#!/usr/bin/env python3
"""Add the validated 12-lane web overlay without replacing the FPGA image."""
import argparse
import gzip
from hashlib import sha256
import json
from pathlib import Path
import stat
import sys
import tarfile

REPO = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(REPO / 'firmware/scripts'))
import e200_rootfs as rootfs

FW = 'e200-gnss-rf-ab-12-web'
OLD = 'e200-gnss-rf-ab-12'
PREFIX = 'usr/lib/e200-gnss-web/'
WWW = 'usr/share/e200-gnss-web/'
TX_FLOOR = 'etc/e200-gnss-web12-shielded-floor.conf'
NAV_PATH = 'usr/share/e200-gnss-data/brdc0010.22n'
NAV_HASH = '7db04513dd2d0e13c0ee20cb4eaa8f71e5a28ab58b65c9b5b789f86eeab436cd'


def digest(data):
    return sha256(data).hexdigest()


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def value(buf, entry):
    _, pos, _, fields = entry
    return buf[pos:pos+fields[6]]


def write_entry(output, ino, name, mode, data):
    name = name.encode() + b'\0'
    fields = (ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name), 0)
    head = b'070701' + b''.join(f'{v:08x}'.encode() for v in fields) + name
    output.extend(head + bytes(-len(head) % 4) + data + bytes(-len(data) % 4))


def package(current, previous, stage, arm, nav, out, enable_tx_30db=False):
    env = (current.parent / 'uEnv.txt').read_bytes()
    check(env.count(f'firmware_id={OLD}\n'.encode()) == 1, 'unexpected SD environment')
    check(env.count(f'ramdisk_image={current.name}\n'.encode()) == 1, 'unexpected SD rootfs')
    with tarfile.open(previous) as tar:
        prior_name = next(m.name for m in tar if 'rootfs-gnss-web-' in m.name and m.name.endswith('.cpio.gz'))
        old = gzip.decompress(tar.extractfile(prior_name).read())
    orig = gzip.decompress(current.read_bytes())
    records = rootfs._inspect(orig, OLD, 'lab')
    prior = {key: rest for key, *rest in rootfs._entries(old)}
    assets = {
        'etc/init.d/S60e200-gnss-web': (stage / 'S60e200-gnss-web').read_bytes(),
        PREFIX+'tx-runner': (stage / 'tx-runner').read_bytes(),
        PREFIX+'e200-lvds-check': (arm / 'app/e200-lvds-check').read_bytes(),
        PREFIX+'tx-supervisor': (arm / 'app/ps/e200-web-tx-supervisor').read_bytes(),
        WWW+'cgi-bin/tx': (arm / 'app/ps/e200-web-tx').read_bytes(),
        WWW+'index.html': (stage / 'index.html').read_bytes(),
        WWW+'tx-live.js': (stage / 'tx.js').read_bytes(),
    }
    extras = {}
    for n in (PREFIX.rstrip('/'), WWW.rstrip('/'), WWW+'cgi-bin'):
        extras[n] = (b'', stat.S_IFDIR | 0o755)
    for n in (PREFIX+'httpd', PREFIX+'board-id', WWW+'cgi-bin/digital', WWW+'coastline.svg'):
        extras[n] = (value(old, prior[n]), prior[n][3][1])
    for name in ('gnss-ps-diag', 'spidev.ko', 'ad9361-tx-bench.dtbo', 'gnss-nav-tx.dtbo'):
        entry = records['usr/lib/e200-rf-ab/'+name]
        extras[PREFIX+name] = (value(orig, entry), 0o100750 if name=='gnss-ps-diag' else 0o100644)
    for name, data in assets.items():
        extras[name] = (data, 0o100644 if name.endswith(('.html','.js')) else 0o100755)
    if enable_tx_30db:
        extras[TX_FLOOR] = (b'30000\n', stat.S_IFREG | 0o644)
    nav_data = nav.read_bytes()
    check(digest(nav_data) == NAV_HASH, 'unexpected historical broadcast data')
    check(value(orig, records[NAV_PATH]) == nav_data, 'base rootfs historical broadcast data differs')
    # Preserve the original CLI but block it after a web cleanup failure.
    cli = 'usr/lib/e200-rf-ab/board-rf-stage.sh'
    data = value(orig, records[cli])
    anchor = b'flock -n 7\n'
    check(data.count(anchor) == 1, 'unexpected CLI lock')
    data = data.replace(anchor, anchor + b'[ ! -e /run/e200-gnss-tx/cleanup-required ]\n')
    marker = b"^firmware=e200-gnss-rf-ab-(10|12)$"
    check(data.count(marker) == 1, 'unexpected CLI release check')
    data = data.replace(marker, b"^firmware=e200-gnss-rf-ab-(10|12|12-web)$")
    launcher = 'usr/bin/e200-rf-ab'
    launch = value(orig, records[launcher])
    marker = b'firmware=e200-gnss-rf-ab-12:*|'
    check(launch.count(marker) == 1, 'unexpected CLI launcher release check')
    launch = launch.replace(marker, marker + b'firmware=e200-gnss-rf-ab-12-web:*|')
    replacements = {rootfs.RELEASE: rootfs._release(FW, 'lab'), cli: data, launcher: launch}
    check(not records.keys() & extras.keys(), 'web records already present')
    output = bytearray()
    for name, (start, _, end, fields) in records.items():
        if name in replacements:
            write_entry(output, fields[0], name, fields[1], replacements[name])
        else:
            output.extend(orig[start:end])
    ino = max(e[3][0] for e in records.values())
    for name, (data, mode) in extras.items():
        ino += 1
        write_entry(output, ino, name, mode, data)
    output.extend(orig[max(e[2] for e in records.values()):])
    result = rootfs._inspect(output, FW, 'lab')
    check(result.keys() == records.keys() | extras.keys(), 'incorrect newc file list')
    permits = {name for name in result if name.endswith(('link.conf', 'shielded-floor.conf'))}
    check(permits == ({TX_FLOOR} if enable_tx_30db else set()), 'unexpected TX permission')
    if enable_tx_30db:
        check(result[TX_FLOOR][3][2:4] == [0, 0], 'unexpected TX permission owner')
    for n, (data, mode) in extras.items():
        check(value(output, result[n]) == data and result[n][3][1] == mode, n)
    for n in records.keys() - replacements.keys():
        check(value(output, result[n]) == value(orig, records[n]) and result[n][3] == records[n][3], n)
    out.mkdir()
    ram_name = 'rootfs-gnss-rf-ab-12-web-live-2022-tx30.cpio.gz' if enable_tx_30db else 'rootfs-gnss-rf-ab-12-web-live-2022.cpio.gz'
    (out / ram_name).write_bytes(gzip.compress(output, mtime=0))
    (out / 'uEnv.txt').write_bytes(env.replace(f'firmware_id={OLD}\n'.encode(), f'firmware_id={FW}\n'.encode()).replace(
        f'ramdisk_image={current.name}\n'.encode(), f'ramdisk_image={ram_name}\n'.encode()))
    (out / 'uEnv.previous').write_bytes(env)
    hashes = {n: digest((out/n).read_bytes()) for n in ('uEnv.txt', ram_name)}
    (out / 'SHA256SUMS').write_text(''.join(f'{h}  {n}\n' for n,h in hashes.items()))
    (out / 'manifest.json').write_text(json.dumps({'firmware':FW, 'shell':'0x474e000c', 'rf_autostart':False,
        'web_autostart':True, 'max_duration_s':300, 'live_attenuation':True, 'min_attenuation_mdb':30000 if enable_tx_30db else None, 'gps_week':2190, 'gps_tow':519240, 'nav_path':'/'+NAV_PATH, 'nav_sha256':NAV_HASH, 'files':hashes},indent=2)+'\n')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ('current', 'previous', 'stage', 'arm', 'nav', 'out'):
        p.add_argument(arg, type=Path)
    p.add_argument('--enable-tx-30db', action='store_true',
                   help='persist the 30 dB shielded bench permit in the boot rootfs')
    package(**vars(p.parse_args()))


if __name__ == '__main__':
    main()
