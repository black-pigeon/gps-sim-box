import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


CHECK = Path(__file__).resolve().parents[1] / 'tools/e316/check-gps-fix.py'
DEVICE = '/dev/ttyPS1'


def tpv(mode, **fields):
    return {'class': 'TPV', 'device': DEVICE, 'mode': mode, **fields}


def fix(second, **changes):
    fields = {'time': f'2022-01-01T00:00:{second:02d}.000Z', 'lat': 0.0, 'lon': 0.0}
    fields.update(changes)
    return tpv(3, **fields)


class FixCheck(unittest.TestCase):
    def check(self, during, before=None, after=None):
        with tempfile.TemporaryDirectory() as tmp:
            files = []
            for name, rows in zip(('before', 'during', 'after'), (
                    [tpv(1)] if before is None else before, during,
                    [tpv(1)] if after is None else after)):
                path = Path(tmp) / f'{name}.jsonl'
                path.write_text('\n'.join(map(json.dumps, rows)))
                files.append(str(path))
            return subprocess.run([sys.executable, str(CHECK), *files, '--lat', '0', '--lon', '0',
                                   '--utc-from', '2022-01-01T00:00:00Z',
                                   '--utc-until', '2022-01-01T00:01:00Z'],
                                  capture_output=True, text=True)

    def test_matching_hardware_fixes_between_no_fix_controls(self):
        result = self.check([fix(28), fix(29), fix(30)])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('3 consecutive', result.stdout)

    def test_reject_repeated_timestamps(self):
        result = self.check([fix(28), fix(28), fix(28)])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('distinct', result.stderr)

    def test_reject_wrong_position_or_time(self):
        for bad in (fix(30, lon=0.1), fix(30, time='2025-01-01T00:00:30Z')):
            with self.subTest(bad=bad):
                result = self.check([fix(28), fix(29), bad])
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('no run', result.stderr)

    def test_requires_observed_before_and_after(self):
        for before, after in (([], None), ([fix(27)], None), (None, [fix(31)])):
            result = self.check([fix(28), fix(29), fix(30)], before, after)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('control', result.stderr)

    def test_different_receiver_cannot_supply_fixes(self):
        result = self.check([fix(s, device='/dev/ttyPS0') for s in (28, 29, 30)])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(DEVICE, result.stderr)
