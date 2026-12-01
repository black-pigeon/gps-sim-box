"""Read-only E316 gpsd transport with automatic SSH reconnection."""
import os
import re
import selectors
import subprocess
from threading import Event, Lock, Thread
from time import monotonic

from gps_monitor import JsonLines, Receiver


def ssh_command(host, user, device, password_auth=False):
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9.-]{0,252}', host):
        raise ValueError('请输入有效的 E316 IP 地址或主机名')
    if not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_.-]{0,31}', user):
        raise ValueError('请输入有效的 SSH 用户名')
    if not re.fullmatch(r'/dev/[A-Za-z0-9_.-]{1,64}', device):
        raise ValueError('串口路径必须是 /dev/ 下的设备名')
    auth = ['-o', 'PreferredAuthentications=password', '-o', 'NumberOfPasswordPrompts=1']
    return ['ssh', '-T', '-S', 'none', '-o', 'StrictHostKeyChecking=yes',
            '-o', 'ConnectTimeout=5', '-o', 'ServerAliveInterval=5',
            '-o', 'ServerAliveCountMax=2', *(auth if password_auth else ['-o', 'BatchMode=yes']),
            '--', f'{user}@{host}', f'exec gpspipe -w --nobuffer 127.0.0.1:2947:{device}']


def spawn(argv, password):
    options = dict(stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if not password:
        return subprocess.Popen(argv, **options)
    secret = password.encode() + b'\n'
    if len(secret) > 1024 or b'\n' in secret[:-1] or b'\r' in secret or b'\0' in secret:
        raise ValueError('SSH 密码格式无效')
    read_fd, write_fd = os.pipe()
    try:
        os.write(write_fd, secret)
        return subprocess.Popen(['sshpass', '-d', str(read_fd), *argv], pass_fds=(read_fd,), **options)
    finally:
        os.close(write_fd)
        os.close(read_fd)


class Connection:
    def __init__(self, device, command, password='', *, stale_after=5, initial_timeout=12,
                 idle_timeout=12, retry_delays=(1, 2, 4, 8)):
        self.device, self.command, self.password = device, command, password
        self.stale_after, self.initial_timeout, self.idle_timeout = stale_after, initial_timeout, idle_timeout
        self.retry_delays = retry_delays
        self.stop = Event()
        self.lock = Lock()
        self.receiver = self._new_receiver()
        self.link, self.detail = 'connecting', ''
        self.thread = Thread(target=self._run, daemon=True)

    def _new_receiver(self):
        return Receiver(self.device, self.stale_after, False)

    def start(self):
        self.thread.start()

    def close(self, wait=True):
        self.stop.set()
        if wait:
            self.thread.join(timeout=2)

    def snapshot(self):
        with self.lock:
            return dict(self.receiver.snapshot(), link=self.link, detail=self.detail)

    def _state(self, link, detail='', clear=False):
        with self.lock:
            self.link, self.detail = link, detail
            if clear:
                self.receiver = self._new_receiver()

    def _read(self, proc):
        lines = JsonLines()
        received = False
        deadline = monotonic() + self.initial_timeout
        stderr = b''
        with selectors.DefaultSelector() as watch:
            watch.register(proc.stdout, selectors.EVENT_READ, 'data')
            watch.register(proc.stderr, selectors.EVENT_READ, 'error')
            while not self.stop.is_set() and watch.get_map():
                remaining = deadline - monotonic()
                if remaining <= 0:
                    return received, '未收到 TPV 或 SKY 报文', False
                for key, _ in watch.select(min(.2, remaining)):
                    chunk = os.read(key.fd, 8192)
                    if not chunk:
                        watch.unregister(key.fd)
                    elif key.data == 'error':
                        stderr = (stderr + chunk)[-2048:]
                    else:
                        for line in lines.feed(chunk):
                            if self.receiver.ingest(line):
                                deadline = monotonic() + self.idle_timeout
                                if not received:
                                    received = True
                                    self._state('live')
        error = ' '.join(stderr.decode(errors='replace').split())
        lowered = error.lower()
        permanent = any(text in lowered for text in ('permission denied', 'host key verification failed',
                                                       'host identification has changed', 'gpspipe: not found'))
        return received, error or 'SSH 数据流已结束', permanent

    def _run(self):
        failures = 0
        while not self.stop.is_set():
            self._state('connecting', clear=True)
            try:
                with spawn(self.command(), self.password) as proc:
                    try:
                        received, detail, permanent = self._read(proc)
                    finally:
                        if proc.poll() is None:
                            proc.terminate()
                            try:
                                proc.wait(timeout=.6)
                            except subprocess.TimeoutExpired:
                                proc.kill()
            except (FileNotFoundError, ValueError) as exc:
                self._state('error', str(exc), clear=True)
                return
            except OSError as exc:
                received, detail, permanent = False, str(exc), False
            if self.stop.is_set():
                break
            if permanent:
                self._state('error', detail, clear=True)
                return
            if received:
                failures = 0
            delay = self.retry_delays[min(failures, len(self.retry_delays) - 1)]
            failures += 1
            self._state('retrying', f'{detail} · {delay:g} 秒后重连', clear=True)
            self.stop.wait(delay)
        self._state('stopped', clear=True)
