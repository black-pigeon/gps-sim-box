#!/usr/bin/env python3
"""Populate local source trees at the commits locked for this project."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

FIRMWARE = Path(__file__).resolve().parent.parent


def git(*args):
    subprocess.run(['git', *map(str, args)], check=True)


def revision(directory):
    return subprocess.check_output(
        ['git', '-C', directory, 'rev-parse', 'HEAD'], text=True).strip()


def prepare(name, item, cache):
    destination = FIRMWARE / item['directory']
    expected = item['commit']
    if not destination.exists():
        with tempfile.TemporaryDirectory(prefix=f'.{name}-', dir=FIRMWARE / 'build') as temp:
            checkout = Path(temp) / name
            cached = cache / item['directory'] if cache else None
            if cached and (cached / '.git').exists():
                # Local clone copies/hard-links Git objects, never the working tree.
                git('clone', '--local', '--no-checkout', cached, checkout)
                git('-C', checkout, 'remote', 'set-url', 'origin', item['url'])
            else:
                git('init', checkout)
                git('-C', checkout, 'remote', 'add', 'origin', item['url'])
                git('-C', checkout, 'fetch', '--depth=1', 'origin', expected)
            git('-C', checkout, 'checkout', '--detach', expected)
            if revision(checkout) != expected:
                raise SystemExit(f'{name}: wrong revision checked out')
            checkout.rename(destination)
    if revision(destination) != expected:
        raise SystemExit(f'{name}: checkout HEAD must be {expected}')
    status = subprocess.check_output(
        ['git', '-C', destination, 'status', '--porcelain', '--untracked-files=normal'], text=True)
    if status:
        raise SystemExit(f'{name}: source directory has local changes:\n{status}')
    print(f'{name}: {expected}', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cache', type=Path, help='optional directory of existing Git repositories')
    parser.add_argument('component', nargs='*')
    args = parser.parse_args()
    manifest = json.loads((FIRMWARE / 'sources.lock.json').read_text())
    if manifest['schema'] != 1:
        raise SystemExit('unexpected firmware source lock schema')
    components = manifest['components']
    names = args.component or list(components)
    if set(names) - components.keys():
        parser.error(f'unknown components: {set(names) - components.keys()}')
    (FIRMWARE / 'build').mkdir(exist_ok=True)
    for name in names:
        prepare(name, components[name], args.cache)


if __name__ == '__main__':
    main()
