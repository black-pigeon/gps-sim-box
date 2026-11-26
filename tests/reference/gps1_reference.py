"""Check the C software format against an independent byte and integer model."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


FS = 1 << 22
UNIT = 1 << 64
FIRST = 0x102030405


def gps1_frame():
    header = struct.pack('<4sHHIIIHHQQ', b'GPS1', 1, 1, 252, FS, 0x12345678,
                         2, 3, FIRST, FIRST + 256)
    channels = b''.join(
        struct.pack('<BBH4xQQQQqqq16x', slot, svid, amplitude, 0x201030405,
                    4091 << 30, UNIT // 4, 1023000 * (UNIT // FS),
                    -direction * 2000 * (UNIT // FS), -direction * (UNIT // FS**2),
                    direction * 12 * (UNIT // FS**2))
        for slot, svid, amplitude, direction in ((1, 3, 16384, 1), (6, 32, 8192, -1))
    )
    events = b''.join(struct.pack('<QBb6x', sample, slot, sign) for sample, slot, sign in
                      ((FIRST, 1, -1), (FIRST, 6, 1), (FIRST + 100, 1, 1)))
    payload = header + channels + events
    return payload + struct.pack('<I', zlib.crc32(payload))


def numeric_checkpoints():
    carrier_step = -2000 * (UNIT // FS)
    for slope in (-1, 0, 1):
        count = 409601 if slope else FS * 172800 + 17
        code_step = 1023000 * (UNIT // FS) + (0 if slope else 3)
        initial = 4091 * (UNIT // 4) + (0 if slope else 123)
        code_delta = slope * (UNIT // FS**2)
        carrier_delta = -12 * code_delta
        triangle = count * (count - 1) // 2
        periods, chip_position = divmod(initial + count * code_step
                                        + triangle * code_delta, 1023 * UNIT)
        carrier = (UNIT // 4 + count * carrier_step + triangle * carrier_delta) % UNIT
        yield (9 + periods, chip_position >> 32, chip_position & 0xFFFFFFFF, carrier,
               code_step + count * code_delta, carrier_step + count * carrier_delta)


def main(wire_exe, numeric_exe):
    fixed = bytes.fromhex(Path(__file__).with_name('gps1_init.hex').read_text())
    if gps1_frame() != fixed:
        raise AssertionError('Python GPS1 encoder differs from fixed complete byte vector')
    with tempfile.TemporaryDirectory() as temp:
        vector = Path(temp) / 'gps1_init.bin'
        vector.write_bytes(fixed)
        subprocess.run([wire_exe, str(vector)], check=True)
    output = subprocess.check_output([numeric_exe, '--vector'], text=True)
    rows = [tuple(map(int, line.split())) for line in output.splitlines()]
    if rows != list(numeric_checkpoints()):
        raise AssertionError(f'C accumulator differs from integer checkpoints: {rows}')
    print('GPS1: 252 fixed bytes; two signed-slope checkpoints and 48-hour advance agree')


if __name__ == '__main__':
    main(*sys.argv[1:])
