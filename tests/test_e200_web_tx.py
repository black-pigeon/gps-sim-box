"""Host-only integration tests: CGI -> Unix socket -> fake resident runner."""
import concurrent.futures
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
WEB = ROOT / 'firmware/board/e200/gnss-web'
HOST = '192.168.3.122:8080'
GOOD = b'start,31.23,121.47,0,1,60000'
FAKE = r'''#!/usr/bin/env python3
import os, select, sys, time
from pathlib import Path
mode = (Path(__file__).parent / 'mode').read_text()
if mode == 'reject':
    print('E200 WEB PREFLIGHT', flush=True)
    sys.exit(2)
if mode == 'deadline':
    select.select([0], [], [], 6)
    print('E200 WEB QUIET\nE200 WEB CLEAN', flush=True)
    sys.exit(1)
if mode == 'rogue':
    print('E200 WEB ARM\nE200 WEB DRAIN\nE200 WEB QUIET\nE200 WEB CLEAN', flush=True)
    sys.exit(0)
print('E200 WEB ATTEN ' + sys.argv[2], flush=True)
print('E200 WEB ARM', flush=True)
if mode == 'stop' and select.select([0], [], [], 6)[0] and not os.read(0, 1):
    print('E200 WEB QUIET\nE200 WEB CLEAN', flush=True)
    sys.exit(1)
time.sleep(.25)
print('E200 WEB DRAIN', flush=True)
if mode != 'unclean':
    print('E200 WEB QUIET\nE200 WEB CLEAN', flush=True)
'''


class ResidentTxTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='e200-tx-test-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.d = Path(cls.tmp.name)
        cls.fake = cls.d / 'fake'
        cls.fake.write_text(FAKE)
        cls.fake.chmod(0o755)
        cls.sock = cls.d / 'socket'
        cls.dirty = cls.d / 'dirty'
        cls.link = cls.d / 'link'
        for stem in ('tx-cgi', 'tx-supervisor'):
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2',
                            f'-DE200_TX_SOCKET="{cls.sock}"', f'-DE200_TX_DIRTY="{cls.dirty}"',
                            f'-DE200_TX_RUNNER="{cls.fake}"', f'-DE200_TX_LINK="{cls.link}"', '-DE200_TX_SETUP_MS=450',
                            '-DE200_TX_STOP_MS=450', WEB / (stem + '.c'), '-lm', '-o', cls.d / stem], check=True)

    def setUp(self):
        self.dirty.unlink(missing_ok=True)
        self.link.write_text('0\n')
        self.link.chmod(0o644)
        self.mode('normal')
        self.start_daemon()

    def start_daemon(self):
        self.sock.unlink(missing_ok=True)
        self.daemon = subprocess.Popen([self.d / 'tx-supervisor'], stdout=subprocess.DEVNULL)
        self.addCleanup(self.stop_daemon, self.daemon)
        self.wait(lambda d: d['state'] != 'unavailable')

    @staticmethod
    def stop_daemon(daemon):
        if daemon.poll() is None:
            daemon.terminate()
            daemon.wait(timeout=5)

    def mode(self, value):
        (self.d / 'mode').write_text(value)

    def call(self, body=GOOD, method='POST', **overrides):
        env = dict(REQUEST_METHOD=method, HTTP_HOST=HOST, HTTP_ORIGIN='http://' + HOST,
                   SCRIPT_NAME='/cgi-bin/tx', PATH_INFO='', QUERY_STRING='',
                   CONTENT_LENGTH=str(len(body)), CONTENT_TYPE='application/vnd.e200.tx')
        env.update(overrides)
        out = subprocess.run([self.d / 'tx-cgi'], env=env, input=body, capture_output=True,
                             check=True, timeout=5).stdout
        header, payload = out.split(b'\r\n\r\n', 1)
        headers = dict(line.split(b': ', 1) for line in header.split(b'\r\n'))
        self.assertIn(b'Content-Length', headers, 'browser must not have to wait for connection EOF')
        self.assertEqual(int(headers[b'Content-Length']), len(payload))
        self.assertEqual(headers.get(b'Connection'), b'close')
        return int(header.split()[1]), json.loads(payload)

    def wait(self, predicate):
        end = time.monotonic() + 5
        while time.monotonic() < end:
            data = self.call(method='GET')[1]
            if predicate(data):
                return data
            time.sleep(.025)
        self.fail(f'state timed out: {data}')

    def test_config_limits_and_same_origin(self):
        self.assertEqual(self.call()[0], 202)
        self.wait(lambda r: r['state'] == 'done')
        for bad in (b'start,90.1,0,0,1,250', b'start,0,181,0,1,250', b'start,1,2,nan,1,250',
                    b'start,1,2,0,121,250', b'start,1,2,0,0,0', b'start,1,2,0,1,78001',
                    b'start,1,2,0,1,60100', b'start,1,2,0,1,-250', GOOD + b'\x00'):
            self.assertEqual(self.call(bad)[0], 400, bad)
        self.assertEqual(self.call(HTTP_ORIGIN='http://different')[0], 403)
        self.assertEqual(self.call(HTTP_HOST='different')[0], 403)
        self.assertEqual(self.call(PATH_INFO='/extra')[0], 404)
        self.assertEqual(self.call(CONTENT_TYPE='text/plain')[0], 415)
        for attenuation in (b'0', b'78000'):
            self.assertEqual(self.call(b'start,-90,-180,-500,120,' + attenuation)[0], 202)
            self.wait(lambda r: r['state'] == 'done')

    def test_unconfigured_or_uncalibrated_link_cannot_start(self):
        self.link.unlink()
        self.assertFalse(self.call(method='GET')[1]['link_enabled'])
        self.assertEqual(self.call(), (409, {'state': 'link_not_configured'}))
        self.link.write_text('62000\n')
        self.link.chmod(0o644)
        self.assertEqual(self.call(), (409, {'state': 'below_link_floor'}))
        self.assertEqual(self.call(method='GET')[1]['min_attenuation_mdb'], 62000)
        self.link.write_text('0\n')
        self.link.chmod(0o666)
        try:
            self.assertFalse(self.call(method='GET')[1]['link_enabled'])
        finally:
            self.link.chmod(0o644)

    def test_track_uses_same_session_and_reports_endpoints(self):
        body = b'track,120,60000,-33.8688,151.2093,25,-33.8681,151.21,25,-33.8674,151.2094,25'
        code, r = self.call(body)
        self.assertEqual(code, 202)
        self.assertEqual((r['mode'], r['points'], r['lat'], r['end_lat']),
                         ('track', 3, -33.8688, -33.8674))
        self.wait(lambda r: r['state'] == 'done')
        for bad in (b'track,59,60000,1,2,0,1,3,0', b'track,120,60000,1,2,0',
                    b'track,120,60000,1,2,0,1,181,0', b'track,120,60000,1,2,0,1,3'):
            self.assertEqual(self.call(bad)[0], 400)

    def test_receipt_and_concurrent_starts(self):
        self.mode('stop')
        with concurrent.futures.ThreadPoolExecutor() as pool:
            replies = list(pool.map(lambda _: self.call(), range(10)))
        self.assertEqual(sorted(code for code, _ in replies), [202] + [409] * 9)
        receipt = next(data for code, data in replies if code == 202)
        self.assertEqual(receipt['state'], 'accepted')
        self.assertIsNone(receipt['attenuation_readback_mdb'])
        r = self.wait(lambda r: r['state'] == 'running')
        self.assertEqual((r['run_id'], r['lat'], r['lon'], r['attenuation_readback_mdb']),
                         (receipt['run_id'], 31.23, 121.47, 60000))
        self.assertTrue(r['armed'])
        self.assertFalse(r['drained'])
        self.assertEqual(self.call(b'stop,' + b'0' * 16)[0], 409)
        self.assertEqual(self.call(b'stop,' + r['run_id'].encode())[0], 202)
        done = self.wait(lambda r: r['state'] == 'stopped')
        self.assertEqual(done['cleanup'], 'confirmed')
        self.assertFalse(done['drained'])

    def test_success_requires_drain_and_cleanup(self):
        self.call()
        done = self.wait(lambda r: r['state'] == 'done')
        self.assertTrue(done['armed'] and done['drained'])
        self.assertEqual(done['cleanup'], 'confirmed')
        self.mode('rogue')
        self.call()
        failed = self.wait(lambda r: r['state'] == 'failed')
        self.assertFalse(failed['armed'] or failed['drained'])

    def test_failed_cleanup_blocks_next_start_and_restart(self):
        self.mode('unclean')
        self.call()
        r = self.wait(lambda r: r['state'] == 'cleanup_unconfirmed')
        self.assertEqual(self.call()[0], 409)
        self.assertEqual(r['cleanup'], 'unconfirmed')
        self.stop_daemon(self.daemon)
        self.start_daemon()
        self.assertEqual(self.call(method='GET')[1]['state'], 'cleanup_unconfirmed')
        self.assertEqual(self.call()[0], 409)

    def test_deadline_and_preflight(self):
        self.mode('deadline')
        self.call()
        r = self.wait(lambda r: r['state'] == 'failed')
        self.assertEqual((r['reason'], r['cleanup']), ('deadline', 'confirmed'))
        self.mode('reject')
        self.call()
        r = self.wait(lambda r: r['state'] == 'failed')
        self.assertEqual((r['reason'], r['cleanup']), ('preflight', 'not_started'))


if __name__ == '__main__':
    unittest.main()
