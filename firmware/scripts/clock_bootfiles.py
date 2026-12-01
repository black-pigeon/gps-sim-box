#!/usr/bin/env python3
"""Assemble boot files for the existing E200 lab SD layout with a new PL image."""
import argparse
import os
from pathlib import Path
import shutil
import tempfile

from package_sd import BOOT_NAMES, sha256, verify


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('base', type=Path)
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    manifest = verify(args.base)
    if manifest.get('network', {}).get('address') != '192.168.3.122':
        parser.error('Expected E200 lab base for 192.168.3.122')
    if 'All user specified timing constraints are met.' not in (args.build / 'timing.rpt').read_text():
        parser.error('Candidate timing did not pass')
    bit = args.build / 'e200_gnss.bit'
    if f'{sha256(bit)}  e200_gnss.bit' not in (args.build / 'SHA256SUMS').read_text().splitlines():
        parser.error('Candidate bitstream checksum mismatch')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if args.output.exists():
        parser.error('Choose a new output directory')
    with tempfile.TemporaryDirectory(prefix='.e200-clock-', dir=args.output.parent) as tmp:
        stage = Path(tmp) / 'boot'
        stage.mkdir(mode=0o700)
        names = (*BOOT_NAMES, 'known_hosts')
        for name in names:
            source = bit if name == 'e200_gnss.bit' else args.base / name
            shutil.copyfile(source, stage / name)
            (stage / name).chmod(0o600)
        checksums = stage / 'SHA256SUMS'
        checksums.write_text(''.join(f'{sha256(stage / name)}  {name}\n' for name in names))
        checksums.chmod(0o600)
        os.rename(stage, args.output)
    print(f'Wrote {args.output}')


if __name__ == '__main__':
    main()
