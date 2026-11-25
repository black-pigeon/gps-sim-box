#!/usr/bin/env python3
"""Export independent GPS references and production PS results for comparison."""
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
    # This adapter exercises production software, not the independent oracle.
    # MATLAB compares its pages and readback with separate model encoders.
    production = target/'export-ps-navigation'
    sources = sorted((ROOT/'app/gnss').glob('*.c'))
    subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I'+str(ROOT/'app/gnss/include'),
                    str(ROOT/'tests/reference/export_ps_navigation.c'),
                    *map(str, sources), '-lm', '-o', str(production)], check=True)
    sem = ROOT/'reference/multi-sdr-gps-sim-core/sample_almanac.al3'
    run = subprocess.run([str(production), str(sem)], check=True, capture_output=True, text=True)
    ps = json.loads(run.stdout)
    ps['production_source'] = {
        'upstream': manifest['origins']['multi-sdr-gps-sim'],
        # MATLAB jsondecode rewrites non-identifier object keys. Keep paths as
        # values so the final MATLAB report preserves exact source identities.
        'files': [{'path': str(p.relative_to(ROOT)),
                   'sha256': hashlib.sha256(p.read_bytes()).hexdigest()}
                  for p in sorted((ROOT/'app/gnss').rglob('*')) if p.is_file()],
    }
    ps['sem_fixture_sha256'] = hashlib.sha256(sem.read_bytes()).hexdigest()
    (target/'ps-navigation.json').write_text(json.dumps(ps, indent=2)+'\n')
    lnav = target/'export-ps-lnav'
    subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I'+str(ROOT/'app/gnss/include'), str(ROOT/'tests/reference/export_ps_lnav.c'),
                    *map(str, sources), '-lm', '-o', str(lnav)], check=True)
    run = subprocess.run([str(lnav)], check=True, capture_output=True, text=True)
    (target/'ps-lnav.json').write_text(json.dumps(json.loads(run.stdout), indent=2)+'\n')
    orbit = target/'export-ps-orbit'
    subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I'+str(ROOT/'app/gnss/include'), str(ROOT/'tests/reference/export_ps_orbit.c'),
                    *map(str, sources), '-lm', '-o', str(orbit)], check=True)
    run = subprocess.run([str(orbit), str(fixture)], check=True, capture_output=True, text=True)
    (target/'ps-orbit.json').write_text(json.dumps(json.loads(run.stdout), indent=2)+'\n')
    scene = target/'export-ps-scene'
    subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I'+str(ROOT/'app/gnss/include'), str(ROOT/'tests/reference/export_ps_scene.c'),
                    *map(str, sources), '-lm', '-o', str(scene)], check=True)
    run = subprocess.run([str(scene), str(fixture)], check=True, capture_output=True, text=True)
    (target/'ps-scene.json').write_text(json.dumps(json.loads(run.stdout), indent=2)+'\n')
    print(f"Exported {len(data['ca'])} full C/A periods, {len(data['states'])} satellite states, "
          f"{len(data['lnav_words'])} LNAV words and {len(data['ephemeris_payloads'])} "
          f"ephemeris layouts, {len(data['page_subframes'])} SF4/5 chains: {output}")
    print(f"Exported {len(pages['almanacs'])} multi-SDR almanacs and 3 UTC/health pages: "
          f"{target/'multi-nav-reference.json'}")
    print(f"Exported {len(ps['datasets'])} production PS datasets: {target/'ps-navigation.json'}")


if __name__ == '__main__':
    main()
