#!/usr/bin/env python3
"""
build_firefox_mobile_wlf.py — Build & RSA-2048 sign Firefox Mobile for Arctian Mobile (ARM64).

Pipeline:
  1. Cross-compile `sdk/firefox/firefox_launcher.c` with `-DARCTIAN_FIREFOX_MOBILE`
     via `aarch64-linux-gnu-gcc` (local PATH or WSL) into a static Ring-3 ELF64.
     The mobile launcher configures a dedicated Mobile Firefox profile (`arctian.mobile`):
       - `user.js` preferences: mobile Android 15 UA, `dom.meta-viewport.enabled=true`,
         `apz.allow_zooming=true`, `dom.w3c_touch_events.enabled=1`, portrait-default
         (`480x800`) with landscape rotation support (`ARCTIAN_MOBILE_ORIENTATION`).
       - `userChrome.css`: compact One UI 9 dark-glass touch-friendly URL bar,
         larger tap targets, hidden desktop menu/bookmarks bars.
  2. Locate the AArch64 Firefox runtime bundle (`firefox_bundle.tar.gz`), either from
     `--bundle-tar` / `FIREFOX_RUNTIME_DIR` or by extracting the embedded `ARCFX1`
     payload directly from `build/wlf/firefox-aarch64.wlf`.
  3. Package `[launcher ELF64 + firefox_bundle.tar.gz + ARCFX1 trailer]` into a
     self-extracting `WLF1` container (`id=firefox_mobile`, `title='Firefox Mobile'`,
     `arch=aarch64`, `role=ui`, `480x800`) and RSA-2048 sign (`ASG1`) with
     `tools/keys/dev_rsa2048.txt` -> `build/mobile/apps/firefox-mobile-aarch64.wlf`.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from typing import Optional, Tuple


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_LAUNCHER_SRC = REPO_ROOT / "sdk" / "firefox" / "firefox_launcher.c"
DEFAULT_ICON_SVG = REPO_ROOT / "sdk" / "firefox" / "firefox.svg"
DEFAULT_ELF_OUT = REPO_ROOT / "build" / "userland" / "firefox_launcher-mobile-aarch64.elf"
DEFAULT_WLF_OUT = REPO_ROOT / "build" / "mobile" / "apps" / "firefox-mobile-aarch64.wlf"
DEFAULT_KEY_FILE = REPO_ROOT / "tools" / "keys" / "dev_rsa2048.txt"

ARCFX_MAGIC = b"ARCFX1\x00\x00"
SIG_MAGIC = b"ASG1"
SIG_TRAILER_LEN = 260
ARCFX_TRAILER_LEN = 24

REQUIRED_MOBILE_MARKERS = (
    b"Mozilla/5.0 (Android 15; Mobile; rv:161.0) Gecko/161.0 Firefox/161.0",
    b"dom.meta-viewport.enabled",
    b"apz.allow_zooming",
    b"dom.w3c_touch_events.enabled",
    b"userChrome.css",
    b"One UI 9",
    b"arctian.mobile",
)


def win_to_wsl_path(p: Path) -> str:
    ap = str(p.resolve()).replace("\\", "/")
    m = re.match(r"^([A-Za-z]):/(.*)$", ap)
    if m:
        return f"/mnt/{m.group(1).lower()}/{m.group(2)}"
    return ap


def find_aarch64_toolchain() -> Tuple[bool, str, Optional[str]]:
    """Return (use_wsl, gcc_bin, strip_bin) for AArch64 cross-compilation."""
    gcc = shutil.which("aarch64-linux-gnu-gcc")
    strip_bin = shutil.which("aarch64-linux-gnu-strip")
    if gcc:
        return False, gcc, strip_bin

    wsl = shutil.which("wsl")
    if wsl:
        chk = subprocess.run(
            ["wsl", "which", "aarch64-linux-gnu-gcc"],
            capture_output=True,
            text=True,
        )
        if chk.returncode == 0 and chk.stdout.strip():
            gcc_path = chk.stdout.strip()
            st_chk = subprocess.run(
                ["wsl", "which", "aarch64-linux-gnu-strip"],
                capture_output=True,
                text=True,
            )
            strip_path = st_chk.stdout.strip() if st_chk.returncode == 0 else None
            return True, gcc_path, strip_path

    raise SystemExit(
        "HATA: aarch64-linux-gnu-gcc bulunamadi (yerel PATH veya WSL icinde)."
    )


def compile_mobile_launcher(src_path: Path, out_elf: Path) -> bytes:
    """Compile sdk/firefox/firefox_launcher.c with -DARCTIAN_FIREFOX_MOBILE."""
    if not src_path.is_file():
        raise SystemExit(f"HATA: Launcher kaynagi bulunamadi: {src_path}")

    out_elf.parent.mkdir(parents=True, exist_ok=True)
    use_wsl, gcc_bin, strip_bin = find_aarch64_toolchain()

    inc_dirs = [
        REPO_ROOT / "sdk" / "userland" / "apps",
        REPO_ROOT / "sdk" / "toolchain" / "include",
        REPO_ROOT / "include" / "arctian",
    ]

    def fmt_path(p: Path) -> str:
        return win_to_wsl_path(p) if use_wsl else str(p)

    cflags = [
        "-O2",
        "-std=c11",
        "-D_GNU_SOURCE",
        "-DARCTIAN_FIREFOX_MOBILE",
        "-static",
        "-Wall",
        "-Wextra",
        "-Werror",
        *[f"-I{fmt_path(d)}" for d in inc_dirs],
        "-ffunction-sections",
        "-fdata-sections",
        "-Wl,--gc-sections",
        "-Wl,-Ttext-segment=0x40000000",
        "-Wl,-z,max-page-size=4096",
        fmt_path(src_path),
        "-lm",
        "-o",
        fmt_path(out_elf),
    ]

    cmd = ["wsl", gcc_bin, *cflags] if use_wsl else [gcc_bin, *cflags]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise SystemExit(
            f"HATA: firefox_launcher.c derlemesi basarisiz (RC={res.returncode}):\n"
            f"{res.stdout}\n{res.stderr}"
        )

    if strip_bin:
        strip_cmd = (
            ["wsl", strip_bin, "--strip-all", fmt_path(out_elf)]
            if use_wsl
            else [strip_bin, "--strip-all", fmt_path(out_elf)]
        )
        subprocess.run(strip_cmd, capture_output=True, text=True)

    elf_bytes = out_elf.read_bytes()
    if len(elf_bytes) < 64 or elf_bytes[:4] != b"\x7fELF" or elf_bytes[4] != 2:
        raise SystemExit("HATA: Derlenen cikti gecerli bir ELF64 degil.")
    e_machine = struct.unpack_from("<H", elf_bytes, 18)[0]
    if e_machine != 183:
        raise SystemExit(f"HATA: Beklenen e_machine=183 (AArch64), alinan={e_machine}")

    for marker in REQUIRED_MOBILE_MARKERS:
        if marker not in elf_bytes:
            raise SystemExit(
                f"HATA: Mobil Firefox profil/tercih isareti ELF icinde bulunamadi: {marker!r}"
            )

    return elf_bytes


def extract_tar_from_wlf(wlf_path: Path) -> Optional[bytes]:
    """Read embedded ARCFX1 firefox_bundle.tar.gz slice from an existing Firefox .wlf."""
    if not wlf_path.is_file():
        return None
    file_size = wlf_path.stat().st_size
    if file_size < ARCFX_TRAILER_LEN + 64:
        return None

    with wlf_path.open("rb") as f:
        trailer_off = file_size - ARCFX_TRAILER_LEN
        if file_size >= SIG_TRAILER_LEN + ARCFX_TRAILER_LEN:
            f.seek(file_size - SIG_TRAILER_LEN)
            if f.read(len(SIG_MAGIC)) == SIG_MAGIC:
                trailer_off = file_size - SIG_TRAILER_LEN - ARCFX_TRAILER_LEN

        f.seek(trailer_off)
        magic, tar_offset, tar_size = struct.unpack("<8sQQ", f.read(ARCFX_TRAILER_LEN))
        if magic != ARCFX_MAGIC or tar_size == 0 or tar_offset + tar_size > file_size:
            return None

        f.seek(tar_offset)
        tar_bytes = f.read(tar_size)
        if len(tar_bytes) != tar_size or tar_bytes[:2] != b"\x1f\x8b":
            return None
        return tar_bytes


def load_firefox_bundle_tar(explicit_tar: str = "") -> Tuple[bytes, str]:
    """Load AArch64 firefox_bundle.tar.gz from explicit path, runtime dir, or existing .wlf."""
    if explicit_tar:
        p = Path(explicit_tar)
        if not p.is_file():
            raise SystemExit(f"HATA: Belirtilen bundle tar bulunamadi: {p}")
        data = p.read_bytes()
        if data[:2] != b"\x1f\x8b":
            raise SystemExit(f"HATA: Gecerli gzip arşivi degil: {p}")
        return data, str(p)

    env_dir = os.environ.get("FIREFOX_RUNTIME_DIR", "").strip()
    if env_dir:
        cand = Path(env_dir) / "firefox_bundle.tar.gz"
        if cand.is_file():
            data = cand.read_bytes()
            if data[:2] == b"\x1f\x8b":
                return data, str(cand)

    wlf_candidates = [
        REPO_ROOT / "build" / "wlf" / "firefox-aarch64.wlf",
        REPO_ROOT / "build" / "mobile" / "apps" / "firefox-aarch64.wlf",
    ]
    for wlf_cand in wlf_candidates:
        tar_bytes = extract_tar_from_wlf(wlf_cand)
        if tar_bytes is not None:
            return tar_bytes, f"{wlf_cand} (ARCFX1)"

    linux_cand = Path("/home/duck/firefox-runtime-aarch64/firefox_bundle.tar.gz")
    if linux_cand.is_file():
        data = linux_cand.read_bytes()
        if data[:2] == b"\x1f\x8b":
            return data, str(linux_cand)

    raise SystemExit(
        "HATA: AArch64 Firefox runtime paketi (firefox_bundle.tar.gz) bulunamadi. "
        "build/wlf/firefox-aarch64.wlf mevcut olmali veya --bundle-tar verilmelidir."
    )


def build_firefox_mobile_wlf(
    launcher_src: Path,
    icon_path: Path,
    elf_out: Path,
    wlf_out: Path,
    key_path: Path,
    bundle_tar_arg: str = "",
) -> int:
    sys.path.insert(0, str(REPO_ROOT / "store" / "common"))
    import wlflib  # type: ignore

    if not icon_path.is_file():
        raise SystemExit(f"HATA: Firefox ikon dosyasi bulunamadi: {icon_path}")
    if not key_path.is_file():
        raise SystemExit(f"HATA: RSA-2048 imzalama anahtari bulunamadi: {key_path}")

    print("[1/3] Mobil Firefox baslatici derleniyor (-DARCTIAN_FIREFOX_MOBILE, AArch64)...")
    elf_bytes = compile_mobile_launcher(launcher_src, elf_out)
    print(f"      ELF64 hazir: {elf_out} ({len(elf_bytes):,} bayt)")

    print("[2/3] AArch64 Firefox runtime paketi yukleniyor...")
    tar_bytes, tar_src = load_firefox_bundle_tar(bundle_tar_arg)
    tar_mb = len(tar_bytes) / (1024 * 1024)
    print(f"      Runtime kaynak: {tar_src} ({tar_mb:.2f} MiB)")

    icon_bytes = icon_path.read_bytes()
    key = wlflib.load_key(str(key_path))

    meta = {
        "name": "firefox_mobile",
        "title": "Firefox Mobile",
        "version": "161.0.1",
        "publisher": "Mozilla / Arctian Mobile",
        "category": "Internet",
        "role": "ui",
        "handles": "html,htm,svg,pdf",
        "w": 480,
        "h": 800,
        "resizable": True,
        "system": False,
        "permissions": ["fs", "net", "exec"],
    }

    mblk = wlflib._pack_meta(meta)
    payload_off = wlflib.HDR_SIZE + len(mblk) + len(icon_bytes)
    tar_offset = payload_off + len(elf_bytes)
    tar_size = len(tar_bytes)
    trailer = struct.pack("<8sQQ", ARCFX_MAGIC, tar_offset, tar_size)
    combined_payload = elf_bytes + tar_bytes + trailer

    if len(combined_payload) + payload_off + wlflib.SIG_TRAILER_LEN > wlflib.WLF_MAX_PACKAGE:
        raise SystemExit("HATA: Paket boyutu WLF_MAX_PACKAGE sinirini asiyor.")

    print("[3/3] WLF1 paketleniyor ve RSA-2048 ile imzalaniyor...")
    blob = wlflib.pack_ring3_elf(
        meta,
        combined_payload,
        icon=icon_bytes,
        key=key,
        sign_pkg=True,
    )

    info = wlflib.validate(blob)
    sig_ok = wlflib.verify_pkg(blob, key)
    if not sig_ok:
        raise SystemExit("HATA: RSA-2048 imza dogrulamasi basarisiz!")
    if info["id"] != "firefox_mobile":
        raise SystemExit(f"HATA: Beklenmeyen id={info['id']!r}")
    if info["title"] != "Firefox Mobile":
        raise SystemExit(f"HATA: Beklenmeyen title={info['title']!r}")
    if info["arch"] != "aarch64":
        raise SystemExit(f"HATA: Beklenmeyen arch={info['arch']!r}")
    if info["role"] != wlflib.WLF_ROLE_UI:
        raise SystemExit(f"HATA: Beklenmeyen role={info['role']!r}")
    if (info["win_w"], info["win_h"]) != (480, 800):
        raise SystemExit(f"HATA: Beklenmeyen pencere boyutu={info['win_w']}x{info['win_h']}")

    assert blob[-260:-256] == SIG_MAGIC, "ASG1 imza son eki eksik!"
    tr_magic, tr_off, tr_sz = struct.unpack("<8sQQ", blob[-284:-260])
    assert tr_magic == ARCFX_MAGIC and tr_off == tar_offset and tr_sz == tar_size
    assert blob[tr_off:tr_off + 2] == b"\x1f\x8b"

    wlf_out.parent.mkdir(parents=True, exist_ok=True)
    wlf_out.write_bytes(blob)

    print(
        f"OK  {wlf_out} ({len(blob) / (1024 * 1024):.2f} MiB) | "
        f"id={info['id']} title={info['title']!r} arch={info['arch']} "
        f"role=ui win={info['win_w']}x{info['win_h']} imza gecerli: {sig_ok}"
    )
    return 0


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="replace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(errors="replace")

    parser = argparse.ArgumentParser(
        description="Arctian Mobile (ARM64) icin Firefox Mobile .wlf paketini derler ve imzalar."
    )
    parser.add_argument(
        "--launcher",
        default=str(DEFAULT_LAUNCHER_SRC),
        help=f"Launcher C kaynagi (varsayilan: {DEFAULT_LAUNCHER_SRC})",
    )
    parser.add_argument(
        "--icon",
        default=str(DEFAULT_ICON_SVG),
        help=f"SVG ikon yolu (varsayilan: {DEFAULT_ICON_SVG})",
    )
    parser.add_argument(
        "--bundle-tar",
        default="",
        help="Opsiyonel AArch64 firefox_bundle.tar.gz yolu",
    )
    parser.add_argument(
        "--elf-out",
        default=str(DEFAULT_ELF_OUT),
        help=f"Ara ELF64 cikti yolu (varsayilan: {DEFAULT_ELF_OUT})",
    )
    parser.add_argument(
        "--out",
        default=str(DEFAULT_WLF_OUT),
        help=f"Cikti .wlf yolu (varsayilan: {DEFAULT_WLF_OUT})",
    )
    parser.add_argument(
        "--key",
        default=str(DEFAULT_KEY_FILE),
        help=f"RSA-2048 imzalama anahtari (varsayilan: {DEFAULT_KEY_FILE})",
    )

    args = parser.parse_args()
    return build_firefox_mobile_wlf(
        launcher_src=Path(args.launcher),
        icon_path=Path(args.icon),
        elf_out=Path(args.elf_out),
        wlf_out=Path(args.out),
        key_path=Path(args.key),
        bundle_tar_arg=args.bundle_tar,
    )


if __name__ == "__main__":
    raise SystemExit(main())
