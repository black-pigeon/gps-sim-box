#!/usr/bin/env python3
"""Prepare candidate userspace and DTB; do not install or change boot selection."""
import argparse
import gzip
from hashlib import sha256
from pathlib import Path
import stat
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / 'scripts'))
import e200_rootfs as rootfs

BASE_HASH = '38fd1495f23d2cc61348a89a2e62bfed87023fe398ab847c440ba65c43259064'
DTB_HASH = '1dc78e38e598e09fccf8bb573e4bc32a4845150b2744a8d1c00ca2617b30241d'


def check(condition, message):
    if not condition:
        raise ValueError(message)


def read_pinned(path, digest):
    data = path.read_bytes()
    check(sha256(data).hexdigest() == digest, f'wrong baseline: {path}')
    return data


def make(base, dtb, arm, source, out):
    archive = gzip.decompress(read_pinned(base, BASE_HASH))
    read_pinned(dtb, DTB_HASH)
    entries = {name: (start, at, end, fields) for name, start, at, end, fields in rootfs._entries(archive)}
    ps = (arm / 'app/ps/gnss-ps').read_bytes()
    radio = (arm / 'app/e200-lvds-check').read_bytes()
    supervisor = (arm / 'app/ps/e200-web-tx-supervisor').read_bytes()
    cgi = (arm / 'app/ps/e200-web-tx').read_bytes()
    for elf in (ps, radio, supervisor, cgi):
        check(elf[:6] == b'\x7fELF\x01\x01' and int.from_bytes(elf[18:20], 'little') == 40,
              'expected a 32-bit little-endian ARM executable')
    web = 'usr/lib/e200-gnss-web/'
    www = 'usr/share/e200-gnss-web/'
    web_src = source / 'firmware/board/e200/gnss-web'
    executables = {
        'usr/bin/gnss-ps': ps,
        web + 'gnss-ps-diag': ps,
        web + 'e200-lvds-check': radio,
        web + 'tx-runner': (web_src / 'tx-runner').read_bytes(),
        web + 'tx-supervisor': supervisor,
        www + 'cgi-bin/tx': cgi,
        'etc/init.d/S60e200-gnss-web': (web_src / 'S60e200-gnss-web').read_bytes(),
        'usr/lib/e200-rf-ab/gnss-ps-diag': ps,
        'usr/lib/e200-rf-ab/e200-lvds-check': radio,
        # The inherited stand-alone bench script uses removed GPIO windows
        # and loads the old navigation overlay. Keep it on the GPIO image.
        'usr/lib/e200-rf-ab/board-rf-stage.sh': (
            b'#!/bin/sh\n'
            b"echo 'Legacy GPIO bench runner; use the unified Web12 navigation service' >&2\n"
            b'exit 2\n'),
    }
    assets = {www + 'index.html': (web_src / 'index.html').read_bytes(),
              www + 'tx-session.js': (web_src / 'tx.js').read_bytes()}
    check(b'id="tx-board-summary"' in assets[www + 'index.html'] and
          b'tx-board-summary' in assets[www + 'tx-session.js'] and b'"dac_busy"' in supervisor,
          'apply web-status.patch and rebuild both Web12 executables')
    replacements = {**executables, **assets}
    for name in replacements:
        fields = entries[name][3]
        check(stat.S_ISREG(fields[1]) and fields[4] == 1 and
              bool(fields[1] & 0o111) == (name in executables), f'unexpected file metadata: {name}')
    rebuilt = rootfs._replace_files(archive, entries, replacements)
    raw = gzip.decompress(rebuilt)
    revised = {n: (at, f) for n, _, at, _, f in rootfs._entries(raw)}
    check(revised.keys() == entries.keys(), 'candidate changed the archive file list')
    for name, (_, offset, _, fields) in entries.items():
        at, actual = revised[name]
        expect = replacements.get(name, archive[offset:offset + fields[6]])
        check(raw[at:at + actual[6]] == expect, f'bad candidate payload for {name}')
        check(actual[:6] == fields[:6] and actual[7:] == fields[7:], f'changed metadata: {name}')
    out.mkdir(parents=True)
    overlay = out / 'unified-regs.dtbo'
    merged = out / 'devicetree-unified.dtb'
    subprocess.run(['dtc', '-@', '-I', 'dts', '-O', 'dtb', '-o', overlay, HERE / 'board.dtso'], check=True)
    subprocess.run(['fdtoverlay', '-i', dtb, '-o', merged, overlay], check=True)
    for addr in ('43c10000', '43c20000', '43c30000'):
        status = subprocess.check_output(['fdtget', merged, f'/amba_pl/gpio@{addr}', 'status'], text=True)
        check(status.strip() == 'disabled', f'legacy GPIO enabled: {addr}')
    node = '/amba_pl/gnss-regs@43c10000'
    reg = subprocess.check_output(['fdtget', '-t', 'x', merged, node, 'reg'], text=True).split()
    name = subprocess.check_output(['fdtget', merged, node, 'linux,uio-name'], text=True).strip()
    check(reg == ['43c10000', '10000'] and name == 'e200-gnss-regs', 'incorrect unified UIO node')
    image = out / 'rootfs-e200-unified-regs.cpio.gz'
    image.write_bytes(rebuilt)
    (out / 'SHA256SUMS').write_text(''.join(
        f'{sha256(file.read_bytes()).hexdigest()}  {file.name}\n' for file in (image, merged, overlay)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ('base', 'dtb', 'arm', 'source', 'out'):
        parser.add_argument(argument, type=Path)
    make(**vars(parser.parse_args()))
