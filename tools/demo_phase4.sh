#!/usr/bin/env bash
# Phase 4 one-shot demo. Runs Stages 1-3 + 5 automatically.
# Stage 4 (peer/host round-trip) must be run in 3 terminals — instructions printed at the end.
set -uo pipefail

# Normalise to project root regardless of where the script was invoked from
cd "$(dirname "$0")/.."
ROOT="$(pwd)"
LOG="$ROOT/phase4_demo.log"
: > "$LOG"

say() { echo "$*" | tee -a "$LOG"; }

say "Phase 4 demo — project root: $ROOT"
say "Log: $LOG"
say "Date: $(date -Is)"
say ""

say "=== Stage 1: Tasks 43/44/45 — LLVM IR -> x86-64 object ==="
cmake --build build --target test_chrono_send_e2e -j2           | tee -a "$LOG"
( cd build && ./test_chrono_send_e2e )                          | tee -a "$LOG"
tools/validate_x86_object.sh \
    build/chrono_send_e2e.ll \
    build/phase4/chrono_send_e2e.o                              | tee -a "$LOG"

say ""
say "=== Stage 2: Task 46 — link host with generated .o ==="
tools/relink_host.sh build                                       | tee -a "$LOG"
file build/chronosynth_host_real                                 | tee -a "$LOG"
nm   build/chronosynth_host_real | grep -E \
     'chronosynth_generated_entry|chronosynth_mmio_write32'      | tee -a "$LOG"

say ""
say "=== Stage 3: Tasks 48/49/51 — unit tests ==="
ctest --test-dir build -V \
      -R 'test_protocol|test_serial_loopback'                    | tee -a "$LOG"

say ""
say "=== Stage 4: Tasks 47 + 50 — end-to-end run (3 terminals) ==="
say "T1:"
say "  pkill -f 'socat.*chrono' 2>/dev/null"
say "  rm -f /tmp/chrono_host /tmp/chrono_peer"
say "  socat pty,raw,echo=0,link=/tmp/chrono_host \\"
say "        pty,raw,echo=0,link=/tmp/chrono_peer &"
say "T2 (Task 47):"
say "  python3 tools/peer_sim.py"
say "T2 (Task 50):"
say "  python3 tools/peer_sim.py --drop-first"
say "T3:"
say "  CHRONO_DEVICE=/tmp/chrono_host CHRONO_BAUD=115200 \\"
say "  CHRONO_ACK_MS=300 ./build/chronosynth_host_real"
say ""
say "=== Stage 5: full-suite regression ==="
ctest --test-dir build -V -R \
    'test_x86_object_codegen|test_protocol|test_serial_loopback' | tee -a "$LOG"

say ""
say "DONE. Log: $LOG"
