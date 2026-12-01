"""Exercise full arbitrary-IQ loop traces; fixed tones must not hide bad alignment."""
import importlib.util
from pathlib import Path
import random
import struct
import unittest
import zlib

SPEC = importlib.util.spec_from_file_location('nav_loop', Path(__file__).resolve().parents[1] /
                                             'tools/e200/check-nav-loop.py')
nav = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(nav)


def fixture(count=7680, delay=46):
    rng = random.Random(20261127)
    pairs = [(0, 0)] * 3 + [(15, -1), (32767, -32768), (-17, 16)]
    pairs += [(rng.randrange(-16384, 16384), rng.randrange(-16384, 16384))
              for _ in range(count - len(pairs) - 2)]
    pairs += [(0, 0)] * 2
    reference = b''.join(struct.pack('<hh', *pair) for pair in pairs)
    # Hardware keeps signed bits [15:4] of each SC16 component. These hand
    # checked boundary values catch rounding, truncation and sign mistakes.
    converted = [(i // 16 & 0xffff) | (q // 16 & 0xffff) << 16 for i, q in pairs]
    assert converted[3:6] == [0xffff0000, 0xf80007ff, 0x0001fffe]
    end = 4 * (count - 1) + 129
    rows = []
    for tick in range(end + 1):
        req = tick % 4 == 0
        take = req and tick < 4 * count
        get = tick % 4 == delay % 4
        if not (req or get or tick == end):
            continue
        tx = struct.unpack_from('<I', reference, tick)[0] if take else 0
        ri = (tick - delay) // 4
        rx = converted[ri] if get and 0 <= ri < count else 0
        flags = (0x30 if req else 0) | (0xc0 if get else 0)
        flags |= 3 if tick <= 4 * (count - 1) else 4
        flags |= 1 if take else 0
        if not take:
            flags &= ~1
        meta = tick << 8 | flags | (0x80000000 if tick == end else 0)
        rows.append((tx, rx, meta))
    return bytearray(b''.join(struct.pack('<III', *row) for row in rows)), reference


class NavigationLoopTest(unittest.TestCase):
    def test_full_millisecond_handles_initial_zeros_and_signed_msb12(self):
        trace, ref = fixture()
        result = nav.check(trace, ref, 7680000)
        self.assertEqual(result['samples'], 7680)
        self.assertEqual(result['delay_clocks'], 46)
        self.assertLess(result['rows'], 16384)
        self.assertGreaterEqual(result['tail_samples'], 4)

    def test_finds_delay_at_each_adc_phase(self):
        for delay in (1, 27, 44, 45, 46, 47, 95):
            with self.subTest(delay=delay):
                trace, ref = fixture(count=64, delay=delay)
                self.assertEqual(nav.check(trace, ref, 7680000)['delay_clocks'], delay)

    def test_detects_tx_lsb_corruption_even_when_rx_quantization_hides_it(self):
        trace, ref = fixture(count=64)
        trace[0] ^= 1
        with self.assertRaisesRegex(ValueError, 'TX sample'):
            nav.check(trace, ref, 7680000)

    def test_rejects_corrupt_rx_swapped_iq_and_shifted_samples(self):
        trace, ref = fixture(count=64)
        rx_rows = [i for i, (_, _, m) in enumerate(struct.iter_unpack('<III', trace))
                   if m & 0xc0]
        for kind in ('bit', 'swap', 'drop'):
            altered = bytearray(trace)
            ix = rx_rows[20]
            rx = struct.unpack_from('<I', altered, ix * 12 + 4)[0]
            if kind == 'bit':
                rx ^= 1
            elif kind == 'swap':
                rx = ((rx & 0xffff) << 16) | (rx >> 16)
            else:
                rx = struct.unpack_from('<I', altered, rx_rows[21] * 12 + 4)[0]
            struct.pack_into('<I', altered, ix * 12 + 4, rx)
            with self.subTest(kind=kind), self.assertRaisesRegex(ValueError, 'RX'):
                nav.check(altered, ref, 7680000)

    def test_rejects_missing_rows_end_faults_and_trailing_signal(self):
        trace, ref = fixture(count=64)
        variants = [trace[:-12], trace[:36] + trace[48:]]
        for bit in (0x08, 0x01000000, 0x10):
            altered = bytearray(trace)
            struct.pack_into('<I', altered, 8, struct.unpack_from('<I', altered, 8)[0] ^ bit)
            variants.append(altered)
        altered = bytearray(trace)
        for i in range(len(altered) // 12 - 1, 0, -1):
            meta = struct.unpack_from('<I', altered, i * 12 + 8)[0]
            if meta & 0xc0:
                struct.pack_into('<I', altered, i * 12 + 4, 1)
                break
        variants.append(altered)
        for index, altered in enumerate(variants):
            with self.subTest(index=index), self.assertRaises(ValueError):
                nav.check(altered, ref, 7680000)

    def test_rejects_empty_partial_oversize_and_unidentifiable_reference(self):
        trace, ref = fixture(count=64)
        for altered_ref in (b'', ref[:-1], ref[:32], bytes(len(ref)), ref * 129):
            with self.subTest(size=len(altered_ref)), self.assertRaises(ValueError):
                nav.check(trace, altered_ref, 7680000)


class FrameExtentTest(unittest.TestCase):
    @staticmethod
    def frame(first=0, end=7680, kind=1, generation=1):
        payload = struct.pack('<4sHHIIIHHQQ', b'GPS1', 1, kind, 124, 7680000,
                              generation, 1, 0, first, end) + bytes(80)
        return payload + struct.pack('<I', zlib.crc32(payload))

    def test_gets_exact_complete_frame_extent(self):
        self.assertEqual(nav.frame_samples(self.frame()), 7680)
        self.assertEqual(nav.frame_samples(self.frame(end=100) +
                         self.frame(first=100, end=7680, kind=2)), 7680)

    def test_rejects_corrupt_partial_discontinuous_and_oversized_frames(self):
        good = self.frame()
        bad_crc = bytearray(good)
        bad_crc[45] ^= 1
        cases = (b'', good[:-1], good + b'x', bad_crc, self.frame(end=8193),
                 self.frame(first=1), self.frame(end=15), self.frame(kind=2),
                 self.frame(end=100) + self.frame(first=101, kind=2),
                 self.frame(end=100) + self.frame(first=100, kind=1),
                 self.frame(end=100) + self.frame(first=100, kind=2, generation=2))
        for data in cases:
            with self.subTest(size=len(data)), self.assertRaises(ValueError):
                nav.frame_samples(data)
