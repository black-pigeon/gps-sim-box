#!/usr/bin/env python3
"""Validate recorded E316 positions against one completed E200 web static point or track (offline)."""
import argparse
from bisect import bisect_right
from datetime import datetime, timezone
import math
from pathlib import Path
import re
from runpy import run_path


capture = run_path(str(Path(__file__).with_name('compare-gps-runs.py')))
read_json, records, playback_window = (capture[k] for k in ('read_json', 'records', 'playback_window'))
utc, position, distance_m, NS = (capture[k] for k in ('utc', 'position', 'distance_m', 'NS'))
EPOCH = datetime(2022, 1, 1, 0, 13, 42, tzinfo=timezone.utc)
ECC2, RADIUS = 6.6943799901413165e-3, 6378137.0


def cartesian(lat, lon, height):
    lat, lon = math.radians(lat), math.radians(lon)
    sinlat = math.sin(lat)
    n = RADIUS / math.sqrt(1 - ECC2 * sinlat ** 2)
    xy = (n + height) * math.cos(lat)
    return xy * math.cos(lon), xy * math.sin(lon), (n * (1 - ECC2) + height) * sinlat


def coordinates(x, y, z):
    xy = math.hypot(x, y)
    lat = math.atan2(z, xy * (1 - ECC2))
    for _ in range(12):
        sinlat = math.sin(lat)
        n = RADIUS / math.sqrt(1 - ECC2 * sinlat ** 2)
        lat = math.atan2(z + ECC2 * n * sinlat, xy)
    return math.degrees(lat), math.degrees(math.atan2(y, x))


class Scene:
    def __init__(self, path, tolerance):
        kind, *fields = path.read_text().rstrip('\r\n').split(',')
        try:
            if kind == 'start' and len(fields) == 5:
                self.mode = 'static'
                *coords, duration, attenuation = fields
            elif kind == 'track' and 8 <= len(fields) <= 50 and (len(fields) - 2) % 3 == 0:
                self.mode = 'track'
                duration, attenuation, *coords = fields
            else:
                raise ValueError('invalid static or track browser POST body')
            if any(not re.fullmatch(r'[0-9]+', s) for s in (duration, attenuation)):
                raise ValueError('expected an integer duration and attenuation')
            self.duration, self.attenuation = int(duration), int(attenuation)
            minimum = 60 if self.mode == 'track' else 1
            if not minimum <= self.duration <= 120 or not 0 <= self.attenuation <= 78000 or self.attenuation % 250:
                raise ValueError('duration or attenuation outside web contract')
            if any(not re.fullmatch(r'[0-9.eE+\-]+', s) for s in coords):
                raise ValueError('invalid coordinate')
            values = list(map(float, coords))
            self.points = list(zip(values[::3], values[1::3], values[2::3]))
            if any(not (-90 <= lat <= 90 and -180 <= lon <= 180 and -500 <= h <= 100000)
                   for lat, lon, h in self.points):
                raise ValueError('coordinates outside web contract')
        except ValueError as exc:
            raise ValueError(f'{path}: {exc}') from exc
        if self.mode == 'static':
            self.times = []
            return
        self.xyz = [cartesian(*p) for p in self.points]
        self.times = [45.0]
        lengths = [math.dist(a, b) for a, b in zip(self.xyz, self.xyz[1:])]
        weights = [math.sqrt(length) for length in lengths]
        for i, (a, b, length, weight) in enumerate(zip(self.points, self.points[1:], lengths, weights), 1):
            if distance_m(*a[:2], *b[:2]) <= 4 * tolerance:
                raise ValueError(f'{path}: segment {i} too short to distinguish motion at {tolerance:g} m tolerance')
            span = (self.duration - 50) * weight / sum(weights)
            if span < 1 or 1.875 * length / span > 55 or 6 * length / span ** 2 > 15:
                raise ValueError(f'{path}: segment {i} exceeds board motion limits')
            self.times.append(self.times[-1] + span)
        self.times[-1] = self.duration - 5

    def at(self, elapsed):
        if self.mode == 'static':
            return -1, False, self.points[0][:2]
        end = bisect_right(self.times, elapsed)
        if end == 0:
            return -1, False, self.points[0][:2]
        if end == len(self.times):
            return len(self.times) - 1, False, self.points[-1][:2]
        u = (elapsed - self.times[end - 1]) / (self.times[end] - self.times[end - 1])
        fraction = u ** 3 * (10 + u * (-15 + 6 * u))
        xyz = [a + fraction * (b - a) for a, b in zip(self.xyz[end - 1], self.xyz[end])]
        return end - 1, 1 / 3 <= u <= 2 / 3, coordinates(*xyz)


def receipts(root, scene, window):
    args = dict(mode=scene.mode, points=len(scene.points), duration_s=scene.duration, attenuation_mdb=scene.attenuation,
                lat=scene.points[0][0], lon=scene.points[0][1], height_m=scene.points[0][2],
                end_lat=scene.points[-1][0], end_lon=scene.points[-1][1])
    docs = []
    for name in ('accepted', 'final'):
        p = root / f'{name}.json'
        doc = read_json(p, p.read_text())
        if any(type(doc.get(k)) not in (type(v), int) or doc.get(k) != v for k, v in args.items()):
            raise ValueError(f'{p}: board receipt disagrees with submitted scene')
        docs.append(doc)
    accepted, final = docs
    run_id = accepted.get('run_id')
    if (not isinstance(run_id, str) or not re.fullmatch(r'[0-9a-f]{16}', run_id) or
            final.get('run_id') != run_id or window.get('run_id') != run_id or accepted.get('state') != 'accepted' or
            final.get('state') != 'done' or final.get('cleanup') != 'confirmed' or final.get('armed') is not True or
            final.get('drained') is not True or type(final.get('attenuation_readback_mdb')) is not int or
            final['attenuation_readback_mdb'] != scene.attenuation):
        raise ValueError(f'{root}: missing or mismatched board receipt for ARM, drain, cleanup or TX1 readback')
    return run_id


def check(args):
    scene = Scene(args.capture / 'request.txt', args.tolerance_m)
    window, (start_min, start_max, end_min, end_max) = playback_window(args.capture)
    run_id = receipts(args.capture, scene, window)
    if (max(start_max - start_min, end_max - end_min) > NS or
            not end_min - start_max - NS <= scene.duration * NS <= end_max - start_min + NS):
        raise ValueError('playback bounds are too uncertain or conflict with the submitted duration')
    before, after = {}, {}
    chain = []
    last = None
    longest = 0
    passed = None
    is_static = scene.mode == 'static'
    end_segment = len(scene.times) - 1
    for host, row in records(args.capture):
        if row.get('device') != args.device or row.get('class') != 'TPV':
            continue
        mode = row.get('mode')
        control_mode = mode if type(mode) is int and mode in (0, 1) else None
        if start_min - 15 * NS <= host < start_min:
            before.setdefault(host, set()).add(control_mode)
        if end_max + 10 * NS <= host <= end_max + 25 * NS:
            after.setdefault(host, set()).add(control_mode)
        if not start_max <= host < end_min:
            continue
        try:
            if type(mode) is not int or mode != 3:
                raise ValueError('not a 3D fix')
            elapsed = (utc(row.get('time')) - EPOCH).total_seconds()
            if not 0 <= elapsed < scene.duration:
                raise ValueError('outside scenario UTC')
            scene_ns = round(elapsed * NS)
            # Allow up to 2 seconds of receipt latency, not a later/replayed fix.
            if not start_min + scene_ns - NS // 4 <= host <= start_max + scene_ns + 2 * NS:
                raise ValueError('receiver epoch does not align with host arrival')
            if last is not None and elapsed == last and ('lat' not in row or 'lon' not in row):
                continue  # gpsd can split the same epoch across multiple TPV objects.
            segment, midpoint, expected = scene.at(elapsed)
            error = distance_m(*position(row), *expected)
            if error > args.tolerance_m:
                raise ValueError('outside expected position at this epoch')
        except (ValueError, KeyError, OverflowError):
            chain = []
            continue
        if last is not None:
            if elapsed <= last:
                if elapsed < last:
                    chain = []
                continue
            if elapsed - last > 2:
                chain = []
        last = elapsed
        chain.append((segment, midpoint, error))
        longest = max(longest, len(chain))
        if is_static:
            if len(chain) >= 3 and (passed is None or len(chain) > len(passed)):
                passed = chain.copy()
        elif segment == end_segment and sum(i == end_segment for i, _, _ in chain) >= 3:
            if (sum(i == -1 for i, _, _ in chain) >= 3 and
                    {i for i, mid, _ in chain if mid} == set(range(end_segment))):
                passed = chain.copy()
    for label, control in (('before', before), ('after', after)):
        modes = set().union(*control.values())
        if len(control) < 3 or modes - {0, 1} or 1 not in modes:
            raise ValueError(f'{label} no-fix control needs at least 3 reports from {args.device}; observed {len(control)}')
    if is_static:
        if passed is None:
            raise ValueError(f'{args.device}: static fix not established: need at least three consecutive '
                             f'matching epochs during the observed run; longest matching run={longest}')
        print(f'PASS: {args.device} run {run_id}: {len(passed)} distinct 3D fixes at the static point, '
              f'worst horizontal error={max(e for _, _, e in passed):.2f} m; before/after no-fix observed')
        return
    if passed is None:
        raise ValueError(f'{args.device}: ordered track not established: need uninterrupted start dwell, '
                         f'each segment midpoint and endpoint dwell; longest matching run={longest}')
    print(f'PASS: {args.device} run {run_id}: {len(passed)} distinct 3D fixes, {end_segment} ordered segments, '
          f'{sum(i == end_segment for i, _, _ in passed)} endpoint fixes, '
          f'worst horizontal error={max(e for _, _, e in passed):.2f} m; before/after no-fix observed')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path, help='directory containing request, run receipts and timestamped capture')
    parser.add_argument('--device', default='/dev/ttyPS1')
    parser.add_argument('--tolerance-m', type=float, default=30)
    args = parser.parse_args()
    if not math.isfinite(args.tolerance_m) or args.tolerance_m <= 0:
        parser.error('horizontal tolerance must be positive and finite')
    try:
        check(args)
    except (OSError, ValueError) as exc:
        parser.exit(1, f'FAIL: {exc}\n')


if __name__ == '__main__':
    main()
