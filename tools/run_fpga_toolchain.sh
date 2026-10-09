#!/usr/bin/env bash
# Run the FPGA toolchain once and validate the JSON report.
#
# Usage:
#   run_fpga_toolchain.sh <source_sv> <top_module>
#                         [--min-freq MHZ] [--max-luts N] [--work-dir DIR]
#
# Exit status:
#   0  toolchain ok and all requested thresholds met
#   1  a tool that ran failed, or a threshold was missed
#   2  invocation error (missing CLI, missing source file, bad args)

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

# Forward --min-freq / --max-luts to the Python validator by parsing
# them out here, and pass everything else to the CLI.
CLI_ARGS=("$1" "$2")
PY_ARGS=()
shift 2
while [[ $# -gt 0 ]]; do
    case "$1" in
        --min-freq|--max-luts)
            PY_ARGS+=("$1" "$2")
            CLI_ARGS+=("$1" "$2")
            shift 2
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
"${CLI}" "${CLI_ARGS[@]}" > "${REPORT}" || CLI_RC=$?
CLI_RC="${CLI_RC:-0}"

echo
python3 "${DIR}/validate_fpga.py" "${REPORT}" "${PY_ARGS[@]}" || PY_RC=$?
PY_RC="${PY_RC:-0}"

# Either non-zero is a failure of the overall run.
if [[ "${CLI_RC}" -ne 0 || "${PY_RC}" -ne 0 ]]; then
    exit 1
fi
