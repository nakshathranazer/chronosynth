#!/usr/bin/env bash

# --- deterministic fixture (auto-inserted by patch_grover_sh.py) ---
export PYTHONHASHSEED=0
export QISKIT_SEED=42
# --- end deterministic fixture ---
set -e
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${BUILD_DIR:-$SCRIPT_DIR/build}"
MOCKTURTLE_BUILD="${MOCKTURTLE_BUILD:-/home/msi/Combination/mockturtle-master/build}"
# Use conda python if available, otherwise fall back to python3
if [ -x "/home/msi/anaconda3/envs/tweedle_build/bin/python" ]; then
    PYTHON_EXE="${PYTHON_EXE:-/home/msi/anaconda3/envs/tweedle_build/bin/python}"
else
    PYTHON_EXE="${PYTHON_EXE:-python3}"
fi
TWEEDLEDUM_PYTHON="${TWEEDLEDUM_PYTHON:-/home/msi/Combination/mockturtle-master/lib/tweedledum/python}"

export PYTHONPATH="$BUILD_DIR:$TWEEDLEDUM_PYTHON:$PYTHONPATH"

cd "$MOCKTURTLE_BUILD"
if [ ! -f "experiments/xag_full" ]; then
    make xag_full -j2
fi
./experiments/xag_full
cp xag_function_0.v "$BUILD_DIR/test_oracle.v"

cd "$BUILD_DIR"
$PYTHON_EXE "$SCRIPT_DIR/grover_fixed.py" test_oracle.v 0x8181818181818181

if [ ! -f grover_metrics.json ]; then
    echo "ERROR: grover_metrics.json not created"
    exit 1
fi
if ! grep -q "feedforward_nodes" grover_metrics.json; then
    echo "ERROR: feedforward_nodes missing in output"
    exit 1
fi
echo "Test passed"
