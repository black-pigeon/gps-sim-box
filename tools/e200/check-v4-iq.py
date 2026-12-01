#!/usr/bin/env python3
"""Compare valid, synchronously tagged E200 ILA rows to interleaved SC16LE."""
import argparse
import csv
import re
import struct
from pathlib import Path


def hexadecimal(text, name, bits):
    text = text.strip()
    if not re.fullmatch(r'(?:0x)?[0-9a-f]+', text, re.I):
        raise ValueError(f'invalid {name}: {text!r}')
    number = int(text, 16)
    if number >= 1 << bits:
        raise ValueError(f'{name} exceeds {bits} bits')
    return number


def compare(args):
    if not 0 <= args.origin < 1 << 64 or args.min_samples < 1:
        raise ValueError('invalid origin or minimum sample count')
    length = args.reference.stat().st_size
    if not length or length % 4:
        raise ValueError('reference must contain complete little-endian SC16 pairs')
    previous = None
    count = 0
    nonzero = False
    with args.capture.open(newline='', encoding='utf-8-sig') as raw, args.reference.open('rb') as ref:
        rows = csv.reader(raw, strict=True)
        fields = [field.strip() for field in next(rows, [])]
        if len(set(args.columns)) != 4 or any(fields.count(key) != 1 for key in args.columns):
            raise ValueError(f'four distinct probe columns required; CSV has {fields!r}')
        positions = [fields.index(key) for key in args.columns]
        for row in rows:
            if len(row) != len(fields):
                raise ValueError(f'line {rows.line_num}: wrong column count')
            values = [row[pos].strip() for pos in positions]
            if rows.line_num == 2 and any(cell.lstrip().upper().startswith('RADIX') for cell in row):
                if any(not re.fullmatch(r'(?:Radix\s*-\s*)?hex(?:adecimal)?', value, re.I) for value in values):
                    raise ValueError('set all four display radices to HEX')
                continue
            if not hexadecimal(values[0], 'valid', 1):
                continue
            tag = hexadecimal(values[1], 'sample tag', 64)
            if previous is not None and tag != previous+1:
                raise ValueError(f'nonconsecutive sample tag: {previous} to {tag}')
            offset = tag-args.origin
            if not 0 <= offset < length//4:
                raise ValueError(f'sample tag {tag} outside reference')
            if previous is None:
                ref.seek(offset*4)
            actual = tuple(hexadecimal(text, name, 16) for text, name in zip(values[2:], ('I', 'Q')))
            expected = struct.unpack('<HH', ref.read(4))
            if actual != expected:
                raise ValueError(f'I/Q mismatch at tag {tag}: got {actual[0]:04x}/{actual[1]:04x}, '
                                 f'expected {expected[0]:04x}/{expected[1]:04x}')
            nonzero |= actual != (0, 0)
            count += 1
            previous = tag
    if count < args.min_samples:
        raise ValueError(f'fewer than {args.min_samples} matched samples ({count})')
    if not nonzero:
        raise ValueError('all zero I/Q, no evidence of active waveform')
    print(f'PASS: {count} consecutive samples, tags {previous-count+1}–{previous}, I/Q bit-exact')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('--columns', nargs=4, default=('valid', 'sample', 'i', 'q'),
                        metavar=('VALID', 'SAMPLE', 'I', 'Q'), help='exact CSV headers in order')
    parser.add_argument('--min-samples', default=64, type=int)
    parser.add_argument('--origin', default=0, type=lambda x: int(x, 0), help='sample tag of first reference pair')
    args = parser.parse_args()
    try:
        compare(args)
    except (ValueError, OSError, csv.Error, struct.error) as exc:
        parser.exit(1, f'I/Q verification failed: {exc}\n')


if __name__ == '__main__':
    main()
