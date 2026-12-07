#!/usr/bin/env bash
set -euo pipefail

IR="${1:-build/chrono_send_e2e.ll}"
OUT="${2:-build/phase4/chrono_send_e2e.o}"

LLC="${LLC:-/home/msi/llvm-20/bin/llc}"
OBJDUMP="${OBJDUMP:-/home/msi/llvm-20/bin/llvm-objdump}"

mkdir -p "$(dirname "$OUT")"

for tool in "$LLC" "$OBJDUMP" readelf nm file; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "ERROR: required tool not found: $tool"
        exit 1
    }
done

test -f "$IR" || {
    echo "ERROR: LLVM IR not found: $IR"
    exit 1
}

"$LLC" \
    -mtriple=x86_64-unknown-linux-gnu \
    -filetype=obj \
    "$IR" \
    -o "$OUT"

file "$OUT" | grep -q 'ELF 64-bit' || {
    echo "ERROR: object is not ELF 64-bit"
    exit 1
}

readelf -h "$OUT" | grep -q 'Advanced Micro Devices X86-64' || {
    echo "ERROR: object architecture is not x86-64"
    exit 1
}

nm "$OUT" | grep -q 'chronosynth_run' || {
    echo "ERROR: chronosynth_run symbol missing"
    exit 1
}

readelf -r "$OUT" > "${OUT}.relocations.txt"
"$OBJDUMP" -d -r "$OUT" > "${OUT}.disassembly.txt"

echo "[PASS] x86-64 ELF object generated"
echo "[PASS] chronosynth_run symbol found"
echo "[PASS] Relocations and disassembly saved"
echo "Object: $OUT"
