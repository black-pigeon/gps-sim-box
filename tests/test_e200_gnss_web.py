import base64
import concurrent.futures
from contextlib import contextmanager
import http.client
import json
import threading
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/e200'))
from gnss_web.core import Console, Error, validate_scene

SCENE = dict(name='悉尼静态点', lat=-34, lon=151, height_m=0,
             epoch='2022-01-01T08:13:42+08:00', duration_s=10,
             dataset='sim-fixture', attenuation_db=71.75)


class CoreTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.time = 100
        self.console = Console(self.directory.name, now=lambda: self.time)

    def task(self, key='scene', revision=1, request='a'):
        token = self.console.preflight(key, revision)['token']
        return self.console.start(token, request)

    def test_canonical_validation(self):
        self.assertEqual(validate_scene(SCENE)['epoch'], '2022-01-01T00:13:42Z')
        for patch in (dict(lat=True), dict(lon=float('inf')), dict(lat=91),
                      dict(epoch='2022-01-01T00:00:00'), dict(epoch='2022-01-02T00:00:00Z'),
                      dict(duration_s=61), dict(attenuation_db=60.1), dict(attenuation_db=49.75),
                      dict(dataset='../anything'), dict(gpx='x'), dict(name='bad\nlog')):
            with self.subTest(patch=patch), self.assertRaises(Error):
                validate_scene(SCENE | patch)

    def test_save_edit_invalidate_preflight_and_confirm_expiry(self):
        self.assertEqual(self.console.save_scene('scene', SCENE)['revision'], 1)
        stale = self.console.preflight('scene', 1)['token']
        self.assertEqual(self.console.save_scene('scene', SCENE | {'lat': 8})['revision'], 2)
        with self.assertRaises(Error):
            self.console.start(stale, 'a')
        expires = self.console.preflight('scene', 2)['token']
        self.time += 61
        with self.assertRaises(Error):
            self.console.start(expires, 'b')

    def test_exclusion_replay_stop_and_frozen_snapshot(self):
        self.console.save_scene('scene', SCENE)
        first = self.task()
        self.assertEqual(first['status'], 'preparing')
        self.assertEqual(self.console.start('unused', 'a')['id'], first['id'])
        with self.assertRaises(Error):
            self.task(request='b')
        self.console.save_scene('scene', SCENE | {'lat': 8})
        self.assertEqual(self.console.stop(first['id'])['status'], 'stopping')
        self.assertEqual(self.console.stop(first['id'])['status'], 'stopping')
        self.time += 1
        snapshot = self.console.snapshot()
        self.assertIsNone(snapshot['active'])
        run = snapshot['history'][0]
        self.assertEqual(run['status'], 'stopped')
        self.assertEqual(run['scene']['lat'], -34)
        self.assertNotIn('output', [e['status'] for e in run['events']])
        self.assertIsNone(run['hardware_attenuation_db'])

    def test_concurrent_start_has_one_winner_and_no_queue(self):
        self.console.save_scene('scene', SCENE)
        tokens = [self.console.preflight('scene', 1)['token'] for _ in range(12)]
        def run(item):
            n, token = item
            try:
                return self.console.start(token, str(n))['id']
            except Error as exc:
                self.assertEqual(exc.status, 409)
                return None
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
            ids = list(pool.map(run, enumerate(tokens)))
        self.assertEqual(sum(x is not None for x in ids), 1)

    def test_deadline_and_restart_fault_do_not_resume(self):
        self.console.save_scene('scene', SCENE)
        first = self.task()
        self.time = 111
        self.assertEqual(self.console.snapshot()['active']['status'], 'stopping')
        self.time = 112
        self.assertEqual(self.console.snapshot()['history'][0]['status'], 'completed')
        self.assertEqual(self.console.stop(first['id'])['status'], 'completed')
        in_flight = self.task(request='b')
        other = Console(self.directory.name, now=lambda: self.time)
        snapshot = other.snapshot()
        self.assertIsNone(snapshot['active'])
        self.assertEqual(snapshot['history'][0]['status'], 'fault')
        self.assertEqual(snapshot['history'][0]['id'], in_flight['id'])
        self.assertIsNone(snapshot['history'][0]['elapsed_s'])
        self.assertFalse(snapshot['history'][0]['physical_silence_confirmed'])
        self.assertEqual(other.start('unused', 'b')['id'], in_flight['id'])
        self.assertEqual(snapshot['scenes'][0]['name'], SCENE['name'])


class HttpTests(unittest.TestCase):
    def setUp(self):
        from gnss_web.server import make_server
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.console = Console(directory.name)
        server = make_server(self.console, 'test-password-not-for-use', port=0)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.port = server.server_port
        self.origin = f'http://127.0.0.1:{self.port}'

    def request(self, method, path, body=None, *, auth=True, origin=None, host=None):
        headers = {}
        if auth:
            headers['Authorization'] = 'Basic ' + base64.b64encode(b'operator:test-password-not-for-use').decode()
        if origin is not None:
            headers['Origin'] = origin
        if host is not None:
            headers['Host'] = host
        if body is not None:
            headers['Content-Type'] = 'application/json'
        with client(self.port) as conn:
            conn.request(method, path, body=body, headers=headers)
            response = conn.getresponse()
            return response.status, response.read()

    def test_management_requires_auth_host_and_same_origin(self):
        self.assertEqual(self.request('GET', '/', auth=False)[0], 401)
        self.assertEqual(self.request('GET', '/api/state', host='untrusted.invalid')[0], 403)
        self.assertEqual(self.request('GET', '/')[0], 200)
        path = '/api/scenes'
        body = json.dumps(dict(id='scene', scene=SCENE))
        for origin in (None, 'http://untrusted.invalid'):
            self.assertEqual(self.request('POST', path, body, origin=origin)[0], 403)
        self.assertEqual(self.request('POST', path, '{', origin=self.origin)[0], 400)
        self.assertEqual(self.request('POST', path, '{"id":1,"id":2}', origin=self.origin)[0], 400)
        self.assertEqual(self.request('POST', path, ' ' * 8193, origin=self.origin)[0], 413)
        self.assertEqual(self.console.snapshot()['scenes'], [])
        self.assertEqual(self.request('GET', '/api/start')[0], 404)
        self.assertEqual(self.request('GET', '/api/state')[0], 200)

    def test_simulated_http_flow(self):
        def post(path, **payload):
            status, raw = self.request('POST', '/api/' + path, json.dumps(payload), origin=self.origin)
            self.assertEqual(status, 200, raw)
            return json.loads(raw)

        scene = post('scenes', id='sydney', scene=SCENE)
        token = post('preflight', id=scene['id'], revision=scene['revision'])['token']
        task = post('start', token=token, request_id='retry-key')
        self.assertEqual(task['mode'], 'simulation')
        self.assertFalse(task['physical_silence_confirmed'])
        self.assertEqual(post('start', token=token, request_id='retry-key')['id'], task['id'])
        self.assertEqual(post('stop', id=task['id'])['status'], 'stopping')
        state = json.loads(self.request('GET', '/api/state')[1])
        self.assertFalse(state['rf_available'])
        self.assertEqual(state['active']['id'], task['id'])


@contextmanager
def client(port):
    conn = http.client.HTTPConnection('127.0.0.1', port, timeout=3)
    try:
        yield conn
    finally:
        conn.close()


if __name__ == '__main__':
    unittest.main()
