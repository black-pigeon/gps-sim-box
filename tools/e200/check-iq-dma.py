#!/usr/bin/env python3
"""Validate an E200 digital IQ capture and optionally export raw SC16LE."""
import argparse
from array import array
import hashlib
from pathlib import Path
import struct
import sys

HEADER = struct.Struct('<4sIIIQII')
PAIR = struct.Struct('<hh')
RATE = 7_680_000
MAX_SAMPLES = 1_536_000
DONE = 1 << 31


def ramp(count):
    words = array('I', ((((0xa580 ^ ((n >> 16) << 9) ^ (n & 511)) << 16)
                        | ((n & 65535) ^ 0x8000)) for n in range(count)))
    if words.itemsize != 4:
        raise ValueError('expected a 32-bit word array')
    if sys.byteorder != 'little':
        words.byteswap()
    return words.tobytes()


def check(path, reference, origin, expected_count, expected_first, extract):
    size = path.stat().st_size
    with path.open('rb') as file:
        if size < HEADER.size:
            raise ValueError('truncated header')
        magic, version, mode, rate, first, count, status = HEADER.unpack(file.read(HEADER.size))
        if (magic, version, rate) != (b'E2IQ', 1, RATE) or mode not in (0, 1):
            raise ValueError('unknown capture format, mode or rate')
        if not 1 <= count <= MAX_SAMPLES or size != HEADER.size + count * PAIR.size:
            raise ValueError(f'capture length does not match {count} samples: {size} bytes')
        if expected_count is not None and count != expected_count:
            raise ValueError(f'expected {expected_count} samples, got {count}')
        if expected_first is not None and first != expected_first:
            raise ValueError(f'expected first sample {expected_first}, got {first}')
        if status != DONE | count:
            raise ValueError(f'invalid terminal status: 0x{status:08x}')
        payload = file.read(count * PAIR.size)
        if len(payload) != count * PAIR.size or file.read(1):
            raise ValueError('capture length changed while reading')
    if mode == 1:
        if first != 0 or reference is not None:
            raise ValueError('ramp must begin with tag 0 and uses its built-in reference')
        expected = ramp(count)
    else:
        if reference is None:
            raise ValueError('GPS capture requires --reference')
        with reference.open('rb') as file:
            file.seek(0, 2)
            size = file.tell()
            offset = (first - origin) * PAIR.size
            if size % PAIR.size or not 0 <= offset <= size - len(payload):
                raise ValueError('captured sample window is outside the SC16LE reference')
            file.seek(offset)
            expected = file.read(len(payload))
        if len(expected) != len(payload):
            raise ValueError('reference length changed while reading')
    if payload != expected:
        for n, (observed, wanted) in enumerate(zip(PAIR.iter_unpack(payload), PAIR.iter_unpack(expected))):
            if observed != wanted:
                raise ValueError(f'sample {first + n}: observed {observed}, expected {wanted}')
    if extract is not None:
        with extract.open('xb') as file:
            file.write(payload)
    print(f'PASS: {("gps", "ramp")[mode]} first={first} end_exclusive={first+count} '
          f'samples={count} rate={rate} sc16le_sha256={hashlib.sha256(payload).hexdigest()}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--reference', type=Path, help='raw SC16LE software reference for GPS mode')
    parser.add_argument('--reference-first', type=lambda x: int(x, 0), default=0)
    parser.add_argument('--expect-samples', type=int)
    parser.add_argument('--expect-first', type=lambda x: int(x, 0))
    parser.add_argument('--extract', type=Path, help='write checked raw SC16LE to a new file')
    args = parser.parse_args()
    try:
        if not 0 <= args.reference_first < (1 << 64):
            raise ValueError('reference first sample must be an unsigned 64-bit integer')
        check(args.capture, args.reference, args.reference_first, args.expect_samples, args.expect_first, args.extract)
    except (OSError, ValueError) as exc:
        parser.exit(1, f'capture rejected: {exc}\n')


if __name__ == '__main__':
    main()
