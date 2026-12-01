#!/usr/bin/env python3
"""Measure and discipline an E200 against its external 10 MHz or PPS input."""
import argparse
import json
import math
import shlex
from pathlib import Path
import re
import statistics
import subprocess
import time


NOMINAL = 200_000_000
FLAGS = '0x43c90008'
CYCLES = '0x43ca0000'
DAC = '0x43ca0008'
CMD = '0x43c90000'
CONTROL_LOCK = '/run/e200-lvds.lock'  # Existing board diagnostic owns this through PL load/restore.
CLOCK_LOCK = '/run/e200-clock-ref.lock'


class ReferenceUnavailable(RuntimeError):
    pass


class TransportUnavailable(RuntimeError):
    pass


class Meter:
    def __init__(self, args):
        self.ssh = ['ssh', '-o', 'BatchMode=yes', '-o', 'StrictHostKeyChecking=yes',
                    '-o', f'UserKnownHostsFile={args.known_hosts}', '-o', 'ConnectTimeout=4', args.board]
        self.mode = int(args.reference == 'pps')
        self.sequence = None
        self.boot_id = None
        self.name = args.reference
        self.unified = getattr(args, 'unified_regs', False)
        self.flags, self.cycles, self.dac, self.cmd = (
            ('0x43c10078', '0x43c10080', '0x43c10088', '0x43c10070')
            if self.unified else (FLAGS, CYCLES, DAC, CMD))

    def ssh_output(self, command):
        try:
            return subprocess.check_output(self.ssh + [command], text=True, timeout=8)
        except subprocess.TimeoutExpired as exc:
            raise TransportUnavailable('SSH transaction timed out') from exc
        except subprocess.CalledProcessError as exc:
            if exc.returncode == 255:
                raise TransportUnavailable('SSH connection unavailable') from exc
            raise

    def remote(self, *commands):
        return [int(word, 0) for word in self.ssh_output(' && '.join(commands)).split()]

    def pin_boot(self):
        boot_id = self.ssh_output('cat /proc/sys/kernel/random/boot_id').strip()
        if not re.fullmatch(r'[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}', boot_id):
            raise RuntimeError('Invalid board boot identity')
        self.boot_id = boot_id

    def access(self, *commands, shared=True):
        # Resident playback and tracking share the PL lock. Clock register
        # transactions are serialized and recheck the PL identity before access.
        body = (f'set -e; exec 9>{CONTROL_LOCK}; flock {"-s " if shared else ""}-n 9 || exit 73; '
                f'exec 8>{CLOCK_LOCK}; flock -n 8 || exit 73; ')
        if self.boot_id is not None:
            body += (f'[ "$(cat /proc/sys/kernel/random/boot_id)" = {shlex.quote(self.boot_id)} ] || exit 77; ')
        body += 'id=$(devmem 0x43c10000 32); cap=$(devmem 0x43c10008 32); '
        if self.unified:
            body += ('[ "$((id)):$((cap))" = "$((0x474e010c)):$((0x434c4b02))" ] || exit 76; '
                     'abi=$(devmem 0x43c10010 32); [ "$((abi))" = 1 ] || exit 76; '
                     'features=$(devmem 0x43c10014 32); [ "$((features & 0x18))" = 24 ] || exit 76; ')
        else:
            body += ('case "$((id)):$((cap))" in '
                     '"$((0x474e0002)):$((0x434c4b01))"|"$((0x474e0002)):$((0x434c4b02))"|'
                     '"$((0x474e000c)):$((0x434c4b02))") ;; *) exit 76;; esac; ')
        try:
            return self.remote('sh -c ' + shlex.quote(body + '; '.join(commands)))
        except subprocess.CalledProcessError as exc:
            if exc.returncode == 73 and shared:
                raise ReferenceUnavailable('Clock registers are busy. Keeping current DAC code.') from exc
            if exc.returncode == 77:
                raise RuntimeError('E200 rebooted; verify the clock before starting a new tracker') from exc
            if exc.returncode == 76:
                raise RuntimeError('Expected an E200 clock-reference or offset-IQ bitstream') from exc
            raise

    def status(self):
        if self.unified:
            flags, cycles, dac = self.access('devmem 0x43c10090 32 1',
                                           'devmem 0x43c10094 32', 'devmem 0x43c10098 32', 'devmem 0x43c1009c 32')
            return flags, cycles, dac
        reads = tuple(f'devmem {addr} 32' for addr in (self.flags, self.cycles, self.dac, self.flags))
        for _ in range(4):
            before, cycles, dac, after = self.access(*reads)
            if before == after:
                return after, cycles, dac
        raise ReferenceUnavailable('Reference read was unstable. Keeping current DAC code.')

    def snapshot(self):
        flags, cycles, dac = self.status()
        actual = 'pps' if flags & 4 else '10mhz'
        valid = (flags & 3) == 3
        initialized, busy = bool(dac & 0x20000), bool(dac & 0x10000)
        return dict(boot_id=self.boot_id, reference=actual, requested_reference=self.name,
                    reference_valid=valid, sequence=(flags >> 4) & 0xfff,
                    cycles=cycles if valid else None, error_ppb=5 * (cycles - NOMINAL) if valid else None,
                    dac=dac & 0xffff if initialized else None, dac_busy=busy,
                    ready=valid and initialized and not busy and actual == self.name)

    def resync(self):
        flags, _, dac = self.status()
        if ((flags >> 2) & 1) != self.mode:
            raise RuntimeError('Reference mode changed; verify the clock before continuing')
        # Fence off the window already present when SSH reconnects.
        self.sequence = (flags >> 4) & 0xfff
        return dac & 0xffff if (dac & 0x30000) == 0x20000 else None

    def configure(self, *, attach=False):
        flags, _, _ = self.status()
        if ((flags >> 2) & 1) != self.mode:
            if attach:
                raise RuntimeError('Reference mode does not match the running meter; initialize it first')
            # The AXI GPIO command register is output-only. Preserve the actual
            # DAC code and its acknowledged command bit using the return registers.
            self.access(f'flags=$(devmem {self.flags} 32)', f'dac=$(devmem {self.dac} 32)',
                        '[ "$((dac & 0x10000))" -eq 0 ] || exit 75',
                        f'devmem {self.cmd} 32 "$((((dac & 0xffff) << 16) | (((flags >> 3) & 1) << 1) | {self.mode}))"',
                        shared=False)
            flags, _, _ = self.status()
        self.sequence = (flags >> 4) & 0xfff

    def current_code(self):
        _, _, dac = self.status()
        return dac & 0xffff if dac & 0x20000 else None

    def write(self, code, *, expected_code=None):
        if not 0 <= code <= 65535:
            raise RuntimeError('DAC code outside 0..65535')
        guard = ':' if expected_code is None else (
            f'[ "$((dac & 0x3ffff))" -eq {0x20000 | expected_code} ] || exit 75')
        try:
            flags_after, = self.access(
                f'flags=$(devmem {self.flags} 32)',
                f'[ "$((flags & 7))" -eq {3 | (self.mode << 2)} ] || exit 74',
                f'dac=$(devmem {self.dac} 32)', '[ "$((dac & 0x10000))" -eq 0 ] || exit 75', guard,
                'ack=$((((flags >> 3) & 1) ^ 1))',
                f'devmem {self.cmd} 32 "$(({code << 16} | (ack << 1) | {self.mode}))"',
                'sleep .02', f'after=$(devmem {self.flags} 32)', f'dac=$(devmem {self.dac} 32)',
                f'[ "$((dac & 0x3ffff))" -eq {0x20000 | code} ] || exit 75',
                '[ "$(((after >> 3) & 1))" -eq "$ack" ] || exit 75',
                'echo "$after"', shared=expected_code is not None)
        except subprocess.CalledProcessError as exc:
            if exc.returncode == 74:
                raise ReferenceUnavailable('Reference missing or invalid. Keeping current DAC code.') from exc
            raise RuntimeError('DAC command refused or not acknowledged') from exc
        self.sequence = (flags_after >> 4) & 0xfff

    def measure(self, count, *, settle=0, max_wait=None):
        samples = []
        deadline = time.monotonic() + (max_wait or (count + settle + 5))
        while len(samples) < count and time.monotonic() < deadline:
            flags, cycles, dac = self.status()
            seq = (flags >> 4) & 0xfff
            if (flags & 7) != (3 | (self.mode << 2)):
                samples.clear()
                self.sequence = seq
            elif seq != self.sequence:
                if settle:
                    settle -= 1
                else:
                    samples.append(cycles - NOMINAL)
                    print(json.dumps({'utc': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
                                      'reference': self.name, 'sequence': seq, 'cycles': cycles,
                                      'error_ppb': 5 * (cycles - NOMINAL),
                                      'dac': (dac & 0xffff) if (dac & 0x20000) else None}), flush=True)
                self.sequence = seq
            time.sleep(0.22)
        if len(samples) != count:
            raise ReferenceUnavailable(f'Only {len(samples)}/{count} valid fresh reference windows. Keeping current DAC code.')
        return statistics.median(samples)


def discipline(meter, args):
    center = args.center
    low, high = center - args.probe, center + args.probe
    if not 0 <= low < center < high <= 65535:
        raise RuntimeError('DAC probe range is outside the 16-bit interface')
    meter.measure(args.samples)
    meter.write(center)
    mid0 = meter.measure(args.samples, settle=2)
    try:
        meter.write(low)
        below = meter.measure(args.samples, settle=2)
        meter.write(high)
        above = meter.measure(args.samples, settle=2)
    finally:
        meter.write(center)
    mid1 = meter.measure(args.samples, settle=2)
    midpoint = (mid0 + mid1) / 2
    slope = (above - below) / (high - low)
    print(json.dumps({'center_ticks': midpoint, 'low_ticks': below, 'high_ticks': above,
                      'slope_ppb_per_code': 5 * slope}), flush=True)
    excursion = abs(above - below)
    if excursion < 6 or (below - midpoint) * (above - midpoint) >= 0 or abs(mid1 - mid0) > excursion / 3:
        raise RuntimeError('DAC response did not establish a repeatable tuning direction. DAC at center.')
    code = center
    error = mid1
    for _ in range(args.iterations):
        if abs(error) <= args.deadband_ticks:
            print(json.dumps({'within_deadband': True, 'dac': code, 'error_ppb': 5 * error}), flush=True)
        else:
            limit = min(256, args.probe)
            adjustment = max(-limit, min(limit, round(-0.5 * error / slope)))
            target = max(low, min(high, code + adjustment))
            if target == code:
                raise RuntimeError('Correction reached DAC limit or resolution')
            meter.write(target)
            code = target
        error = meter.measure(args.samples, settle=1)
    if abs(error) > args.deadband_ticks:
        raise RuntimeError(f'Final error {5 * error:g} ppb is outside the deadband')


def track(meter, args):
    """Continue from the calibrated DAC code with no disruptive slope probing."""
    low, high = args.center - args.probe, args.center + args.probe
    if not 0 <= low < high <= 65535:
        raise RuntimeError('DAC tracking range is outside the 16-bit interface')
    code = meter.current_code()
    if code is None or not low <= code <= high:
        raise RuntimeError('Initialize the DAC within its calibrated range before tracking')
    slope = args.slope_ppb_per_code / 5
    settle = 0
    reacquire = False
    reconnect = False
    iteration = 0
    while args.iterations is None or iteration < args.iterations:
        iteration += 1
        try:
            if reconnect:
                if meter.resync() != code:
                    raise RuntimeError('DAC state changed or was reset; stop and verify before tracking')
                reconnect = False
            error = meter.measure(args.samples, settle=settle)
            settle = 0
            if meter.current_code() != code:
                raise RuntimeError('DAC state changed or was reset; stop and verify before tracking')
            if reacquire or abs(error) <= args.deadband_ticks:
                state = 'reference_restored' if reacquire else 'within_deadband'
                reacquire = False
            else:
                limit = min(256, args.probe)
                bounded = max(-limit, min(limit, -0.5 * error / slope))
                change = round(bounded)
                target = max(low, min(high, code + change))
                if target != code:
                    try:
                        meter.write(target, expected_code=code)
                    except TransportUnavailable as exc:
                        # A lost reply cannot establish whether the DAC command ran.
                        raise RuntimeError('DAC write outcome unknown; verify the clock before restarting') from exc
                    code, settle = target, 1
                    state = 'adjusted'
                else:
                    state = 'correction_limited'
            print(json.dumps({'state': state, 'dac': code, 'error_ppb': 5 * error}), flush=True)
        except TransportUnavailable as exc:
            settle = 0
            reacquire = reconnect = True
            print(json.dumps({'state': 'holdover', 'dac': code, 'reason': str(exc)}), flush=True)
            time.sleep(2)
        except ReferenceUnavailable:
            settle = 0
            reacquire = True
            print(json.dumps({'state': 'holdover', 'dac': code}), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['status', 'measure', 'set-dac', 'discipline', 'track'])
    parser.add_argument('--reference', choices=['10mhz', 'pps'], default='10mhz')
    parser.add_argument('--unified-regs', action='store_true', help='Use register ABI 1 on shell 0x474e010c')
    parser.add_argument('--board', default='root@192.168.3.122')
    parser.add_argument('--known-hosts', type=Path, default=Path(__file__).resolve().parents[2] / 'images/e200-gnss-v4-lab/known_hosts')
    parser.add_argument('--code', type=int)
    parser.add_argument('--samples', type=int, default=5)
    parser.add_argument('--center', type=int, default=45500)
    parser.add_argument('--probe', type=int, default=2048)
    parser.add_argument('--iterations', type=int, help='Default: 12 for discipline; unlimited for track')
    parser.add_argument('--slope-ppb-per-code', type=float, help='Measured DAC tuning slope for track')
    parser.add_argument('--deadband-ticks', type=int, default=2)
    args = parser.parse_args()
    if args.action == 'discipline' and args.iterations is None:
        args.iterations = 12
    if args.action == 'track':
        if args.slope_ppb_per_code is None or not math.isfinite(args.slope_ppb_per_code) or abs(args.slope_ppb_per_code) < .001:
            parser.error('track requires a measured, nonzero --slope-ppb-per-code')
    elif args.slope_ppb_per_code is not None:
        parser.error('--slope-ppb-per-code is only for track')
    if (min(args.samples, args.probe, args.deadband_ticks) < 1 or
            (args.iterations is not None and args.iterations < 1)):
        parser.error('Samples, probe, iterations and deadband must be positive')
    if (args.action == 'set-dac') != (args.code is not None):
        parser.error('set-dac requires --code')
    meter = Meter(args)
    try:
        if args.action in ('status', 'track'):
            meter.pin_boot()
        if args.action == 'status':
            print(json.dumps(meter.snapshot()), flush=True)
            return
        meter.configure(attach=args.action == 'track')
        if args.action == 'measure':
            meter.measure(args.samples)
        elif args.action == 'set-dac':
            meter.measure(2)
            meter.write(args.code)
            meter.measure(args.samples, settle=2)
        elif args.action == 'discipline':
            discipline(meter, args)
        else:
            track(meter, args)
    except KeyboardInterrupt:
        return
    except (RuntimeError, subprocess.SubprocessError) as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    main()
