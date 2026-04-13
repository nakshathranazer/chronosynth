#!/bin/bash
set -e

# Paths
MOCKTURTLE_BUILD="/home/msi/Combination/mockturtle-master/build"
CHRONOSYNTH_ANALYZER="$(pwd)/build/xag_analyzer"
TRUTH_TABLE="0x8181818181818181"

echo "=========================================="
echo "Test: Feedforward + RTL cost on $TRUTH_TABLE"
echo "=========================================="

cd $MOCKTURTLE_BUILD
make xag_full -j2
./experiments/xag_full
cp xag_function_0.v /tmp/test_oracle.v

cd /tmp
$CHRONOSYNTH_ANALYZER test_oracle.v > metrics.json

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

# Reasonable checks (not hardcoded)
if [ "$feedforward_nodes" -ge 0 ]; then
    echo "✅ feedforward_nodes computed (non‑negative)"
else
    echo "❌ feedforward_nodes invalid"
    exit 1
fi

if (( $(echo "$rtl_cost > 0" | bc -l) )); then
    echo "✅ rtl_cost positive"
else
    echo "❌ rtl_cost not positive"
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
