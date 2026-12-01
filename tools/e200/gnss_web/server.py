"""Loopback-only host simulator; not an embedded production HTTP server."""
import argparse
from base64 import b64encode
import fcntl
from getpass import getpass
from hmac import compare_digest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
from threading import BoundedSemaphore, Event, Thread

from .core import Console, Error

LOOPBACK = '127.0.0.1'
STATIC = Path(__file__).resolve().parent / 'static'
ASSETS = {'/': ('index.html', 'text/html'), '/app.js': ('app.js', 'text/javascript'),
          '/style.css': ('style.css', 'text/css')}
ROUTES = {'/api/scenes': ('save_scene', ('id', 'scene')),
          '/api/preflight': ('preflight', ('id', 'revision')),
          '/api/start': ('start', ('token', 'request_id')),
          '/api/stop': ('stop', ('id',))}


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('Duplicate JSON field')
        result[key] = value
    return result


class LocalServer(ThreadingHTTPServer):
    def __init__(self, port, handler):
        super().__init__((LOOPBACK, port), handler)
        self.slots = BoundedSemaphore(16)

    def process_request(self, request, address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        try:
            super().process_request(request, address)
        except BaseException:
            self.slots.release()
            raise

    def process_request_thread(self, *args):
        try:
            super().process_request_thread(*args)
        finally:
            self.slots.release()


def make_server(console, password, port=8080):
    auth = 'Basic ' + b64encode(f'operator:{password}'.encode()).decode('ascii')

    class Handler(BaseHTTPRequestHandler):
        timeout = 5
        server_version = 'GNSS-Simulator'
        sys_version = ''

        def log_message(self, *_):
            pass

        def reply(self, status, body, mime, challenge=False):
            self.send_response(status)
            self.send_header('Content-Type', mime + '; charset=utf-8')
            self.send_header('Content-Length', str(len(body)))
            self.send_header('Cache-Control', 'no-store')
            self.send_header('X-Content-Type-Options', 'nosniff')
            self.send_header('Referrer-Policy', 'no-referrer')
            self.send_header('Content-Security-Policy', "default-src 'none'; script-src 'self'; "
                             "style-src 'self'; connect-src 'self'; base-uri 'none'; "
                             "frame-ancestors 'none'; form-action 'none'")
            if challenge:
                self.send_header('WWW-Authenticate', 'Basic realm="GNSS local simulator", charset="UTF-8"')
            self.end_headers()
            self.wfile.write(body)

        def json_reply(self, status, payload, challenge=False):
            self.reply(status, json.dumps(payload, ensure_ascii=False, allow_nan=False).encode(),
                       'application/json', challenge)

        def handle_api(self, write):
            host = f'{LOOPBACK}:{self.server.server_port}'
            if self.headers.get_all('Host') != [host]:
                raise Error('只允许通过控制台的回环地址访问。', 403)
            supplied = self.headers.get_all('Authorization') or []
            if len(supplied) != 1 or not compare_digest(supplied[0].encode('latin-1'), auth.encode()):
                self.json_reply(401, {'error': '需要操作员认证。'}, challenge=True)
                return
            if not write:
                if self.path == '/api/state':
                    self.json_reply(200, console.snapshot())
                elif self.path in ASSETS:
                    name, mime = ASSETS[self.path]
                    self.reply(200, (STATIC / name).read_bytes(), mime)
                else:
                    raise Error('页面不存在。', 404)
                return
            if self.headers.get_all('Origin') != [f'http://{host}']:
                raise Error('请求不来自当前控制台。', 403)
            if self.path not in ROUTES:
                raise Error('接口不存在。', 404)
            if self.headers.get_all('Content-Type') != ['application/json'] or self.headers.get('Transfer-Encoding') is not None:
                raise Error('请求必须使用 application/json。', 415)
            lengths = self.headers.get_all('Content-Length') or []
            if len(lengths) != 1 or not re.fullmatch(r'[0-9]{1,10}', lengths[0]):
                raise Error('无效的请求长度。')
            length = int(lengths[0])
            if not 0 < length <= 8192:
                raise Error('请求体不得超过 8 KiB。', 413)
            try:
                body = self.rfile.read(length)
                if len(body) != length:
                    raise ValueError('Incomplete request')
                payload = json.loads(body.decode('utf-8'), object_pairs_hook=unique_object)
            except (ValueError, RecursionError) as exc:
                raise Error('JSON 请求无效。') from exc
            operation, args = ROUTES[self.path]
            if not isinstance(payload, dict) or set(payload) != set(args):
                raise Error('接口字段不匹配。')
            self.json_reply(200, getattr(console, operation)(*(payload[key] for key in args)))

        def dispatch(self, write):
            try:
                self.handle_api(write)
            except Error as exc:
                self.json_reply(exc.status, {'error': str(exc)})
            except (BrokenPipeError, ConnectionResetError, TimeoutError):
                self.close_connection = True
            except OSError:
                self.json_reply(503, {'error': '本机模拟服务无法读写数据。'})

        def do_GET(self):
            self.dispatch(False)

        def do_POST(self):
            self.dispatch(True)

    return LocalServer(port, Handler)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--state-dir', required=True, type=Path)
    parser.add_argument('--port', type=int, default=8080)
    args = parser.parse_args()
    password = getpass('Set a local simulation password (operator): ')
    if len(password) < 12:
        parser.error('Password must have at least 12 characters')
    args.state_dir.mkdir(mode=0o700, parents=True, exist_ok=True)
    with (args.state_dir / '.lock').open('a') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            parser.error('This simulation state directory is already in use')
        console = Console(args.state_dir)
        stop = Event()

        def advance():
            while not stop.wait(0.25):
                try:
                    console.tick()
                except OSError:
                    # Simulated timing can retry; no hardware exists to leave active.
                    continue

        with make_server(console, password, args.port) as server:
            worker = Thread(target=advance, daemon=True)
            worker.start()
            print(f'SIMULATION ONLY: http://{LOOPBACK}:{server.server_port}', flush=True)
            try:
                server.serve_forever()
            except KeyboardInterrupt:
                pass
            finally:
                stop.set()
                worker.join()


if __name__ == '__main__':
    main()
