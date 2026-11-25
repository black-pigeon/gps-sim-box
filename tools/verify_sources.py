#!/usr/bin/env python3
"""Verify project-local imported inputs; never read a reference checkout."""
import argparse
import hashlib
import json
from pathlib import Path


def verify(root, manifest):
    root = Path(root).resolve()
    errors = []
    if manifest.get('schema') != 1 or not isinstance(manifest.get('files'), list):
        return ['unsupported manifest schema']
    seen = set()
    for item in manifest['files']:
        name = item.get('path', '')
        path = root / name
        if not name or Path(name).is_absolute() or '..' in Path(name).parts:
            errors.append(f'unsafe path: {name}')
            continue
        if name in seen:
            errors.append(f'duplicate path: {name}')
        seen.add(name)
        if root not in path.resolve().parents or path.is_symlink():
            errors.append(f'path escapes project or is a symlink: {name}')
        elif not path.is_file():
            errors.append(f'missing: {name}')
        elif hashlib.sha256(path.read_bytes()).hexdigest() != item.get('sha256'):
            errors.append(f'hash mismatch: {name}')
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    try:
        manifest = json.loads((args.root / 'reference/source-manifest.json').read_text())
        errors = verify(args.root, manifest)
    except (OSError, ValueError, TypeError) as exc:
        parser.exit(1, f'source manifest error: {exc}\n')
    if errors:
        parser.exit(1, '\n'.join(errors) + '\n')
    print(f"Verified {len(manifest['files'])} project-local reference files")


if __name__ == '__main__':
    main()
