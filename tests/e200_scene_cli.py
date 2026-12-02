"""Test the static scenario CLI without opening any UIO device."""
import subprocess
import sys
import tempfile
from pathlib import Path

cli, rinex, scene = map(Path, sys.argv[1:4])
web12 = sys.argv[4:] == ['--web12']
legacy_profile = 'gps-v4-static-1'
profile = 'gps-rf-ab-1' if web12 else legacy_profile
base = scene.read_text().replace(f'profile={legacy_profile}', f'profile={profile}')
with tempfile.TemporaryDirectory() as temp:
    cfg = Path(temp) / 'scenario.conf'

    def validate(text):
        cfg.write_text(text)
        return subprocess.run([cli, 'validate-scene-v4', rinex, cfg], capture_output=True, text=True)

    good = validate(base)
    assert good.returncode == 0, good.stderr
    assert 'channels=8 samples=7718400 prns=16,26,27,3,32,21,8,1' in good.stdout, good.stdout
    for altered, error in (
        (base + 'duration_ms=1\n', 'duplicate'),
        (base.replace('receiver_m=6378137,0,0', 'receiver_m=nan,0,0'), 'receiver_m'),
        (base.replace('channels=8', 'channels=9'), 'channels'),
        (base.replace('navigation_until=2191,100000\n', ''), 'navigation_until'),
        (base.replace(f'profile={profile}', 'profile=bds'), 'profile'),
        (base.replace('prn_mask=0xffffffff', 'prn_mask=0x00008000'), 'requested channels'),
        (base.replace('start=2190,518400', 'start=2191,50000'), 'GPS record'),
    ):
        bad = validate(altered)
        assert bad.returncode != 0 and error in bad.stderr, (altered, bad)

    trace = Path(temp) / 'frames.gps1'
    trace.write_bytes(b'keep existing evidence')
    cfg.write_text(base)
    result = subprocess.run([cli, 'run-scene-v4-trace', rinex, cfg, trace], capture_output=True, text=True)
    assert result.returncode == 1 and 'Cannot create GPS1 trace' in result.stderr, result.stderr
    assert trace.read_bytes() == b'keep existing evidence'

    result = subprocess.run([cli, 'run-scene-v4-nav-trace', rinex, cfg, trace],
                            capture_output=True, text=True)
    assert result.returncode == 1 and 'Cannot create GPS1 trace' in result.stderr, result.stderr
    assert trace.read_bytes() == b'keep existing evidence'
    short = validate(base.replace('duration_ms=1005', 'duration_ms=1'))
    assert short.returncode == 0 and 'samples=7680' in short.stdout, (short.stdout, short.stderr)

    cfg.write_text(base)
    frames = Path(temp) / 'capture.gps1'
    iq = Path(temp) / 'capture.trace'
    result = subprocess.run([cli, 'run-scene-v4-nav-capture', rinex, cfg, frames, iq],
                            capture_output=True, text=True)
    assert result.returncode == 1 and 'requires duration_ms=1' in result.stderr, result.stderr
    assert not frames.exists() and not iq.exists()
    cfg.write_text(base.replace('duration_ms=1005', 'duration_ms=1'))
    result = subprocess.run([cli, 'run-scene-v4-nav-capture', rinex, cfg, trace, iq],
                            capture_output=True, text=True)
    assert result.returncode == 1 and 'Cannot create GPS1 trace' in result.stderr, result.stderr
    assert trace.read_bytes() == b'keep existing evidence' and not iq.exists()

    result = subprocess.run([cli, 'check-nav-profile'], capture_output=True, text=True)
    expected = 'requires a supported GPIO or unified register shell' if web12 else 'requires shell 0x474e0002'
    assert result.returncode == 1 and expected in result.stderr, result
