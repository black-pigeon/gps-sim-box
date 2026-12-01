"""Exercise the 12-lane CGI and supervisor with a runner in place of the radio."""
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

    def test_track_duration_does_not_set_transmit_deadline(self):
        self.assertEqual(self.call(b'track-cont,60,70000,-30,30,20,-30.0001,30,20,uploaded')[0], 202)
        run = self.wait(lambda d: d['state'] == 'running')
        self.assertEqual((run['mode'], run['duration_s'], run['track_duration_s'], run['nav']),
                         ('track', None, 60, 'uploaded'))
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
        'test_track_duration_does_not_set_transmit_deadline'))
