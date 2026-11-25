#!/usr/bin/env python3
"""Run tool probes and save a machine-readable report; never access a board."""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def probe(argv, timeout=60):
    path = shutil.which(argv[0])
    if path is None:
        return {'ok': False, 'command': argv, 'error': 'executable not found'}
    try:
        result = subprocess.run([path, *argv[1:]], capture_output=True,
                                text=True, timeout=timeout, cwd=ROOT)
        return {'ok': result.returncode == 0, 'path': path,
                'command': argv, 'returncode': result.returncode,
                'output': (result.stdout + result.stderr).strip()}
    except (OSError, subprocess.TimeoutExpired) as exc:
        return {'ok': False, 'command': argv, 'error': str(exc)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--matlab', default=os.environ.get('MATLAB', '/opt/Polyspace/R2020b/bin/matlab'))
    parser.add_argument('--output', type=Path, default=ROOT/'artifacts/m0/environment.json')
    parser.add_argument('--full', action='store_true', help='also run MATLAB and Xilinx tool probes')
    args = parser.parse_args()
    commands = {
        'python': ['python3', '--version'], 'cmake': ['cmake', '--version'],
        'cc': ['cc', '--version'], 'iverilog': ['iverilog', '-V'],
        'verilator': ['verilator', '--version'],
    }
    # Always check MATLAB's presence; license/compute checks require --full.
    tools = {name: probe(cmd) for name, cmd in commands.items()}
    tools['matlab'] = {'ok': shutil.which(args.matlab) is not None, 'path': args.matlab,
                       'execution_checked': False}
    if args.full:
        tools['matlab'] = probe([args.matlab, '-batch',
            "assert(license('test','MATLAB')); assert(sin(pi/2)==1); disp(version);"], 90)
        tools['matlab']['execution_checked'] = True
        tools['vivado'] = probe(['/opt/Xilinx/Vivado/2022.2/bin/vivado', '-version'])
        tools['arm_gcc'] = probe([
            '/opt/Xilinx/Vitis/2022.2/gnu/aarch32/lin/gcc-arm-linux-gnueabi/bin/arm-linux-gnueabihf-gcc',
            '--version'])
    report = {'schema': 1, 'date_utc': datetime.now(timezone.utc).isoformat(),
              'root': str(ROOT), 'full': args.full,
              'ok': all(item['ok'] for item in tools.values()), 'tools': tools}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, ensure_ascii=False, indent=2)+'\n')
    for name, result in tools.items():
        print(f"{name}: {'OK' if result['ok'] else 'FAIL'}")
    print(f'Report: {args.output}')
    return 0 if report['ok'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
