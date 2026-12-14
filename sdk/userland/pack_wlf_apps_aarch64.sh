#!/usr/bin/env bash
# Cross-compile & pack vital Ring-3 userland apps for AArch64 into build/wlf/*-aarch64.wlf
# using aarch64-linux-gnu-gcc + store/common/wlflib.py (WLF_FLAG_RING3_ELF + CRC + RSA-2048).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
ELF_DIR="$ROOT/build/userland"
OUT_DIR="$ROOT/build/wlf"
mkdir -p "$ELF_DIR" "$OUT_DIR"

AARCH64_CC="${AARCH64_CC:-aarch64-linux-gnu-gcc}"

CFLAGS=(
    -O2
    -std=c11
    -D_GNU_SOURCE
    -static
    -Wl,-Ttext-segment=0x40000000
    -Wl,-z,max-page-size=4096
    -s
    -I"$ROOT/sdk/toolchain/include"
    -I"$ROOT/include/arctian"
    -I"$ROOT/sdk/userland/third_party"
    -I"$ROOT/sdk/userland/apps"
)

compile_app() {
    local id="$1"
    shift
    local out_elf="$ELF_DIR/${id}-aarch64.elf"
    echo "[AARCH64] Compiling ${id} -> ${out_elf}"
    "$AARCH64_CC" "${CFLAGS[@]}" "$@" -lm -o "$out_elf"
}

compile_app "terminal" "$ROOT/sdk/userland/apps/terminal_r3.c"
compile_app "dosya"    "$ROOT/sdk/userland/apps/filemanager_r3.c"
compile_app "metin"    "$ROOT/sdk/userland/apps/metin_r3.c"
compile_app "sistem"   "$ROOT/sdk/userland/apps/taskmgr_r3.c"
compile_app "foto"     "$ROOT/sdk/userland/apps/foto_r3.c"
compile_app "takvim"   "$ROOT/sdk/userland/apps/takvim_r3.c"
compile_app "hesap"    "$ROOT/sdk/userland/apps/calc_r3.c"
compile_app "medya"    "$ROOT/sdk/userland/apps/medya_r3.c"
compile_app "gl_cube"  -I"$ROOT/sdk/gl/include" "$ROOT/sdk/gl/demo/gl_cube.c" "$ROOT/sdk/gl/src/arctian_gl.c"

python3 - "$ROOT" "$ELF_DIR" "$OUT_DIR" <<'PY'
import os
import struct
import subprocess
import sys

root, elf_dir, out_dir = sys.argv[1:4]
sys.path.insert(0, os.path.join(root, "store", "common"))
import wlflib

key = wlflib.load_key(os.path.join(root, "tools", "keys", "dev_rsa2048.txt"))

SVG_TERMINAL = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
    '<rect x="4" y="8" width="40" height="32" rx="5" fill="#181B22" stroke="#3B82F6" stroke-width="2"/>'
    '<path d="M13 19l7 5-7 5M23 29h11" fill="none" stroke="#E5E7EB" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>'
    '</svg>'
).encode("utf-8")

SVG_DOSYA = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
    '<path d="M6 12a4 4 0 0 1 4-4h10l4 4h14a4 4 0 0 1 4 4v20a4 4 0 0 1-4 4H10a4 4 0 0 1-4-4V12z" '
    'fill="#181B22" stroke="#3B82F6" stroke-width="2"/>'
    '<path d="M6 18h36" stroke="#3B82F6" stroke-width="2"/>'
    '</svg>'
).encode("utf-8")

SVG_SISTEM = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
    '<rect x="6" y="8" width="36" height="32" rx="4" fill="#181B22" stroke="#10B981" stroke-width="2"/>'
    '<path d="M10 26h6l4-10 6 16 4-8h8" fill="none" stroke="#10B981" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>'
    '</svg>'
).encode("utf-8")

SVG_MEDYA = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
    '<rect x="6" y="8" width="36" height="32" rx="5" fill="#181B22" stroke="#EC4899" stroke-width="2"/>'
    '<polygon points="19,16 33,24 19,32" fill="#EC4899"/>'
    '</svg>'
).encode("utf-8")

SVG_GL_CUBE = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
    '<rect x="4" y="4" width="40" height="40" rx="8" fill="#0F172A" stroke="#38BDF8" stroke-width="2"/>'
    '<polygon points="24,10 37,17 24,24 11,17" fill="#38BDF8" fill-opacity="0.85"/>'
    '<polygon points="11,17 24,24 24,38 11,31" fill="#0284C7" fill-opacity="0.9"/>'
    '<polygon points="37,17 37,31 24,38 24,24" fill="#0EA5E9" fill-opacity="0.75"/>'
    '<path d="M24 10l13 7v14l-13 7-13-7V17zM11 17l13 7 13-7M24 24v14" fill="none" stroke="#E0F2FE" stroke-width="1.6" stroke-linejoin="round"/>'
    '</svg>'
).encode("utf-8")

APPS = [
    {
        "out": "terminal-aarch64.wlf",
        "elf": "terminal-aarch64.elf",
        "icon_svg": SVG_TERMINAL,
        "meta": {
            "name": "terminal",
            "title": "Terminal",
            "version": "1.0",
            "publisher": "Arctian OS",
            "category": "Araclar",
            "role": "ui",
            "w": 780,
            "h": 470,
            "resizable": True,
            "system": True,
            "permissions": ["fs", "exec"],
        },
    },
    {
        "out": "dosya-aarch64.wlf",
        "elf": "dosya-aarch64.elf",
        "icon_svg": SVG_DOSYA,
        "meta": {
            "name": "dosya",
            "title": "Dosya Yoneticisi",
            "version": "1.0",
            "publisher": "Arctian OS",
            "category": "Araclar",
            "role": "ui",
            "w": 1080,
            "h": 600,
            "resizable": True,
            "system": True,
            "permissions": ["fs", "exec"],
        },
    },
    {
        "out": "metin-aarch64.wlf",
        "elf": "metin-aarch64.elf",
        "icon_path": "desktop/apps/metin/icon.svg",
        "meta": {
            "name": "metin",
            "title": "Metin Duzenleyici",
            "version": "1.0",
            "publisher": "Arctian OS",
            "category": "Araclar",
            "role": "ui",
            "handles": "md,txt,json,cfg,ini,log",
            "w": 880,
            "h": 560,
            "resizable": True,
            "system": True,
            "permissions": ["fs"],
        },
    },
    {
        "out": "sistem-aarch64.wlf",
        "elf": "sistem-aarch64.elf",
        "icon_svg": SVG_SISTEM,
        "meta": {
            "name": "sistem",
            "title": "Sistem Izleyici",
            "version": "1.0",
            "publisher": "Arctian OS",
            "category": "Sistem",
            "role": "ui",
            "w": 880,
            "h": 560,
            "resizable": True,
            "system": True,
            "permissions": ["fs"],
        },
    },
    {
        "out": "foto-aarch64.wlf",
        "elf": "foto-aarch64.elf",
        "icon_path": "desktop/apps/foto/icon.svg",
        "meta": {
            "name": "foto",
            "title": "Fotograflar",
            "version": "1.0",
            "publisher": "Arctian OS",
            "category": "Medya",
            "role": "ui",
            "handles": "png,jpg,jpeg,bmp,gif,tga,ppm",
            "w": 880,
            "h": 560,
            "resizable": True,
            "system": True,
            "permissions": ["fs"],
        },
    },
    {
        "out": "takvim-aarch64.wlf",
        "elf": "takvim-aarch64.elf",
        "icon_path": "desktop/apps/takvim/icon.svg",
        "meta": {
            "name": "takvim",
            "title": "Takvim",
            "version": "1.0",
            "publisher": "Arctian OS",
            "category": "Araclar",
            "role": "ui",
            "w": 880,
            "h": 560,
            "resizable": True,
            "system": True,
            "permissions": ["fs"],
        },
    },
    {
        "out": "hesap-aarch64.wlf",
        "elf": "hesap-aarch64.elf",
        "icon_path": "desktop/apps/hesap/icon.svg",
        "meta": {
            "name": "hesap",
            "title": "Hesap Makinesi",
            "version": "1.0",
            "publisher": "Arctian OS",
            "category": "Araclar",
            "role": "ui",
            "w": 430,
            "h": 580,
            "system": True,
            "permissions": [],
        },
    },
    {
        "out": "medya-aarch64.wlf",
        "elf": "medya-aarch64.elf",
        "icon_svg": SVG_MEDYA,
        "meta": {
            "name": "medya",
            "title": "Medya Oynatıcı",
            "version": "1.0",
            "publisher": "Arctian OS",
            "category": "Medya",
            "role": "ui",
            "handles": "mp3,wav",
            "w": 780,
            "h": 480,
            "resizable": True,
            "system": True,
            "permissions": ["fs"],
        },
    },
    {
        "out": "gl_cube-aarch64.wlf",
        "elf": "gl_cube-aarch64.elf",
        "icon_svg": SVG_GL_CUBE,
        "meta": {
            "name": "gl_cube",
            "title": "OpenGL 3D Cube",
            "version": "1.0",
            "publisher": "Arctian SDK",
            "category": "Gelistirici",
            "role": "ui",
            "w": 720,
            "h": 520,
            "resizable": True,
            "system": False,
            "permissions": ["fs"],
        },
    },
]

wlflib_py = os.path.join(root, "store", "common", "wlflib.py")
for spec in APPS:
    elf_path = os.path.join(elf_dir, spec["elf"])
    if not os.path.isfile(elf_path):
        raise SystemExit("Eksik AArch64 Ring-3 ELF64: %s" % elf_path)
    with open(elf_path, "rb") as f:
        elf_bytes = f.read()

    if "icon_path" in spec:
        with open(os.path.join(root, spec["icon_path"]), "rb") as f:
            icon = f.read()
    else:
        icon = spec["icon_svg"]

    blob = wlflib.pack_ring3_elf(spec["meta"], elf_bytes, icon=icon, key=key, sign_pkg=True)
    out_path = os.path.join(out_dir, spec["out"])
    with open(out_path, "wb") as f:
        f.write(blob)

    info = wlflib.validate(blob)
    sig_ok = wlflib.verify_pkg(blob, key)
    hdr = struct.unpack_from(wlflib.HDR_FMT, blob, 0)
    poff, plen = hdr[11], hdr[12]
    assert info["arch"] == "aarch64", "unexpected arch: %s" % info["arch"]
    assert info["flags"] & wlflib.WLF_FLAG_RING3_ELF, "missing WLF_FLAG_RING3_ELF"
    assert bool(info["flags"] & wlflib.WLF_FLAG_SYSTEM) == bool(spec["meta"].get("system")), "WLF_FLAG_SYSTEM mismatch"
    assert blob[poff:poff + 4] == b"\x7fELF", "payload is not ELF"
    assert sig_ok, "invalid RSA signature"

    res = subprocess.run(
        [sys.executable, wlflib_py, out_path],
        check=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    out_txt = res.stdout.strip()
    assert "arch=aarch64" in out_txt and "imza gecerli: True" in out_txt, out_txt
    print("%-22s %7d B  (ELF %7d B) -> %s" % (spec["out"], len(blob), plen, out_txt.replace("\n", " | ")))
PY
