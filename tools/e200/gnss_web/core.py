"""Simulated task catalog and executor. This module has no hardware backend."""
from copy import deepcopy
from datetime import datetime, timedelta, timezone
import json
import math
import os
from pathlib import Path
import re
from secrets import token_urlsafe
import tempfile
from threading import RLock
from time import monotonic
from uuid import uuid4

MODE = 'simulation'
DATASET = 'sim-fixture'
SIM_FLOOR = 50
MAX_SCENES = 64
MAX_HISTORY = 32
MAX_TOKENS = 32
TOKEN_TTL = 60
UTC = timezone.utc
COVERAGE_START = datetime(2022, 1, 1, tzinfo=UTC)
COVERAGE_END = COVERAGE_START + timedelta(days=1)
ID = re.compile(r'[a-zA-Z0-9_-]{1,64}')
EPOCH = re.compile(r'\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:Z|[+-]\d{2}:\d{2})', re.ASCII)
FIELDS = {'name', 'lat', 'lon', 'height_m', 'epoch', 'duration_s', 'dataset', 'attenuation_db'}


class Error(ValueError):
    def __init__(self, message, status=400):
        super().__init__(message)
        self.status = status


def valid_id(value):
    return isinstance(value, str) and ID.fullmatch(value) is not None


def validate_scene(raw):
    if not isinstance(raw, dict) or set(raw) != FIELDS:
        raise Error('场景字段不完整或包含未知字段。')
    name = raw['name']
    if not isinstance(name, str) or not name.strip() or len(name) > 80 or not name.isprintable():
        raise Error('场景名称须为 1–80 个可打印字符。')
    for field, low, high in [('lat', -90, 90), ('lon', -180, 180),
                             ('height_m', -500, 100000), ('attenuation_db', SIM_FLOOR, 89.75)]:
        value = raw[field]
        if type(value) not in (int, float) or not low <= value <= high:
            raise Error(f'{field} 必须在 {low} 到 {high} 之间。')
    if raw['attenuation_db'] * 4 % 1:
        raise Error('衰减只能按 0.25 dB 步进设置。')
    duration = raw['duration_s']
    if type(duration) is not int or not 1 <= duration <= 60:
        raise Error('时长必须是 1–60 秒的整数。')
    if raw['dataset'] != DATASET:
        raise Error('只能选择本机模拟数据集。')
    epoch = raw['epoch']
    if not isinstance(epoch, str) or not EPOCH.fullmatch(epoch):
        raise Error('场景时间须为带时区的 ISO 8601 时间，精确到秒。')
    if epoch[-6:-5] in ('+', '-') and (int(epoch[-5:-3]) > 23 or int(epoch[-2:]) > 59):
        raise Error('场景时区偏移无效。')
    try:
        instant = datetime.fromisoformat(epoch.removesuffix('Z') + ('+00:00' if epoch.endswith('Z') else '')).astimezone(UTC)
    except (ValueError, OverflowError) as exc:
        raise Error('场景时间无效。') from exc
    if not COVERAGE_START <= instant <= COVERAGE_END - timedelta(seconds=duration):
        raise Error('任务全程须落在模拟数据集覆盖范围（2022-01-01 UTC）内。')
    return dict(raw, name=name.strip(), epoch=instant.isoformat().replace('+00:00', 'Z'))


class Console:
    def __init__(self, directory, now=monotonic):
        self.directory = Path(directory)
        self.directory.mkdir(mode=0o700, parents=True, exist_ok=True)
        self.file = self.directory / 'state.json'
        self.now = now
        self.lock = RLock()
        self.tokens = {}
        self.state = dict(version=1, scenes={}, active=None, history=[])
        if self.file.exists():
            with self.file.open('rb') as stream:
                self.state = json.load(stream)
            if self.state['version'] != 1:
                raise ValueError('Unsupported simulation data version')
        if job := self.state['active']:
            self._transition(job, 'fault', None)
            job['reason'] = 'executor_restart'
            self._finish(job)

    def _write(self, **updates):
        state = self.state | updates
        fd, path = tempfile.mkstemp(prefix='.state-', dir=self.directory)
        try:
            with os.fdopen(fd, 'w', encoding='utf-8') as stream:
                json.dump(state, stream, ensure_ascii=False, allow_nan=False)
                stream.flush()
                os.fsync(stream.fileno())
            os.replace(path, self.file)
        finally:
            Path(path).unlink(missing_ok=True)
        self.state = state

    def save_scene(self, key, raw):
        if not valid_id(key):
            raise Error('无效的场景 ID。')
        scene = validate_scene(raw)
        with self.lock:
            scenes = self.state['scenes']
            if key not in scenes and len(scenes) >= MAX_SCENES:
                raise Error('保存的场景数量已达到上限。', 409)
            saved = dict(scene, id=key, revision=scenes.get(key, {}).get('revision', 0) + 1)
            self._write(scenes=scenes | {key: saved})
            return deepcopy(saved)

    def _trim_tokens(self, at):
        self.tokens = {token: row for token, row in self.tokens.items() if row[0] > at}

    def preflight(self, key, revision):
        if not valid_id(key) or type(revision) is not int or revision < 1:
            raise Error('无效的场景版本。')
        with self.lock:
            scene = self.state['scenes'].get(key)
            if scene is None or scene['revision'] != revision:
                raise Error('场景版本已失效，请重新加载。', 409)
            validate_scene({field: scene[field] for field in FIELDS})
            at = self.now()
            self._trim_tokens(at)
            if len(self.tokens) >= MAX_TOKENS:
                self.tokens.pop(next(iter(self.tokens)))
            token = token_urlsafe(24)
            self.tokens[token] = (at + TOKEN_TTL, key, revision)
            return dict(token=token, expires_in_s=TOKEN_TTL, mode=MODE,
                        scene=deepcopy(scene), simulated_minimum_db=SIM_FLOOR)

    def _transition(self, job, status, due):
        job['status'] = status
        job['due'] = due
        job['events'].append(dict(status=status, mode=MODE,
                                  logged_at=datetime.now(UTC).isoformat(timespec='milliseconds')))

    def _finish(self, job):
        self._write(active=None, history=[job, *self.state['history'][:MAX_HISTORY - 1]])

    def tick(self):
        with self.lock:
            active = self.state['active']
            if not active or self.now() < active['due']:
                return
            job = deepcopy(active)
            at = self.now()
            while at >= job['due']:
                due = job['due']
                if job['status'] == 'preparing':
                    job['output_at'] = due
                    self._transition(job, 'output', due + job['scene']['duration_s'])
                elif job['status'] == 'output':
                    job['reason'] = 'duration_elapsed'
                    self._transition(job, 'stopping', due + 1)
                else:
                    final = 'completed' if job['reason'] == 'duration_elapsed' else 'stopped'
                    self._transition(job, final, None)
                    self._finish(job)
                    return
            self._write(active=job)

    def _view(self, job):
        view = deepcopy(job)
        view.pop('due')
        output_at = view.pop('output_at')
        view.pop('request_id')
        if job['status'] == 'fault':
            view['elapsed_s'] = None
        elif output_at is None:
            view['elapsed_s'] = 0
        else:
            stop_at = job.get('stop_at', self.now())
            view['elapsed_s'] = min(job['scene']['duration_s'], max(0, math.floor(stop_at - output_at)))
        view.pop('stop_at', None)
        return view

    def _jobs(self):
        active = self.state['active']
        return ([active] if active else []) + self.state['history']

    def start(self, token, request_id):
        if not valid_id(token) or not valid_id(request_id):
            raise Error('无效的预检凭据或请求 ID。')
        with self.lock:
            self.tick()
            for job in self._jobs():
                if job['request_id'] == request_id:
                    return self._view(job)
            if self.state['active']:
                raise Error('已有模拟任务，未加入队列。', 409)
            at = self.now()
            self._trim_tokens(at)
            entry = self.tokens.get(token)
            if entry is None:
                raise Error('预检已失效，请重新预检。', 409)
            _, key, revision = entry
            scene = self.state['scenes'].get(key)
            if scene is None or scene['revision'] != revision:
                raise Error('场景已修改，请重新预检。', 409)
            job = dict(id=uuid4().hex, request_id=request_id, mode=MODE, scene=scene,
                       events=[], output_at=None, reason=None, hardware_attenuation_db=None,
                       physical_silence_confirmed=False)
            self._transition(job, 'preparing', at + 1)
            self._write(active=job)
            self.tokens.pop(token)
            return self._view(job)

    def stop(self, job_id):
        if not valid_id(job_id):
            raise Error('无效的任务 ID。')
        with self.lock:
            self.tick()
            for found in self._jobs():
                if found['id'] != job_id:
                    continue
                if found['status'] not in ('preparing', 'output'):
                    return self._view(found)
                job = deepcopy(found)
                at = self.now()
                job.update(reason='operator_stop', stop_at=at)
                self._transition(job, 'stopping', at + 1)
                self._write(active=job)
                return self._view(job)
            raise Error('任务不存在。', 404)

    def snapshot(self):
        with self.lock:
            self.tick()
            running = self.state['active']
            return dict(mode=MODE, rf_available=False, simulated_minimum_db=SIM_FLOOR,
                        scenes=deepcopy(list(self.state['scenes'].values())),
                        active=self._view(running) if running else None,
                        history=[self._view(job) for job in self.state['history']])
