import json
from datetime import datetime, timedelta, timezone
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / 'tools/e316/check-gps-track.py'
DEVICE = '/dev/ttyPS1'
NS = 10**9
START = 20 * NS
SECONDS = 100
EPOCH = datetime(2022, 1, 1, 0, 13, 42, tzinfo=timezone.utc)
# Approximately 180 m east, then 180 m north. At the equator the segment
# times agree within 0.1 s; the test positions need not use the production model.
TURN = 0.00162
WAYPOINTS = f'0,0,0,0,{TURN},0,{TURN},{TURN},0'


def point_at(second):
    def blend(u):
        return 6 * u ** 5 - 15 * u ** 4 + 10 * u ** 3
    if second <= 45:
        return 0, 0
    if second <= 70:
        return 0, TURN * blend((second - 45) / 25)
    return TURN * blend(min(1, (second - 70) / 25)), TURN


def fix(second, **fields):
    lat, lon = point_at(second)
    return {'class': 'TPV', 'device': DEVICE, 'mode': 3, 'lat': lat, 'lon': lon,
            'time': (EPOCH + timedelta(seconds=second)).isoformat().replace('+00:00', 'Z')} | fields


class TrackAcceptance(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.request = f'track,{SECONDS},60000,{WAYPOINTS}'
        self.accepted = dict(state='accepted', mode='track', run_id='0011223344556677',
                             points=3, duration_s=SECONDS, attenuation_mdb=60000,
                             lat=0, lon=0, height_m=0, end_lat=TURN, end_lon=TURN)
        self.final = self.accepted | dict(state='done', cleanup='confirmed', armed=True, drained=True,
                                          attenuation_readback_mdb=60000)
        end = START + SECONDS * NS
        self.window = dict(run_id=self.accepted['run_id'], start_min_ns=START - NS // 10, start_max_ns=START + NS // 10,
                           end_min_ns=end - NS // 10, end_max_ns=end + NS // 10, runner_status=0)

    def check(self, records, before=True, after=True):
        no_fix = {'class': 'TPV', 'device': DEVICE, 'mode': 1}
        rows = ([(START - i * NS, no_fix) for i in (4, 3, 2)] if before else []) + records + (
            [(START + (SECONDS + i) * NS, no_fix) for i in (11, 12, 13)] if after else [])
        self.root.joinpath('request.txt').write_text(self.request + '\n')
        for name in ('accepted', 'final', 'window'):
            self.root.joinpath(name + '.json').write_text(json.dumps(getattr(self, name)))
        self.root.joinpath('receiver.jsonl').write_text(''.join(json.dumps(row) + '\n' for _, row in rows))
        self.root.joinpath('arrival.jsonl').write_text(''.join(
            json.dumps(dict(line=i, host_ns=host)) + '\n' for i, (host, _) in enumerate(rows, 1)))
        return subprocess.run([sys.executable, str(SCRIPT), str(self.root)], text=True, capture_output=True)

    @staticmethod
    def records(make_fix=fix, seconds=range(38, 99)):
        return [(START + second * NS + NS // 2, make_fix(second)) for second in seconds]

    def rejected(self, result, why):
        self.assertEqual(result.returncode, 1, result)
        self.assertIn(why, result.stderr)

    def test_ordered_route_and_distinct_endpoint_fixes(self):
        result = self.check(self.records())
        self.assertEqual(result.returncode, 0, result.stderr)
        for text in ('0011223344556677', 'endpoint', 'PASS:'):
            self.assertIn(text, result.stdout)

    def test_fixed_receiver(self):
        self.rejected(self.check(self.records(lambda s: fix(s, lat=0, lon=0))), 'ordered track')

    def test_wrong_route_order(self):
        def reordered(s):
            if 45 < s < 95:
                lat, lon = point_at(140 - s)
                return fix(s, lat=lat, lon=lon)
            return fix(s)
        self.rejected(self.check(self.records(reordered)), 'ordered track')

    def test_wrong_utc_device_or_host_alignment(self):
        for mode in ('utc', 'device', 'host'):
            with self.subTest(mode=mode):
                if mode == 'utc':
                    rows = self.records(lambda s: fix(s, time=fix(s)['time'].replace('2022', '2023')))
                elif mode == 'device':
                    rows = self.records(lambda s: fix(s, device='/dev/ttyPS0'))
                else:
                    rows = [(host + 3 * NS, row) for host, row in self.records() if host < START + 95 * NS]
                    rows += self.records(seconds=range(95, 99))
                    rows.sort(key=lambda pair: pair[0])
                self.rejected(self.check(rows), 'ordered track')

    def test_endpoint_only_or_duplicates(self):
        self.rejected(self.check(self.records(seconds=range(95, 99))), 'ordered track')
        rows = self.records(seconds=range(38, 96))
        rows += [(START + 95 * NS + delay, fix(95)) for delay in (600_000_000, 900_000_000, 1_100_000_000)]
        self.rejected(self.check(rows), 'ordered track')

    def test_same_epoch_partial_tpv_does_not_break_track(self):
        rows = self.records()
        stamp = fix(60)['time']
        rows.append((START + 60 * NS + 600_000_000,
                     {'class': 'TPV', 'device': DEVICE, 'mode': 3, 'time': stamp}))
        rows.sort(key=lambda pair: pair[0])
        result = self.check(rows)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_gap_during_motion(self):
        self.rejected(self.check(self.records(seconds=[s for s in range(38, 99) if not 60 <= s <= 63])), 'ordered track')

    def test_requires_controls(self):
        self.rejected(self.check(self.records(), before=False), 'before no-fix control')
        self.rejected(self.check(self.records(), after=False), 'after no-fix control')

    def test_board_receipt_must_match_and_prove_completed_run(self):
        for key, invalid in (('run_id', 'aaaabbbbccccdddd'), ('drained', False), ('cleanup', 'unconfirmed'),
                             ('end_lat', 1), ('attenuation_readback_mdb', 61000)):
            with self.subTest(key=key):
                orig = self.final[key]
                self.final[key] = invalid
                self.rejected(self.check(self.records()), 'board receipt')
                self.final[key] = orig

    def test_reject_unresolved_track(self):
        self.request = 'track,100,60000,0,0,0,0,0.0001,0,0.0001,0.0001,0'
        self.accepted['end_lat'] = self.accepted['end_lon'] = 0.0001
        self.final['end_lat'] = self.final['end_lon'] = 0.0001
        self.rejected(self.check(self.records()), 'too short to distinguish')

    def static_capture(self):
        self.request = f'start,31.23,121.47,12,{SECONDS},60000'
        fields = dict(mode='static', points=1, lat=31.23, lon=121.47, height_m=12,
                      end_lat=31.23, end_lon=121.47)
        self.accepted.update(fields)
        self.final.update(fields)

    def test_static_web_fix_matches_board_run(self):
        self.static_capture()
        rows = self.records(lambda s: fix(s, lat=31.23001, lon=121.47004), range(38, 44))
        result = self.check(rows)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('6 distinct 3D fixes', result.stdout)
        self.assertIn('static', result.stdout)

    def test_static_rejects_correct_coordinates_from_stale_or_duplicate_epochs(self):
        self.static_capture()
        for lag, same_epoch in ((5, False), (0, True)):
            with self.subTest(lag=lag, same_epoch=same_epoch):
                rows = self.records(lambda s: fix(38 if same_epoch else s - lag, lat=31.23, lon=121.47), range(38, 41))
                self.rejected(self.check(rows), 'static fix not established')

    def test_static_requires_coordinates_and_same_completed_run(self):
        self.static_capture()
        exact = self.records(lambda s: fix(s, lat=31.23, lon=121.47), range(38, 44))
        wrong = self.records(lambda s: fix(s, lat=31.233, lon=121.47), range(38, 44))
        self.rejected(self.check(wrong), 'static fix not established')
        self.rejected(self.check(exact, after=False), 'after no-fix control')
        self.final['height_m'] = 42
        self.rejected(self.check(exact), 'board receipt')
