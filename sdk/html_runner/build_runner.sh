#!/usr/bin/env bash
# Build Ring-3 static-PIE HTML app launcher (build/userland/html_runner.elf).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
CC="$REPO_ROOT/sdk/toolchain/arctian-cc"
TC="${ARCTIAN_TOOLCHAIN:-$HOME/arctian-toolchain}"
OUT_ELF="$REPO_ROOT/build/userland/html_runner.elf"

export PATH="$TC/host/bin:$PATH"
mkdir -p "$REPO_ROOT/build/userland"

echo "=== Compiling html_runner.c -> build/userland/html_runner.elf ==="
"$CC" \
    -O2 -std=c11 -D_GNU_SOURCE \
    -Wall -Wextra -Werror \
    -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -s \
    "$SCRIPT_DIR/html_runner.c" \
    -o "$OUT_ELF"

strip --strip-all "$OUT_ELF" 2>/dev/null || true

SZ="$(stat -c%s "$OUT_ELF")"
INTERP="$(readelf -l "$OUT_ELF" | grep -c 'INTERP' || true)"
NEEDED="$(readelf -d "$OUT_ELF" | grep -c 'NEEDED' || true)"
TEXTREL="$(readelf -d "$OUT_ELF" | grep -c 'TEXTREL' || true)"

echo "[html_runner] ${SZ} bytes | PT_INTERP=${INTERP} | NEEDED=${NEEDED} | TEXTREL=${TEXTREL}"
readelf -h "$OUT_ELF" | grep -E 'Class:|Type:|Machine:'

if [ "$INTERP" -ne 0 ] || [ "$NEEDED" -ne 0 ] || [ "$TEXTREL" -ne 0 ]; then
    echo "ERROR: html_runner.elf failed static-PIE verification!" >&2
    exit 1
fi
