#!/usr/bin/env python3
"""Validate the JSON report from chronosynth's FPGA toolchain.

Reads the output of `fpga_toolchain_cli` (or any file written by
chronosynth::toolchain::FPGAToolchain::toJson) and checks:

  * Yosys ran and reported a nonzero LUT count.
  * nextpnr, if present, reported a LUT count (post-P&R).
  * icetime, if present, reported a max frequency.
  * Optional thresholds from the command line are met:
      --min-freq MHZ    fail if max_freq_mhz < MHZ
      --max-luts N      fail if lut_count > N

Missing optional tools (nextpnr-ice40, icetime) are reported but do
not fail the script: those tools are not required for the project
to build, and their absence is an environment property, not a
design failure.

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
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("report", type=Path,
                   help="JSON file produced by fpga_toolchain_cli")
    p.add_argument("--min-freq", type=float, default=None,
                   help="minimum acceptable max frequency in MHz")
    p.add_argument("--max-luts", type=int, default=None,
                   help="maximum acceptable LUT count")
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

    runs     = rep.get("runs", [])
    metrics  = rep.get("metrics", {})
    diags    = rep.get("diagnostics", [])

    # ---------- Tool status summary ----------
    print("Tool status:")
    yosys_ok = False
    for r in runs:
        tool   = r.get("tool", "?")
        status = r.get("status", "?")
        note   = r.get("diagnostic", "")
        line = f"  {tool:20s} {status:8s}"
        if note:
            line += f"  ({note})"
        print(line)
        if tool.endswith("yosys") or tool == "yosys":
            yosys_ok = (status == "OK")

    print("\nMetrics:")
    for k in ("yosys_lut_count", "yosys_ff_count", "yosys_io_count",
              "pnr_lut_count", "max_freq_mhz", "critical_path_ns"):
        print(f"  {k:20s} {metrics.get(k)}")

    # ---------- Required: Yosys must have run ----------
    failures = []
    if not yosys_ok:
        failures.append("Yosys did not run successfully")

    yosys_luts = metrics.get("yosys_lut_count", 0) or 0
    if yosys_ok and yosys_luts == 0:
        failures.append("Yosys reported 0 LUTs (design may be empty "
                        "or the stat block was not parsed)")

    # ---------- Thresholds ----------
    # Use nextpnr's LUT count if available, else Yosys's.
    lut_count = metrics.get("pnr_lut_count", 0) or yosys_luts

    if args.max_luts is not None:
        if lut_count == 0:
            failures.append(f"--max-luts {args.max_luts} requested "
                            f"but no LUT count was produced")
        elif lut_count > args.max_luts:
            failures.append(f"LUT count {lut_count} > limit {args.max_luts}")
        else:
            print(f"\nLUT budget: {lut_count} <= {args.max_luts} (OK)")

    if args.min_freq is not None:
        max_freq = metrics.get("max_freq_mhz", 0.0) or 0.0
        if max_freq <= 0.0:
            failures.append(f"--min-freq {args.min_freq} requested "
                            f"but icetime did not produce a max frequency "
                            f"(nextpnr and icetime both required)")
        elif max_freq < args.min_freq:
            failures.append(f"max frequency {max_freq:.2f} MHz "
                            f"< target {args.min_freq:.2f} MHz")
        else:
            print(f"Frequency:  {max_freq:.2f} MHz >= "
                  f"{args.min_freq:.2f} MHz (OK)")

    # ---------- Diagnostics echo ----------
    if diags:
        print("\nReport diagnostics:")
        for d in diags:
            print(f"  {d}")

    # ---------- Verdict ----------
    print()
    if failures:
        print("FAILED:")
        for f in failures:
            print(f"  - {f}")
        return 1

    if rep.get("fully_verified"):
        print("PASSED (fully verified: Yosys + nextpnr + icetime).")
    else:
        print("PASSED (Yosys verified; nextpnr and/or icetime not "
              "available so timing was not measured).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
