#!/usr/bin/env python3
"""Capture E316 gpspipe input and E200 TX status GETs with one host clock."""
import argparse
import json
import os
from pathlib import Path
import re
import select
import sys
from threading import Event, Thread
from time import monotonic, monotonic_ns
from urllib.error import URLError
from urllib.request import HTTPRedirectHandler, ProxyHandler, Request, build_opener


NS = 10**9


def extract_window(polls, accepted):
    run_id = accepted.get('run_id')
    if (accepted.get('state') != 'accepted' or not isinstance(run_id, str) or
            not re.fullmatch(r'[0-9a-f]{16}', run_id)):
        raise ValueError('missing successful start receipt')
    starts, ends = [None, None], [None, None]
    previous = 0
    final = None
    for row in polls:
        sent, received = row.get('send_ns'), row.get('receive_ns')
        if type(sent) is not int or type(received) is not int or not previous <= sent <= received:
            raise ValueError('invalid poll timing')
        previous = received
        status = row.get('status')
        if status is None and isinstance(row.get('error'), str):
            continue  # A missed observation does not advance either boundary.
        if not isinstance(status, dict):
            raise ValueError('invalid poll status')
        if status.get('run_id') != run_id:
            if final is not None:
                raise ValueError('run ID changed after first observation; preserve only one run per capture')
            continue
        armed, drained = status.get('armed'), status.get('drained')
        if type(armed) is not bool or type(drained) is not bool or (drained and not armed):
            raise ValueError('invalid ARM/drain flags')
        for flag, bounds in ((armed, starts), (drained, ends)):
            if flag and bounds[1] is None:
                bounds[1] = received
            elif not flag:
                if bounds[1] is not None:
                    raise ValueError('ARM/drain flag regressed')
                bounds[0] = sent
        final = status
    if final is None or final.get('state') != 'done' or final.get('cleanup') != 'confirmed':
        raise ValueError('no confirmed board completion for the accepted run')
    for label, (lower, upper) in (('ARM', starts), ('drain', ends)):
        if lower is None or upper is None:
            raise ValueError(f'{label} transition not observed on both sides')
        if upper - lower > NS:
            raise ValueError(f'{label} time is too uncertain (>1 second)')
    if starts[1] >= ends[0]:
        raise ValueError('ARM and drain bounds overlap')
    return dict(run_id=run_id, runner_status=0, start_min_ns=starts[0], start_max_ns=starts[1],
                end_min_ns=ends[0], end_max_ns=ends[1]), final


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *_args, **_kwargs):
        return None


def poll_status(endpoint, stream, stop):
    opener = build_opener(ProxyHandler({}), NoRedirect())
    request = Request(endpoint, headers={'Cache-Control': 'no-cache'}, method='GET')
    while not stop.is_set():
        sent = monotonic_ns()
        try:
            with opener.open(request, timeout=.35) as response:
                payload = response.read(2049)
            received = monotonic_ns()
            status = json.loads(payload)
            if len(payload) > 2048 or not isinstance(status, dict):
                raise ValueError('invalid status payload')
            body = dict(status=status)
        except (URLError, OSError, ValueError) as exc:
            received = monotonic_ns()
            body = dict(error=str(exc))
        stream.write(json.dumps(dict(send_ns=sent, receive_ns=received, **body)) + '\n')
        stop.wait(max(0, .20 - (monotonic_ns() - sent) / NS))


def receiver(output, arrival, seconds):
    deadline = monotonic() + seconds
    pending = b''
    count = 0
    fd = sys.stdin.fileno()
    while monotonic() < deadline and select.select([fd], [], [], max(0, deadline - monotonic()))[0]:
        data = os.read(fd, 8192)
        host = monotonic_ns()
        if not data:
            break
        *lines, pending = (pending + data).split(b'\n')
        for line in lines:
            count += 1
            output.write(line + b'\n')
            arrival.write(json.dumps(dict(line=count, host_ns=host)) + '\n')
        output.flush()
        if len(pending) > 65536:
            raise ValueError('gpspipe input did not contain a newline within 64 KiB')
    if count == 0:
        raise ValueError('no complete gpspipe lines received')
    return count


def record(args):
    args.directory.mkdir(mode=0o700)
    with (args.directory / 'receiver.jsonl').open('wb') as output, \
            (args.directory / 'arrival.jsonl').open('w', buffering=1) as arrival, \
            (args.directory / 'status-polls.jsonl').open('w', buffering=1) as status:
        stop = Event()
        poller = Thread(target=poll_status, args=(args.origin + '/cgi-bin/tx', status, stop))
        poller.start()
        try:
            count = receiver(output, arrival, args.seconds)
        finally:
            stop.set()
            poller.join()
    print(f'Recorded {count} receiver reports. No start or stop requests sent.')


def finalize(args):
    root = args.directory
    with (root / 'status-polls.jsonl').open() as stream:
        window, final = extract_window((json.loads(line) for line in stream),
                                       json.loads((root / 'accepted.json').read_text()))
    for name in ('window', 'final'):
        if (root / f'{name}.json').exists():
            raise ValueError(f'{name}.json already exists; not overwriting evidence')
    for name, details in (('window', window), ('final', final)):
        with (root / f'{name}.json').open('x') as output:
            json.dump(details, output, indent=2)
            output.write('\n')
    print(f'Extracted ARM/drain bounds for {window["run_id"]}; receiver evidence has not yet been checked.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    collect = commands.add_parser('record', help='read gpspipe -w from stdin and poll E200 over HTTP GET')
    collect.add_argument('directory', type=Path, help='new evidence directory (must not exist)')
    collect.add_argument('--seconds', type=int, default=180, choices=range(1, 301), metavar='1..300')
    collect.add_argument('--origin', default='http://192.168.3.122:8080', help='E200 web origin, no trailing slash')
    assemble = commands.add_parser('finalize', help='extract clock bounds for the saved accepted.json; does not access hardware')
    assemble.add_argument('directory', type=Path)
    args = parser.parse_args()
    try:
        if args.command == 'record':
            if not re.fullmatch(r'http://[A-Za-z0-9.\-]+:[0-9]{1,5}', args.origin):
                raise ValueError('expected an HTTP origin with an explicit port')
            record(args)
        else:
            finalize(args)
    except (OSError, ValueError) as exc:
        parser.exit(1, f'FAIL: {exc}\n')


if __name__ == '__main__':
    main()
