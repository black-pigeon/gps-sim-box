"""Refuse chip initialization without a real physical-termination declaration."""
import hashlib
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest


class LvdsRunnerPreflight(unittest.TestCase):
    def test_navigation_mode_refuses_unconfirmed_connection_before_deployment(self):
        env = dict(os.environ)
        env.pop('E200_LVDS_TX_TERMINATED', None)
        env.pop('E200_NAV_RF_CONDUCTED', None)
        env.pop('E200_NAV_RF_SHIELDED', None)
        script = Path(__file__).resolve().parents[1] / 'tools/e200/run-lvds-check.sh'
        for mode in ('--nav-iq', '--nav-rf'):
            with self.subTest(mode=mode):
                result = subprocess.run(['bash', str(script), mode], env=env,
                                        capture_output=True, text=True, timeout=3)
                self.assertEqual(result.returncode, 2, result)
                self.assertIn('Disconnect the GPS receiver', result.stderr)
                self.assertNotIn('Local evidence:', result.stdout)

    def test_conflicting_tx_path_refuses_before_deployment(self):
        env = dict(os.environ, E200_LVDS_TX_TERMINATED='yes', E200_NAV_RF_CONDUCTED='yes')
        script = Path(__file__).resolve().parents[1] / 'tools/e200/run-lvds-check.sh'
        result = subprocess.run(['bash', str(script), '--nav-rf'], env=env,
                                capture_output=True, text=True, timeout=3)
        self.assertEqual(result.returncode, 2, result)
        self.assertIn('Conflicting TX paths', result.stderr)
        self.assertNotIn('Local evidence:', result.stdout)


    def test_attenuation_override_rejects_unapproved_path_and_invalid_step(self):
        script = Path(__file__).resolve().parents[1] / 'tools/e200/run-lvds-check.sh'
        for mode, shielded, attenuation in (
            ('--nav-rf', 'no', '83750'),
            ('--nav-iq', 'yes', '83750'),
            ('--nav-rf', 'yes', '60000'),
            ('--nav-rf', 'yes', '83751'),
        ):
            with self.subTest(mode=mode, shielded=shielded, attenuation=attenuation):
                env = dict(os.environ, E200_NAV_RF_SHIELDED=shielded,
                           E200_LVDS_TX_TERMINATED='no', E200_NAV_RF_CONDUCTED='no',
                           E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB='',
                           E200_NAV_RF_ATTEN_MDB=attenuation)
                result = subprocess.run(['bash', str(script), mode], env=env,
                                        capture_output=True, text=True, timeout=3)
                self.assertEqual(result.returncode, 2, result)
                self.assertIn('TX1 attenuation override', result.stderr)
                self.assertNotIn('Local evidence:', result.stdout)

    def test_conducted_overrides_require_valid_steps_and_a_calibrated_floor(self):
        script = Path(__file__).resolve().parents[1] / 'tools/e200/run-lvds-check.sh'
        for attenuation, floor, expected in (
            ('0', '0', 'TX bandwidth override'),
            ('60000', '60000', 'TX bandwidth override'),
            ('71750', '60000', 'TX bandwidth override'),
            ('78000', '60000', 'TX bandwidth override'),
            ('89750', '60000', 'TX bandwidth override'),
            ('60000', '', 'calibrated minimum'),
            ('59750', '60000', 'calibrated minimum'),
            ('60000', '60001', 'calibrated minimum'),
            ('60000', '0; false', 'calibrated minimum'),
            ('60001', '60000', 'TX1 attenuation override'),
            ('90000', '60000', 'TX1 attenuation override'),
            ('060000', '60000', 'TX1 attenuation override'),
            ('-250', '0', 'TX1 attenuation override'),
        ):
            with self.subTest(attenuation=attenuation, floor=floor):
                env = dict(os.environ, E200_NAV_RF_SHIELDED='no', E200_LVDS_TX_TERMINATED='no',
                           E200_NAV_RF_CONDUCTED='yes', E200_NAV_RF_ATTEN_MDB=attenuation,
                           E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB=floor,
                           E200_NAV_TX_BW_HZ='invalid-before-ssh')
                result = subprocess.run(['bash', str(script), '--nav-rf'], env=env,
                                        capture_output=True, text=True, timeout=3)
                self.assertEqual(result.returncode, 2, result)
                self.assertIn(expected, result.stderr)
                self.assertNotIn('Local evidence:', result.stdout)

    def test_tx_bandwidth_override_requires_resident_offset_iq_and_supported_value(self):
        script = Path(__file__).resolve().parents[1] / 'tools/e200/run-lvds-check.sh'
        for mode, profile, resident, bandwidth in (
            ('--nav-iq', 'offset-iq', 'yes', '56000000'),
            ('--nav-rf', 'clock-ref', 'yes', '56000000'),
            ('--nav-rf', 'offset-iq', 'no', '56000000'),
            ('--nav-rf', 'offset-iq', 'yes', '55000000'),
            ('--nav-rf', 'offset-iq', 'yes', '56000000; false'),
        ):
            with self.subTest(mode=mode, profile=profile, resident=resident, bandwidth=bandwidth):
                env = dict(os.environ, E200_NAV_RF_SHIELDED='yes', E200_LVDS_TX_TERMINATED='yes'
                           if mode == '--nav-iq' else 'no', E200_NAV_RF_CONDUCTED='no',
                           E200_NAV_CLOCK_PROFILE=profile, E200_NAV_CLOCK_RESIDENT=resident,
                           E200_NAV_RF_ATTEN_MDB='', E200_NAV_TX_BW_HZ=bandwidth)
                result = subprocess.run(['bash', str(script), mode], env=env,
                                        capture_output=True, text=True, timeout=3)
                self.assertEqual(result.returncode, 2, result)
                self.assertIn('TX bandwidth override', result.stderr)
                self.assertNotIn('Local evidence:', result.stdout)

    def test_resident_rejects_commands_that_would_reinitialize_the_dac(self):
        script = Path(__file__).resolve().parents[1] / 'tools/e200/run-lvds-check.sh'
        env = dict(os.environ, E200_NAV_RF_SHIELDED='yes', E200_LVDS_TX_TERMINATED='no',
                   E200_NAV_RF_CONDUCTED='no', E200_NAV_CLOCK_PROFILE='offset-iq',
                   E200_NAV_CLOCK_RESIDENT='yes', E200_NAV_CLOCK_DAC='45532')
        result = subprocess.run(['bash', str(script), '--nav-rf'], env=env,
                                capture_output=True, text=True, timeout=3)
        self.assertEqual(result.returncode, 2, result)
        self.assertIn('Resident clock', result.stderr)
        self.assertNotIn('Local evidence:', result.stdout)


    def test_resident_stages_only_diagnostics_and_demands_preservation_evidence(self):
        src = Path(__file__).resolve().parents[1] / 'tools/e200/run-lvds-check.sh'
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            inputs = {
                'build/e200-lvds-arm/app/e200-lvds-check': '',
                'build/e200-lvds-arm/app/ps/gnss-ps': '',
                'firmware/build/e200-tx-bench-spi/module/spidev.ko': '',
                'firmware/build/e200-tx-bench-spi/ad9361-tx-bench.dtbo': '',
                'tools/e200/board-lvds-check.sh': '',
                'images/e200-gnss-v4/e200_gnss.bit': 'legacy',
                'reference/gps-sdr-sim/brdc0010.22n': '',
                'scenarios/gps-v4-rf-bench.conf': '',
                'build/e200-offset-iq/gnss-nav-tx.dtbo': '',
                'build/e200-offset-iq/e200_gnss.bit': 'resident',
                'build/e200-offset-iq/timing.rpt': 'All user specified timing constraints are met.',
                'build/e200-offset-iq/audit-pads.log': ('TX_BENCH_PAD_DRIVER enable GND\n'
                    'TX_BENCH_PAD_DRIVER txnrx GND\nTX_BENCH_PAD_DRIVER tx_amp_en1 FDRE\n'),
            }
            for name, data in inputs.items():
                file = root / name
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text(data)
            digest = hashlib.sha256(b'resident').hexdigest()
            (root / 'build/e200-offset-iq/SHA256SUMS').write_text(f'{digest}  e200_gnss.bit\n')
            script = root / 'tools/e200/run-lvds-check.sh'
            shutil.copyfile(src, script)
            bin_dir = root / 'bin'
            bin_dir.mkdir()
            (bin_dir / 'ssh').write_text("""#!/bin/bash
cmd=${!#}
case $cmd in
    *'mount -r'*) printf '%s  e200_gnss.bit\n' "$BOARD_DIGEST" ;;
    *'umask 077'*) echo /tmp/e200-lvds.a123bc ;;
    *'nohup sh'*)
        [[ $cmd == *'E200_NAV_CLOCK_RESIDENT=yes E200_NAV_CLOCK_REFERENCE=pps '* ]] || exit 2
        if [[ ${E200_NAV_RF_CONDUCTED:-} == yes ]]; then
            [[ $cmd == *'E200_NAV_RF_CONDUCTED=yes '* &&
               $cmd == *'E200_NAV_RF_ATTEN_MDB=60000 '* &&
               $cmd == *'E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB=60000 '* &&
               $cmd != *'E200_NAV_RF_SHIELDED=yes '* ]] || exit 2
        fi
        if [[ -n ${E200_NAV_TX_BW_HZ:-} ]]; then
            [[ $cmd == *"E200_NAV_TX_BW_HZ=$E200_NAV_TX_BW_HZ "* ]]
        else
            [[ $cmd != *'E200_NAV_TX_BW_HZ='* ]]
        fi ;;
    *'test -s'*) exit 0 ;;
    *'test -f'*) [[ $cmd == *'/nav.log'* || $cmd == *'/result'* || $cmd == *'/nav-traces.sha256'* || $cmd == *'/nav.gps1'* ]] ;;
    *) exit 2 ;;
esac
""")
            (bin_dir / 'scp').write_text("""#!/bin/bash
out=${!#}
if [[ $out != *:* ]]; then
    src=${@: -2:1}
    case ${src##*/} in
        board.log) echo 'PRESERVED resident clock PL' > "$out/board.log" ;;
        result) echo 'exit_code=0' > "$out/result" ;;
        nav.log) printf '%s\n' 'COMPLETED navigation RF bench sequence' 'CLEANUP PASS:' "TX setup readback: LO=1560060000 Hz bandwidth=${MOCK_TX_BW} Hz" "RF bench armed: TX LO=1560060000 Hz locked; bandwidth=${MOCK_TX_BW} Hz; TX1 bridge, TX2 ZERO; TX1 attenuation=${MOCK_TX_ATTEN:-89750} mdB; duration=49000 ms" > "$out/nav.log" ;;
        nav.gps1) printf 'GPS1' > "$out/nav.gps1" ;;
        nav-traces.sha256) (cd "$out" && sha256sum nav.gps1 > nav-traces.sha256) ;;
        *) exit 2 ;;
    esac
else
    printf '%s\n' "$@" > "$STAGED_ARGS"
fi
""")
            for app in bin_dir.iterdir():
                app.chmod(0o700)
            staged = root / 'staged'
            env = dict(os.environ)
            for key in tuple(env):
                if key.startswith(('E200_LVDS_', 'E200_NAV_')):
                    del env[key]
            env.update(PATH=f'{bin_dir}:{os.environ["PATH"]}', BOARD_DIGEST=digest, STAGED_ARGS=str(staged),
                       E200_NAV_RF_SHIELDED='yes', E200_NAV_CLOCK_PROFILE='offset-iq',
                       E200_NAV_CLOCK_RESIDENT='yes', E200_NAV_CLOCK_REFERENCE='pps',
                       E200_NAV_TX_BW_HZ='56000000', MOCK_TX_BW='56000000')
            result = subprocess.run(['bash', str(script), '--nav-rf'], env=env,
                                    capture_output=True, text=True, timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            staged_files = staged.read_text().splitlines()
            self.assertIn('gnss-nav-tx.dtbo', staged_files)
            self.assertNotIn('candidate.bit.bin', staged_files)
            self.assertNotIn('baseline.bit.bin', staged_files)
            env['MOCK_TX_BW'] = '36000000'
            result = subprocess.run(['bash', str(script), '--nav-rf'], env=env,
                                    capture_output=True, text=True, timeout=5)
            self.assertEqual(result.returncode, 1, result)
            self.assertIn('Expected TX bandwidth 56000000 Hz', result.stderr)
            for bandwidth in ('', '36000000'):
                with self.subTest(bandwidth=bandwidth):
                    env['E200_NAV_TX_BW_HZ'] = bandwidth
                    result = subprocess.run(['bash', str(script), '--nav-rf'], env=env,
                                            capture_output=True, text=True, timeout=5)
                    self.assertEqual(result.returncode, 0, result.stderr)
            env.update(E200_NAV_RF_SHIELDED='no', E200_NAV_RF_CONDUCTED='yes',
                       E200_NAV_RF_ATTEN_MDB='60000', E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB='60000',
                       MOCK_TX_ATTEN='60000')
            result = subprocess.run(['bash', str(script), '--nav-rf'], env=env,
                                    capture_output=True, text=True, timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            env['MOCK_TX_ATTEN'] = '60250'
            result = subprocess.run(['bash', str(script), '--nav-rf'], env=env,
                                    capture_output=True, text=True, timeout=5)
            self.assertEqual(result.returncode, 1, result)
            self.assertIn('Expected TX1 attenuation 60000 mdB', result.stderr)


if __name__ == '__main__':
    unittest.main()
