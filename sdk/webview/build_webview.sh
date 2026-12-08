#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
CC="$REPO_ROOT/sdk/toolchain/arctian-cc"
OUT_LIB="$SCRIPT_DIR/libarctian_webview.a"
OBJ_FILE="$SCRIPT_DIR/arctian_webview.o"
OUT_DEMO="$REPO_ROOT/build/userland/webview_demo.elf"
OUT_WLF="$REPO_ROOT/build/wlf/webview_demo.wlf"

export PATH="$HOME/arctian-toolchain/host/bin:$PATH"

mkdir -p "$REPO_ROOT/build/userland" "$REPO_ROOT/build/wlf"

echo "[WebView] Compiling arctian_webview.c..."
"$CC" -O2 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror \
    -ffunction-sections -fdata-sections \
    -I"$SCRIPT_DIR/include" \
    -c "$SCRIPT_DIR/src/arctian_webview.c" \
    -o "$OBJ_FILE"

echo "[WebView] Archiving $OUT_LIB..."
rm -f "$OUT_LIB"
ar rcs "$OUT_LIB" "$OBJ_FILE"
rm -f "$OBJ_FILE"

echo "[WebView] Building demo app -> $OUT_DEMO..."
"$CC" -O2 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror \
    -ffunction-sections -fdata-sections \
    -I"$SCRIPT_DIR/include" \
    "$SCRIPT_DIR/demo/webview_demo.c" \
    -L"$SCRIPT_DIR" -larctian_webview \
    -Wl,--gc-sections \
    -o "$OUT_DEMO"

UNSTRIPPED_SZ="$(stat -c%s "$OUT_DEMO")"
strip --strip-all "$OUT_DEMO" 2>/dev/null || true
STRIPPED_SZ="$(stat -c%s "$OUT_DEMO")"
LIB_SZ="$(stat -c%s "$OUT_LIB")"

echo "[WebView] Sizes:"
echo "  libarctian_webview.a: ${LIB_SZ} bytes"
echo "  webview_demo.elf:     ${STRIPPED_SZ} bytes (unstripped: ${UNSTRIPPED_SZ} bytes)"

echo "[WebView] ELF verification ($OUT_DEMO):"
readelf -h "$OUT_DEMO" | grep -E 'Class:|Type:|Machine:'
INTERP_CNT="$(readelf -l "$OUT_DEMO" | grep -c 'INTERP' || true)"
NEEDED_CNT="$(readelf -d "$OUT_DEMO" | grep -c 'NEEDED' || true)"
TEXTREL_CNT="$(readelf -d "$OUT_DEMO" | grep -c 'TEXTREL' || true)"
echo "  PT_INTERP=${INTERP_CNT} NEEDED=${NEEDED_CNT} TEXTREL=${TEXTREL_CNT}"

if [ "$INTERP_CNT" -ne 0 ] || [ "$NEEDED_CNT" -ne 0 ] || [ "$TEXTREL_CNT" -ne 0 ]; then
    echo "[WebView] ERROR: ELF verification failed!" >&2
    exit 1
fi

echo "[WebView] Packing Ring-3 WLF -> $OUT_WLF..."
python3 - "$REPO_ROOT" "$OUT_DEMO" "$OUT_WLF" <<'PY'
import os
import struct
import sys

root, elf_path, wlf_path = sys.argv[1], sys.argv[2], sys.argv[3]
sys.path.insert(0, os.path.join(root, "store", "common"))
import wlflib

key = wlflib.load_key(os.path.join(root, "tools", "keys", "dev_rsa2048.txt"))
with open(elf_path, "rb") as f:
    elf_bytes = f.read()

SVG_WEBVIEW = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
    '<rect x="4" y="6" width="40" height="36" rx="8" fill="#0F172A" stroke="#38BDF8" stroke-width="2"/>'
    '<rect x="4" y="6" width="40" height="10" rx="4" fill="#1E293B"/>'
    '<circle cx="11" cy="11" r="2" fill="#F87171"/>'
    '<circle cx="17" cy="11" r="2" fill="#FBBF24"/>'
    '<circle cx="23" cy="11" r="2" fill="#34D399"/>'
    '<circle cx="24" cy="29" r="9" fill="none" stroke="#38BDF8" stroke-width="2"/>'
    '<ellipse cx="24" cy="29" rx="4.5" ry="9" fill="none" stroke="#38BDF8" stroke-width="1.6"/>'
    '<line x1="15" y1="29" x2="33" y2="29" stroke="#38BDF8" stroke-width="1.6"/>'
    '</svg>'
).encode("utf-8")

meta = {
    "name": "webview_demo",
    "title": "WebView Demo",
    "version": "1.0",
    "publisher": "Arctian SDK",
    "category": "Geliştirici",
    "role": "ui",
    "handles": "html,htm",
    "w": 1080,
    "h": 720,
    "resizable": True,
    "system": False,
    "permissions": ["fs", "net", "exec"],
}

blob = wlflib.pack_ring3_elf(meta, elf_bytes, icon=SVG_WEBVIEW, key=key, sign_pkg=True)
with open(wlf_path, "wb") as f:
    f.write(blob)

info = wlflib.validate(blob)
sig_ok = wlflib.verify_pkg(blob, key)
hdr = struct.unpack_from(wlflib.HDR_FMT, blob, 0)
poff, plen = hdr[11], hdr[12]
assert info["flags"] & wlflib.WLF_FLAG_RING3_ELF
assert not (info["flags"] & wlflib.WLF_FLAG_SYSTEM)
assert blob[poff:poff + 4] == b"\x7fELF"
assert sig_ok, "RSA-2048 signature verification failed!"

print("  webview_demo.wlf: %d B (ELF %d B, cat=%s, flags=0x%04x, sig=%s)" % (
    len(blob), plen, info["category"], info["flags"], "OK" if sig_ok else "FAIL"
))
PY

echo "[WebView] Verifying with store/common/wlflib.py..."
python3 "$REPO_ROOT/store/common/wlflib.py" "$OUT_WLF"

echo "[WebView] Running WSL headless self-test..."
"$OUT_DEMO" --headless-test

echo "[WebView] Build and verification succeeded."
