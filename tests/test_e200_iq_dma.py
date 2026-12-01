#!/usr/bin/env python3
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / 'tools/e200/check-iq-dma.py'


class CaptureTest(unittest.TestCase):
    def checker(self, cap, *args):
        return subprocess.run([sys.executable, TOOL, cap, *args], capture_output=True, text=True)

    def test_ramp_exact_and_corrupt(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            file = directory / 'ramp.iqcap'
            raw = directory / 'ramp.sc16le'
            # Fixed independent vectors; exercise index rollover above 16 bits.
            data = b''.join(struct.pack('<HH', (i ^ 0x8000) & 0xffff,
                                        ((i // 65536) * 512 + i % 512) ^ 0xa580)
                            for i in range(65538))
            self.assertEqual(data[-8:], bytes.fromhex('008080a7018081a7'))
            head = struct.pack('<4sIIIQII', b'E2IQ', 1, 1, 7680000, 0, 65538, 0x80010002)
            file.write_bytes(head + data)
            result = self.checker(file, '--extract', raw)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn(hashlib.sha256(data).hexdigest(), result.stdout)
            self.assertEqual(raw.read_bytes(), data)
            file.write_bytes(head + data[:8] + b'\0' + data[9:])
            result = self.checker(file)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('sample 2', result.stderr)
            file.write_bytes(head + data[:-4])
            self.assertIn('length', self.checker(file).stderr)

    def test_gps_window_and_status(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            capture = directory / 'gps.iqcap'
            reference = directory / 'reference.sc16le'
            reference.write_bytes(bytes(range(16)))
            origin = 0xffffffff
            head = struct.pack('<4sIIIQII', b'E2IQ', 1, 0, 7680000, origin + 1, 2, 0x80000002)
            capture.write_bytes(head + bytes(range(4, 12)))
            self.assertNotEqual(self.checker(capture).returncode, 0)
            result = self.checker(capture, '--reference', reference, '--reference-first', str(origin))
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('first=4294967296 end_exclusive=4294967298', result.stdout)
            self.assertIn('outside', self.checker(capture, '--reference', reference).stderr)
            capture.write_bytes(head[:-4] + struct.pack('<I', 0x40000002) + bytes(range(4, 12)))
            self.assertIn('status', self.checker(capture, '--reference', reference).stderr)


if __name__ == '__main__':
    unittest.main()
