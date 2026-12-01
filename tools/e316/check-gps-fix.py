#!/usr/bin/env python3
"""Check an E316 GPS fix against a static scene and observed no-fix controls."""
import argparse
from datetime import datetime, timezone
import json
import math
from pathlib import Path


def utc(value):
    if not isinstance(value, str) or not value.endswith('Z'):
        raise ValueError('expected a UTC timestamp ending in Z')
    return datetime.fromisoformat(value[:-1] + '+00:00').astimezone(timezone.utc)


def tpv_rows(path, device):
    with path.open() as stream:
        for line, raw in enumerate(stream, 1):
            if not raw.strip():
                continue
            try:
                row = json.loads(raw)
                if not isinstance(row, dict):
                    raise ValueError('expected a JSON object')
            except ValueError as exc:
                raise ValueError(f'{path}:{line}: {exc}') from exc
            if row.get('class') == 'TPV' and row.get('device') == device:
                yield row


def control(path, device):
    modes = [row.get('mode') for row in tpv_rows(path, device)]
    if 1 not in modes or any(mode not in (0, 1) for mode in modes):
        raise ValueError(f'{path}: control must show no fix on {device}; observed modes {modes}')


def position(row):
    lat, lon = row['lat'], row['lon']
    if type(lat) not in (int, float) or type(lon) not in (int, float) or not valid_coords(lat, lon):
        raise ValueError('invalid coordinates')
    return lat, lon


def valid_coords(lat, lon):
    return -90 <= lat <= 90 and -180 <= lon <= 180


def distance_m(lat1, lon1, lat2, lon2):
    dlat, dlon = map(math.radians, (lat2 - lat1, lon2 - lon1))
    a = math.sin(dlat / 2)**2 + math.cos(math.radians(lat1)) * math.cos(math.radians(lat2)) * math.sin(dlon / 2)**2
    return 12742000 * math.asin(math.sqrt(min(1, a)))


def check(args):
    control(args.before, args.device)
    control(args.after, args.device)
    rows = 0
    run = []
    best = []
    last = None
    for row in tpv_rows(args.during, args.device):
        rows += 1
        try:
            if row.get('mode') != 3:
                raise ValueError('no 3D fix')
            stamp = utc(row.get('time'))
            lat, lon = position(row)
            error = distance_m(lat, lon, args.lat, args.lon)
            if not args.utc_from <= stamp < args.utc_until or error > args.tolerance_m:
                raise ValueError('fix outside scene bounds')
        except (ValueError, KeyError, OverflowError):
            run = []
            continue
        if last is not None and stamp <= last:
            # A receiver may report multiple TPV objects for one epoch. Count it once.
            if stamp < last:
                run = []
            continue
        if run and (stamp - run[-1][0]).total_seconds() > args.max_gap_s:
            run = []
        last = stamp
        run.append((stamp, error))
        if len(run) > len(best):
            best = run
    if len(best) < args.min_fixes:
        raise ValueError(f'{args.during}: {args.device}: no run of {args.min_fixes} consecutive fixes '
                         f'with distinct UTC epochs (matching run={len(best)}, TPV records={rows})')
    print(f'PASS: {args.device}: {len(best)} consecutive matching 3D fixes, '
          f'{best[0][0].isoformat()} to {best[-1][0].isoformat()}, '
          f'worst horizontal error={max(error for _, error in best):.2f} m; no-fix controls observed')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('before', 'during', 'after'):
        parser.add_argument(name, type=Path, help=f'{name} gpspipe -w JSONL')
    parser.add_argument('--device', default='/dev/ttyPS1')
    parser.add_argument('--lat', required=True, type=float)
    parser.add_argument('--lon', required=True, type=float)
    parser.add_argument('--utc-from', required=True, type=utc)
    parser.add_argument('--utc-until', required=True, type=utc)
    parser.add_argument('--tolerance-m', type=float, default=30)
    parser.add_argument('--min-fixes', type=int, default=3)
    parser.add_argument('--max-gap-s', type=float, default=2.0)
    args = parser.parse_args()
    if not (valid_coords(args.lat, args.lon) and args.utc_from < args.utc_until and args.min_fixes >= 2
            and all(math.isfinite(x) and x > 0 for x in (args.tolerance_m, args.max_gap_s))):
        parser.error('invalid scene bounds or acceptance thresholds')
    try:
        if len({x.resolve() for x in (args.before, args.during, args.after)}) != 3:
            raise ValueError('before, during and after require separate captures')
        check(args)
    except (OSError, ValueError) as exc:
        parser.exit(1, f'FAIL: {exc}\n')


if __name__ == '__main__':
    main()
