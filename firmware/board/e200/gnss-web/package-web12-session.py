#!/usr/bin/env python3
"""Upgrade the legacy web12 rootfs and retain its SD boot configuration for rollback."""
import argparse
import gzip
import importlib.util
import json
from pathlib import Path

spec = importlib.util.spec_from_file_location('web12', Path(__file__).with_name('package-web12.py'))
web12 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(web12)

BASE = 'rootfs-gnss-rf-ab-12-web-live-2022-tx30.cpio.gz'
IMAGE = 'rootfs-gnss-rf-ab-12-web-session-tx30.cpio.gz'
RECENT = 'usr/share/e200-gnss-data/brdc3330.26n'
RECENT_HASH = 'fdac191dab7455a59cc1e3030b5e7938ee9606153a88af4bf22f32b9deb8034d'


def package(base, arm, web, nav, out):
    env = (base / 'uEnv.txt').read_bytes()
    marker = f'ramdisk_image={BASE}\n'.encode()
    web12.check(env.count(marker) == 1 and env.count(b'bitstream_image=e200_gnss_rf_ab_12.bit\n') == 1,
                'unexpected base boot configuration')
    original = gzip.decompress((base / BASE).read_bytes())
    records = web12.rootfs._inspect(original, web12.FW, 'lab')
    web12.check(web12.value(original, records[web12.TX_FLOOR]) == b'30000\n', 'unexpected link permit')
    web12.check(web12.digest(web12.value(original, records[web12.NAV_PATH])) == web12.NAV_HASH,
                'unexpected legacy navigation data')
    replacements = {
        'etc/init.d/S60e200-gnss-web': (web / 'S60e200-gnss-web').read_bytes(),
        web12.PREFIX + 'e200-lvds-check': (arm / 'app/e200-lvds-check').read_bytes(),
        web12.PREFIX + 'tx-supervisor': (arm / 'app/ps/e200-web-tx-supervisor').read_bytes(),
        web12.WWW + 'cgi-bin/tx': (arm / 'app/ps/e200-web-tx').read_bytes(),
        web12.WWW + 'index.html': (web / 'index.html').read_bytes(),
    }
    recent = nav.read_bytes()
    web12.check(web12.digest(recent) == RECENT_HASH, 'unexpected recent navigation data')
    additions = {
        web12.WWW + 'tx-session.js': ((web / 'tx.js').read_bytes(), 0o100644),
        web12.WWW + 'cgi-bin/nav': ((arm / 'app/ps/e200-web-nav').read_bytes(), 0o100755),
        RECENT: (recent, 0o100644),
    }
    web12.check(replacements.keys() <= records.keys() and not records.keys() & additions.keys(),
                'unexpected base web paths')
    rewritten = gzip.decompress(web12.rootfs._replace_files(original, records, replacements))
    updated = web12.rootfs._inspect(rewritten, web12.FW, 'lab')
    end = max(entry[2] for entry in updated.values())
    result = bytearray(rewritten[:end])
    ino = max(entry[3][0] for entry in updated.values())
    for name, (data, mode) in additions.items():
        ino += 1
        web12.write_entry(result, ino, name, mode, data)
    result.extend(rewritten[end:])
    archive = web12.rootfs._inspect(result, web12.FW, 'lab')
    web12.check(archive.keys() == records.keys() | additions.keys(), 'unexpected packaged file list')
    for name, (data, mode) in additions.items():
        web12.check(web12.value(result, archive[name]) == data and archive[name][3][1] == mode, name)
    for name, data in replacements.items():
        web12.check(web12.value(result, archive[name]) == data, name)
    for name in records.keys() - replacements.keys():
        web12.check(web12.value(result, archive[name]) == web12.value(original, records[name]) and
                    archive[name][3] == records[name][3], name)
    out.mkdir()
    (out / IMAGE).write_bytes(gzip.compress(result, mtime=0))
    (out / 'uEnv.txt').write_bytes(env.replace(marker, f'ramdisk_image={IMAGE}\n'.encode()))
    (out / 'uEnv.previous').write_bytes(env)
    hashes = {name: web12.digest((out / name).read_bytes()) for name in ('uEnv.txt', IMAGE)}
    (out / 'SHA256SUMS').write_text(''.join(f'{digest}  {name}\n' for name, digest in hashes.items()))
    (out / 'manifest.json').write_text(json.dumps({
        'firmware': web12.FW, 'shell': '0x474e000c', 'rf_autostart': False, 'max_duration_s': None,
        'manual_stop': True, 'nav_upload': 'boot-local GPS RINEX 2.x', 'files': hashes,
        'recent': {'path': '/' + RECENT, 'week': 2447, 'tow': 63000, 'sha256': RECENT_HASH},
    }, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('base', 'arm', 'web', 'nav', 'out'):
        parser.add_argument(name, type=Path)
    package(**vars(parser.parse_args()))
