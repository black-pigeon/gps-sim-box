#!/usr/bin/env python3
"""Verify a complete navigation TX/chip-loopback trace against its committed GPS1 frames."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

ROW = struct.Struct('<III')
HEADER = struct.Struct('<4sHHIIIHHQQ')
RATE = 7680000
STEP = 4


def check(raw, reference, rate=RATE):
    if rate != RATE:
        raise ValueError('navigation profile requires 7680000 samples/s')
    if not reference or len(reference) % 4 or not 16 <= len(reference) // 4 <= 8192:
        raise ValueError('reference must contain 16..8192 complete SC16 IQ pairs')
    if not raw or len(raw) % ROW.size or len(raw) > 16384 * ROW.size:
        raise ValueError('invalid trace length or capture overflow')
    expected = [word for word, in struct.iter_unpack('<I', reference)]
    # ADI drives the most significant 12 bits, then sign-extends received I/Q.
    rx_expected = [((word & 0xffff) >> 4 | (0xf000 if word & 0x8000 else 0)) |
                   (((word >> 20) | (0xf000 if word & 0x80000000 else 0)) << 16)
                   for word in expected]
    rows = list(ROW.iter_unpack(raw))
    if not rows[-1][2] & 0x80000000 or any(m & 0x80000000 for _, _, m in rows[:-1]):
        raise ValueError('missing or misplaced end marker')
    previous, done_tick = -1, None
    requests, tx_ticks, received = [], [], []
    for tx, rx, meta in rows:
        tick = (meta >> 8) & 0xffff
        take, active, done = (bool(meta & mask) for mask in (1, 2, 4))
        req, valid = meta & 0x30, meta & 0xc0
        if tick <= previous or meta & 0x7f000008:
            raise ValueError(f'invalid timestamp, reserved bits or fault at tick {tick}')
        previous = tick
        if req not in (0, 0x30) or valid not in (0, 0xc0):
            raise ValueError(f'unpaired I/Q at tick {tick}')
        if done and (active or take):
            raise ValueError(f'active sample during DONE at tick {tick}')
        if done_tick is not None and not done:
            raise ValueError(f'DONE was not held at tick {tick}')
        if done and done_tick is None:
            done_tick = tick
        if req:
            requests.append(tick)
        if take:
            index = len(tx_ticks)
            if (not active or not req or index >= len(expected) or tick != STEP * index
                    or tx != expected[index]):
                raise ValueError(f'TX sample {index} at tick {tick} differs from GPS1 reference')
            tx_ticks.append(tick)
        elif tx and (req or not active):
            raise ValueError(f'TX not zero outside an active sample at tick {tick}')
        if valid:
            received.append((tick, rx))
    if len(tx_ticks) != len(expected) or done_tick is None:
        raise ValueError(f'TX count/DONE mismatch: {len(tx_ticks)} of {len(expected)}')
    if not tx_ticks[-1] < done_tick <= tx_ticks[-1] + STEP:
        raise ValueError('DONE does not follow the final TX sample')
    if not 125 <= previous - done_tick <= 128:
        raise ValueError('trace does not contain the complete 128-clock post-DONE tail')
    if requests != list(range(0, previous + 1, STEP)):
        raise ValueError('DAC request cadence changed or rows are missing')
    if not received or any(b[0] - a[0] != STEP for a, b in zip(received, received[1:])):
        raise ValueError('ADC valid cadence changed or rows are missing')
    # Search the bounded physical delay using the whole sequence, including
    # leading/trailing zeros. First-nonzero detection fails on arbitrary IQ.
    matches = []
    for first, (delay, _) in enumerate(received):
        if not 0 < delay < 128 or first + len(expected) + 4 > len(received):
            continue
        if any(word for _, word in received[:first]):
            continue
        if any(tick != STEP * n + delay or word != rx_expected[n]
               for n, (tick, word) in enumerate(received[first:first + len(expected)])):
            continue
        tail = received[first + len(expected):]
        if any(word for _, word in tail):
            continue
        matches.append((delay, len(tail)))
    if len(matches) != 1:
        raise ValueError(f'RX sequence has {len(matches)} valid delays; expected one exact round trip')
    delay, tail = matches[0]
    return {'samples': len(expected), 'rows': len(rows), 'delay_clocks': delay,
            'delay_ns': delay * 1e9 / (rate * STEP), 'tail_samples': tail}


def frame_samples(data):
    offset, next_sample, generation = 0, 0, None
    while offset < len(data):
        if len(data) - offset < HEADER.size:
            raise ValueError('truncated GPS1 header')
        magic, version, kind, size, fs, gen, channels, events, first, end = HEADER.unpack_from(data, offset)
        if (magic != b'GPS1' or version != 1 or kind != (1 if offset == 0 else 2)
                or fs != RATE or not 1 <= channels <= 8 or first != next_sample
                or not first < end <= 8192 or size != 44 + 80 * channels + 16 * events
                or offset + size > len(data) or (generation is not None and gen != generation)):
            raise ValueError('invalid, discontinuous or oversized GPS1 navigation capture')
        payload = data[offset:offset + size]
        if zlib.crc32(payload[:-4]) != struct.unpack_from('<I', payload, size - 4)[0]:
            raise ValueError('GPS1 CRC mismatch')
        generation, next_sample, offset = gen, end, offset + size
    if next_sample < 16:
        raise ValueError('GPS1 capture must have at least 16 samples')
    return next_sample


def render_reference(frames, rom, renderer):
    samples = frame_samples(frames)
    with tempfile.TemporaryDirectory(prefix='e200-nav-reference-') as temp:
        frame_path, rom_path = Path(temp) / 'frames.gps1', Path(temp) / 'gps_ca.mem'
        frame_path.write_bytes(frames)
        rom_path.write_bytes(rom)
        result = subprocess.run([str(renderer.resolve()), str(frame_path), str(rom_path), str(samples)],
                                capture_output=True, check=True)
    if len(result.stdout) != 4 * samples:
        raise ValueError('GPS1 reference renderer returned an incorrect sample count')
    return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace', type=Path)
    parser.add_argument('frames', type=Path, help='GPS1 frames committed by this same navigation run')
    parser.add_argument('--renderer', type=Path, required=True, help='built gnss-iq-reference executable')
    parser.add_argument('--ca-rom', type=Path, required=True)
    args = parser.parse_args()
    try:
        raw, frames, rom = args.trace.read_bytes(), args.frames.read_bytes(), args.ca_rom.read_bytes()
        reference = render_reference(frames, rom, args.renderer)
        result = check(raw, reference)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'{args.trace}: {exc}\n')
    result.update({'verdict': 'PASS', 'rate_hz': RATE,
                   'trace_sha256': hashlib.sha256(raw).hexdigest(),
                   'frames_sha256': hashlib.sha256(frames).hexdigest(),
                   'ca_rom_sha256': hashlib.sha256(rom).hexdigest(),
                   'reference_iq_sha256': hashlib.sha256(reference).hexdigest()})
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
