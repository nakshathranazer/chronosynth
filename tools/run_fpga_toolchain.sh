#!/usr/bin/env bash
# Run the FPGA toolchain once and validate the JSON report.
#
# Usage:
#   run_fpga_toolchain.sh <source_sv> <top_module>
#                         [--min-freq[-mhz] MHZ]
#                         [--max-lut[s] N]
#                         [--require-fully-verified] [--quiet]
#                         [--work-dir DIR]
#
# Exit status:
#   0  toolchain ok and all requested thresholds met
#   1  a tool that ran failed, or a threshold was missed
#   2  invocation error (missing CLI, bad args)
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${DIR}/.." && pwd)"
CLI="${ROOT}/build/fpga_toolchain_cli"

if [[ ! -x "${CLI}" ]]; then
    echo "error: ${CLI} not found; build the project first" >&2
    echo "  cmake --build build --target fpga_toolchain_cli" >&2
    exit 2
fi

if [[ $# -lt 2 ]]; then
    echo "usage: $0 <source_sv> <top_module> [options]" >&2
    exit 2
fi

# Normalise aliases to the canonical CLI flag names before forwarding.
CLI_ARGS=("$1" "$2")
PY_ARGS=()
shift 2
while [[ $# -gt 0 ]]; do
    case "$1" in
        --min-freq|--min-freq-mhz)
            PY_ARGS+=("--min-freq" "$2")
            CLI_ARGS+=("--min-freq" "$2")
            shift 2
            ;;
        --max-luts|--max-lut)
            PY_ARGS+=("--max-luts" "$2")
            CLI_ARGS+=("--max-luts" "$2")
            shift 2
            ;;
        --require-fully-verified|--quiet)
            PY_ARGS+=("$1")
            shift
            ;;
        *)
            CLI_ARGS+=("$1")
            shift
            ;;
    esac
done

REPORT="$(mktemp -t chronosynth_toolchain_report.XXXXXX.json)"
trap 'rm -f "${REPORT}"' EXIT

echo "running toolchain..."
CLI_RC=0
"${CLI}" "${CLI_ARGS[@]}" > "${REPORT}" || CLI_RC=$?

echo
PY_RC=0
if [[ ${#PY_ARGS[@]} -gt 0 ]]; then
    python3 "${DIR}/validate_fpga.py" "${REPORT}" "${PY_ARGS[@]}" || PY_RC=$?
else
    python3 "${DIR}/validate_fpga.py" "${REPORT}" || PY_RC=$?
fi

# CLI exit code 2 means "bad invocation" — propagate as such, not as
# a threshold failure.
if [[ "${CLI_RC}" -eq 2 ]]; then
    echo "error: fpga_toolchain_cli rejected its arguments" >&2
    exit 2
fi
if [[ "${CLI_RC}" -ne 0 || "${PY_RC}" -ne 0 ]]; then
    exit 1
fi
