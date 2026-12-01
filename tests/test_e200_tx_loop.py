import importlib.util
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location('loop', Path(__file__).resolve().parents[1] /
                                             'tools/e200/check-tx-loop.py')
loop = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(loop)


def fixture():
    tx = [0x0800, 0x08000000, 0xf800, 0xf8000000] * 1024
    rx = [0x0080, 0x00800000, 0xff80, 0xff800000] * 1024
    trace = bytearray()
    for tick in range(0x4000 + 129):
        take = tick % 4 == 0 and tick < 0x4000
        get = tick % 4 == 3
        if take or get or tick % 4 == 0 or tick == 0x4080:
            t = tx[tick // 4] if take else 0
            ri = (tick - 27) // 4
            r = rx[ri] if get and 0 <= ri < len(rx) else 0
            flags = (0x33 if take else 0x30 if tick % 4 == 0 else 0) | (0xc0 if get else 0)
            flags |= 4 if tick >= 0x4000 else 0
            trace.extend(struct.pack('<III', t, r, (tick << 8) | flags |
                                     (0x80000000 if tick == 0x4080 else 0)))
    return trace


class TraceTest(unittest.TestCase):
    def test_known_roundtrip_and_bad_sign(self):
        trace = fixture()
        self.assertEqual(loop.check(trace, 61440000)['delay_clocks'], 27)
        for i, (_, rx, _) in enumerate(struct.iter_unpack('<III', trace)):
            if rx == 0xff80:
                struct.pack_into('<I', trace, i * 12 + 4, 0x0080)
                break
        with self.assertRaisesRegex(ValueError, 'RX sample'):
            loop.check(trace, 61440000)

    def test_cli_accepts_7m68_and_reports_delay_at_its_data_clock(self):
        with tempfile.TemporaryDirectory() as tmp:
            trace = Path(tmp) / 'loop.trace'
            trace.write_bytes(fixture())
            result = subprocess.run([sys.executable, SPEC.origin, str(trace), '--rate', '7680000'],
                                    capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('delay=27 DATA_CLK cycles (878.91 ns)', result.stdout)

    def test_rejects_missing_end_and_corrupt_tx(self):
        trace = fixture()
        with self.assertRaisesRegex(ValueError, 'end marker'):
            loop.check(trace[:-12], 61440000)
        trace[0] ^= 1
        with self.assertRaisesRegex(ValueError, 'TX sample'):
            loop.check(trace, 61440000)
