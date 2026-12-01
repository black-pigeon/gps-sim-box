#!/usr/bin/env python3
"""Passively record E316 gpsd raw bytes and E200 clock anchors on one host clock."""

import argparse
from contextlib import ExitStack
import json
import math
import os
from pathlib import Path
import selectors
import subprocess
import sys
import time

from receiver_ubx import ubx_frames


BOARD_CLOCK = ("set -eu; read -r boot </proc/sys/kernel/random/boot_id; "
               "while read -r seq; do read -r age idle </proc/uptime; "
               "printf '%s %s %s\\n' \"$seq\" \"$boot\" \"$age\"; done")
START_LIMIT_S = 12
ANCHOR_TIMEOUT_S = 6


def ssh(target, command, control_path=None):
    options = [] if control_path is None else ['-S', str(control_path), '-o', 'ControlMaster=no']
    return ['ssh', *options, '-o', 'StrictHostKeyChecking=yes', '-o', 'BatchMode=yes',
            '-o', 'ConnectTimeout=5', '-o', 'ServerAliveInterval=5',
            '-o', 'ServerAliveCountMax=2', '-T', '--', target, command]


def stop(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    proc.stdout.close()
    if proc.stdin is not None:
        proc.stdin.close()


def record(args, state):
    path = args.directory
    with ExitStack() as stack:
        watch = stack.enter_context(selectors.DefaultSelector())
        raw = stack.enter_context((path/'raw.ubx').open('wb', buffering=0))
        arrivals = stack.enter_context((path/'raw-arrival.jsonl').open('w', buffering=1))
        anchors = stack.enter_context((path/'board-uplink.jsonl').open('w', buffering=1))
        for device, cmd, stdin in (
            ('e200', BOARD_CLOCK, subprocess.PIPE),
            ('e316', 'test -c /dev/ttyPS1 && exec gpspipe -R --nobuffer '
                     f'--seconds {args.seconds+15} 127.0.0.1:2947:/dev/ttyPS1', subprocess.DEVNULL),
        ):
            err = stack.enter_context((path/f'{device}-ssh.stderr').open('wb'))
            control_path = args.e316_control_path if device == 'e316' else None
            proc = subprocess.Popen(ssh(getattr(args, device), cmd, control_path), stdin=stdin, stdout=subprocess.PIPE,
                                    stderr=err, bufsize=0)
            stack.callback(stop, proc)
            watch.register(proc.stdout, selectors.EVENT_READ, device)
            if device == 'e200':
                clock = proc

        started = time.monotonic()
        deadline, next_anchor = started + args.seconds, started
        startup = min(deadline, started + START_LIMIT_S)
        sent = None
        sequence = 0
        state.update(start_host_s=started, board_boot_id=None, raw_bytes=0, anchors=0, raw_ubx_solution=False)
        previous_uptime = -1
        board_reply = probe = b''
        while (now := time.monotonic()) < deadline:
            if not state['ready'] and now >= startup:
                raise ValueError('timed out waiting for a UBX solution and an E200 clock anchor')
            if sent is None and now >= next_anchor:
                sent = time.monotonic()
                clock.stdin.write(f'{sequence}\n'.encode())
            if sent is not None and now >= sent + ANCHOR_TIMEOUT_S:
                raise ValueError('E200 timeout waiting for clock anchor')
            wake = min(deadline, next_anchor if sent is None else sent + ANCHOR_TIMEOUT_S)
            if not state['ready']:
                wake = min(wake, startup)
            for key, _ in watch.select(max(0., wake-time.monotonic())):
                chunk = os.read(key.fd, 64*1024)
                received = time.monotonic()
                if not chunk:
                    raise ValueError(f'{key.data.upper()} stream ended early; see {key.data}-ssh.stderr')
                if key.data == 'e316':
                    raw.write(chunk)
                    state['raw_bytes'] += len(chunk)
                    arrivals.write(json.dumps(dict(tag='raw', end_offset=state['raw_bytes'],
                                                    recv_mono=received))+'\n')
                    if not state['raw_ubx_solution']:
                        probe += chunk
                        state['raw_ubx_solution'] = any((msg, len(payload)) in ((6, 52), (7, 92))
                                                        for msg, payload, _ in ubx_frames(probe))
                        probe = probe[-100:] if not state['raw_ubx_solution'] else b''
                else:
                    board_reply += chunk
                    if len(board_reply) > 256:
                        raise ValueError('E200 invalid clock reply size')
                    if b'\n' not in board_reply:
                        continue
                    fields = board_reply.decode('ascii').rstrip('\n').split()
                    if len(fields) != 3 or board_reply.count(b'\n') != 1 or not board_reply.endswith(b'\n'):
                        raise ValueError('E200 malformed clock reply')
                    tag, boot, age = fields
                    uptime = float(age)
                    if sent is None or tag != str(sequence) or not math.isfinite(uptime) or uptime <= previous_uptime:
                        raise ValueError('E200 stale clock reply')
                    if state['board_boot_id'] not in (None, boot):
                        raise ValueError('E200 rebooted during capture')
                    anchors.write(json.dumps(dict(boot_id=boot, seq=sequence, send=sent, recv=received,
                        board_uptime_s=uptime, offset_lb=sent-uptime-.01, offset_ub=received-uptime))+'\n')
                    state.update(board_boot_id=boot, anchors=sequence+1)
                    previous_uptime, next_anchor = uptime, sent+args.anchor_interval
                    sequence += 1
                    sent = None
                    board_reply = b''
                if not state['ready'] and state['raw_ubx_solution'] and state['anchors']:
                    state['ready'] = True
                    print('READY: E316 UBX solution and E200 clock anchor received', flush=True)
        if not state['ready']:
            raise ValueError('capture ended before receiving a UBX solution and an E200 clock anchor')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path, help='new output directory; does not overwrite captures')
    parser.add_argument('--e200', default='root@192.168.3.122', help='SSH destination or configured alias')
    parser.add_argument('--e316', default='root@192.168.2.1', help='SSH destination or configured alias')
    parser.add_argument('--e316-control-path', type=Path, help='reuse an existing authenticated E316 SSH control socket')
    parser.add_argument('--seconds', type=int, default=180)
    parser.add_argument('--anchor-interval', type=float, default=2.0)
    args = parser.parse_args()
    if not 1 <= args.seconds <= 3600 or not .2 <= args.anchor_interval <= 5:
        parser.error('seconds must be 1–3600 and anchor interval must be 0.2–5 seconds')
    try:
        args.directory.mkdir(mode=0o700)
    except OSError as exc:
        parser.exit(1, f'{exc}\n')
    state = dict(schema_version=1, ready=False, outcome='incomplete', e200=args.e200, e316=args.e316)
    try:
        record(args, state)
        state['outcome'] = 'recorded'
    except (OSError, ValueError, KeyboardInterrupt) as exc:
        state['reason'] = str(exc) or 'interrupted'
        print(state['reason'], file=sys.stderr)
    finally:
        state['end_host_s'] = time.monotonic()
        (args.directory/'capture.json').write_text(json.dumps(state, indent=2)+'\n')
    return int(state['outcome'] != 'recorded')


if __name__ == '__main__':
    sys.exit(main())
