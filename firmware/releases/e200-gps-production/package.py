#!/usr/bin/env python3
"""Assemble the E200 production boot files in a new local directory."""
import argparse
import gzip
from hashlib import sha256
import json
from pathlib import Path
import stat
import subprocess
import sys

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parents[1]
sys.path.insert(0, str(FIRMWARE / 'scripts'))
import e200_rootfs as rootfs

ID = 'e200-gps-production'
BOOT_INPUTS = {
    'BOOT.BIN': '6f6d0a4fb4ecf9e96f733771bc87eed5d409bc8c0b1f91478fcd8b32ba4fe1ce',
    'zImage': '453dcaeb8c397b1b7ad4482008762e17ce55165aab3fe768093d5d5229b7bc6d',
    'devicetree.dtb': '1dc78e38e598e09fccf8bb573e4bc32a4845150b2744a8d1c00ca2617b30241d',
    'uEnv.txt': 'e67eaca50b96b4770124a6f849ade8f13d6d83ad6e65aa5ba04364938963f73f',
}
BASE_HASH = '38fd1495f23d2cc61348a89a2e62bfed87023fe398ab847c440ba65c43259064'


def read_pinned(path, expected):
    data = path.read_bytes()
    if sha256(data).hexdigest() != expected:
        raise ValueError(f'unexpected input digest: {path}')
    return data


def read_arm(path):
    data = path.read_bytes()
    if data[:6] != b'\x7fELF\x01\x01' or data[18:20] != b'\x28\x00':
        raise ValueError(f'expected an ARM executable: {path}')
    return data


def pack_rootfs(base, arm):
    raw = gzip.decompress(read_pinned(base, BASE_HASH))
    entries = {name: entry for name, *entry in rootfs._entries(raw)}
    web = 'usr/lib/e200-gnss-web/'
    www = 'usr/share/e200-gnss-web/'
    source = FIRMWARE / 'board/e200/gnss-web/production'
    ps = read_arm(arm / 'app/ps/gnss-ps')
    radio = read_arm(arm / 'app/e200-lvds-check')
    replacements = {
        'usr/bin/gnss-ps': ps,
        web + 'gnss-ps-diag': ps,
        web + 'e200-lvds-check': radio,
        web + 'tx-runner': (source / 'tx-runner').read_bytes(),
        web + 'tx-supervisor': read_arm(arm / 'app/ps/e200-web-tx-supervisor'),
        'etc/init.d/S60e200-gnss-web': (source / 'S60e200-gnss-web').read_bytes(),
        www + 'cgi-bin/tx': read_arm(arm / 'app/ps/e200-web-tx'),
        www + 'cgi-bin/nav': read_arm(arm / 'app/ps/e200-web-nav'),
        www + 'index.html': (source / 'index.html').read_bytes(),
        'usr/lib/e200-rf-ab/gnss-ps-diag': ps,
        'usr/lib/e200-rf-ab/e200-lvds-check': radio,
        'usr/lib/e200-rf-ab/board-rf-stage.sh': b'#!/bin/sh\necho "Use the E200 GPS Web service" >&2\nexit 2\n',
    }
    for name in replacements:
        fields = entries[name][3]
        if not stat.S_ISREG(fields[1]) or fields[4] != 1:
            raise ValueError(f'unexpected base filesystem entry: {name}')
    updated = gzip.decompress(rootfs._replace_files(raw, entries, replacements))
    revised = {name: entry for name, *entry in rootfs._entries(updated)}
    ending = max(e[2] for e in revised.values())
    ino = max(e[3][0] for e in revised.values()) + 1
    added = {web + 'clock-service': (stat.S_IFREG | 0o755, read_arm(arm / 'app/ps/e200-web-clock-service')),
             www + 'leaflet': (stat.S_IFDIR | 0o755, b''),
             www + 'leaflet/images': (stat.S_IFDIR | 0o755, b'')}
    assets = ('tx.js', 'scene-map.js', 'leaflet/LICENSE', 'leaflet/leaflet.js', 'leaflet/leaflet.css',
              'leaflet/images/layers.png', 'leaflet/images/layers-2x.png', 'leaflet/images/marker-icon.png',
              'leaflet/images/marker-icon-2x.png', 'leaflet/images/marker-shadow.png')
    added.update({www + path: (stat.S_IFREG | 0o644, (source / path).read_bytes()) for path in assets})
    if added.keys() & entries.keys():
        raise ValueError('production paths unexpectedly present in base image')
    payload = bytearray()
    added_metadata = {}
    for offset, (name, (mode, contents)) in enumerate(added.items()):
        new_name = name.encode() + b'\0'
        fields = [ino + offset, mode, 0, 0, 2 if stat.S_ISDIR(mode) else 1, 0, len(contents),
                  0, 0, 0, 0, len(new_name), 0]
        header = b'070701' + b''.join(f'{i:08x}'.encode() for i in fields) + new_name
        payload.extend(header + bytes(-len(header) % 4) + contents + bytes(-len(contents) % 4))
        added_metadata[name] = fields
    revised_data = updated[:ending] + payload + updated[ending:]
    final = {name: entry for name, *entry in rootfs._entries(revised_data)}
    if final.keys() != entries.keys() | added.keys():
        raise ValueError('unexpected final filesystem paths')
    for name, (_, offset, _, metadata) in final.items():
        contents = revised_data[offset:offset + metadata[6]]
        if name in added:
            valid = metadata == added_metadata[name] and contents == added[name][1]
        else:
            _, old_offset, _, old_metadata = entries[name]
            expected = replacements.get(name, raw[old_offset:old_offset + old_metadata[6]])
            valid = (contents == expected and metadata[:6] == old_metadata[:6] and metadata[7:] == old_metadata[7:])
        if not valid:
            raise ValueError(f'filesystem verification failed: {name}')
    return gzip.compress(revised_data, mtime=0)


def package(boot, base, arm, bitstream, out):
    files = {name: read_pinned(boot / name, digest) for name, digest in BOOT_INPUTS.items()}
    bit = bitstream.read_bytes()
    if not bit.startswith(b'\x00\x09\x0f\xf0') or b'\xaa\x99\x55\x66' not in bit[:512]:
        raise ValueError('expected a Vivado .bit file')
    files['e200_gnss.bit'] = bit
    files['rootfs.cpio.gz'] = pack_rootfs(base, arm)
    files['uEnv.txt'] = files['uEnv.txt'].replace(b'firmware_id=e200-gnss-rf-ab-12\n', f'firmware_id={ID}\n'.encode(), 1)
    out.mkdir(parents=True)
    for name, contents in files.items():
        (out / name).write_bytes(contents)
    dtb = out / 'devicetree.dtb'
    overlay = out / 'unified-regs.dtbo'
    subprocess.run(['dtc', '-@', '-I', 'dts', '-O', 'dtb', '-o', overlay,
                    HERE.parent / 'e200-unified-regs/board.dtso'], check=True)
    subprocess.run(['fdtoverlay', '-i', dtb, '-o', out / 'merged.dtb', overlay], check=True)
    (out / 'merged.dtb').replace(dtb)
    overlay.unlink()
    for addr in ('43c10000', '43c20000', '43c30000'):
        status = subprocess.check_output(['fdtget', dtb, f'/amba_pl/gpio@{addr}', 'status'], text=True)
        if status.strip() != 'disabled':
            raise ValueError(f'legacy GPIO at {addr} is not disabled')
    reg = subprocess.check_output(['fdtget', '-tx', dtb, '/amba_pl/gnss-regs@43c10000', 'reg'], text=True)
    name = subprocess.check_output(['fdtget', dtb, '/amba_pl/gnss-regs@43c10000', 'linux,uio-name'], text=True)
    if reg.split() != ['43c10000', '10000'] or name.strip() != 'e200-gnss-regs':
        raise ValueError('unexpected unified UIO mapping')
    hashes = {name: sha256((out / name).read_bytes()).hexdigest() for name in sorted(files)}
    manifest = {'firmware': ID, 'shell': '0x474e010c', 'clock_control': True,
                'rf_autostart': False, 'sample_rate_hz': 61440000, 'bandwidth_hz': 36000000,
                'files': hashes}
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    hashes['manifest.json'] = sha256((out / 'manifest.json').read_bytes()).hexdigest()
    (out / 'SHA256SUMS').write_text(''.join(f'{digest}  {name}\n' for name, digest in hashes.items()))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ('boot', 'base', 'arm', 'bitstream', 'out'):
        parser.add_argument(argument, type=Path)
    args = parser.parse_args()
    package(args.boot, args.base, args.arm, args.bitstream, args.out)
