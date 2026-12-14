#!/usr/bin/env bash
# Build & pack Arctian OS Hardware & Syscall Diagnostic (.wlf) for aarch64 and x86_64.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
SRC="$SCRIPT_DIR/rpi_diag.c"
ELF_DIR="$ROOT/build/userland"
WLF_DIR="$ROOT/build/wlf"

mkdir -p "$ELF_DIR" "$WLF_DIR"

AARCH64_CC="${AARCH64_CC:-aarch64-linux-gnu-gcc}"
X86_64_CC="${X86_64_CC:-gcc}"
AARCH64_ELF="$ELF_DIR/rpi_diag-aarch64.elf"
X86_64_ELF="$ELF_DIR/rpi_diag-x86_64.elf"
AARCH64_WLF="$WLF_DIR/rpi_diag-aarch64.wlf"
X86_64_WLF="$WLF_DIR/rpi_diag.wlf"

COMMON_CFLAGS=(
    -O2
    -std=c11
    -static
    -nostdlib
    -ffreestanding
    -fno-builtin
    -fno-stack-protector
    -fno-asynchronous-unwind-tables
    -Wall
    -Wextra
    -Werror
)

echo "[DIAG] Building aarch64 ELF: $AARCH64_ELF"
"$AARCH64_CC" "${COMMON_CFLAGS[@]}" \
    -mgeneral-regs-only \
    -Wl,-Ttext-segment=0x40000000 \
    -Wl,-z,max-page-size=4096 \
    -Wl,--build-id=none \
    -s \
    "$SRC" -o "$AARCH64_ELF"

echo "[DIAG] Building x86_64 ELF: $X86_64_ELF"
"$X86_64_CC" "${COMMON_CFLAGS[@]}" \
    -fPIE -no-pie \
    -Wl,-Ttext-segment=0x8000400000 \
    -Wl,-z,max-page-size=4096 \
    -Wl,--build-id=none \
    -s \
    "$SRC" -o "$X86_64_ELF"

echo "[DIAG] Packing .wlf packages via store/common/wlflib.py"
python3 - "$ROOT" "$AARCH64_ELF" "$AARCH64_WLF" "$X86_64_ELF" "$X86_64_WLF" <<'PY'
import os
import sys

root, aarch64_elf, aarch64_wlf, x86_elf, x86_wlf = sys.argv[1:6]
sys.path.insert(0, os.path.join(root, "store", "common"))
import wlflib

key = wlflib.load_key(os.path.join(root, "tools", "keys", "dev_rsa2048.txt"))

SVG_DIAG = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
    '<rect x="6" y="8" width="36" height="32" rx="4" fill="#181B22" stroke="#10B981" stroke-width="2"/>'
    '<path d="M10 26h6l4-10 6 16 4-8h8" fill="none" stroke="#10B981" stroke-width="2.5" '
    'stroke-linecap="round" stroke-linejoin="round"/>'
    '</svg>'
).encode("utf-8")

meta = {
    "name": "rpi_diag",
    "title": "RPi4 Sistem Testi",
    "version": "1.0",
    "publisher": "Arctian OS",
    "category": "Sistem",
    "role": "cli",
    "entry": "rpi_diag",
    "terminal": True,
    "w": 780,
    "h": 480,
    "resizable": True,
    "system": True,
    "permissions": ["fs"],
}

for elf_path, wlf_path in ((aarch64_elf, aarch64_wlf), (x86_elf, x86_wlf)):
    with open(elf_path, "rb") as f:
        elf_bytes = f.read()
    pkg = wlflib.pack_ring3_elf(meta, elf_bytes, icon=SVG_DIAG, key=key, sign_pkg=True)
    with open(wlf_path, "wb") as f:
        f.write(pkg)
    print(f"[DIAG] Packed {wlf_path} ({len(pkg)} bytes from {len(elf_bytes)} byte ELF)")
PY

echo "[DIAG] Verifying .wlf packages with store/common/wlflib.py"
python3 "$ROOT/store/common/wlflib.py" "$AARCH64_WLF"
python3 "$ROOT/store/common/wlflib.py" "$X86_64_WLF"

echo "[DIAG] Artifact sizes:"
ls -lh "$AARCH64_ELF" "$AARCH64_WLF" "$X86_64_ELF" "$X86_64_WLF"
