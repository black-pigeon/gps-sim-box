"""Check that the environment checker fails closed for unavailable tools."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class EnvironmentTests(unittest.TestCase):
    def test_missing_matlab_is_failure_and_report_is_written(self):
        with tempfile.TemporaryDirectory() as temp:
            report = Path(temp) / 'environment.json'
            run = subprocess.run([
                'python3', str(ROOT/'tools/check_env.py'),
                '--matlab', '/missing/gnss-test/matlab', '--output', str(report)
            ], capture_output=True, text=True)
            self.assertEqual(run.returncode, 1, run.stderr)
            result = json.loads(report.read_text())
            self.assertFalse(result['ok'])
            self.assertFalse(result['tools']['matlab']['ok'])


if __name__ == '__main__':
    unittest.main()
