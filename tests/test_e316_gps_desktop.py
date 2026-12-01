import importlib.util
import json
from pathlib import Path
import sys
import time
import unittest


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/e316'))


def report(kind, **fields):
    return json.dumps({'class': kind, 'device': '/dev/ttyPS1', **fields})


class DesktopConnection(unittest.TestCase):
    def open(self, scripts):
        self.assertIsNotNone(importlib.util.find_spec('gps_desktop_link'),
                             'Desktop reconnect worker is missing')
        from gps_desktop_link import Connection

        def command():
            index = self.attempts
            self.attempts += 1
            return [sys.executable, '-u', '-c', scripts[min(index, len(scripts) - 1)]]

        self.attempts = 0
        connection = Connection('/dev/ttyPS1', command, stale_after=.25,
                                initial_timeout=.5, idle_timeout=1, retry_delays=(.15,))
        connection.start()
        self.addCleanup(connection.close)
        return connection

    def wait(self, connection, predicate, timeout=4):
        until = time.monotonic() + timeout
        while time.monotonic() < until:
            status = connection.snapshot()
            if predicate(status):
                return status
            time.sleep(.015)
        self.fail(f'did not receive expected state: {connection.snapshot()}')

    def test_eof_reconnects_without_retaining_previous_fix(self):
        fix = report('TPV', mode=3, lat=-30, lon=30)
        nofix = report('TPV', mode=1)
        connection = self.open([
            f'import time; print({fix!r}); time.sleep(.4)',
            f'import time; print({nofix!r}); time.sleep(10)',
        ])
        self.wait(connection, lambda s: (s['tpv'] or {}).get('lat') == -30)
        reconnect = self.wait(connection, lambda s: s['link'] == 'retrying')
        self.assertIsNone(reconnect['tpv'])
        current = self.wait(connection, lambda s: (s['tpv'] or {}).get('mode') == 1)
        self.assertEqual(current['link'], 'live')
        self.assertNotIn('lat', current['tpv'])
        self.assertEqual(self.attempts, 2)

    def test_silent_process_is_replaced_and_sky_can_arrive_before_tpv(self):
        sky = report('SKY', nSat=3, uSat=0)
        fix = report('TPV', mode=3, lat=-30, lon=30)
        connection = self.open([
            f'import time; print({fix!r}); time.sleep(10)',
            f'import time; print({sky!r}); time.sleep(10)',
        ])
        self.wait(connection, lambda s: s['link'] == 'live')
        stale = self.wait(connection, lambda s: s['link'] == 'live' and s['tpv_stale'])
        self.assertEqual(stale['tpv']['mode'], 3)
        status = self.wait(connection, lambda s: (s['sky'] or {}).get('nSat') == 3)
        self.assertEqual(status['link'], 'live')
        self.assertIsNone(status['tpv'])
        self.assertEqual(self.attempts, 2)


if __name__ == '__main__':
    unittest.main()
