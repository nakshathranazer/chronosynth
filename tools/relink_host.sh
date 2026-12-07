#!/usr/bin/env bash
# Task 46: relink chronosynth_host with the real generated object.
# No `set -e`; failures stay in the log and never kill the terminal.
set -uo pipefail
BUILD="${1:-build}"
LOG="$(pwd)/relink_host.log"
: > "$LOG"
log()  { echo "$*" | tee -a "$LOG"; }
fail() { log "[FAIL] $*"; log "Full log: $LOG"; }

log "===== relink_host.sh $(date -Is) ====="
log "[1/5] tools"
for t in g++ objcopy nm readelf file; do
    command -v "$t" >/dev/null 2>&1 || { fail "missing tool: $t"; exit 1; }
done

OBJ_IN="$BUILD/phase4/chrono_send_e2e.o"
OBJ_PREP="$BUILD/phase4/chrono_send_e2e_prepared.o"
LIB="$BUILD/libchronosynth_runtime.a"
OUT="$BUILD/chronosynth_host_real"

log "[2/5] inputs"
for f in "$OBJ_IN" "$LIB"; do
    [[ -f "$f" ]] || { fail "missing input: $f"; exit 1; }
    log "  $f ($(stat -c%s "$f") bytes)"
done

log "[3/5] objcopy"
if ! objcopy \
     --redefine-sym  main=chronosynth_generated_entry \
     --weaken-symbol chronosynth_mmio_write32 \
     --weaken-symbol chronosynth_mmio_read32 \
     --weaken-symbol chronosynth_delay_cycles \
     "$OBJ_IN" "$OBJ_PREP" >>"$LOG" 2>&1; then
    fail "objcopy failed"; exit 1
fi
nm --defined-only "$OBJ_PREP" 2>>"$LOG" | grep -E \
    'chronosynth_generated_entry|chronosynth_mmio_write32' >>"$LOG"

log "[4/5] link"
if ! g++ -std=c++17 -O0 -g -Iinclude -o "$OUT" \
     tools/chronosynth_host_main.cpp \
     "$OBJ_PREP" "$LIB" -lutil >>"$LOG" 2>&1; then
    fail "g++ link failed"; tail -30 "$LOG"; exit 1
fi
log "  built $OUT ($(stat -c%s "$OUT") bytes)"

log "[5/5] verify"
file "$OUT" | grep -q 'ELF 64-bit.*x86-64' \
    || { fail "not x86-64 ELF"; exit 1; }
log "OK: $OUT"
log "Run: CHRONO_DEVICE=/dev/ttyUSB1 sudo -E $OUT"
