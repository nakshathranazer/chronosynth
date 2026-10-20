#!/usr/bin/env python3
"""Tests for tools/validate_fpga.py."""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

# tools/validate_fpga.py sits at <repo_root>/tools/
ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "tools" / "validate_fpga.py"
assert SCRIPT.is_file(), f"validator not found at {SCRIPT}"


def run(report, *extra):
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
        json.dump(report, f)
        path = Path(f.name)
    try:
        proc = subprocess.run(
            [sys.executable, str(SCRIPT), str(path), *extra],
            capture_output=True, text=True)
        return proc.returncode, proc.stdout, proc.stderr
    finally:
        path.unlink()


def test_pass():
    rc, out, err = run({
        "config":  {"min_freq_mhz": 20.0, "max_lut_count": 100},
        "metrics": {"max_freq_mhz": 30.0, "pnr_lut_count": 50},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": True,
    })
    assert rc == 0, f"expected 0, got {rc}: {err}"
    assert "max_freq_mhz 30.000" in out
    assert "lut_count 50" in out


def test_freq_fail():
    rc, _, err = run({
        "metrics": {"max_freq_mhz": 25.0, "pnr_lut_count": 50},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": True,
    }, "--min-freq-mhz", "100")
    assert rc == 1
    assert "max_freq_mhz 25.000 < threshold 100.000" in err


def test_lut_fail():
    rc, _, err = run({
        "metrics": {"max_freq_mhz": 50.0, "pnr_lut_count": 50},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": True,
    }, "--max-lut", "10")
    assert rc == 1
    assert "lut_count 50 > threshold 10" in err


def test_legacy_flag_names():
    """The deleted scripts/run_fpga_toolchain.sh used --min-freq / --max-luts."""
    rc, _, _ = run({
        "metrics": {"max_freq_mhz": 50.0, "pnr_lut_count": 50},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": True,
    }, "--min-freq", "20", "--max-luts", "200")
    assert rc == 0


def test_cli_overrides_config():
    rc, _, _ = run({
        "config":  {"min_freq_mhz": 1000.0, "max_lut_count": 1},
        "metrics": {"max_freq_mhz": 50.0, "pnr_lut_count": 50},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": True,
    }, "--min-freq-mhz", "20", "--max-lut", "200")
    assert rc == 0


def test_yosys_fallback():
    rc, _, _ = run({
        "metrics": {"max_freq_mhz": 50.0,
                    "yosys_lut_count": 50, "pnr_lut_count": 0},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": False,
    }, "--max-lut", "100")
    assert rc == 0


def test_fully_verified_required():
    rc, _, err = run({
        "metrics": {"max_freq_mhz": 50.0, "pnr_lut_count": 50},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": False,
    }, "--require-fully-verified")
    assert rc == 1
    assert "fully_verified" in err


def test_missing_freq():
    rc, _, err = run({
        "metrics": {"max_freq_mhz": 0.0, "pnr_lut_count": 50},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": False,
    }, "--min-freq-mhz", "20")
    assert rc == 1
    assert "not produce a max frequency" in err


def test_yosys_missing():
    rc, _, err = run({
        "metrics": {},
        "runs":    [{"tool": "yosys", "status": "MISSING"}],
        "fully_verified": False,
    })
    assert rc == 1
    assert "Yosys did not run successfully" in err


def test_no_lut_count_at_all():
    """Yosys OK but neither parser produced a LUT count -> fail."""
    rc, _, err = run({
        "metrics": {},
        "runs":    [{"tool": "yosys", "status": "OK"}],
        "fully_verified": False,
    })
    assert rc == 1
    assert "no LUT count" in err


def test_bad_report():
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
        f.write("not json {")
        bad_path = Path(f.name)
    try:
        proc = subprocess.run(
            [sys.executable, str(SCRIPT), str(bad_path)],
            capture_output=True, text=True)
        assert proc.returncode == 2, (
            f"expected 2 (malformed report), got {proc.returncode}: "
            f"{proc.stderr}")
    finally:
        bad_path.unlink()


if __name__ == "__main__":
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn()
            print(f"OK: {name}")
    print("All validator tests passed.")
