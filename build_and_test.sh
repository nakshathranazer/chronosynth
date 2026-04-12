#!/bin/bash
set -e
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
rm -rf "$SCRIPT_DIR/build"
mkdir -p "$SCRIPT_DIR/build"
cd "$SCRIPT_DIR/build"
cmake .. -DCMAKE_BUILD_TYPE=Release
make test_qec_schedule_parser
cd "$SCRIPT_DIR"
./build/test_qec_schedule_parser
echo "=================================================================="
echo "Task 2 test passed successfully!"
echo "=================================================================="
