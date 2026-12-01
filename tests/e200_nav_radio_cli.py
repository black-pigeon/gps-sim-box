"""Navigation radio preflight must fail before AD9361 initialization.

Removing termination, scene-duration, output-preservation or PL-profile guards
must make these real CLI checks fail; no RF/MMIO mocks are used.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

binary, rinex, config = map(lambda s: Path(s).resolve(), sys.argv[1:])
env = dict(os.environ)
env.pop("E200_LVDS_TX_TERMINATED", None)
env.pop("E200_NAV_RF_CONDUCTED", None)
env.pop("E200_NAV_RF_SHIELDED", None)
env.pop("E200_NAV_RF_ATTEN_MDB", None)
env.pop("E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB", None)
env.pop("E200_NAV_TX_BW_HZ", None)
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    short = root / "short.conf"
    short.write_text(config.read_text().replace("duration_ms=1005", "duration_ms=1"))
    frames, iq = root / "frames.gps1", root / "iq.trace"

    def rejected(scene, message, source=rinex):
        result = subprocess.run([str(binary), "--nav-iq", str(source), str(scene),
                                 str(frames), str(iq)], env=env, text=True,
                                capture_output=True, timeout=5)
        assert result.returncode == 2, result
        assert message in result.stderr, result
        assert "Init E200 AD9361" not in result.stdout, result

    rejected(short, "E200_LVDS_TX_TERMINATED=yes")
    assert not frames.exists() and not iq.exists()
    env["E200_LVDS_TX_TERMINATED"] = "yes"
    rejected(short, "navigation scene", root / "missing.rnx")
    rejected(config, "duration_ms=1")
    frames.write_bytes(b"existing GPS1 evidence")
    rejected(short, "output must not exist")
    assert frames.read_bytes() == b"existing GPS1 evidence" and not iq.exists()
    frames.unlink()
    iq.symlink_to(root / "missing-target")
    rejected(short, "output must not exist")
    assert iq.is_symlink() and not iq.resolve().exists() and not frames.exists()
    iq.unlink()
    # A host has no E200 shell GPIO; refuse before RF setup or output creation.
    rejected(short, "requires shell 0x474e0002")
    assert not frames.exists() and not iq.exists()
    long = root / "long.conf"
    long.write_text(config.read_text().replace("duration_ms=1005", "duration_ms=60001"))
    env.pop("E200_LVDS_TX_TERMINATED", None)

    def rf_rejected(scene, message):
        result = subprocess.run([str(binary), "--nav-rf", str(rinex), str(scene), str(frames)],
                                env=env, capture_output=True, text=True, timeout=5)
        assert result.returncode == 2 and message in result.stderr, result
        assert "Init E200 AD9361" not in result.stdout, result

    rf_rejected(config, "E200_LVDS_TX_TERMINATED=yes")
    env["E200_LVDS_TX_TERMINATED"] = "yes"
    rf_rejected(long, "60000")
    frames.write_bytes(b"keep RF run evidence")
    rf_rejected(config, "output must not exist")
    assert frames.read_bytes() == b"keep RF run evidence"
    frames.unlink()
    rf_rejected(config, "requires shell 0x474e0002")
    assert not frames.exists()
    env["E200_NAV_RF_CONDUCTED"] = "yes"
    rf_rejected(config, "Conflicting TX paths")
    env.pop("E200_LVDS_TX_TERMINATED")
    rf_rejected(long, "60000")
    rf_rejected(config, "requires shell 0x474e0002")
    frames.write_bytes(b"keep RF run evidence")
    for attenuation, floor, message in (
        ("0", "0", "output must not exist"),
        ("60000", "60000", "output must not exist"),
        ("71750", "60000", "output must not exist"),
        ("78000", "60000", "output must not exist"),
        ("89750", "60000", "output must not exist"),
        ("60000", "", "calibrated minimum"),
        ("59750", "60000", "calibrated minimum"),
        ("60000", "60001", "calibrated minimum"),
        ("60000", "0; false", "calibrated minimum"),
        ("60001", "60000", "TX1 attenuation override"),
        ("90000", "60000", "TX1 attenuation override"),
        ("060000", "60000", "TX1 attenuation override"),
        ("-250", "0", "TX1 attenuation override"),
    ):
        env.update(E200_NAV_RF_ATTEN_MDB=attenuation, E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB=floor)
        rf_rejected(config, message)
    assert frames.read_bytes() == b"keep RF run evidence"
    frames.unlink()
    env.pop("E200_NAV_RF_ATTEN_MDB")
    env.pop("E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB")
    rejected(short, "E200_LVDS_TX_TERMINATED=yes")
    assert not frames.exists() and not iq.exists()
    env["E200_NAV_RF_SHIELDED"] = "yes"
    rf_rejected(config, "Conflicting TX paths")
    env.pop("E200_NAV_RF_CONDUCTED")
    rf_rejected(config, "requires shell 0x474e0002")
    env["E200_NAV_RF_ATTEN_MDB"] = "60000"
    rf_rejected(config, "TX1 attenuation override")
    env.pop("E200_NAV_RF_ATTEN_MDB")
    rejected(short, "E200_LVDS_TX_TERMINATED=yes")
    env["E200_NAV_TX_BW_HZ"] = "55000000"
    rf_rejected(config, "TX bandwidth override")
    env["E200_NAV_TX_BW_HZ"] = "56000000"
    rf_rejected(config, "TX bandwidth override requires resident")
    env["E200_NAV_CLOCK_RESIDENT"] = "yes"
    rf_rejected(config, "requires shell 0x474e0002")
    assert not frames.exists()
print("PASS: navigation preflight rejects unsafe/mismatched input without RF or evidence writes")
