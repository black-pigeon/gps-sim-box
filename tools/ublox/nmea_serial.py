"""Read a Linux serial port and decode the u-blox NMEA reports used by the UI."""
from collections import deque
import errno
import fcntl
import math
import os
import re
import termios
import time
import tty


class SerialPort:
    """Nonblocking 9600/8N1 with no flow control, read-only by default."""

    def __init__(self, path, *, writable=False):
        access = os.O_RDWR if writable else os.O_RDONLY
        self.fd = os.open(path, access | os.O_NOCTTY | os.O_NONBLOCK)
        self.original = None
        try:
            fcntl.flock(self.fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.original = termios.tcgetattr(self.fd)
            tty.setraw(self.fd, termios.TCSANOW)
            attrs = termios.tcgetattr(self.fd)
            attrs[0] &= ~(termios.IXON | termios.IXOFF | termios.IXANY)
            attrs[2] &= ~(termios.CSTOPB | termios.PARENB | termios.PARODD | termios.CRTSCTS)
            attrs[2] |= termios.CLOCAL | termios.CREAD
            attrs[4] = attrs[5] = termios.B9600
            termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        except BaseException:
            self.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def read(self):
        try:
            data = os.read(self.fd, 4096)
        except BlockingIOError:
            return b''
        if not data:
            raise OSError(errno.ENODEV, '串口已断开')
        return data

    def close(self):
        if self.fd is not None:
            try:
                if self.original is not None:
                    termios.tcsetattr(self.fd, termios.TCSANOW, self.original)
            except termios.error:
                pass  # A USB adapter may already have been removed.
            finally:
                os.close(self.fd)
                self.fd = None


def integer(value, lower, upper):
    if re.fullmatch(r'[0-9]+', value):
        number = int(value)
        if lower <= number <= upper:
            return number
    return None


def metres(value, unit):
    if unit == 'M':
        try:
            number = float(value)
            if math.isfinite(number):
                return number
        except ValueError:
            pass
    return None


def coordinate(value, hemisphere, length, directions, limit):
    if hemisphere not in directions or not re.fullmatch(rf'[0-9]{{{length + 2}}}(?:\.[0-9]+)?', value):
        return None
    minutes = float(value[length:])
    degrees = int(value[:length])
    if minutes >= 60 or degrees > limit or (degrees == limit and minutes != 0):
        return None
    return (degrees + minutes / 60) * (-1 if hemisphere == directions[1] else 1)


def position(fields, utc):
    lat = coordinate(*fields[:2], 2, ('N', 'S'), 90)
    lon = coordinate(*fields[2:4], 3, ('E', 'W'), 180)
    if lat is not None and lon is not None:
        whole, _, fraction = utc.partition('.')
        key = (whole, fraction.rstrip('0')) if re.fullmatch(r'[0-9]{6}(?:\.[0-9]+)?', utc) else None
        return dict(lat=lat, lon=lon, utc=key, msl=None, ellipsoid=None)
    return None


class NmeaMonitor:
    """Session state. Freshness depends on host monotonic time, not GNSS UTC."""

    def __init__(self, stale_after=5):
        self.stale_after = stale_after
        self.pending = b''
        self.recent = deque(maxlen=40)
        self.last_byte = self.last_nmea = None
        self.bytes_received = self.valid_count = 0
        self.fix = self.gga = None
        self.last_loss = -math.inf
        self.modes, self.gsv_pending, self.gsv = {}, {}, {}

    def fresh(self, stamp, now):
        return stamp is not None and now - stamp <= self.stale_after

    def feed(self, chunk, now=None):
        if not chunk:
            return
        if now is None:
            now = time.monotonic()
        self.last_byte = now
        self.bytes_received += len(chunk)
        *lines, tail = (self.pending + chunk).split(b'\n')
        start = tail.rfind(b'$')
        self.pending = tail[start:] if start >= 0 and len(tail) - start <= 512 else b''
        for line in lines:
            start = line.rfind(b'$')
            if start < 0 or len(line) - start > 512:
                continue
            self._sentence(line[start + 1:].rstrip(b'\r'), now)

    def _sentence(self, line, now):
        body, star, check = line.rpartition(b'*')
        if not star or not re.fullmatch(rb'[0-9A-Fa-f]{2}', check):
            return
        checksum = 0
        for byte in body:
            if not 32 <= byte <= 126:
                return
            checksum ^= byte
        if checksum != int(check, 16):
            return
        name, *fields = body.decode('ascii').split(',')
        if not re.fullmatch(r'[A-Z][A-Z0-9]{3,}', name):
            return
        self.last_nmea = now
        self.valid_count += 1
        self.recent.append('$' + line.decode('ascii'))
        if not re.fullmatch(r'[A-Z]{5}', name):
            return
        kind = name[2:]
        talker = name[:2]
        if kind == 'GGA' and len(fields) >= 7:
            quality = integer(fields[5], 1, 5)
            result = position(fields[1:5], fields[0]) if quality is not None else None
            if result and len(fields) >= 12:
                msl = metres(fields[8], fields[9])
                separation = metres(fields[10], fields[11])
                result['msl'] = msl
                if msl is not None and separation is not None and math.isfinite(msl + separation):
                    result['ellipsoid'] = msl + separation
            self.gga = now, result, integer(fields[6], 0, 999)
            self._fix(now, result)
        elif kind == 'RMC' and len(fields) >= 6:
            active = fields[1] == 'A' and (len(fields) <= 11 or fields[11] not in ('E', 'M', 'N', 'S'))
            self._fix(now, position(fields[2:6], fields[0]) if active else None)
        elif kind == 'GSA' and len(fields) >= 2:
            mode = integer(fields[1], 1, 3)
            if mode is not None:
                system = fields[17] if len(fields) > 17 else ''
                if re.fullmatch(r'[0-9]?', system):
                    self.modes[talker, system] = now, mode
        elif kind == 'GSV' and len(fields) >= 3:
            self._gsv(talker, fields, now)

    def _fix(self, now, result):
        self.fix = now, result
        if result is None:
            self.last_loss = now
            self.gga = None

    def _gsv(self, talker, fields, now):
        count = integer(fields[0], 1, 32)
        page = integer(fields[1], 1, count) if count is not None else None
        if page is None:
            return
        entries = fields[3:]
        remainder = len(entries) % 4
        if remainder > 1:
            return
        signal = entries.pop() if remainder else ''
        if not re.fullmatch(r'[0-9A-Fa-f]?', signal):
            return
        key = talker, signal
        if page == 1:
            rows = []
        else:
            pending = self.gsv_pending.get(key)
            if not pending or pending[1:3] != (count, page) or not self.fresh(pending[0], now):
                self.gsv_pending.pop(key, None)
                return
            rows = pending[3]
        for i in range(0, len(entries), 4):
            prn, elevation, azimuth, cn0 = entries[i:i+4]
            number = integer(prn, 1, 999)
            if number is not None:
                rows.append((talker, signal, number, integer(elevation, 0, 90),
                             integer(azimuth, 0, 359), integer(cn0, 0, 99)))
        if page == count:
            self.gsv_pending.pop(key, None)
            self.gsv[key] = now, tuple(rows)
        else:
            self.gsv_pending[key] = now, count, page + 1, rows

    def snapshot(self, now=None):
        if now is None:
            now = time.monotonic()
        for cache in (self.modes, self.gsv_pending, self.gsv):
            for key in list(cache):
                if not self.fresh(cache[key][0], now):
                    del cache[key]
        result = mode = used = None
        if self.fix and self.fresh(self.fix[0], now) and self.fix[1]:
            result = dict(self.fix[1])
            mode = max((mode for stamp, mode in self.modes.values() if stamp >= self.last_loss and mode >= 2),
                       default=None)
            if self.gga and self.fresh(self.gga[0], now):
                gga = self.gga[1]
                if self.fix[1] is gga or (result['utc'] is not None and result['utc'] == gga['utc']):
                    used = self.gga[2]
                    result.update(msl=gga['msl'], ellipsoid=gga['ellipsoid'])
        health = ('nmea' if self.fresh(self.last_nmea, now) else
                  'unrecognized' if self.fresh(self.last_byte, now) else
                  'stale' if self.last_byte is not None else 'waiting')
        return dict(position=result, mode=mode, used=used, health=health,
                    bytes_received=self.bytes_received, valid_count=self.valid_count,
                    recent=tuple(self.recent),
                    satellites=tuple(row for key in sorted(self.gsv) for row in self.gsv[key][1]))
