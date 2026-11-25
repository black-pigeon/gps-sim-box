#!/usr/bin/env python3
"""Build a local test-only reference and save independently computed GPS vectors."""
import hashlib
import json
from pathlib import Path
import subprocess
from verify_sources import verify

ROOT = Path(__file__).resolve().parents[1]


def main():
    manifest = json.loads((ROOT/'reference/source-manifest.json').read_text())
    errors = verify(ROOT, manifest)
    if errors:
        raise SystemExit('\n'.join(errors))
    target = ROOT/'build/reference'
    target.mkdir(parents=True, exist_ok=True)
    executable = target/'export-gps'
    subprocess.run(['cc','-O2',str(ROOT/'tests/reference/export_gps.c'),'-lm',
                    '-o',str(executable)], check=True)
    fixture = ROOT/'reference/gps-sdr-sim/brdc0010.22n'
    run = subprocess.run([str(executable),str(fixture)], check=True,
                         capture_output=True, text=True)
    data = json.loads(run.stdout)
    data['provenance'] = manifest['origins']['gps-sdr-sim']
    data['fixture_sha256'] = hashlib.sha256(fixture.read_bytes()).hexdigest()
    output = target/'gps-reference.json'
    output.write_text(json.dumps(data, indent=2)+'\n')
    multi = target/'export-multi-nav'
    subprocess.run(['cc', '-std=c11', '-O2',
                    str(ROOT/'tests/reference/export_multi_nav.c'),
                    str(ROOT/'reference/multi-sdr-gps-sim-core/navmsg.c'),
                    '-lm', '-o', str(multi)], check=True)
    run = subprocess.run([str(multi)], check=True, capture_output=True, text=True)
    pages = json.loads(run.stdout)
    pages['provenance'] = manifest['origins']['multi-sdr-gps-sim']
    (target/'multi-nav-reference.json').write_text(json.dumps(pages, indent=2)+'\n')
    print(f"Exported {len(data['ca'])} full C/A periods, {len(data['states'])} satellite states, "
          f"{len(data['lnav_words'])} LNAV words and {len(data['ephemeris_payloads'])} "
          f"ephemeris layouts, {len(data['page_subframes'])} SF4/5 chains: {output}")
    print(f"Exported {len(pages['almanacs'])} multi-SDR almanacs and 3 UTC/health pages: "
          f"{target/'multi-nav-reference.json'}")


if __name__ == '__main__':
    main()
