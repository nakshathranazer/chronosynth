#!/bin/bash
set -e
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build"
MOCKTURTLE_BUILD="/home/msi/Combination/mockturtle-master/build"
# Use the Python from your conda environment (which has numpy and all dependencies)
PYTHON_EXE="/home/msi/anaconda3/envs/tweedle_build/bin/python"

# 1. Generate Verilog file using xag_full
cd "$MOCKTURTLE_BUILD"
if [ ! -f "experiments/xag_full" ]; then
    make xag_full -j2
fi
./experiments/xag_full
cp xag_function_0.v "$BUILD_DIR/test_oracle.v"

# 2. Run grover_fixed.py (which does Chronosynth + Grover)
cd "$BUILD_DIR"
export PYTHONPATH="$BUILD_DIR:$PYTHONPATH"
$PYTHON_EXE "$SCRIPT_DIR/grover_fixed.py" test_oracle.v 0x8181818181818181

# 3. Check metrics
if [ ! -f grover_metrics.json ]; then
    echo "ERROR: grover_metrics.json not created"
    exit 1
fi
if ! grep -q "feedforward_nodes" grover_metrics.json; then
    echo "ERROR: feedforward_nodes missing in output"
    exit 1
fi
echo "Test passed"
