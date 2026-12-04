#!/usr/bin/env python3
"""Poll u-blox CFG-NMEA or explicitly change its current version to NMEA 4.10."""
import argparse
import os
import select
import sys
import time

from nmea_serial import SerialPort

SYNC = b'\xb5\x62'
CFG_NMEA = b'\x06\x17'
VERSIONS = {0x21: '2.1', 0x23: '2.3', 0x40: '4.00', 0x41: '4.10', 0x4b: '4.11'}


def checksum(body):
    a = b = 0
    for byte in body:
        a = (a + byte) & 255
        b = (b + a) & 255
    return bytes((a, b))


def frame(payload):
    body = CFG_NMEA + len(payload).to_bytes(2, 'little') + payload
    return SYNC + body + checksum(body)


class ConfigLink:
    def __init__(self, port):
        self.port = port
        self.pending = bytearray()

    def frames(self):
        while len(self.pending) >= 2:
            start = self.pending.find(SYNC)
            if start < 0:
                del self.pending[:-1]
                return
            del self.pending[:start]
            if len(self.pending) < 6:
                return
            msg = bytes(self.pending[2:4])
            size = int.from_bytes(self.pending[4:6], 'little')
            if not ((msg == CFG_NMEA and size in (4, 12, 20)) or
                    (msg in (b'\x05\x00', b'\x05\x01') and size == 2)):
                # Only relevant frames are needed; do not wait on unrelated or corrupt lengths.
                del self.pending[0]
                continue
            if len(self.pending) < size + 8:
                return
            if checksum(self.pending[2:6+size]) != self.pending[6+size:8+size]:
                del self.pending[0]
                continue
            payload = bytes(self.pending[6:6+size])
            del self.pending[:size+8]
            yield msg, payload

    def request(self, data=b''):
        out = frame(data)
        if os.write(self.port.fd, out) != len(out):
            raise RuntimeError('串口写入不完整；停止，不自动重发')
        deadline = time.monotonic() + 3.0
        while (left := deadline - time.monotonic()) > 0:
            if not select.select([self.port.fd], [], [], left)[0]:
                break
            self.pending.extend(self.port.read())
            result = None
            for msg, payload in self.frames():
                if msg == b'\x05\x00' and payload == CFG_NMEA:
                    raise RuntimeError('接收机拒绝 CFG-NMEA（NAK）')
                if data and msg == b'\x05\x01' and payload == CFG_NMEA:
                    result = payload
                if not data and msg == CFG_NMEA:
                    result = payload
            if result is not None:
                return result
        stage = '写入 ACK' if data else '回读'
        raise RuntimeError(f'CFG-NMEA {stage}超时；若已发送配置，请先只读查询，不要盲目重写')


def describe(config):
    version = config[1]
    filters = f' gnssToFilter=0x{int.from_bytes(config[4:8], "little"):08x}' if len(config) >= 12 else ''
    return f'NMEA {VERSIONS.get(version, "未知版本")} (0x{version:02x}), filter=0x{config[0]:02x}{filters}'


def run(link, change):
    old = link.request()
    print('当前：' + describe(old), flush=True)
    if not change:
        return
    if len(old) != 20 or old[11] != 1:
        raise RuntimeError('不是受支持的 CFG-NMEA V1 格式，不写入')
    if old[1] == 0x41:
        print('回读确认：已是 NMEA 4.10，无需写入')
        return
    if old[1] != 0x40:
        raise RuntimeError('本工具只把 NMEA 4.00 切到 4.10，其他版本不写入')
    desired = old[:1] + b'\x41' + old[2:]
    link.request(desired)
    got = link.request()
    if got != desired:
        raise RuntimeError('配置写入后回读不符：' + describe(got))
    print('回读确认：' + describe(got) + '（未做掉电保存）')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('port', help='USB 串口设备，9600/8N1')
    parser.add_argument('--set-4.10', dest='change', action='store_true', help='切换当前 NMEA 版本；不保存到 BBR')
    args = parser.parse_args()
    try:
        with SerialPort(args.port, writable=True) as port:
            run(ConfigLink(port), args.change)
    except BlockingIOError as exc:
        sys.exit(f'停止：串口正被占用或暂不能写入，请断开监视器后重试（{exc}）')
    except (OSError, RuntimeError) as exc:
        sys.exit(f'停止：{exc}')


if __name__ == '__main__':
    main()
