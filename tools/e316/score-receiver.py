#!/usr/bin/env python3
"""Score one static-scene run from board telemetry and passive, timestamped UBX."""

import argparse
from bisect import bisect_left, bisect_right
from collections import defaultdict
from itertools import pairwise
import json
import math
from pathlib import Path
import re
import statistics
import struct

from receiver_ubx import ubx_frames


WEEK_MS = 604_800_000
BASEBAND_PER_MS = 7680
FRAME_MS = 100
ANCHOR_RANGE_S = 15
ANCHOR_DRIFT = 0.001  # Allow 1 ms relative host/board drift per second from an anchor.
NAV_MAX_GAP_S = 2.5   # This experiment records nominal 1 Hz solution messages.


def unique(log, pattern, name):
    results = list(re.finditer(pattern, log, re.M))
    if len(results) != 1:
        raise ValueError(f'board log: expected one {name}, got {len(results)}')
    return results[0]


def counters(line, *keys):
    values = dict(re.findall(r'\b(\w+)=([0-9]+)\b', line))
    if any(key not in values for key in keys):
        raise ValueError('board log: incomplete counters')
    return {key: int(values[key]) for key in keys}


def board_window(log, channels):
    timestamp = r'uptime=(\d+(?:\.\d+)?)\s+status=[0-9a-fA-F]+$'
    arm = unique(log, '^E200 TX EVENT ARM_ACK ' + timestamp, 'ARM_ACK')
    drain = unique(log, '^E200 TX EVENT DRAINED ' + timestamp, 'DRAINED')
    done = unique(log, r'^E200 v4 DONE: (.*)$', 'DONE')
    diag = unique(log, r'^E200 v4 DIAG: (.*)$', 'DIAG')
    clear = unique(log, r'^E200 v4 CLEAR: state=IDLE pending=0 committed=0$', 'successful CLEAR')
    duration = int(unique(log, r'^RF bench armed: .*\bduration=(\d+) ms$', 'duration')[1])
    if not (arm.start() < drain.start() < done.start() < diag.start() < clear.start()):
        raise ValueError('board log: events out of order')
    start, end = float(arm[1]), float(drain[1])
    state = counters(done[1], 'committed', 'sample', 'expected', 'channels', 'clipped')
    state.update(counters(diag[1], 'min_prefinal_pending', 'rejected_attempts', 'submit_max_us'))
    if duration < 3000 or abs(end-start-duration/1000) > .25:
        raise ValueError('board log: measured RF window does not match declared duration')
    if (state['channels'] != channels or state['committed'] != (duration+FRAME_MS-1)//FRAME_MS
            or state['sample'] != state['expected'] or state['sample'] != duration*BASEBAND_PER_MS):
        raise ValueError('board log: channels, committed frames or final sample do not match')
    if state['rejected_attempts'] or state['clipped']:
        raise ValueError('board log: rejected frames or clipping')
    return start, end, duration, state


def rows(path):
    with path.open() as stream:
        for i, line in enumerate(stream, 1):
            try:
                row = json.loads(line)
                if not isinstance(row, dict):
                    raise ValueError('expected object')
                yield row
            except ValueError as exc:
                raise ValueError(f'{path.name}:{i}: {exc}') from exc


def clock_bounds(path, start, end):
    anchors = []
    boot = None
    for row in rows(path):
        send, recv, uptime = (float(row[key]) for key in ('send', 'recv', 'board_uptime_s'))
        if (not isinstance(row['boot_id'], str) or not row['boot_id']
                or not (0 <= send <= recv and 0 <= uptime)
                or not all(map(math.isfinite, (send, recv, uptime)))):
            raise ValueError('anchor clock: invalid sample')
        if not anchors:
            boot = row['boot_id']
        if row['boot_id'] != boot or (anchors and (uptime <= anchors[-1][0] or send < anchors[-1][2])):
            raise ValueError('anchor clock: boot changed or samples are not ordered')
        anchors.append((uptime, send, recv))

    def at(event):
        nearby = [(uptime, send, recv) for uptime, send, recv in anchors
                  if abs(uptime-event) <= ANCHOR_RANGE_S]
        if not nearby or not nearby[0][0] <= event <= nearby[-1][0]:
            raise ValueError('anchor clock: no nearby samples bracketing event')
        # /proc/uptime reports centiseconds, rounded down. Each read lies in [send, recv].
        lo = max(send - uptime - .01 - abs(uptime-event)*ANCHOR_DRIFT for uptime, send, _ in nearby)
        hi = min(recv - uptime + abs(uptime-event)*ANCHOR_DRIFT for uptime, _, recv in nearby)
        if not 0 <= hi-lo <= .15:
            raise ValueError('anchor clock: inconsistent or imprecise time bracket')
        return (event+lo, event+hi)

    return boot, at(start), at(end)


def arrivals(path, length):
    offsets, times = [], []
    for row in rows(path):
        offset, when = row.get('end_offset'), float(row['recv_mono'])
        if (row.get('tag') != 'raw' or type(offset) is not int
                or not 0 < offset <= length or not math.isfinite(when) or when < 0
                or (offsets and (offset <= offsets[-1] or when < times[-1]))):
            raise ValueError('arrival offsets or times are invalid or not ordered')
        offsets.append(offset)
        times.append(when)
    if not offsets or offsets[-1] != length:
        raise ValueError('arrival log does not account for every recorded byte')
    return offsets, times


def xyz(lat, lon, h):
    lat, lon = map(math.radians, (lat, lon))
    e2 = 6.6943799901413165e-3
    n = 6378137 / math.sqrt(1-e2*math.sin(lat)**2)
    return ((n+h)*math.cos(lat)*math.cos(lon), (n+h)*math.cos(lat)*math.sin(lon),
            (n*(1-e2)+h)*math.sin(lat))


def altitude(x, y, z):
    a = 6378137
    e2 = 6.6943799901413165e-3
    p = math.hypot(x, y)
    lat = math.atan2(z, p*(1-e2))
    for _ in range(10):
        n = a / math.sqrt(1-e2*math.sin(lat)**2)
        lat = math.atan2(z+e2*n*math.sin(lat), p)
    return p*math.cos(lat)+z*math.sin(lat)-a*math.sqrt(1-e2*math.sin(lat)**2)


def satellite_rows(msg, p):
    modern = msg == 0x35
    count = p[5] if modern else p[4]
    if (modern and p[4] != 1) or len(p) != 8+12*count:
        return None
    gps = {}
    for j in range(8, len(p), 12):
        if modern:
            gnss, prn, cno = p[j:j+3]
            flags, = struct.unpack_from('<I', p, j+8)
            if gnss != 0:
                continue
            quality, used, eph = flags & 7, bool(flags & 8), bool(flags & (1 << 11))
        else:
            _, prn, flags, quality, cno = p[j:j+5]
            quality, used, eph = quality & 15, bool(flags & 1), (flags & 12) == 12
        if 1 <= prn <= 32:
            gps[prn] = (quality, cno, used, eph)
    return gps


def decode(data, offsets, times, arm, drain):
    nav, sats, weeks = [], [], defaultdict(list)
    for msg, p, offset in ubx_frames(data):
        at = times[bisect_left(offsets, offset)]
        if msg == -1 and arm[0] <= at <= drain[1]:
            raise ValueError('UBX: corrupt solution or time message in RF window')
        if len(p) < 4:
            continue
        tow, = struct.unpack_from('<I', p)
        if msg == 0x20 and len(p) == 16 and (p[11] & 3) == 3:
            weeks[tow].append((at, struct.unpack_from('<h', p, 8)[0]))
        elif msg == 6 and len(p) == 52:
            week, fix, flags, x, y, z = struct.unpack_from('<hBBiii', p, 8)
            week = week if (flags & 12) == 12 else None
            if week is not None:
                weeks[tow].append((at, week))
            nav.append((at, msg, tow, fix == 3 and bool(flags & 1), (x/100, y/100, z/100), p[47]))
        elif msg == 7 and len(p) == 92:
            lon, lat, hae = struct.unpack_from('<iii', p, 24)
            nav.append((at, msg, tow, p[20] == 3 and bool(p[21] & 1), (lat/1e7, lon/1e7, hae/1000), p[23]))
        elif msg in (0x30, 0x35) and len(p) >= 8 and (sv := satellite_rows(msg, p)) is not None:
            sats.append((at, tow, msg, sv))
    return nav, sats, weeks


def coverage(nav, arm, drain):
    times = [row[0] for row in nav]
    before, after = bisect_right(times, arm[0]), bisect_left(times, drain[1])
    if before == 0 or after == len(times):
        raise ValueError('arrival coverage: solution messages do not bracket the RF window')
    gap = max(b-a for a, b in pairwise(times[before-1:after+1]))
    if gap > NAV_MAX_GAP_S:
        raise ValueError(f'arrival coverage: {gap:.3f} s gap in solution messages')
    return gap


def stats(values):
    if not values:
        return None
    values = sorted(values)
    return dict(median=statistics.median(values), p95=values[math.ceil(.95*len(values))-1], max=values[-1])


def position_metrics(args, selected, arm):
    lat, lon = map(math.radians, (args.lat, args.lon))
    truth = xyz(args.lat, args.lon, args.hae)
    quality = dict(horizontal_limit_m=5, absolute_hae_limit_m=10, consecutive_epochs=5,
                   epoch_spacing_ms=[500, 1500], first_met_scene_s=None, first_met_arrival_s=None)
    epochs = []
    streak, previous, last_arrival = 0, None, None
    for dt, fix in sorted(selected.items()):
        horizontal = hae_error = None
        if fix['fix']:
            x, y, z = (u-v for u, v in zip(fix['xyz'], truth))
            east = -math.sin(lon)*x + math.cos(lon)*y
            north = -math.sin(lat)*(math.cos(lon)*x+math.sin(lon)*y) + math.cos(lat)*z
            horizontal = math.hypot(east, north)
            hae_error = abs(fix['hae']-args.hae)
        epochs.append(dict(scene_ms=dt, horizontal_m=horizontal, absolute_hae_m=hae_error))
        if horizontal is None or horizontal > quality['horizontal_limit_m'] or hae_error > quality['absolute_hae_limit_m']:
            streak, previous, last_arrival = 0, None, None
            continue
        min_gap, max_gap = quality['epoch_spacing_ms']
        if previous is None or not min_gap <= dt-previous <= max_gap:
            streak, last_arrival = 0, fix['at']
        streak += 1
        previous, last_arrival = dt, max(last_arrival, fix['at'])
        if streak == quality['consecutive_epochs'] and quality['first_met_scene_s'] is None:
            quality.update(first_met_scene_s=dt/1000,
                           first_met_arrival_s=[last_arrival-arm[1], last_arrival-arm[0]])
    return epochs, quality


def score(args, report):
    start, end, duration, state = board_window(args.board.read_text(), args.channels)
    report['rf'] = dict(state, duration_s=duration/1000)
    boot, arm, drain = clock_bounds(args.anchors, start, end)
    data = args.ubx.read_bytes()
    offsets, times = arrivals(args.arrivals, len(data))
    report['window'] = dict(boot_id=boot, arm_host_s=arm, drain_host_s=drain)
    nav, sats, weeks = decode(data, offsets, times, arm, drain)
    report['max_solution_gap_s'] = coverage(nav, arm, drain)
    scene = args.week*WEEK_MS + round(args.sow*1000)

    def elapsed(tow, at):
        near = {week for t, week in weeks[tow] if abs(t-at) <= 1}
        if len(near) != 1 or tow >= WEEK_MS:
            return None
        return near.pop()*WEEK_MS + tow - scene

    selected, outside, foreign_epochs = {}, 0, 0
    unknown_fixes = []
    for at, msg, tow, fix, position, used in nav:
        if not arm[0] <= at <= drain[1]:
            continue
        dt = elapsed(tow, at)
        if dt is None or not 0 <= dt < duration:
            if dt is not None:
                foreign_epochs += 1
            if fix:
                if dt is None:
                    unknown_fixes.append(at)
                else:
                    outside += 1
            continue
        if at < arm[1] or at >= drain[0]:
            if fix:
                unknown_fixes.append(at)
            continue
        if dt in selected and selected[dt]['fix'] != fix:
            raise ValueError('UBX: conflicting solution status for the same GPS epoch')
        if dt in selected:
            continue  # Keep the first receipt, including when NAV-SOL and NAV-PVT both report.
        row = dict(at=at, fix=fix, used=used)
        if fix:
            if msg == 7:
                lat, lon, hae = position
                if abs(lat) > 90 or abs(lon) > 180:
                    raise ValueError('UBX: invalid fix coordinates')
                position = xyz(lat, lon, hae)
            else:
                if math.hypot(*position) < 3e6:
                    raise ValueError('UBX: invalid ECEF fix coordinates')
                hae = altitude(*position)
            row.update(xyz=position, hae=hae)
        selected[dt] = row
    fixes = {dt: row for dt, row in selected.items() if row['fix']}
    report['out_of_scene_3d_reports'] = outside
    first = min(fixes, key=lambda dt: fixes[dt]['at'], default=None)
    if unknown_fixes and (first is None or min(unknown_fixes) <= fixes[first]['at']):
        raise ValueError('UBX: possible first fix has unverified GPS time or RF-window membership')
    if first is None and (outside or (not selected and foreign_epochs)):
        raise ValueError('UBX: solution reports belong to a different GPS week/TOW window')

    qualified_sat = {}
    for at, tow, msg, values in sats:
        if arm[1] <= at < drain[0]:
            dt = elapsed(tow, at)
            if dt is not None and 0 <= dt < duration and (dt not in qualified_sat or msg == 0x35):
                qualified_sat[dt] = dict(scene_s=dt/1000,
                    tracked_prns=sorted(prn for prn, (q, c, _, _) in values.items() if q >= 4 and c > 0),
                    ephemeris_prns=sorted(prn for prn, sv in values.items() if sv[3]),
                    used_prns=sorted(prn for prn, sv in values.items() if sv[2]),
                    cn0_dbhz={str(prn): sv[1] for prn, sv in sorted(values.items()) if sv[1]})
    sat_epochs = [qualified_sat[dt] for dt in sorted(qualified_sat)]
    report['satellites'] = dict(epochs=sat_epochs or None,
        first_four_tracked_scene_s=next((row['scene_s'] for row in sat_epochs
                                         if len(row['tracked_prns']) >= 4), None),
        first_four_ephemerides_scene_s=next((row['scene_s'] for row in sat_epochs
                                             if len(row['ephemeris_prns']) >= 4), None))
    position_epochs, quality = position_metrics(args, selected, arm)
    report.update(position_epochs=position_epochs, position_quality=quality)
    if first is None:
        report.update(outcome='no-fix', ttff_censored_s=duration/1000)
        return

    when = fixes[first]['at']
    lo, hi = max(0, duration-30_000), duration-2000
    steady = [row for row in position_epochs if lo <= row['scene_ms'] < hi and row['horizontal_m'] is not None]
    epochs = sorted(selected)
    report.update(outcome='fix', ttff_arrival_s=[when-arm[1], when-arm[0]], ttff_scene_s=first/1000,
        fix_epochs=len(fixes), first_fix_used=fixes[first]['used'],
        fix_lost_transitions=sum(a >= first and b-a <= 1500 and selected[a]['fix'] and not selected[b]['fix']
                                 for a, b in pairwise(epochs)),
        steady=dict(window_scene_s=[lo/1000, hi/1000], fix_epochs=len(steady),
                    horizontal_m=stats([row['horizontal_m'] for row in steady]),
                    absolute_hae_m=stats([row['absolute_hae_m'] for row in steady])))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('board', 'anchors', 'ubx', 'arrivals'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--week', type=int, default=2190)
    parser.add_argument('--sow', type=float, required=True)
    parser.add_argument('--lat', type=float, required=True)
    parser.add_argument('--lon', type=float, required=True)
    parser.add_argument('--hae', type=float, required=True)
    parser.add_argument('--channels', type=int, required=True)
    args = parser.parse_args()
    if (not 0 <= args.week <= 32767 or not 0 <= args.sow < WEEK_MS/1000
            or not -90 <= args.lat <= 90 or not -180 <= args.lon <= 180
            or not math.isfinite(args.hae) or not 1 <= args.channels <= 12):
        parser.error('invalid reference week/TOW, coordinates or channel count')
    report = dict(schema_version=1, outcome='unscorable', ttff_arrival_s=None, ttff_censored_s=None,
                  reference=dict(week=args.week, sow=args.sow, lat=args.lat, lon=args.lon,
                                 hae_m=args.hae, channels=args.channels))
    try:
        score(args, report)
    except (OSError, ValueError, KeyError, TypeError) as exc:
        report['reason'] = str(exc)
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
