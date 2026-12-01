#!/usr/bin/env python3
"""Validate the E200 fixed IQ round trip from an immutable DAC-clock trace."""
import argparse
from pathlib import Path
import struct

ROW = struct.Struct('<III')
TX_WORDS = (0x00000800, 0x08000000, 0x0000F800, 0xF8000000)
RX_WORDS = (0x00000080, 0x00800000, 0x0000FF80, 0xFF800000)
COUNT = 4096
STEP = 4


def check(raw, rate):
    if not raw or len(raw) % ROW.size or len(raw) > 0x4000 * ROW.size:
        raise ValueError('invalid trace length')
    rows = list(ROW.iter_unpack(raw))
    if not rows[-1][2] & 0x80000000 or any(row[2] & 0x80000000 for row in rows[:-1]):
        raise ValueError('missing or misplaced end marker')
    tx_ticks = []
    rx_rows = []
    req_ticks = []
    done_tick = None
    prev = -1
    for tx, rx, meta in rows:
        tick = (meta >> 8) & 0xffff
        take, active, done = (bool(meta & mask) for mask in (1, 2, 4))
        tx_req, rx_valid = meta & 0x30, meta & 0xc0
        if tick <= prev or meta & 0x7f000008:
            raise ValueError(f'invalid timestamp, reserved bits or fault at tick {tick}')
        prev = tick
        if tx_req not in (0, 0x30) or rx_valid not in (0, 0xc0):
            raise ValueError(f'unpaired I/Q at tick {tick}')
        if done_tick is not None and (not done or active or take):
            raise ValueError(f'unexpected state after DONE at tick {tick}')
        if done and done_tick is None:
            done_tick = tick
        if tx_req:
            req_ticks.append(tick)
        if take:
            i = len(tx_ticks)
            if not active or not tx_req or done or tick != STEP * i or tx != TX_WORDS[i % 4]:
                raise ValueError(f'TX sample {i} tick {tick}: got {tx:08x}, expected {TX_WORDS[i % 4]:08x}')
            tx_ticks.append(tick)
        elif tx and (tx_req or not active):
            raise ValueError(f'TX not zero outside an active sample at tick {tick}')
        if rx_valid:
            rx_rows.append((tick, rx))
    if len(tx_ticks) != COUNT or done_tick is None:
        raise ValueError(f'TX count/DONE mismatch: {len(tx_ticks)}, DONE at {done_tick}')
    if req_ticks != list(range(0, prev + 1, STEP)):
        raise ValueError('DAC request cadence changed or samples are missing')
    if any(b[0] - a[0] != STEP for a, b in zip(rx_rows, rx_rows[1:])):
        raise ValueError('ADC valid cadence changed or samples are missing')
    first = next((i for i, (_, rx) in enumerate(rx_rows) if rx), len(rx_rows))
    delay = rx_rows[first][0] if first < len(rx_rows) else 0
    if not 0 < delay < 128 or first + COUNT + 4 > len(rx_rows):
        raise ValueError(f'RX sample phase/length: delay={delay}, index={first}, total={len(rx_rows)}')
    for i in range(COUNT):
        tick, rx = rx_rows[first + i]
        if rx != RX_WORDS[i % 4] or tick != tx_ticks[i] + delay:
            raise ValueError(f'RX sample {i} tick {tick}: got {rx:08x}, expected {RX_WORDS[i % 4]:08x}')
    tail = rx_rows[first + COUNT:]
    if any(word for _, word in tail):
        raise ValueError('RX not zero after the fixed burst')
    return {'delay_clocks': delay, 'delay_ns': delay * 1e9 / (rate * STEP), 'rows': len(rows),
            'tail_samples': len(tail)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace', type=Path)
    parser.add_argument('--rate', type=int, choices=(7680000, 30720000, 61440000), required=True)
    args = parser.parse_args()
    try:
        result = check(args.trace.read_bytes(), args.rate)
    except (OSError, ValueError) as exc:
        parser.exit(1, f'{args.trace}: {exc}\n')
    print(f'PASS: {args.rate} S/s, {COUNT} exact TX/RX pairs; '
          f'delay={result["delay_clocks"]} DATA_CLK cycles ({result["delay_ns"]:.2f} ns); '
          f'RX tail={result["tail_samples"]} zero pairs; trace rows={result["rows"]}')


if __name__ == '__main__':
    main()
