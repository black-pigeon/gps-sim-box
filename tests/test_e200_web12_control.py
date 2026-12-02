"""Exercise the 12-lane CGI and supervisor with a runner in place of the radio."""
import concurrent.futures
from pathlib import Path
import socket
import subprocess
import unittest
from unittest.mock import patch

import test_e200_web_tx as legacy


class Web12ControlTest(legacy.ResidentTxTest):
    @classmethod
    def setUpClass(cls):
        run = subprocess.run
        fake = r'''#!/usr/bin/env python3
import os, struct, sys
if sys.argv[1] == 'auto' and sys.argv[-2:] == ['90', '20']:
    print('E200 WEB TRACK_COVERAGE\nE200 WEB PREFLIGHT', flush=True)
    raise SystemExit(2)
print('E200 WEB ATTEN ' + sys.argv[2], flush=True)
print('E200 WEB ARM', flush=True)
while value := os.read(0, 4):
    print('E200 WEB SET_ATTEN ' + str(struct.unpack('=I', value)[0]), flush=True)
print('E200 WEB QUIET\nE200 WEB CLEAN', flush=True)
raise SystemExit(1)
'''

        def compile_web12(cmd, *args, **kwargs):
            return run([cmd[0], '-DE200_WEB12', *cmd[1:]], *args, **kwargs)

        with patch.object(legacy, 'FAKE', fake), patch.object(subprocess, 'run', compile_web12):
            super().setUpClass()

    def setUp(self):
        super().setUp()
        self.link.write_text('65000\n')

    def test_continuous_start_live_attenuation_and_manual_stop(self):
        self.assertEqual(self.call(b'start-cont,-30,30,20,70000,recent')[0], 202)
        run = self.wait(lambda d: d['state'] == 'running')
        run_id = run['run_id'].encode()
        self.assertTrue(run['continuous'])
        self.assertIsNone(run['duration_s'])
        self.assertEqual(run['nav'], 'recent')
        self.assertEqual(self.call(b'atten,' + run_id + b',65000')[0], 202)
        self.assertEqual(self.wait(lambda d: d['attenuation_readback_mdb'] == 65000)['run_id'], run['run_id'])
        self.assertEqual(self.call(b'stop,' + run_id)[0], 202)
        self.assertEqual(self.wait(lambda d: d['state'] == 'stopped')['cleanup'], 'confirmed')

    def test_clock_timeout_does_not_block_start_or_stop(self):
        clock_sock = str(self.sock) + '.clock'
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as endpoint:
            endpoint.bind(clock_sock)
            self.addCleanup(Path(clock_sock).unlink, missing_ok=True)
            endpoint.listen(1)
            endpoint.settimeout(3)
            with concurrent.futures.ThreadPoolExecutor() as worker:
                waiting = worker.submit(self.call, method='GET', QUERY_STRING='clock')
                peer, _ = endpoint.accept()
                with peer:
                    self.assertEqual(peer.recv(64), b'status')
                    self.assertEqual(self.call(b'start-cont,-30,30,20,70000,legacy')[0], 202)
                    run = self.wait(lambda d: d['state'] == 'running')
                    self.assertNotIn('clock', run)
                    self.assertEqual(self.call(b'stop,' + run['run_id'].encode())[0], 202)
                    self.assertEqual(self.wait(lambda d: d['state'] == 'stopped')['cleanup'], 'confirmed')
                    self.assertFalse(waiting.done())
                self.assertEqual(waiting.result()[0], 503)

    def test_track_duration_does_not_set_transmit_deadline(self):
        self.assertEqual(self.call(b'track-cont,60,70000,-30,30,20,-30.0001,30,20,uploaded')[0], 202)
        run = self.wait(lambda d: d['state'] == 'running')
        self.assertEqual((run['mode'], run['duration_s'], run['track_duration_s'], run['nav']),
                         ('track', None, 60, 'uploaded'))
        self.assertEqual(self.call(b'stop,' + run['run_id'].encode())[0], 202)
        self.assertEqual(self.wait(lambda d: d['state'] == 'stopped')['cleanup'], 'confirmed')

    def test_auto_track_timing_and_coverage_preflight(self):
        request = (b'track-cont,auto,65000,30.8228226,121.0071971,120,30.8269535,121.0659061,120,'
                   b'30.8269535,121.0659061,120,30.8151606,121.0638461,120,30.8107341,121.0422164,120,recent')
        self.assertEqual(self.call(request)[0], 202)
        run = self.wait(lambda d: d['state'] == 'running')
        self.assertEqual((run['mode'], run['duration_s'], run['track_duration_s']), ('track', None, 392))
        self.assertEqual(self.call(b'stop,' + run['run_id'].encode())[0], 202)
        self.assertEqual(self.wait(lambda d: d['state'] == 'stopped')['cleanup'], 'confirmed')
        self.assertEqual(self.call(b'track-cont,auto,65000,0,0,20,0,90,20')[0], 202)
        run = self.wait(lambda d: d['state'] == 'failed')
        self.assertEqual((run['reason'], run['cleanup'], run['armed']), ('track_coverage', 'not_started', False))
        self.assertEqual(self.call(b'track-cont,auto,65000,0,0,20,0,0,20')[0], 400)
        self.assertEqual(self.call(b'track,auto,65000,0,0,20,0,90,20')[0], 400)

    def test_status_preserves_all_sixteen_waypoints_for_a_new_client(self):
        # Long, valid double encodings exercise the size of the status datagram as
        # well as exact order and height. This worker is entirely simulated.
        points = [[-1.2345678901234567e-300, -2.3456789012345678e-300, -3.4567890123456789e-300]
                  for _ in range(15)] + [[-33.867412345678901, 151.20941234567891, 24.987654321098765]]
        coordinates = ','.join(format(x, '.17g') for point in points for x in point)
        request = f'track-cont,60,65000,{coordinates},recent'.encode()
        code, receipt = self.call(request)
        self.assertEqual(code, 202)
        self.assertEqual(receipt.get('waypoints'), points)
        run = self.wait(lambda d: d['state'] == 'running')
        self.assertEqual((run['run_id'], run['points'], run.get('waypoints')),
                         (receipt['run_id'], 16, points))
        code, status = self.call(method='GET')
        self.assertEqual(code, 200)
        self.assertEqual((status['run_id'], status['state'], status.get('waypoints')),
                         (receipt['run_id'], 'running', points))
        self.assertEqual(self.call(b'stop,' + run['run_id'].encode())[0], 202)
        self.assertEqual(self.wait(lambda d: d['state'] == 'stopped')['cleanup'], 'confirmed')

    def test_five_minute_start_and_attenuation_update_keep_same_run(self):
        self.assertEqual(self.call(b'start,-30,30,20,301,70000')[0], 400)
        self.assertEqual(self.call(b'start,-30,30,20,300,70000')[0], 202)
        run = self.wait(lambda d: d['state'] == 'running')
        run_id = run['run_id'].encode()
        self.assertEqual(run['duration_s'], 300)
        self.assertEqual(self.call(b'atten,' + b'0' * 16 + b',65000')[1]['state'], 'no_matching_run')
        self.assertEqual(self.call(b'atten,' + run_id + b',64750')[1]['state'], 'below_link_floor')
        self.assertEqual(self.call(b'atten,' + run_id + b',65001')[0], 400)
        self.assertEqual(self.call(b'atten,' + run_id + b',65000')[0], 202)
        result = self.wait(lambda d: d['attenuation_readback_mdb'] == 65000)
        self.assertEqual((result['run_id'], result['state'], result['duration_s']), (run['run_id'], 'running', 300))
        self.assertEqual(self.call(b'stop,' + run_id)[0], 202)
        self.assertEqual(self.wait(lambda d: d['state'] == 'stopped')['cleanup'], 'confirmed')
        self.assertEqual(self.call(b'atten,' + run_id + b',70000')[1]['state'], 'no_matching_run')


def load_tests(loader, tests, pattern):
    # The legacy fixture uses an earlier protocol and a simulated 1-second transmission.
    return unittest.TestSuite(Web12ControlTest(name) for name in (
        'test_five_minute_start_and_attenuation_update_keep_same_run',
        'test_continuous_start_live_attenuation_and_manual_stop',
        'test_track_duration_does_not_set_transmit_deadline',
        'test_clock_timeout_does_not_block_start_or_stop',
        'test_auto_track_timing_and_coverage_preflight',
        'test_status_preserves_all_sixteen_waypoints_for_a_new_client'))
