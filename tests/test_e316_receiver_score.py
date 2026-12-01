import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SCORE = ROOT / 'tools/e316/score-receiver.py'


def ubx(msg, payload):
    body = struct.pack('<BBH', 1, msg, len(payload)) + payload
    a = b = 0
    for byte in body:
        a = (a + byte) & 255
        b = (b + a) & 255
    return b'\xb5\x62' + body + bytes((a, b))


def messages(epoch, fix, week, source, hae_mm):
    tow = 100_000 + epoch * 1000
    if source == 'SOL':
        sol = bytearray(52)
        struct.pack_into('<IihBBiii', sol, 0, tow, 0, week, 3 if fix else 0,
                         13 if fix else 12, 637813700, 0, 0)
        sol[47] = 8 if fix else 0
        return ubx(6, sol)
    pvt = bytearray(92)
    struct.pack_into('<I', pvt, 0, tow)
    pvt[20:24] = bytes((3 if fix else 0, int(fix), 0, 8 if fix else 0))
    struct.pack_into('<i', pvt, 32, hae_mm)
    # TIMEGPS follows PVT in this capture; TTFF is tied to PVT receipt.
    return (ubx(7, pvt) + ubx(0x20, struct.pack('<IihbBI', tow, 0, week, 18, 3, 0)))


class ReceiverScore(unittest.TestCase):
    def capture(self, *, fixed=True, source='PVT', week=2190, epochs=range(-2, 123),
                anchor_shift=0, duplicate_arm=False, bad_arrival=False, bad_altitudes=()):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            arm = 'E200 TX EVENT ARM_ACK uptime=100.000000000 status=4e540403\n'
            (folder / 'board').write_text(
                'RF bench armed: duration=120000 ms\n' + arm + (arm if duplicate_arm else '')
                + 'E200 TX EVENT DRAINED uptime=220.000000000 status=4e540005\n'
                + 'E200 v4 DONE: committed=1200 sample=921600000 expected=921600000 channels=8 clipped=0\n'
                + 'E200 v4 DIAG: min_prefinal_pending=2 rejected_attempts=0 submit_max_us=2000\n'
                + 'E200 v4 CLEAR: state=IDLE pending=0 committed=0\n')
            anchors = []
            for i, board in enumerate(range(95, 226, 5)):
                host = board + 900 + anchor_shift
                anchors.append(dict(boot_id='test-boot', seq=i, send=host,
                                    recv=host+.005, board_uptime_s=board,
                                    offset_lb=host-board-.01, offset_ub=host+.005-board))
            (folder / 'anchors').write_text(''.join(json.dumps(row)+'\n' for row in anchors))
            raw = b''
            rows = []
            for i in epochs:
                raw += messages(i, fixed and i >= 30 and i != 70, week, source,
                                12_000 if i in bad_altitudes else 0)
                rows.append(dict(tag='raw', end_offset=len(raw), recv_mono=1000.4+i))
            (folder / 'ubx').write_bytes(raw)
            (folder / 'arrivals').write_text(''.join(json.dumps(row)+'\n'
                                                    for row in (rows[:-1] if bad_arrival else rows)))
            args = [sys.executable, str(SCORE), *(str(folder / name) for name in
                    ('board', 'anchors', 'ubx', 'arrivals')), '--sow', '100', '--lat', '0',
                    '--lon', '0', '--hae', '0', '--channels', '8']
            return json.loads(subprocess.check_output(args, text=True))

    def test_pvt_and_legacy_sol_have_same_scene_result(self):
        for source in ('PVT', 'SOL'):
            with self.subTest(source=source):
                result = self.capture(source=source)
                self.assertEqual(result['outcome'], 'fix', result)
                self.assertEqual(result['ttff_scene_s'], 30)
                self.assertLess(result['ttff_arrival_s'][0], 30.4)
                self.assertGreater(result['ttff_arrival_s'][1], 30.4)
                self.assertEqual(result['steady']['fix_epochs'], 28)
                self.assertEqual(result['steady']['horizontal_m']['p95'], 0)
                self.assertEqual(result['fix_lost_transitions'], 1)
                self.assertIsNone(result['satellites']['epochs'])

    def test_position_quality_restarts_after_bad_error_and_missing_epoch(self):
        epochs = [i for i in range(-2, 123) if i != 35]
        result = self.capture(epochs=epochs, bad_altitudes=(32,))
        self.assertEqual(result['ttff_scene_s'], 30)
        quality = result['position_quality']
        self.assertEqual(quality['first_met_scene_s'], 40)
        self.assertLess(quality['first_met_arrival_s'][0], 40.4)
        self.assertGreater(quality['first_met_arrival_s'][1], 40.4)
        rows = {row['scene_ms']: row for row in result['position_epochs']}
        self.assertEqual(rows[32000]['absolute_hae_m'], 12)
        self.assertNotIn(35000, rows)
        self.assertIsNone(rows[70000]['horizontal_m'])

    def test_first_fix_can_never_meet_position_quality(self):
        result = self.capture(bad_altitudes=range(30, 120))
        self.assertEqual(result['outcome'], 'fix')
        self.assertIsNone(result['position_quality']['first_met_scene_s'])
        self.assertIsNone(result['position_quality']['first_met_arrival_s'])

    def test_censor_only_complete_observation(self):
        result = self.capture(fixed=False)
        self.assertEqual(result['outcome'], 'no-fix')
        self.assertEqual(result['ttff_censored_s'], 120)
        for kwargs in (dict(epochs=range(-2, 110)), dict(epochs=[*range(-2, 20), *range(24, 123)]),
                       dict(bad_arrival=True)):
            with self.subTest(kwargs=kwargs):
                result = self.capture(fixed=False, **kwargs)
                self.assertEqual(result['outcome'], 'unscorable', result)
                self.assertIsNone(result['ttff_censored_s'])

    def test_reject_mismatched_week_clock_and_ambiguous_window(self):
        for kwargs in (dict(week=2191), dict(week=2191, fixed=False), dict(anchor_shift=200), dict(duplicate_arm=True)):
            with self.subTest(kwargs=kwargs):
                result = self.capture(**kwargs)
                self.assertEqual(result['outcome'], 'unscorable', result)
