#!/usr/bin/env python3
"""Compare two recorded GPS bench runs without accessing either board."""
import argparse
from decimal import Decimal
import hashlib
import json
from itertools import zip_longest
import math
from pathlib import Path
import re
from runpy import run_path


# Use the same scene time, coordinate validation, and distance as the fix checker.
fix = run_path(str(Path(__file__).with_name('check-gps-fix.py')))
utc, position, valid_coords, distance_m = (fix[key] for key in ('utc', 'position', 'valid_coords', 'distance_m'))
NS = 10**9


def read_json(path, raw):
    try:
        row = json.loads(raw)
        if not isinstance(row, dict):
            raise ValueError('expected a JSON object')
        return row
    except ValueError as exc:
        raise ValueError(f'{path}: {exc}') from exc


def records(path):
    with (path / 'receiver.jsonl').open() as report, (path / 'arrival.jsonl').open() as arrival:
        last = -1
        for index, (raw, timing) in enumerate(zip_longest(report, arrival), 1):
            if raw is None or timing is None:
                raise ValueError(f'{path}: receiver and arrival files differ in length at line {index}')
            ts = read_json(f'{path}/arrival.jsonl:{index}', timing)
            host = ts.get('host_ns')
            if type(ts.get('line')) is not int or ts['line'] != index or type(host) is not int or host < 0 or host < last:
                raise ValueError(f'{path}/arrival.jsonl:{index}: invalid line number or host timestamp')
            last = host
            yield host, read_json(f'{path}/receiver.jsonl:{index}', raw)


def used_satellites(row):
    satellites = row.get('satellites')
    if not isinstance(satellites, list):
        return None
    sats = set()
    for sat in satellites:
        if not isinstance(sat, dict) or type(sat.get('used')) is not bool:
            return None
        if not sat['used']:
            continue
        gnss, svid = sat.get('gnssid'), sat.get('svid')
        if type(gnss) is not int or type(svid) is not int or gnss < 0 or svid <= 0:
            return None
        sats.add((gnss, svid))
    count = row.get('uSat')
    if count is not None and (type(count) is not int or count != len(sats)):
        return None
    return frozenset(sats) or None


def errors(values):
    values = sorted(values)
    n = len(values)
    return dict(epochs=n, rms_m=math.sqrt(sum(v * v for v in values) / n) if n else None,
                p95_m=values[math.ceil(.95 * n) - 1] if n else None)


def playback_window(path):
    window = read_json(path / 'window.json', (path / 'window.json').read_text())
    edges = [window.get(k) for k in ('start_min_ns', 'start_max_ns', 'end_min_ns', 'end_max_ns')]
    if (any(type(v) is not int for v in edges) or not 0 <= edges[0] <= edges[1] < edges[2] <= edges[3]
            or type(window.get('runner_status')) is not int or window['runner_status'] != 0):
        raise ValueError(f'{path}/window.json: invalid playback bounds or failed runner')
    return window, edges


def run(path, args):
    _, (start_min, start_max, end_min, _) = playback_window(path)
    steady_from = start_max + round(args.steady_after_s * NS)
    if steady_from >= end_min:
        raise ValueError(f'{path}/window.json: playback ends before the steady observation window')

    before = []
    epochs, sky, steady = {}, {}, {}
    stable_count = 0
    last_epoch = None
    first_stable = None
    for host, row in records(path):
        if row.get('device') != args.device:
            continue
        if host < start_min and row.get('class') == 'TPV':
            before.append(row.get('mode'))
        if not start_max <= host < end_min:
            continue
        if row.get('class') == 'SKY':
            sats = used_satellites(row)
            if sats is not None:
                try:
                    stamp = utc(row.get('time'))
                except ValueError:
                    continue
                # Disagreeing reports at one timestamp make that epoch ambiguous.
                sky[stamp] = sats if sky.get(stamp, sats) == sats else None
            continue
        if row.get('class') != 'TPV':
            continue
        try:
            stamp = utc(row.get('time'))
            if row.get('mode') != 3 or not args.utc_from <= stamp < args.utc_until:
                raise ValueError('no in-scene 3D fix')
            error = distance_m(args.lat, args.lon, *position(row))
        except (ValueError, KeyError, OverflowError):
            stable_count = 0
            continue

        if last_epoch is not None and stamp <= last_epoch:
            if stamp < last_epoch:
                stable_count = 0
            continue
        if last_epoch is not None and (stamp - last_epoch).total_seconds() > args.max_gap_s:
            stable_count = 0
        last_epoch = stamp
        epochs[stamp] = (host, error)
        if host >= steady_from:
            steady[stamp] = error
        stable_count = stable_count + 1 if error <= args.stable_error_m else 0
        if stable_count == args.stable_fixes and first_stable is None:
            first_stable = host

    if 1 not in before or any(mode not in (0, 1) for mode in before):
        raise ValueError(f'{path}: missing or invalid pre-playback no-fix control for {args.device}')

    def latency(host):
        return [(host - start_max) / NS, (host - start_min) / NS] if host is not None else None

    return dict(capture=str(path), pre_playback_no_fix_reports=len(before),
                definite_playback_s=(end_min - start_max) / NS, valid_3d_epochs=len(epochs),
                first_3d_s=latency(next(iter(epochs.values()), (None, None))[0]),
                first_stable_s=latency(first_stable), steady_all=errors(steady.values())), steady, sky


def compare(args):
    baseline, left, left_sky = run(args.baseline, args)
    candidate, right, right_sky = run(args.candidate, args)
    common = left.keys() & right.keys()
    same = set()
    different = missing = 0
    for stamp in common:
        a, b = left_sky.get(stamp), right_sky.get(stamp)
        if a is None or b is None:
            missing += 1
        elif a == b:
            same.add(stamp)
        else:
            different += 1

    def paired(epochs):
        return dict(baseline=errors(left[t] for t in epochs), candidate=errors(right[t] for t in epochs))

    return dict(criteria=dict(device=args.device, lat=args.lat, lon=args.lon,
                              utc_from=args.utc_from.isoformat(), utc_until=args.utc_until.isoformat(),
                              stable_error_m=args.stable_error_m, stable_fixes=args.stable_fixes,
                              max_gap_s=args.max_gap_s, steady_after_s=args.steady_after_s),
                baseline=baseline, candidate=candidate,
                steady_paired=dict(common_epochs=len(common), all_common=paired(common),
                                   different_used_epochs=different, missing_sky_epochs=missing,
                                   same_used_satellites=paired(same)))



AB_FILES = ('nav.conf', 'nav.rnx', 'nav.gps1', 'e200-lvds-check', 'gnss-nav-tx.dtbo',
            'board-lvds-check.sh', 'gnss-ps-diag', 'ad9361-tx-bench.dtbo', 'spidev.ko')
UPTIME = r'([0-9]+(?:\.[0-9]{1,9})?)'


def required_log_match(log, pattern, path, field):
    matches = re.findall(pattern, log, re.MULTILINE)
    if len(matches) != 1:
        raise ValueError(f'{path}: expected one {field} record, found {len(matches)}')
    return matches[0]


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as source:
        for block in iter(lambda: source.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def read_power(path):
    data = read_json(path, path.read_text())
    plane, integration, signal, uncertainty = (data.get(key) for key in (
        'reference_plane', 'integration_hz', 'signal_dbm', 'uncertainty_db'))
    if (not isinstance(plane, str) or not plane.strip() or type(integration) is not int or integration <= 0
            or any(type(x) not in (int, float) or not math.isfinite(x) for x in (signal, uncertainty))
            or uncertainty < 0):
        raise ValueError(f'{path}: invalid reference plane, integration bandwidth, power or uncertainty')
    return dict(reference_plane=plane, integration_hz=integration, signal_dbm=signal,
                uncertainty_db=uncertainty)


def bandwidth_run(path, expected_bw):
    window, (start_min, start_max, end_min, end_max) = playback_window(path)
    evidence = window.get('board_evidence')
    if not isinstance(evidence, str) or not evidence.strip():
        raise ValueError(f'{path}/window.json: missing E200 board_evidence path')
    board = path / evidence
    nav_path, board_path = board / 'nav.log', board / 'board.log'
    nav, log = nav_path.read_text(), board_path.read_text()
    for marker, label in (('COMPLETED navigation RF bench sequence', 'completed RF bench sequence'),
                          ('CLEANUP PASS:', 'cleanup pass')):
        required_log_match(nav, rf'^{re.escape(marker)}[^\n]*$', nav_path, label)
    required_log_match(log, r'^PRESERVED resident clock PL$', board_path, 'preserved resident clock')
    rx, tx = map(int, required_log_match(nav, r'^Rate: RX=([0-9]+) TX=([0-9]+) samples/s;[^\n]*$',
                                         nav_path, 'sample rate'))
    lo, bw = map(int, required_log_match(nav, r'^TX setup readback: LO=([0-9]+) Hz bandwidth=([0-9]+) Hz$',
                                         nav_path, 'TX bandwidth readback'))
    if (rx, tx) != (61_440_000, 61_440_000):
        raise ValueError(f'{nav_path}: expected 61.44 MSPS RX/TX sample rate, got {rx}/{tx}')
    if bw != expected_bw:
        raise ValueError(f'{nav_path}: expected TX bandwidth {expected_bw}, got {bw}')

    snapshots, flags = [], []
    for phase in ('before', 'after'):
        flag, dac, timestamp = required_log_match(
            log, rf'^Resident GPSDO {phase}: flags=(0[xX][0-9A-Fa-f]+) dac=(0[xX][0-9A-Fa-f]+) uptime={UPTIME}$',
            board_path, f'GPSDO {phase} timestamp')
        flag = int(flag, 16)
        if flag >> 16 != 0x4353 or (flag & 7) not in (3, 7) or not (int(dac, 16) & 0x20000):
            raise ValueError(f'{board_path}: GPSDO {phase} lacks a valid reference window or DAC write')
        flags.append(flag)
        snapshots.append(Decimal(timestamp))
    if (flags[0] ^ flags[1]) & 4:
        raise ValueError(f'{board_path}: GPSDO reference mode changed within the run')
    before, after = snapshots

    def event(kind, name, status=''):
        return Decimal(required_log_match(nav, rf'^E200 {kind} EVENT {name} uptime={UPTIME}{status}$', nav_path, name))

    init_start, init_done = (event('RADIO', name) for name in ('INIT_START', 'INIT_DONE'))
    arm, drained = (event('TX', name, r' status=[0-9a-fA-F]{8}') for name in ('ARM_ACK', 'DRAINED'))
    if not before <= init_start <= init_done <= arm < drained <= after + Decimal('0.01'):
        raise ValueError(f'{nav_path}: invalid E200 timing order')
    play_ns = (drained - arm) * NS
    if not end_min - start_max <= play_ns <= end_max - start_min:
        raise ValueError(f'{nav_path}: board playback duration disagrees with the capture playback window')

    bits = board / 'source-bitstreams.txt'
    bit_hash = required_log_match(bits.read_text(), r'^SD \(read-only\) ([a-f0-9]{64})  [^\n]+$',
                                  bits, 'SD bitstream checksum')
    return dict(tx_bandwidth_hz=bw, sample_rate_hz=tx, tx_lo_hz=lo, sd_bitstream_sha256=bit_hash,
                reference_mode='pps' if flags[0] & 4 else '10mhz',
                rf_power=read_power(path / 'rf-power.json'),
                timing_s=dict(gpsdo_to_init=float(init_start - before), radio_init=float(init_done - init_start),
                              init_to_arm=float(arm - init_done), gpsdo_to_arm=float(arm - before),
                              playback=float(drained - arm)),
                file_sha256={name: sha256(board / name) for name in AB_FILES})


def bandwidth_comparison(args, report):
    left = bandwidth_run(args.baseline, 36_000_000)
    right = bandwidth_run(args.candidate, 56_000_000)
    for key, label in (('tx_lo_hz', 'TX LO'), ('sd_bitstream_sha256', 'SD bitstream'),
                       ('reference_mode', 'GPSDO reference mode')):
        if left[key] != right[key]:
            raise ValueError(f'A/B: {label} differs')
    for name in AB_FILES:
        if left['file_sha256'][name] != right['file_sha256'][name]:
            raise ValueError(f'A/B: E200 evidence differs for {name}')
    a, b = left['rf_power'], right['rf_power']
    for key, label in (('reference_plane', 'reference plane'), ('integration_hz', 'integration bandwidth')):
        if a[key] != b[key]:
            raise ValueError(f'A/B: RF power {label} differs')
    power_a, power_b = (Decimal(str(power['signal_dbm'])) for power in (a, b))
    uncertainty = sum(Decimal(str(power['uncertainty_db'])) for power in (a, b))
    worst = abs(power_a - power_b) + uncertainty
    if worst > Decimal(str(args.max_power_delta_db)):
        raise ValueError(f'A/B: worst-case power delta {worst} dB exceeds {args.max_power_delta_db:g} dB')

    delta = {}
    for key in ('first_3d_s', 'first_stable_s'):
        base_time, candidate_time = report['baseline'][key], report['candidate'][key]
        delta[key] = ([candidate_time[0] - base_time[1], candidate_time[1] - base_time[0]]
                      if base_time is not None and candidate_time is not None else None)
    return dict(baseline=left, candidate=right, worst_case_power_delta_db=float(worst),
                max_power_delta_db=args.max_power_delta_db, candidate_minus_baseline=delta)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--device', default='/dev/ttyPS1')
    parser.add_argument('--lat', type=float, required=True)
    parser.add_argument('--lon', type=float, required=True)
    parser.add_argument('--utc-from', type=utc, required=True)
    parser.add_argument('--utc-until', type=utc, required=True)
    parser.add_argument('--stable-error-m', type=float, default=5)
    parser.add_argument('--stable-fixes', type=int, default=5)
    parser.add_argument('--max-gap-s', type=float, default=1.5)
    parser.add_argument('--steady-after-s', type=float, default=90)
    parser.add_argument('--tx-bandwidth-ab', action='store_true', help='Require controlled 36/56 MHz E200 evidence')
    parser.add_argument('--max-power-delta-db', type=float, help='Preset bound including both measurement uncertainties')
    args = parser.parse_args()
    if args.tx_bandwidth_ab != (args.max_power_delta_db is not None) or (
            args.max_power_delta_db is not None and not (math.isfinite(args.max_power_delta_db)
                                                        and args.max_power_delta_db > 0)):
        parser.error('--tx-bandwidth-ab and a positive --max-power-delta-db must be specified together')
    if (not valid_coords(args.lat, args.lon) or args.utc_from >= args.utc_until or args.stable_fixes < 2
            or not all(math.isfinite(x) and x > 0 for x in (args.stable_error_m, args.max_gap_s))
            or not math.isfinite(args.steady_after_s) or args.steady_after_s < 0):
        parser.error('invalid scene bounds or analysis thresholds')
    try:
        if args.baseline.resolve() == args.candidate.resolve():
            raise ValueError('baseline and candidate must be separate captures')
        report = compare(args)
        if args.tx_bandwidth_ab:
            report['tx_bandwidth_ab'] = bandwidth_comparison(args, report)
        print(json.dumps(report, indent=2, allow_nan=False))
    except (OSError, ValueError, OverflowError) as exc:
        parser.exit(1, f'FAIL: {exc}\n')


if __name__ == '__main__':
    main()
