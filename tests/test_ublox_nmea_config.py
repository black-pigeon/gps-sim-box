"""Exercise the maintenance CLI against a pseudo-terminal, not a receiver."""
from pathlib import Path
import os
import pty
import select
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/ublox'))
from nmea_serial import NmeaMonitor, SerialPort

POLL = bytes.fromhex('b5 62 06 17 00 00 1d 5d')
ORIGINAL = bytes((0, 0x40, 8, 0, 0, 0, 0, 0, 1, 3, 0, 1, 66, 68, 0, 0, 0, 0, 0, 0))
DESIRED = ORIGINAL[:1] + b'\x41' + ORIGINAL[2:]


def packet(message, payload=b''):
    body = message + len(payload).to_bytes(2, 'little') + payload
    return b'\xb5\x62' + body + bytes((sum(body) % 256, sum(sum(body[:i]) for i in range(1,len(body)+1)) % 256))


class ConfigTests(unittest.TestCase):
    def setUp(self):
        self.remote, self.slave = pty.openpty()
        self.addCleanup(os.close, self.remote)
        self.addCleanup(os.close, self.slave)
        self.port = os.ttyname(self.slave)

    def cli(self, *args):
        p = subprocess.Popen([sys.executable, str(ROOT/'tools/ublox/ublox-nmea-config.py'), self.port, *args],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.addCleanup(self.cleanup, p)
        return p

    @staticmethod
    def cleanup(p):
        if p.poll() is None:
            p.kill()
        p.communicate()

    def receive(self, expected):
        data = b''
        while len(data) < len(expected):
            self.assertTrue(select.select([self.remote],[],[],1)[0], repr(data))
            data += os.read(self.remote, len(expected)-len(data))
        self.assertEqual(data, expected)

    def reply(self, cfg):
        data = packet(b'\x06\x17', cfg)
        os.write(self.remote, b'$GPGSV,1,1,00*79\r\n' + data[:4])
        os.write(self.remote, data[4:])

    def test_poll_only(self):
        p = self.cli()
        self.receive(POLL)
        self.reply(ORIGINAL)
        self.assertIn('4.00', p.communicate(timeout=3)[0])
        self.assertEqual(p.returncode, 0)
        self.assertFalse(select.select([self.remote], [], [], 0)[0])

    def test_set_preserves_rest_and_polls_after_ack(self):
        p = self.cli('--set-4.10')
        self.receive(POLL)
        self.reply(ORIGINAL)
        self.receive(packet(b'\x06\x17', DESIRED))
        os.write(self.remote, packet(b'\x05\x01', b'\x06\x17'))
        self.receive(POLL)
        self.reply(DESIRED)
        out = p.communicate(timeout=3)[0]
        self.assertEqual(p.returncode,0,out)
        self.assertIn('回读',out)
        self.assertIn('4.10',out)
        self.assertFalse(select.select([self.remote], [], [], 0)[0])

    def test_no_write_when_already_4_10(self):
        p = self.cli('--set-4.10')
        self.receive(POLL)
        self.reply(DESIRED)
        self.assertIn('无需写入', p.communicate(timeout=3)[0])
        self.assertEqual(p.returncode, 0)
        self.assertFalse(select.select([self.remote], [], [], 0)[0])

    def test_nak_does_not_retry(self):
        p = self.cli('--set-4.10')
        self.receive(POLL)
        self.reply(ORIGINAL)
        self.receive(packet(b'\x06\x17', DESIRED))
        os.write(self.remote, packet(b'\x05\x00', b'\x06\x17'))
        self.assertIn('NAK', p.communicate(timeout=3)[0])
        self.assertNotEqual(p.returncode, 0)
        self.assertFalse(select.select([self.remote], [], [], 0)[0])

    def test_ack_without_application_is_failure(self):
        p = self.cli('--set-4.10')
        self.receive(POLL)
        self.reply(ORIGINAL)
        self.receive(packet(b'\x06\x17', DESIRED))
        os.write(self.remote, packet(b'\x05\x01',b'\x06\x17'))
        self.receive(POLL)
        self.reply(ORIGINAL)
        self.assertIn('回读不符',p.communicate(timeout=3)[0])
        self.assertNotEqual(p.returncode,0)

    def test_unknown_layout_and_busy_port_do_not_write(self):
        p = self.cli('--set-4.10')
        self.receive(POLL)
        self.reply(ORIGINAL[:4])
        self.assertIn('不写入',p.communicate(timeout=3)[0])
        self.assertNotEqual(p.returncode,0)
        with SerialPort(self.port):
            p = self.cli('--set-4.10')
            self.assertIn('占用',p.communicate(timeout=3)[0])
            self.assertNotEqual(p.returncode,0)
        self.assertFalse(select.select([self.remote], [], [], 0)[0])

    def test_beidou_gsv_already_parseable_by_monitor(self):
        body = b'GBGSV,1,1,01,06,62,017,47,1'
        checksum = 0
        for byte in body:
            checksum ^= byte
        monitor = NmeaMonitor()
        monitor.feed(b'$'+body+f'*{checksum:02X}\r\n'.encode(), now=1)
        self.assertEqual(monitor.snapshot(now=1)['satellites'], (('GB','1',6,62,17,47),))


if __name__ == '__main__':
    unittest.main()
