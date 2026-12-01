"""Receive-only u-blox monitor tests, including a real Linux tty via a PTY."""
import errno
import os
from pathlib import Path
import pty
import select
import sys
import termios
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ublox'))
from nmea_serial import NmeaMonitor, SerialPort


def nmea(payload):
    body = payload.encode('ascii')
    checksum = 0
    for byte in body:
        checksum ^= byte
    return b'$' + body + f'*{checksum:02X}\r\n'.encode('ascii')


GGA = 'GNGGA,172814.00,3112.0000,N,12130.0000,E,1,08,0.9,22.5,M,7.5,M,,'
RMC = 'GPRMC,172814,A,3112.0000,S,12130.0000,W,0.08,0.0,011226,,,A'
NO_GGA = 'GNGGA,172815.00,,,,,0,00,99.9,,,,,,'
NO_RMC = 'GNRMC,172815.00,V,,,,,,,011226,,,N'


class NmeaTests(unittest.TestCase):
    def test_partial_reads_and_checksum(self):
        state = NmeaMonitor()
        msg = nmea(GGA)
        wrong = msg[:-4] + (b'00' if msg[-4:-2] != b'00' else b'FF') + b'\r\n'
        state.feed(b'\xb5\x62noise' + wrong + msg[:13], now=1)
        first = state.snapshot(now=1)
        self.assertIsNone(first['position'])
        self.assertEqual(first['valid_count'], 0)
        self.assertGreater(first['bytes_received'], 0)
        state.feed(msg[13:], now=1.1)
        received = state.snapshot(now=1.1)
        self.assertEqual(received['valid_count'], 1)
        self.assertAlmostEqual(received['position']['lat'], 31.2)
        self.assertAlmostEqual(received['position']['lon'], 121.5)
        self.assertEqual(received['position']['msl'], 22.5)
        self.assertEqual(received['position']['ellipsoid'], 30.0)
        self.assertEqual(received['used'], 8)
        self.assertEqual(len(received['recent']), 1)

    def test_rmc_only_signed_position_and_expiry(self):
        state = NmeaMonitor(stale_after=5)
        state.feed(nmea(RMC), now=10)
        received = state.snapshot(now=11)
        self.assertAlmostEqual(received['position']['lat'], -31.2)
        self.assertAlmostEqual(received['position']['lon'], -121.5)
        self.assertIsNone(received['position']['msl'])
        self.assertIsNone(state.snapshot(now=15.01)['position'])

    def test_invalid_fix_clears_immediately(self):
        for message in (NO_GGA, NO_RMC, RMC[:-1] + 'E', GGA.replace(',1,08', ',6,08'),
                        GGA.replace('3112.0000', '3160.0000')):
            with self.subTest(message=message):
                state = NmeaMonitor()
                state.feed(nmea(GGA), now=1)
                state.feed(nmea(message), now=2)
                self.assertIsNone(state.snapshot(now=2)['position'])

    def test_fix_mode_and_matching_altitude(self):
        state = NmeaMonitor()
        state.feed(nmea(GGA) + nmea('GPGSA,A,3,01,02,03,04,,,,,,,,,1.4,0.9,1.1'), now=1)
        state.feed(nmea(RMC.replace(',S,', ',N,').replace(',W,', ',E,')), now=1.1)
        result = state.snapshot(now=1.2)
        self.assertEqual(result['mode'], 3)
        self.assertEqual(result['position']['msl'], 22.5)
        state.feed(nmea(RMC.replace('172814', '172815')), now=2)
        self.assertIsNone(state.snapshot(now=2)['position']['msl'])

    def test_gsv_uses_complete_cycles_and_keeps_blank_cn0(self):
        state = NmeaMonitor(stale_after=5)
        # An orphan page must not be mixed into the next cycle.
        state.feed(nmea('GPGSV,2,2,5,05,18,098,,1'), now=0)
        state.feed(nmea('GPGSV,2,1,5,01,45,123,40,02,25,067,32,03,15,201,30,04,19,045,29,1'), now=1)
        self.assertEqual(state.snapshot(now=1)['satellites'], ())
        state.feed(nmea('GPGSV,2,2,5,05,18,098,,1') + nmea('BDGSV,1,1,1,09,20,300,35'), now=2)
        rows = state.snapshot(now=2)['satellites']
        self.assertEqual(len(rows), 6)
        self.assertIn(('GP', '1', 5, 18, 98, None), rows)
        self.assertIn(('BD', '', 9, 20, 300, 35), rows)
        self.assertEqual(state.snapshot(now=8)['satellites'], ())

    def test_recovers_from_non_nmea_and_overlong_line(self):
        state = NmeaMonitor()
        state.feed(b'$' + b'x' * 9000, now=0)
        state.feed(b'junk\xff\x00' + nmea(GGA), now=1)
        self.assertEqual(state.snapshot(now=1)['valid_count'], 1)


class SerialTests(unittest.TestCase):
    def test_9600_8n1_receive_only_and_release(self):
        remote, device = pty.openpty()
        self.addCleanup(os.close, remote)
        self.addCleanup(os.close, device)
        path = os.ttyname(device)
        prior = termios.tcgetattr(device)
        state = NmeaMonitor()
        with SerialPort(path) as connection:
            attrs = termios.tcgetattr(device)
            self.assertEqual(attrs[4:6], [termios.B9600] * 2)
            self.assertEqual(attrs[2] & termios.CSIZE, termios.CS8)
            self.assertFalse(attrs[2] & (termios.PARENB | termios.CSTOPB | termios.CRTSCTS))
            self.assertFalse(attrs[0] & (termios.IXON | termios.IXOFF))
            self.assertFalse(attrs[3] & (termios.ICANON | termios.ECHO))
            self.assertEqual(connection.read(), b'')
            os.write(remote, nmea(GGA))
            self.assertTrue(select.select([device], [], [], 1)[0])
            state.feed(connection.read(), now=1)
            self.assertEqual(state.snapshot(now=1)['used'], 8)
            self.assertFalse(select.select([remote], [], [], 0.01)[0])
            with self.assertRaises(BlockingIOError) as blocked:
                SerialPort(path)
            self.assertIn(blocked.exception.errno, (errno.EAGAIN, errno.EACCES))
        self.assertEqual(termios.tcgetattr(device), prior)
        with SerialPort(path):
            pass


if __name__ == '__main__':
    unittest.main()
