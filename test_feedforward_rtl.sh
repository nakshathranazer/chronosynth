#!/bin/bash
set -e

# ------------------------------------------------------------
# Regression test for Tasks 10 & 11:
# - Feedforward region detection
# - RTL‑aware cost function
# ------------------------------------------------------------

# Paths
MOCKTURTLE_BUILD="/home/msi/Combination/mockturtle-master/build"
CHRONOSYNTH_ANALYZER="$(pwd)/build/xag_analyzer"
TRUTH_TABLE="0x8181818181818181"   # default test function

echo "=========================================="
echo "Test: Feedforward + RTL cost on $TRUTH_TABLE"
echo "=========================================="

# Step 1: Generate Verilog using xag_full
cd $MOCKTURTLE_BUILD
make xag_full -j2
./experiments/xag_full   # creates xag_function_0.v
cp xag_function_0.v /tmp/test_oracle.v

# Step 2: Run Chronosynth analyzer
cd /tmp
if [ ! -f "$CHRONOSYNTH_ANALYZER" ]; then
    echo "ERROR: xag_analyzer not found at $CHRONOSYNTH_ANALYZER"
    exit 1
fi
$CHRONOSYNTH_ANALYZER test_oracle.v > metrics.json

# Step 3: Extract metrics
feedforward_nodes=$(jq .feedforward_nodes metrics.json)
rtl_cost=$(jq .rtl_cost metrics.json)
num_gates=$(jq .num_gates metrics.json)
num_ands=$(jq .num_ands metrics.json)
depth=$(jq .depth metrics.json)

echo "Results:"
echo "  feedforward_nodes = $feedforward_nodes"
echo "  rtl_cost = $rtl_cost"
echo "  num_gates = $num_gates"
echo "  num_ands = $num_ands"
echo "  depth = $depth"

# Step 4: Assertions (adjust expected values according to your known function)
# For 0x8181818181818181 (6‑bit), these are typical numbers – modify as needed.
if [ "$feedforward_nodes" -eq 0 ]; then
    echo "✅ feedforward_nodes OK"
else
    echo "❌ feedforward_nodes expected 0, got $feedforward_nodes"
    exit 1
fi

if (( $(echo "$rtl_cost < 0.3" | bc -l) )); then
    echo "✅ rtl_cost within expected range (<0.3)"
else
    echo "❌ rtl_cost too high: $rtl_cost"
    exit 1
fi

if [ "$num_gates" -gt 0 ]; then
    echo "✅ non‑zero gate count"
else
    echo "❌ no gates in network"
    exit 1
fi

echo "=========================================="
echo "All tests passed for Tasks 10 & 11."
echo "=========================================="
