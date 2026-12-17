#!/usr/bin/env python3
"""
Arctian Mobile (No-SIM, No-Camera) - AArch64 .WLF uygulama paketi toplayici.

`build/wlf/` altindaki gecerli `aarch64` `.wlf` paketlerini (ozellikle
`firefox-aarch64.wlf` ve temel sistem/masaustu uygulamalarini) dogrular,
`build/mobile/apps/` dizinine kopyalar, `manifest.json` uretir ve telefona
gonderilmeye hazir uygulamalari Turkce ozet tablosuyla listeler.
"""

from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import os
import shutil
import struct
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_SRC_DIR = REPO_ROOT / "build" / "wlf"
DEFAULT_OUT_DIR = REPO_ROOT / "build" / "mobile" / "apps"
DEVICE_APPS_DIR = "/data/local/tmp/arctian/apps/"

# include/arctian/wlf.h ile birebir ayni sabitler ve baslik yerlesimi.
WLF_MAGIC = 0x31464C57  # "WLF1" (little-endian)
WLF_VERSION = 1
WLF_KIND_NATIVE = 0
WLF_KIND_SCRIPT = 1

WLF_ROLE_UI = 0
WLF_ROLE_CLI = 1
WLF_ROLE_RUNTIME = 2
ROLE_BY_ID = {
    WLF_ROLE_UI: "ui",
    WLF_ROLE_CLI: "cli",
    WLF_ROLE_RUNTIME: "runtime",
}

WLF_META_MAGIC = 0x4D464C57  # "WLFM"
WLF_META_HDR = 6

WLF_NAME_LEN = 32
WLF_TITLE_LEN = 64
WLF_VER_LEN = 16
WLF_AUTHOR_LEN = 40
WLF_CATEGORY_LEN = 24

WLF_FLAG_RING3_ELF = 0x0400

SIG_MAGIC = b"ASG1"
SIG_RSA_LEN = 256
SIG_TRAILER_LEN = len(SIG_MAGIC) + SIG_RSA_LEN

ELF_MAGIC = b"\x7fELF"
ELF_CLASS_64 = 2
EM_AARCH64 = 183

HDR_FMT = "<IHHHHiiIIIIIIII%ds%ds%ds%ds%ds" % (
    WLF_NAME_LEN,
    WLF_TITLE_LEN,
    WLF_VER_LEN,
    WLF_AUTHOR_LEN,
    WLF_CATEGORY_LEN,
)
HDR_SIZE = struct.calcsize(HDR_FMT)  # 228 bayt


def _cstr(raw: bytes) -> str:
    return raw.split(b"\x00", 1)[0].decode("utf-8", "replace")


def _name_ok(name: str) -> bool:
    if not name or len(name) >= WLF_NAME_LEN:
        return False
    return all(
        ("a" <= c <= "z")
        or ("A" <= c <= "Z")
        or ("0" <= c <= "9")
        or c in "-_"
        for c in name
    )


def compute_sha256(path: Path) -> str:
    """Dosyanin SHA-256 ozetini bellek dostu blok okuma ile hesaplar."""
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def verify_wlf_checksum(path: Path, icon_off: int, icon_len: int, payload_off: int, payload_len: int, expected: int) -> bool:
    """Opsiyonel olarak ikon + payload uzerinde wlf_checksum() dogrular."""
    s = 0x12345678
    with path.open("rb") as f:
        for off, length in ((icon_off, icon_len), (payload_off, payload_len)):
            if length <= 0:
                continue
            f.seek(off)
            rem = length
            while rem > 0:
                chunk = f.read(min(rem, 1024 * 1024))
                if not chunk:
                    return False
                for b in chunk:
                    s = ((s << 1) ^ (s >> 31) ^ b) & 0xFFFFFFFF
                rem -= len(chunk)
    return s == expected


def format_size(num_bytes: int) -> str:
    if num_bytes >= 1024 * 1024:
        return f"{num_bytes / (1024 * 1024):.2f} MiB"
    if num_bytes >= 1024:
        return f"{num_bytes / 1024:.1f} KiB"
    return f"{num_bytes} B"


def inspect_aarch64_wlf(path: Path, verify_checksum: bool = False) -> Tuple[Optional[Dict[str, Any]], Optional[str]]:
    """
    Bir `.wlf` dosyasinin WLF1 basligini ve AArch64 mimari etiketini dogrular.
    Gecerli AArch64 paketiyse (meta_dict, None), aksi halde (None, neden) doner.
    """
    file_size = path.stat().st_size
    if file_size < HDR_SIZE:
        return None, "dosya WLF1 basligindan kucuk"

    with path.open("rb") as f:
        hdr_bytes = f.read(HDR_SIZE)
        (
            magic,
            version,
            kind,
            flags,
            role,
            win_w,
            win_h,
            _load_addr,
            _image_size,
            _bss_size,
            _entry_off,
            payload_off,
            payload_len,
            icon_len,
            checksum,
            name_b,
            title_b,
            ver_b,
            author_b,
            cat_b,
        ) = struct.unpack(HDR_FMT, hdr_bytes)

        if magic != WLF_MAGIC:
            return None, f"gecersiz WLF sihri ({hdr_bytes[:4]!r})"
        if version != WLF_VERSION:
            return None, f"desteklenmeyen WLF surumu ({version})"
        if kind not in (WLF_KIND_NATIVE, WLF_KIND_SCRIPT):
            return None, f"gecersiz WLF turu ({kind})"
        if role > WLF_ROLE_RUNTIME:
            return None, f"gecersiz WLF rolu ({role})"

        # Opsiyonel ASG1 RSA-2048 imza son ekini kontrol et.
        signed = False
        body_len = file_size
        if file_size > SIG_TRAILER_LEN:
            f.seek(file_size - SIG_TRAILER_LEN)
            if f.read(len(SIG_MAGIC)) == SIG_MAGIC:
                signed = True
                body_len = file_size - SIG_TRAILER_LEN

        if payload_len == 0 or payload_off < HDR_SIZE or payload_off + payload_len > body_len:
            return None, "gecersiz payload sinirlari"

        # Opsiyonel WLFM meta blogunu oku.
        meta: Dict[str, str] = {}
        meta_total = 0
        if body_len >= HDR_SIZE + WLF_META_HDR:
            f.seek(HDR_SIZE)
            m_hdr = f.read(WLF_META_HDR)
            m_magic, m_len = struct.unpack("<IH", m_hdr)
            if m_magic == WLF_META_MAGIC:
                if HDR_SIZE + WLF_META_HDR + m_len > body_len:
                    return None, "WLFM meta blogu paket boyutunu asiyor"
                meta_raw = f.read(m_len).decode("utf-8", "replace")
                for line in meta_raw.splitlines():
                    if "=" in line:
                        k, v = line.split("=", 1)
                        meta[k.strip()] = v.strip()
                meta_total = WLF_META_HDR + m_len

        icon_off = HDR_SIZE + meta_total
        if icon_off + icon_len > body_len or payload_off < icon_off + icon_len:
            return None, "ikon ile payload sinirlari tutarsiz"

        name = _cstr(name_b)
        if not _name_ok(name):
            return None, f"gecersiz uygulama adi ({name!r})"

        # AArch64 mimari ve dosya adi dogrulamasi.
        has_aarch64_name = "-aarch64.wlf" in path.name.lower() or path.name.lower().endswith("-arm64.wlf")
        e_machine = 0
        arch = "unknown"

        if flags & WLF_FLAG_RING3_ELF:
            if payload_len < 64:
                return None, "ELF64 payload cok kucuk"
            f.seek(payload_off)
            elf_hdr = f.read(24)
            if elf_hdr[:4] != ELF_MAGIC or elf_hdr[4] != ELF_CLASS_64:
                return None, "payload gecerli ELF64 degil"
            e_machine = struct.unpack_from("<H", elf_hdr, 18)[0]
            if e_machine == EM_AARCH64:
                arch = "aarch64"
            elif e_machine == 62:
                arch = "x86_64"
            else:
                arch = f"elf({e_machine})"
        else:
            arch = meta.get("arch", "x86_64" if kind == WLF_KIND_NATIVE else "script").lower()

        if arch != "aarch64" or not has_aarch64_name:
            return None, f"AArch64 paketi degil (arch={arch}, dosya={path.name})"

    if verify_checksum:
        if not verify_wlf_checksum(path, icon_off, icon_len, payload_off, payload_len, checksum):
            return None, "wlf_checksum uyusmazligi"

    sha256_hex = compute_sha256(path)
    info: Dict[str, Any] = {
        "name": name,
        "title": _cstr(title_b) or name,
        "version": _cstr(ver_b) or "1.0",
        "author": _cstr(author_b) or "Arctian",
        "category": _cstr(cat_b) or "Genel",
        "role": ROLE_BY_ID.get(role, "ui"),
        "arch": "aarch64",
        "e_machine": e_machine,
        "signed": signed,
        "win_w": win_w,
        "win_h": win_h,
        "filename": path.name,
        "size": file_size,
        "sha256": sha256_hex,
    }
    return info, None


def copy_if_changed(src: Path, dst: Path, expected_sha256: str) -> str:
    """Hedef dosya ayni boyut ve SHA-256'ya sahipse kopyalamayi atlar."""
    if dst.is_file() and dst.stat().st_size == src.stat().st_size:
        if compute_sha256(dst) == expected_sha256:
            return "guncel"
    shutil.copy2(src, dst)
    return "kopyalandi"


def print_summary_table(
    apps: List[Dict[str, Any]],
    out_dir: Path,
    manifest_path: Path,
    firefox_included: bool,
    firefox_mobile_included: bool,
) -> None:
    print("\n=== Arctian Mobile AArch64 .WLF Uygulama Paketi Ozeti ===")
    print(f"Hedef Klasor    : {out_dir}")
    print(f"Manifest        : {manifest_path}")
    print(f"Cihaz Hedef Yol : {DEVICE_APPS_DIR}")
    print(f"Firefox AArch64 : {'DAHIL (firefox-aarch64.wlf)' if firefox_included else 'EKSIK!'}")
    print(f"Firefox Mobile  : {'DAHIL (firefox-mobile-aarch64.wlf)' if firefox_mobile_included else 'EKSIK!'}")
    print("")

    headers = ("#", "Uygulama", "Dosya Adi", "Surum", "Boyut", "Mimari", "Durum")
    rows: List[Tuple[str, ...]] = []
    for idx, app in enumerate(apps, start=1):
        rows.append((
            str(idx),
            app["name"],
            app["filename"],
            app["version"],
            format_size(app["size"]),
            app["arch"],
            "HAZIR",
        ))

    widths = [len(h) for h in headers]
    for r in rows:
        for i, col in enumerate(r):
            widths[i] = max(widths[i], len(col))

    def fmt_row(cols: Tuple[str, ...]) -> str:
        padded = []
        for i, c in enumerate(cols):
            if i in (0, 4):
                padded.append(c.rjust(widths[i]))
            else:
                padded.append(c.ljust(widths[i]))
        return " | ".join(padded)

    sep = "-+-".join("-" * w for w in widths)
    print(fmt_row(headers))
    print(sep)
    for r in rows:
        print(fmt_row(r))
    print(sep)

    total_bytes = sum(a["size"] for a in apps)
    print(
        f"Toplam: {len(apps)} adet AArch64 .wlf uygulamasi telefona aktarilmaya hazir "
        f"({format_size(total_bytes)} / {total_bytes:,} bayt).\n"
    )


def pack_mobile_apps(src_dir: Path, out_dir: Path, verify_checksum: bool = False) -> int:
    if not src_dir.is_dir():
        sys.stderr.write(f"HATA: Kaynak WLF dizini bulunamadi: {src_dir}\n")
        return 1

    out_dir.mkdir(parents=True, exist_ok=True)

    candidates = sorted(p for p in src_dir.glob("*.wlf") if p.is_file())
    if not candidates and not any(out_dir.glob("*.wlf")):
        sys.stderr.write(f"HATA: Kaynak dizinde hic .wlf dosyasi bulunamadi: {src_dir}\n")
        return 1

    apps_by_name: Dict[str, Dict[str, Any]] = {}
    skipped: List[Tuple[str, str]] = []

    for wlf_path in candidates:
        is_aarch64_named = "-aarch64.wlf" in wlf_path.name.lower() or "-arm64.wlf" in wlf_path.name.lower()
        info, err = inspect_aarch64_wlf(wlf_path, verify_checksum=verify_checksum)
        if info is None:
            if is_aarch64_named:
                skipped.append((wlf_path.name, err or "bilinmeyen hata"))
            continue

        dst_path = out_dir / wlf_path.name
        copy_if_changed(wlf_path, dst_path, info["sha256"])
        apps_by_name[wlf_path.name] = info

    # Hedef klasorde dogrudan derlenmis/hazirlanmis mobil .wlf paketlerini
    # (or. firefox-mobile-aarch64.wlf, arctian_notlar-aarch64.wlf) silme, dogrula ve manifeste ekle.
    for existing in sorted(p for p in out_dir.glob("*.wlf") if p.is_file()):
        if existing.name in apps_by_name:
            continue
        info, err = inspect_aarch64_wlf(existing, verify_checksum=verify_checksum)
        if info is None:
            skipped.append((existing.name, err or "bilinmeyen hata"))
            continue
        apps_by_name[existing.name] = info

    apps = [apps_by_name[name] for name in sorted(apps_by_name)]

    if skipped:
        for fname, reason in skipped:
            sys.stderr.write(f"UYARI: {fname} atlandi -> {reason}\n")

    if not apps:
        sys.stderr.write(f"HATA: {src_dir} veya {out_dir} icinde gecerli AArch64 .wlf paketi bulunamadi.\n")
        return 1

    firefox_desktop_included = any(a["filename"] == "firefox-aarch64.wlf" for a in apps)
    firefox_mobile_included = any(a["filename"] == "firefox-mobile-aarch64.wlf" for a in apps)
    firefox_included = firefox_desktop_included or firefox_mobile_included
    total_bytes = sum(a["size"] for a in apps)

    manifest = {
        "schema": "arctian.mobile.apps/v1",
        "arch": "aarch64",
        "generated_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "source_dir": str(src_dir),
        "target_device_dir": DEVICE_APPS_DIR.rstrip("/"),
        "total_apps": len(apps),
        "total_bytes": total_bytes,
        "firefox_included": firefox_included,
        "firefox_filename": (
            "firefox-aarch64.wlf"
            if firefox_desktop_included
            else ("firefox-mobile-aarch64.wlf" if firefox_mobile_included else None)
        ),
        "firefox_mobile_included": firefox_mobile_included,
        "firefox_mobile_filename": "firefox-mobile-aarch64.wlf" if firefox_mobile_included else None,
        "apps": apps,
    }

    manifest_path = out_dir / "manifest.json"
    manifest_path.write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )

    print_summary_table(apps, out_dir, manifest_path, firefox_desktop_included, firefox_mobile_included)
    return 0


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="replace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(errors="replace")

    parser = argparse.ArgumentParser(
        description="Arctian Mobile AArch64 .WLF uygulama paketlerini dogrular ve build/mobile/apps/ altina hazirlar."
    )
    parser.add_argument(
        "--src",
        default=str(DEFAULT_SRC_DIR),
        help=f"Kaynak .wlf klasoru (varsayilan: {DEFAULT_SRC_DIR})",
    )
    parser.add_argument(
        "--out",
        default=str(DEFAULT_OUT_DIR),
        help=f"Cikti mobil uygulama klasoru (varsayilan: {DEFAULT_OUT_DIR})",
    )
    parser.add_argument(
        "--verify-checksum",
        action="store_true",
        help="Her paket icin tam byte-duzeyi wlf_checksum() dogrulamasi da calistir",
    )

    args = parser.parse_args()
    return pack_mobile_apps(
        src_dir=Path(args.src),
        out_dir=Path(args.out),
        verify_checksum=args.verify_checksum,
    )


if __name__ == "__main__":
    sys.exit(main())
