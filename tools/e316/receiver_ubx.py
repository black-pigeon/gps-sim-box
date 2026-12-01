"""Framing shared by the passive E316 recorder and offline scorer."""

import struct


def ubx_frames(data):
    offset = 0
    while (pos := data.find(b'\xb5\x62', offset)) >= 0 and pos+8 <= len(data):
        cls, msg, size = struct.unpack_from('<BBH', data, pos+2)
        end = pos+6+size
        offset = pos+2
        if end+2 > len(data):
            continue
        a = b = 0
        for byte in memoryview(data)[pos+2:end]:
            a = (a+byte) & 255
            b = (b+a) & 255
        if data[end:end+2] != bytes((a, b)):
            if cls == 1 and (msg, size) in ((6, 52), (7, 92), (0x20, 16)):
                yield -1, b'', end+2
            continue
        offset = end+2
        if cls == 1:
            yield msg, data[pos+6:end], offset
