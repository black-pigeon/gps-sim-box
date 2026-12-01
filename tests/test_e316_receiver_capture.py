import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


CAPTURE = Path(__file__).resolve().parents[1] / 'tools/e316/capture-receiver.py'
MOCK = '''#!/usr/bin/env python3
import os, sys, time
from pathlib import Path
with Path(os.environ['TEST_SSH_LOG']).open('a') as f:
    f.write(' '.join(sys.argv[1:]) + '\\n')
if 'gpspipe' in sys.argv[-1]:
    if os.environ.get('TEST_DENY'):
        sys.stderr.write('Permission denied (publickey,password)\\n')
        sys.exit(255)
    body = bytes((1, 6, 52, 0)) + bytes(52)
    a = sum(body) % 256
    b = sum((len(body)-i)*x for i,x in enumerate(body)) % 256
    packet = bytes.fromhex('b562') + body + bytes((a,b))
    if os.environ.get('TEST_NMEA'):
        packet = b'$NMEA,sample\\n'
    while True:
        os.write(1, packet)
        time.sleep(.05)
else:
    for seq in sys.stdin:
        print(seq.strip(), 'test-boot', f'{time.monotonic():.2f}', flush=True)
'''


class ReceiverCapture(unittest.TestCase):
    def capture(self, path, *, deny=False, nmea=False, control=False):
        ssh = path / 'ssh'
        ssh.write_text(MOCK)
        ssh.chmod(0o700)
        args = [sys.executable, str(CAPTURE), str(path/'data'), '--e200', 'test-e200',
                '--e316', 'test-e316', '--seconds', '2', '--anchor-interval', '0.3']
        if control:
            args += ['--e316-control-path', str(path/'receiver.sock')]
        env = dict(os.environ, PATH=f'{path}:{os.environ["PATH"]}', TEST_SSH_LOG=str(path/'calls'))
        if deny:
            env['TEST_DENY'] = 'yes'
        if nmea:
            env['TEST_NMEA'] = 'yes'
        return subprocess.run(args, capture_output=True, text=True, env=env, timeout=8)

    def test_same_host_capture_keeps_byte_offsets_and_never_starts_tx(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            run = self.capture(path)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertIn('READY', run.stdout)
            data = path/'data'
            raw = (data/'raw.ubx').read_bytes()
            arrivals = list(map(json.loads, (data/'raw-arrival.jsonl').read_text().splitlines()))
            anchors = list(map(json.loads, (data/'board-uplink.jsonl').read_text().splitlines()))
            self.assertGreaterEqual(len(anchors), 3)
            self.assertGreater(len(arrivals), 8)
            self.assertEqual(arrivals[-1]['end_offset'], len(raw))
            self.assertTrue(all(r['boot_id'] == 'test-boot' and r['send'] <= r['recv'] for r in anchors))
            calls = (path/'calls').read_text().splitlines()
            self.assertEqual(len(calls), 2)
            self.assertTrue(all('StrictHostKeyChecking=yes' in line and 'BatchMode=yes' in line for line in calls))
            self.assertTrue(any('gpspipe -R' in line and '/dev/ttyPS1' in line for line in calls))
            self.assertTrue(any('/proc/uptime' in line for line in calls))

    def test_denied_receiver_stops_without_ready(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            run = self.capture(path, deny=True)
            self.assertNotEqual(run.returncode, 0)
            self.assertNotIn('READY', run.stdout)
            self.assertIn('Permission denied', (path/'data/e316-ssh.stderr').read_text())

    def test_reuses_only_e316_control_socket_with_strict_ssh_options(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            run = self.capture(path, control=True)
            self.assertEqual(run.returncode, 0, run.stderr)
            calls = (path/'calls').read_text().splitlines()
            self.assertEqual(len(calls), 2)
            e316 = next(line for line in calls if 'gpspipe -R' in line)
            e200 = next(line for line in calls if '/proc/uptime' in line)
            self.assertIn(f'-S {path}/receiver.sock', e316)
            self.assertIn('StrictHostKeyChecking=yes', e316)
            self.assertIn('BatchMode=yes', e316)
            self.assertNotIn('receiver.sock', e200)

    def test_non_ubx_stream_is_not_ready_for_scoring(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            run = self.capture(path, nmea=True)
            self.assertNotEqual(run.returncode, 0)
            self.assertNotIn('READY', run.stdout)
            self.assertIn('UBX solution', run.stderr)
