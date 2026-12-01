import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


CHECK = Path(__file__).resolve().parents[1] / 'tools/e316/compare-gps-runs.py'
DEVICE = '/dev/ttyPS1'
NS = 10**9


def tpv(epoch=None, mode=3, lon=0):
    row = dict(device=DEVICE, mode=mode, **{'class': 'TPV'})
    if epoch is not None:
        row.update(time=f'2022-01-01T00:00:{epoch:02d}Z', lat=0, lon=lon)
    return row


def sky(epoch, prns):
    return dict(device=DEVICE, time=tpv(epoch)['time'], **{'class': 'SKY'},
                satellites=[dict(gnssid=0, svid=p, used=True) for p in prns], uSat=len(prns))


class GPSRuns(unittest.TestCase):
    def capture(self, path, records):
        path.mkdir()
        records = [(9, tpv(mode=1)), *records]
        (path / 'window.json').write_text(json.dumps(dict(
            start_min_ns=10 * NS, start_max_ns=10 * NS + NS // 4,
            end_min_ns=29 * NS, end_max_ns=29 * NS + NS // 4, runner_status=0)))
        (path / 'receiver.jsonl').write_text(''.join(json.dumps(row) + '\n' for _, row in records))
        (path / 'arrival.jsonl').write_text(''.join(json.dumps(dict(line=i, host_ns=int(t * NS))) + '\n'
                                                  for i, (t, _) in enumerate(records, 1)))

    def run_comparison(self, first, second, mutate=None, options=(), setup=None):
        with tempfile.TemporaryDirectory() as tmp:
            baseline, candidate = Path(tmp) / 'baseline', Path(tmp) / 'candidate'
            self.capture(baseline, first)
            self.capture(candidate, second)
            if setup:
                setup(baseline, candidate)
            if mutate:
                mutate(candidate)
            return subprocess.run([sys.executable, str(CHECK), str(baseline), str(candidate),
                                   '--lat', '0', '--lon', '0', '--utc-from', '2022-01-01T00:00:10Z',
                                   '--utc-until', '2022-01-01T00:00:30Z', '--stable-fixes', '3',
                                   '--steady-after-s', '5', *options], capture_output=True, text=True)

    def test_times_and_same_satellite_comparison(self):
        first = [(10.1, tpv(10)), (11, tpv(11)), (11.1, tpv(11)), (12, tpv(12)),
                 (13, tpv(13)), (16, tpv(16)), (16.5, sky(16, [1, 2, 3, 4])),
                 (17, tpv(17)), (17.5, sky(17, [1, 2, 3, 4])), (18, tpv(18)), (29, tpv(29))]
        second = [(11, tpv(11, lon=.001)), (12, tpv(12)), (13, tpv(13)), (14, tpv(14)),
                  (16, tpv(16, lon=.00001)), (16.5, sky(16, [4, 3, 2, 1])),
                  (17, tpv(17, lon=.00002)), (17.5, sky(17, [1, 2, 3, 5])), (18, tpv(18))]
        result = self.run_comparison(first, second)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report['baseline']['first_3d_s'], [.75, 1.0])
        self.assertEqual(report['baseline']['first_stable_s'], [2.75, 3.0])
        self.assertEqual(report['candidate']['first_stable_s'], [3.75, 4.0])
        self.assertEqual(report['baseline']['valid_3d_epochs'], 6)
        self.assertEqual(report['steady_paired']['common_epochs'], 3)
        same = report['steady_paired']['same_used_satellites']
        self.assertEqual(same['candidate']['epochs'], 1)
        self.assertAlmostEqual(same['candidate']['p95_m'], 1.112, places=3)
        self.assertEqual(report['steady_paired']['different_used_epochs'], 1)
        self.assertEqual(report['steady_paired']['missing_sky_epochs'], 1)

    def test_no_fix_and_discontinuous_fix_are_not_successes(self):
        result = self.run_comparison([(11, tpv(mode=1)), (12, tpv(9))],
                                     [(12, tpv(12)), (13, tpv(13)), (14, tpv(mode=1)),
                                      (15, tpv(15)), (19, tpv(19)), (20, tpv(20))])
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertIsNone(report['baseline']['first_3d_s'])
        self.assertIsNone(report['candidate']['first_stable_s'])
        self.assertIsNone(report['steady_paired']['same_used_satellites']['baseline']['p95_m'])

    def test_refuses_mismatched_arrivals_and_invalid_control(self):
        good = [(11, tpv(11))]
        result = self.run_comparison(good, good, lambda p: (p / 'arrival.jsonl').write_text('{}\n'))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('arrival', result.stderr)
        result = self.run_comparison(good, [(9.5, tpv(11)), *good])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('no-fix control', result.stderr)

    def bandwidth_evidence(self, baseline, candidate):
        for capture, bw, init_done, power in ((baseline, 36000000, '42.0', -130.0),
                                               (candidate, 56000000, '42.5', -130.25)):
            board = capture / 'e200'
            board.mkdir()
            window = json.loads((capture / 'window.json').read_text())
            window['board_evidence'] = 'e200'
            (capture / 'window.json').write_text(json.dumps(window))
            (capture / 'rf-power.json').write_text(json.dumps(dict(
                reference_plane='fixture-1', integration_hz=2046000,
                signal_dbm=power, uncertainty_db=.125)))
            (board / 'board.log').write_text('Resident GPSDO before: flags=0x43530103 dac=0x2b100 uptime=40.75\n'
                'Resident GPSDO after: flags=0x43531103 dac=0x2b100 uptime=62.00\nPRESERVED resident clock PL\n')
            (board / 'nav.log').write_text(
                'Rate: RX=61440000 TX=61440000 samples/s; attenuation TX1=89750 TX2=89750 mdB\n'
                f'TX setup readback: LO=1560060000 Hz bandwidth={bw} Hz\n'
                f'E200 RADIO EVENT INIT_START uptime=41.5\nE200 RADIO EVENT INIT_DONE uptime={init_done}\n'
                'E200 TX EVENT ARM_ACK uptime=43.0 status=4e540403\n'
                'E200 TX EVENT DRAINED uptime=62.0 status=4e540005\n'
                'CLEANUP PASS: BIST=0x00 OBSERVE=0x00 TX_SYNTH=0x10 DAC=ZERO\n'
                'COMPLETED navigation RF bench sequence\n')
            (board / 'source-bitstreams.txt').write_text(f'SD (read-only) {"a" * 64}  e200_gnss.bit\n')
            for name in ('nav.conf', 'nav.rnx', 'nav.gps1', 'e200-lvds-check', 'gnss-nav-tx.dtbo',
                         'board-lvds-check.sh', 'gnss-ps-diag', 'ad9361-tx-bench.dtbo', 'spidev.ko'):
                (board / name).write_bytes(name.encode())

    def bandwidth_comparison(self, mutate=None):
        return self.run_comparison([(11, tpv(11))], [(12, tpv(12))], mutate,
                                   ('--tx-bandwidth-ab', '--max-power-delta-db', '0.5'),
                                   self.bandwidth_evidence)

    def test_bandwidth_report_bounds_power_and_separates_startup_from_time_to_fix(self):
        result = self.bandwidth_comparison()
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        ab = report['tx_bandwidth_ab']
        self.assertEqual(ab['worst_case_power_delta_db'], .5)
        self.assertEqual(ab['baseline']['tx_bandwidth_hz'], 36000000)
        self.assertEqual(ab['candidate']['tx_bandwidth_hz'], 56000000)
        self.assertEqual(ab['baseline']['timing_s']['radio_init'], .5)
        self.assertEqual(ab['candidate']['timing_s']['radio_init'], 1.0)
        self.assertEqual(ab['candidate']['timing_s']['gpsdo_to_arm'], 2.25)
        self.assertEqual(ab['candidate_minus_baseline']['first_3d_s'], [.75, 1.25])
        self.assertIsNone(ab['candidate_minus_baseline']['first_stable_s'])

    def test_bandwidth_report_refuses_incomparable_evidence(self):
        def change(path, name, before, after):
            file = path / name
            file.write_text(file.read_text().replace(before, after))

        for name, before, after, message in (
            ('rf-power.json', '-130.25', '-130.30', 'power delta'),
            ('rf-power.json', 'fixture-1', 'fixture-2', 'reference plane'),
            ('rf-power.json', '2046000', '3000000', 'integration bandwidth'),
            ('e200/nav.log', 'bandwidth=56000000', 'bandwidth=36000000', 'TX bandwidth'),
            ('e200/nav.log', 'TX=61440000', 'TX=7680000', 'sample rate'),
            ('e200/nav.log', 'INIT_DONE uptime=42.5', 'INIT_DONE uptime=43.1', 'order'),
            ('e200/nav.log', 'DRAINED uptime=62.0', 'DRAINED uptime=61.0', 'playback window'),
            ('e200/nav.log', 'COMPLETED navigation RF bench sequence', '', 'completed'),
            ('e200/nav.conf', 'nav.conf', 'changed scene', 'nav.conf'),
            ('e200/source-bitstreams.txt', 'a' * 64, 'b' * 64, 'bitstream'),
            ('e200/board.log', '0x43530103', '0x43530107', 'reference mode'),
        ):
            with self.subTest(name=name, before=before):
                result = self.bandwidth_comparison(lambda p: change(p, name, before, after))
                self.assertEqual(result.returncode, 1, result)
                self.assertIn(message, result.stderr)
                self.assertEqual(result.stdout, '')
