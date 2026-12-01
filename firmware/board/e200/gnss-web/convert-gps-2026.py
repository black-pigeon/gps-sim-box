#!/usr/bin/env python3
"""Extract GPS LNAV from a DLR mixed RINEX 3.04/3.05 daily broadcast file."""
import argparse
from datetime import datetime
import gzip
from pathlib import Path
import re


def gps_rinex2(lines):
    first = lines[0]
    if first[:9].strip() not in {'3.04', '3.05'} or first[20] != 'N' or first[40] != 'M':
        raise ValueError('Expected mixed RINEX 3.04/3.05 navigation data')
    result = ['     2.11           NAVIGATION DATA'.ljust(60) + 'RINEX VERSION / TYPE']
    needed = {'GPSA', 'GPSB', 'GPUT', 'LEAP SECONDS'}
    header = iter(lines[1:])
    for line in header:
        label, tag = line[60:].strip(), line[:4]
        if label == 'END OF HEADER':
            break
        if label == 'IONOSPHERIC CORR' and tag in {'GPSA', 'GPSB'}:
            content = '  ' + line[5:53]
            output = 'ION ALPHA' if tag == 'GPSA' else 'ION BETA'
        elif label == 'TIME SYSTEM CORR' and tag == 'GPUT':
            content = '   ' + ''.join(f'{line[p:q].strip():>{w}}' for p, q, w in
                                      ((5, 22, 19), (22, 38, 19), (38, 45, 9), (45, 50, 9)))
            output = 'DELTA-UTC: A0,A1,T,W'
        elif label == 'LEAP SECONDS':
            tag = output = label
            if int(line[:6]) != int(line[6:12]):
                raise ValueError('Leap transition requires an explicit playback profile')
            content = line[:6]
        else:
            continue
        if tag not in needed:
            raise ValueError(f'Duplicate header field {tag}')
        needed.remove(tag)
        result.append(content.ljust(60) + output)
    else:
        raise ValueError('Missing end of header')
    if needed:
        raise ValueError(f'Missing GPS header fields: {sorted(needed)}')
    result.append(''.ljust(60) + 'END OF HEADER')
    count = 0
    while (line := next(header, '')):
        match = re.fullmatch(r'([GRECJSI])(\d{2}) (\d{4}) (\d{2}) (\d{2}) (\d{2}) (\d{2}) (\d{2})(.{57}) *', line)
        if not match:
            raise ValueError(f'Malformed navigation record header: {line!r}')
        system, prn, year, month, day, hour, minute, second, clock = match.groups()
        length = 3 if system in 'RS' else 7
        body = [next(header, '') for _ in range(length)]
        if any(not row.startswith('    ') or row[80:].strip() for row in body):
            raise ValueError('Truncated or malformed navigation record')
        if system != 'G':
            continue
        epoch = datetime(*map(int, (year, month, day, hour, minute, second)))
        if not 1980 <= epoch.year <= 2079 or not 1 <= int(prn) <= 32 or any(len(row) < 80 for row in body[:6]):
            raise ValueError('Invalid GPS navigation record')
        result.append(f'{int(prn):2d} {epoch:%y %m %d %H %M} {epoch.second:4.1f}' + clock)
        result.extend(row[1:80].ljust(79) for row in body)
        count += 1
    if not count:
        raise ValueError('No GPS LNAV records')
    return '\n'.join(result) + '\n', count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    data, count = gps_rinex2(gzip.decompress(args.source.read_bytes()).decode('ascii').splitlines())
    args.output.write_text(data, encoding='ascii')
    print(f'{count} GPS LNAV records')


if __name__ == '__main__':
    main()
