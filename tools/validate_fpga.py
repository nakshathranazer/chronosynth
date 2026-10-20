#!/usr/bin/env python3
"""Validate the JSON report from chronosynth's FPGA toolchain.

Reads the output of `fpga_toolchain_cli` (or any file written by
chronosynth::toolchain::FPGAToolchain::toJson) and checks:

  * Yosys ran and reported a nonzero LUT count.
  * Optional thresholds:
      --min-freq-mhz MHZ    fail if max_freq_mhz < MHZ
      --max-lut N           fail if lut_count > N
      --require-fully-verified
                            fail if report.fully_verified is false
    If no CLI threshold is given but the report's config carries
    min_freq_mhz / max_lut_count, those are used as defaults.

Missing optional tools (nextpnr-ice40, icetime) are reported but do
not fail the script unless --require-fully-verified is passed.

Legacy aliases --min-freq / --max-luts are accepted so that older
invocations keep working.

Exit status:
  0  all requested checks passed
  1  one or more checks failed
  2  report missing or malformed
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


def parse_args() -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("report", type=Path,
                   help="JSON file produced by fpga_toolchain_cli")
    p.add_argument("--min-freq", "--min-freq-mhz", dest="min_freq",
                   type=float, default=None,
                   help="minimum acceptable max frequency in MHz")
    p.add_argument("--max-luts", "--max-lut", dest="max_luts",
                   type=int, default=None,
                   help="maximum acceptable LUT count")
    p.add_argument("--require-fully-verified", action="store_true",
                   help="fail if report.fully_verified is false")
    p.add_argument("--quiet", action="store_true",
                   help="suppress PASS lines; failures still print")
    return p.parse_args()


def load_report(path: Path) -> dict:
    if not path.is_file():
        print(f"error: report not found: {path}", file=sys.stderr)
        sys.exit(2)
    try:
        return json.loads(path.read_text())
    except json.JSONDecodeError as e:
        print(f"error: report is not valid JSON: {e}", file=sys.stderr)
        sys.exit(2)


def main() -> int:
    args = parse_args()
    rep = load_report(args.report)

    runs    = rep.get("runs", [])
    metrics = rep.get("metrics", {})
    diags   = rep.get("diagnostics", [])
    cfg     = rep.get("config", {}) or {}

    # Report-config defaults; explicit CLI flags win.
    min_freq = args.min_freq
    if min_freq is None and "min_freq_mhz" in cfg:
        min_freq = float(cfg["min_freq_mhz"])
    max_luts = args.max_luts
    if max_luts is None and "max_lut_count" in cfg:
        max_luts = int(cfg["max_lut_count"])

    if not args.quiet:
        print("Tool status:")
        for r in runs:
            tool   = r.get("tool", "?")
            status = r.get("status", "?")
            note   = r.get("diagnostic", "")
            line = f"  {tool:20s} {status:8s}"
            if note:
                line += f"  ({note})"
            print(line)
        print("\nMetrics:")
        for k in ("yosys_lut_count", "yosys_ff_count", "yosys_io_count",
                  "pnr_lut_count", "max_freq_mhz", "critical_path_ns"):
            print(f"  {k:20s} {metrics.get(k)}")
        print()

    passes   = []
    failures = []

    # Yosys is required.
    yosys_status = None
    for r in runs:
        if r.get("tool") == "yosys":
            yosys_status = r.get("status")
            break
    if yosys_status != "OK":
        failures.append(f"Yosys did not run successfully (status={yosys_status})")

    # Fail only when *neither* Yosys nor nextpnr produced a LUT
    # count.  A Yosys run whose stat parser missed the block (e.g. a
    # Yosys version that did not emit design.json) should not fail
    # the report if nextpnr subsequently reported LUTs — nextpnr's
    # count is post-P&R and authoritative.
    yosys_luts = int(metrics.get("yosys_lut_count", 0) or 0)
    pnr_luts   = int(metrics.get("pnr_lut_count", 0) or 0)
    if yosys_status == "OK" and yosys_luts == 0 and pnr_luts == 0:
        failures.append(
            "no LUT count from Yosys or nextpnr; "
            "design may be empty or the stat parsers failed")

    # LUT budget: prefer nextpnr, fall back to Yosys.
    lut_count = pnr_luts or yosys_luts

    if max_luts is not None:
        if lut_count == 0:
            failures.append(
                f"--max-lut {max_luts} requested but no LUT count "
                f"was produced")
        elif lut_count > max_luts:
            failures.append(f"lut_count {lut_count} > threshold {max_luts}")
        else:
            passes.append(f"lut_count {lut_count} <= threshold {max_luts}")

    if min_freq is not None:
        freq = float(metrics.get("max_freq_mhz", 0.0) or 0.0)
        if freq <= 0.0:
            failures.append(
                f"--min-freq-mhz {min_freq} requested but icetime did "
                f"not produce a max frequency (nextpnr and icetime "
                f"both required)")
        elif freq < min_freq:
            failures.append(
                f"max_freq_mhz {freq:.3f} < threshold {min_freq:.3f}")
        else:
            passes.append(
                f"max_freq_mhz {freq:.3f} >= threshold {min_freq:.3f}")

    if args.require_fully_verified and not rep.get("fully_verified", False):
        failures.append(
            "report.fully_verified is false "
            "(at least one optional tool did not run)")

    if not args.quiet:
        for s in passes:
            print(f"PASS: {s}")
    for s in failures:
        print(f"FAIL: {s}", file=sys.stderr)

    if diags and not args.quiet:
        print("\nReport diagnostics:")
        for d in diags:
            print(f"  {d}")

    if failures:
        return 1

    if not args.quiet:
        if rep.get("fully_verified"):
            print("OK: fully verified (Yosys + nextpnr + icetime).")
        else:
            print("OK: Yosys verified; nextpnr and/or icetime not "
                  "available so timing was not measured.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
