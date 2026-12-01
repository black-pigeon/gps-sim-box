#!/usr/bin/env python3
"""Serve a local browser dashboard for E316 gpspipe JSON lines."""
import argparse
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import sys
from threading import Lock, Thread
from time import monotonic, sleep


ASSETS = Path(__file__).resolve().with_name('gps-monitor-web')
MAX_LINE = 65536
POSITION = {'lat': (-90, 90), 'lon': (-180, 180), 'altHAE': (-1e5, 1e7),
            'altMSL': (-1e5, 1e7), 'speed': (0, 1e5), 'track': (0, 360),
            'eph': (0, 1e7), 'epv': (0, 1e7)}
SIGNAL = {'gnssid': (0, 255), 'svid': (1, 1023), 'PRN': (1, 1023),
          'sigid': (0, 255), 'az': (0, 360), 'el': (0, 90), 'ss': (0, 99)}
DOP = {'hdop': (0, 1e4), 'vdop': (0, 1e4), 'pdop': (0, 1e4)}


class JsonLines:
    def __init__(self):
        self.pending = bytearray()
        self.oversized = False

    def feed(self, chunk):
        *complete, tail = chunk.split(b'\n')
        for line in complete:
            if not self.oversized and len(self.pending) + len(line) <= MAX_LINE:
                yield bytes(self.pending) + line
            self.pending.clear()
            self.oversized = False
        if not self.oversized and len(self.pending) + len(tail) <= MAX_LINE:
            self.pending.extend(tail)
        else:
            self.pending.clear()
            self.oversized = True


def numbers(obj, bounds):
    result = {}
    for field, (low, high) in bounds.items():
        value = obj.get(field)
        if type(value) in (int, float) and low <= value <= high:
            result[field] = value
    return result


class Receiver:
    def __init__(self, device, stale_after, replay):
        self.device, self.stale_after, self.replay = device, stale_after, replay
        self.lock = Lock()
        self.reports = {}
        self.ended = False

    def ingest(self, raw):
        try:
            obj = json.loads(raw)
        except (ValueError, RecursionError):
            return False
        if not isinstance(obj, dict) or obj.get('device') != self.device:
            return False
        kind = obj.get('class')
        if kind == 'TPV':
            mode = obj.get('mode')
            if type(mode) is not int or mode not in range(4):
                return False
            data = {'mode': mode}
            if isinstance(obj.get('time'), str) and 0 < len(obj['time']) <= 40:
                data['time'] = obj['time']
            if mode >= 2:
                data.update(numbers(obj, POSITION))
            if mode != 3:
                for field in ('altHAE', 'altMSL', 'epv'):
                    data.pop(field, None)
        elif kind == 'SKY':
            items = obj.get('satellites')
            sats = []
            if isinstance(items, list):
                for item in items[:256]:
                    if isinstance(item, dict):
                        signal = numbers(item, SIGNAL)
                        # E316 gpsd keeps az=0 when it omits the UBX invalid elevation.
                        if signal.get('az') == 0 and 'el' not in signal:
                            signal.pop('az')
                        if 'svid' in signal or 'PRN' in signal:
                            sats.append(dict(signal, used=item.get('used') is True))
            data = dict(numbers(obj, DOP), satellites=sats)
            if isinstance(obj.get('time'), str) and 0 < len(obj['time']) <= 40:
                data['time'] = obj['time']
            for name in ('nSat', 'uSat'):
                value = obj.get(name)
                if type(value) is int and 0 <= value <= 256:
                    data[name] = value
            if sats or items == []:
                data.setdefault('nSat', len(sats))
                data.setdefault('uSat', sum(s['used'] for s in sats))
            if sats:
                data['satellite_detail'] = 'available'
            elif data.get('nSat') == 0 and not data.get('uSat'):
                data['satellite_detail'] = 'empty'
            else:
                data['satellite_detail'] = 'unreported'
        else:
            return False
        stamp = datetime.now(timezone.utc).isoformat(timespec='milliseconds')
        with self.lock:
            now = monotonic()
            if 'time' in data and kind in self.reports:
                old, updated, _ = self.reports[kind]
                if data['time'] == old.get('time'):
                    if kind == 'TPV' and data['mode'] == old['mode']:
                        data = dict(old, **data)
                    elif (kind == 'SKY' and data['satellite_detail'] == 'unreported'
                          and 'nSat' not in data and 'uSat' not in data
                          and (self.replay or now - updated <= self.stale_after)):
                        # gpsd may emit a satellite report and a separate DOP update at one epoch.
                        data = dict(old, **{field: data[field] for field in DOP if field in data})
            self.reports[kind] = data, now, stamp
        return True

    def snapshot(self):
        with self.lock:
            now = monotonic()
            result = {'source': 'replay' if self.replay else 'e316', 'device': self.device,
                      'stale_after_s': self.stale_after}
            latest = None
            for kind in ('tpv', 'sky'):
                data, updated, stamp = self.reports.get(kind.upper(), (None, None, None))
                age = None if updated is None else now - updated
                if age is not None and (latest is None or age < latest[0]):
                    latest = (age, stamp)
                result[kind] = data
                result[kind + '_stale'] = not self.replay and (age is None or age > self.stale_after)
            result['received_at'] = latest[1] if latest and not self.replay else None
            result['age_s'] = round(latest[0], 1) if latest and not self.replay else None
            if self.ended:
                result['stream'] = 'ended'
            elif latest is None:
                result['stream'] = 'waiting'
            else:
                result['stream'] = 'stale' if latest[0] > self.stale_after and not self.replay else 'live'
            return result

    def read(self, stream):
        lines = JsonLines()
        fd = stream.fileno()
        try:
            while chunk := os.read(fd, 8192):
                for line in lines.feed(chunk):
                    if self.ingest(line) and self.replay:
                        sleep(.2)
            if lines.pending and self.replay:
                self.ingest(bytes(lines.pending))
        except OSError as exc:
            print(f'Input closed: {exc}', file=sys.stderr)
        finally:
            with self.lock:
                self.ended = True


class Web(BaseHTTPRequestHandler):
    ROUTES = {'/': ('index.html', 'text/html; charset=utf-8'),
              '/style.css': ('style.css', 'text/css; charset=utf-8'),
              '/monitor.js': ('monitor.js', 'text/javascript; charset=utf-8')}

    def do_GET(self):
        port = self.server.server_port
        if self.headers.get('Host') not in (f'127.0.0.1:{port}', f'localhost:{port}'):
            self.send_error(403)
            return
        if self.path == '/api/status':
            body = json.dumps(self.server.receiver.snapshot(), allow_nan=False).encode()
            content = 'application/json; charset=utf-8'
        elif self.path in self.ROUTES:
            file, content = self.ROUTES[self.path]
            body = (ASSETS / file).read_bytes()
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header('Content-Type', content)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Content-Security-Policy', "default-src 'self'; frame-ancestors 'none'")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_args):
        pass


def main():
    parser = argparse.ArgumentParser(description=__doc__, epilog='Without --replay, read gpspipe -w from stdin.')
    parser.add_argument('--port', type=int, default=8090)
    parser.add_argument('--device', default='/dev/ttyPS1')
    parser.add_argument('--stale-after', type=float, default=5, metavar='SECONDS')
    parser.add_argument('--replay', type=Path, metavar='GPSPIPE_JSONL')
    args = parser.parse_args()
    if not 1 <= args.port <= 65535 or not 1 <= args.stale_after <= 60:
        parser.error('port must be 1–65535 and stale-after must be 1–60 seconds')
    receiver = Receiver(args.device, args.stale_after, args.replay is not None)
    try:
        source = args.replay.open('rb') if args.replay else sys.stdin.buffer
        with source, ThreadingHTTPServer(('127.0.0.1', args.port), Web) as web:
            web.receiver = receiver
            Thread(target=receiver.read, args=(source,), daemon=True).start()
            print(f'E316 monitor: http://127.0.0.1:{args.port}/', flush=True)
            try:
                web.serve_forever()
            except KeyboardInterrupt:
                return
    except OSError as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    main()
