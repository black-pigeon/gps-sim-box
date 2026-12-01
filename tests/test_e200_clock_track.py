import contextlib
import io
import json
import subprocess
import runpy
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

CLOCK = Path(__file__).resolve().parents[1] / 'tools/e200/clock-ref.py'
API = runpy.run_path(str(CLOCK))


class Board:
    def __init__(self, batches, code=45532):
        self.batches = iter(batches)
        self.code = code
        self.writes = []
        self.settles = []

    def resync(self):
        return self.code

    def measure(self, n, *, settle):
        self.settles.append(settle)
        value = next(self.batches)
        if isinstance(value, Exception):
            raise value
        if value is None:
            raise API['ReferenceUnavailable']('no fresh reference')
        return value

    def current_code(self):
        return self.code

    def write(self, code, *, expected_code):
        if self.code != expected_code:
            raise AssertionError('write without comparing current DAC')
        self.writes.append(code)
        self.code = code


class ClockTrack(unittest.TestCase):
    def run_track(self, batches, code=45532):
        board = Board(batches, code)
        args = SimpleNamespace(center=45532, probe=2048, samples=5, deadband_ticks=2,
                               slope_ppb_per_code=.238, iterations=len(batches))
        with contextlib.redirect_stdout(io.StringIO()) as log:
            API['track'](board, args)
        return board, log.getvalue()

    def test_reference_loss_holds_and_reacquires_before_correction(self):
        board, log = self.run_track([0, 100, None, 100, 100, 0, 0])
        self.assertEqual(board.writes, [45276, 45020])
        self.assertEqual(board.settles, [0, 0, 1, 0, 0, 1, 0])
        self.assertIn('holdover', log)
        self.assertIn('within_deadband', log)

    def test_tracking_will_not_run_with_uninitialized_or_out_of_range_dac(self):
        for code in (None, 1):
            with self.subTest(code=code), self.assertRaisesRegex(RuntimeError, 'DAC'):
                self.run_track([10], code)


    def test_transport_loss_discards_recovery_batch_before_correction(self):
        fault = API['TransportUnavailable']('ssh timeout')
        real_track = API['track']
        with patch.object(real_track.__globals__['time'], 'sleep') as sleep:
            board, log = self.run_track([fault, fault, 100, 100])
        self.assertEqual(board.writes, [45276])
        states = [json.loads(line)['state'] for line in log.splitlines()]
        self.assertEqual(states, ['holdover', 'holdover', 'reference_restored', 'adjusted'])
        self.assertEqual(sleep.call_count, 2)

    def test_disconnect_after_write_stops_without_replaying_command(self):
        board = Board([100, 100])

        def lost_ack(code, *, expected_code):
            board.code = code  # The board applied the command before SSH disconnected.
            raise API['TransportUnavailable']('lost reply')

        board.write = lost_ack
        args = SimpleNamespace(center=45532, probe=2048, samples=5, deadband_ticks=2,
                               slope_ppb_per_code=.238, iterations=2)
        real_track = API['track']
        with patch.object(real_track.__globals__['time'], 'sleep'), contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(RuntimeError, 'DAC write outcome unknown'):
                real_track(board, args)
        self.assertEqual(board.settles, [0])


class ClockTransport(unittest.TestCase):
    def setUp(self):
        self.meter = API['Meter'](SimpleNamespace(reference='10mhz', board='unused', known_hosts='/dev/null'))

    def test_transport_errors_vs_board_command_errors(self):
        meter = self.meter
        for exc in (subprocess.TimeoutExpired('ssh', 8), subprocess.CalledProcessError(255, 'ssh')):
            with self.subTest(exc=exc), patch.object(subprocess, 'check_output', side_effect=exc):
                with self.assertRaises(API['TransportUnavailable']):
                    meter.status()
        with patch.object(subprocess, 'check_output', side_effect=subprocess.CalledProcessError(75, 'ssh')):
            with self.assertRaises(subprocess.CalledProcessError):
                meter.status()

    def test_boot_identity_is_checked_before_touching_hardware(self):
        meter = self.meter
        meter.boot_id = 'b3b67159-5a13-4a73-83ec-51011835264d'
        with patch.object(meter, 'remote', side_effect=subprocess.CalledProcessError(77, 'ssh')) as remote:
            with self.assertRaisesRegex(RuntimeError, 'rebooted'):
                meter.status()
        command, = remote.call_args.args
        self.assertIn(meter.boot_id, command)
        self.assertLess(command.index('/proc/sys/kernel/random/boot_id'), command.index('devmem'))

    def test_resync_excludes_cached_window_and_rejects_changed_reference(self):
        meter = self.meter
        with patch.object(meter, 'status', return_value=(0x43530103, 200000000, 0x2b1dc)):
            self.assertEqual(meter.resync(), 45532)
            self.assertEqual(meter.sequence, 16)
        with patch.object(meter, 'status', return_value=(0x43530107, 200000000, 0x2b1dc)):
            with self.assertRaisesRegex(RuntimeError, 'Reference mode changed'):
                meter.resync()

    def test_snapshot_reports_actual_mode_without_configuring_or_writing(self):
        meter = self.meter
        with patch.object(meter, 'status', return_value=(0x43530107, 200000003, 0x2b1dc)):
            result = meter.snapshot()
        self.assertEqual(result['reference'], 'pps')
        self.assertEqual(result['requested_reference'], '10mhz')
        self.assertEqual(result['error_ppb'], 15)
        self.assertEqual(result['sequence'], 16)
        self.assertFalse(result['ready'])
        with patch.object(meter, 'status', return_value=(0x43530102, 200000003, 0x2b1dc)):
            result = meter.snapshot()
        self.assertIsNone(result['error_ppb'])
        self.assertFalse(result['ready'])


class ClockRegisterAccess(unittest.TestCase):
    def test_hardware_transaction_checks_live_reference_and_dac(self):
        import os
        import shlex
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            state = path / 'registers'
            state.write_text('0x43530017 0x2b1dc\n')
            fake = path / 'devmem'
            fake.write_text('''#!/bin/sh
read -r flags dac < "$REGISTER_STATE"
case "$1" in
    0x43c10000) echo 0x474e0002 ;;
    0x43c10008) echo 0x434c4b02 ;;
    0x43c90008) echo "$flags" ;;
    0x43ca0008) echo "$dac" ;;
    0x43ca0000) echo 200000000 ;;
    0x43c90000)
        [ "$#" = 3 ] || exit 2
        flags=$(((flags & ~12) | ((($3 >> 1) & 1) << 3) | (($3 & 1) << 2)))
        printf '0x%x 0x%x\\n' "$flags" "$((0x20000 | ($3 >> 16)))" > "$REGISTER_STATE"
        ;;
    *) exit 2 ;;
esac
''')
            fake.chmod(0o700)
            meter = API['Meter'](SimpleNamespace(reference='pps', board='unused', known_hosts='/dev/null'))
            env = dict(os.environ, PATH=f'{path}:{os.environ["PATH"]}', REGISTER_STATE=str(state))
            meter.remote = lambda cmd: [int(s, 0) for s in subprocess.check_output(
                shlex.split(cmd), text=True, env=env).split()]
            globals_ = API['Meter'].access.__globals__
            with patch.dict(globals_, CONTROL_LOCK=str(path / 'lvds'), CLOCK_LOCK=str(path / 'clock')):
                meter.configure(attach=True)
                self.assertEqual(meter.current_code(), 45532)
                with self.assertRaisesRegex(RuntimeError, 'DAC command refused'):
                    meter.write(45531, expected_code=45530)
                self.assertEqual(meter.current_code(), 45532)
                meter.write(45531, expected_code=45532)
                self.assertEqual(meter.current_code(), 45531)
                state.write_text('0x4353001c 0x2b1db\n')
                with self.assertRaises(API['ReferenceUnavailable']):
                    meter.write(45530, expected_code=45531)
                self.assertEqual(meter.current_code(), 45531)

    def test_unified_clock_snapshot_checks_id_and_abi_before_access(self):
        import os
        import shlex
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            fake = path / 'devmem'
            marker = path / 'snapshot'
            fake.write_text('''#!/bin/sh
case "$1" in
    0x43c10000) echo "$SHELL_ID" ;;
    0x43c10008) echo 0x434c4b02 ;;
    0x43c10010) echo "$REG_ABI" ;;
    0x43c10014) echo 0x1f ;;
    0x43c10090) [ "$3" = 1 ] && touch "$SNAPSHOT" ;;
    0x43c10094) [ -f "$SNAPSHOT" ] && echo 0x43530017 ;;
    0x43c10098) [ -f "$SNAPSHOT" ] && echo 200000001 ;;
    0x43c1009c) [ -f "$SNAPSHOT" ] && echo 0x2b1dc ;;
    *) exit 2 ;;
esac
''')
            fake.chmod(0o700)
            meter = API['Meter'](SimpleNamespace(reference='pps', board='unused', known_hosts='/dev/null',
                                                unified_regs=True))
            env = dict(os.environ, PATH=f'{path}:{os.environ["PATH"]}', SNAPSHOT=str(marker))
            meter.remote = lambda cmd: [int(s, 0) for s in subprocess.check_output(
                shlex.split(cmd), text=True, env=env).split()]
            globals_ = API['Meter'].access.__globals__
            with patch.dict(globals_, CONTROL_LOCK=str(path / 'lvds'), CLOCK_LOCK=str(path / 'clock')):
                for shell, abi in [('0x474e000c', '1'), ('0x474e010c', '2')]:
                    env.update(SHELL_ID=shell, REG_ABI=abi)
                    with self.assertRaisesRegex(RuntimeError, 'Expected an E200'):
                        meter.status()
                    self.assertFalse(marker.exists())
                env.update(SHELL_ID='0x474e010c', REG_ABI='1')
                self.assertEqual(meter.status(), (0x43530017, 200000001, 0x2b1dc))
