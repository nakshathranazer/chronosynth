#!/usr/bin/env bash
# Task 46: prepare the generated .o for linking with the host runtime.
#   main -> chronosynth_generated_entry
#   weaken @chronosynth_mmio_write32 / _read32 / delay_cycles so the
#   runtime's strong definitions win at link time.
set -euo pipefail
IN="${1:?input object required}"
OUT="${2:?output object required}"
OBJCOPY="${OBJCOPY:-objcopy}"
command -v "$OBJCOPY" >/dev/null 2>&1 || {
    echo "error: $OBJCOPY not found" >&2; exit 3; }
"$OBJCOPY" \
    --redefine-sym  main=chronosynth_generated_entry \
    --weaken-symbol chronosynth_mmio_write32 \
    --weaken-symbol chronosynth_mmio_read32 \
    --weaken-symbol chronosynth_delay_cycles \
    "$IN" "$OUT"
echo "[prepare_generated_object] $IN -> $OUT"
