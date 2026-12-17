#!/usr/bin/env python3
"""
Arctian Mobile - Pure Python 3 Android boot.img (v0 / v2) builder.

No external `mkbootimg` dependency is required.
Packs `build/mobile/Image` (and optional `--dtb` / `--cmdline` / `--ramdisk`)
into a valid `ANDROID!` boot image (`build/mobile/arctian-mobile-boot.img`),
after verifying the ARM64 kernel header magic (`ARM\\x64`) at offset 0x38.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import struct
import sys
from pathlib import Path
from typing import Optional


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_KERNEL = REPO_ROOT / "build" / "mobile" / "Image"
DEFAULT_OUT = REPO_ROOT / "build" / "mobile" / "arctian-mobile-boot.img"

BOOT_MAGIC = b"ANDROID!"
ARM64_MAGIC = b"ARM\x64"
ARM64_MAGIC_OFFSET = 0x38

BOOT_NAME_SIZE = 16
BOOT_ARGS_SIZE = 512
BOOT_EXTRA_ARGS_SIZE = 1024

BOOT_IMG_HDR_V0_SIZE = 1632  # 0x660
BOOT_IMG_HDR_V2_SIZE = 1660  # 0x67C


def parse_int_auto(val: str) -> int:
    return int(val, 0)


def pad_to_page(data: bytes, page_size: int) -> bytes:
    if not data:
        return b""
    rem = len(data) % page_size
    if rem == 0:
        return data
    return data + (b"\x00" * (page_size - rem))


def encode_os_version(os_version: Optional[str], os_patch_level: Optional[str]) -> int:
    a, b, c = 0, 0, 0
    if os_version:
        parts = os_version.split(".")
        if len(parts) > 3 or not all(p.isdigit() for p in parts):
            raise ValueError(f"Gecersiz --os-version bicimi: {os_version} (ornek: 14.0.0)")
        nums = [int(p) for p in parts] + [0, 0, 0]
        a, b, c = nums[0], nums[1], nums[2]
        if a >= 128 or b >= 128 or c >= 128:
            raise ValueError("os-version bilesenleri 127'den buyuk olamaz")

    y, m = 0, 0
    if os_patch_level:
        match = re.fullmatch(r"(\d{4})-(\d{2})(?:-\d{2})?", os_patch_level)
        if not match:
            raise ValueError(
                f"Gecersiz --os-patch-level bicimi: {os_patch_level} (ornek: 2025-01)"
            )
        year = int(match.group(1))
        month = int(match.group(2))
        if year < 2000 or year >= 2128 or not (1 <= month <= 12):
            raise ValueError(f"Gecersiz yama tarihi araligi: {os_patch_level}")
        y = year - 2000
        m = month

    version_bits = ((a << 14) | (b << 7) | c) & 0x1FFFFF
    patch_bits = ((y << 4) | m) & 0x7FF
    return (version_bits << 11) | patch_bits


def verify_arm64_image(kernel_bytes: bytes, kernel_path: Path) -> dict:
    if len(kernel_bytes) < 64:
        raise ValueError(
            f"Kernel Image cok kucuk ({len(kernel_bytes)} bayt): {kernel_path}. "
            "En az 64 baytlik ARM64 Image basligi bekleniyor."
        )
    magic = kernel_bytes[ARM64_MAGIC_OFFSET : ARM64_MAGIC_OFFSET + 4]
    if magic != ARM64_MAGIC:
        raise ValueError(
            f"ARM64 Image sihri dogrulanamadi ({kernel_path} @ 0x38): "
            f"beklenen {ARM64_MAGIC!r}, bulunan {magic!r}"
        )
    text_offset, image_size, flags = struct.unpack_from("<QQQ", kernel_bytes, 0x08)
    return {
        "text_offset": text_offset,
        "image_size": image_size,
        "flags": flags,
        "file_size": len(kernel_bytes),
    }


def split_cmdline(cmdline: str) -> tuple[bytes, bytes]:
    raw = cmdline.encode("utf-8")
    max_total = (BOOT_ARGS_SIZE - 1) + (BOOT_EXTRA_ARGS_SIZE - 1)
    if len(raw) > max_total:
        raise ValueError(
            f"cmdline cok uzun ({len(raw)} bayt, azami {max_total} bayt)"
        )
    primary = raw[: BOOT_ARGS_SIZE - 1]
    extra = raw[BOOT_ARGS_SIZE - 1 :]
    return primary.ljust(BOOT_ARGS_SIZE, b"\x00"), extra.ljust(BOOT_EXTRA_ARGS_SIZE, b"\x00")


def compute_boot_id(
    kernel: bytes,
    ramdisk: bytes,
    second: bytes,
    recovery_dtbo: bytes,
    dtb: bytes,
    header_version: int,
) -> bytes:
    h = hashlib.sha1()
    for blob in (kernel, ramdisk, second):
        h.update(blob)
        h.update(struct.pack("<I", len(blob)))
    if header_version >= 1:
        h.update(recovery_dtbo)
        h.update(struct.pack("<I", len(recovery_dtbo)))
    if header_version >= 2:
        h.update(dtb)
        h.update(struct.pack("<I", len(dtb)))
    return h.digest().ljust(32, b"\x00")


def build_boot_image(
    kernel: bytes,
    ramdisk: bytes = b"",
    second: bytes = b"",
    dtb: bytes = b"",
    cmdline: str = "",
    board: str = "ARCTIAN_MOBILE",
    page_size: int = 4096,
    base: int = 0x00000000,
    kernel_offset: int = 0x00080000,
    ramdisk_offset: int = 0x01000000,
    second_offset: int = 0x00F00000,
    tags_offset: int = 0x00000100,
    dtb_offset: int = 0x01F00000,
    header_version: int = 0,
    os_version_word: int = 0,
) -> bytes:
    if page_size not in (2048, 4096, 8192, 16384):
        raise ValueError(f"Desteklenmeyen page_size: {page_size} (2048/4096/8192/16384)")
    if header_version not in (0, 2):
        raise ValueError(f"Desteklenmeyen header_version: {header_version} (0 veya 2)")
    if header_version == 0 and dtb:
        raise ValueError("header_version=0 DTB bolumunu desteklemez; --header-version 2 kullanin")

    board_bytes = board.encode("utf-8")[: BOOT_NAME_SIZE - 1].ljust(BOOT_NAME_SIZE, b"\x00")
    cmdline_prim, cmdline_extra = split_cmdline(cmdline)
    recovery_dtbo = b""
    img_id = compute_boot_id(kernel, ramdisk, second, recovery_dtbo, dtb, header_version)

    kernel_addr = (base + kernel_offset) & 0xFFFFFFFF
    ramdisk_addr = (base + ramdisk_offset) & 0xFFFFFFFF
    second_addr = (base + second_offset) & 0xFFFFFFFF
    tags_addr = (base + tags_offset) & 0xFFFFFFFF
    dtb_addr = (base + dtb_offset) & 0xFFFFFFFFFFFFFFFF

    hdr_v0 = struct.pack(
        "<8sIIIIIIIIII16s512s32s1024s",
        BOOT_MAGIC,
        len(kernel),
        kernel_addr,
        len(ramdisk),
        ramdisk_addr,
        len(second),
        second_addr,
        tags_addr,
        page_size,
        header_version,
        os_version_word,
        board_bytes,
        cmdline_prim,
        img_id,
        cmdline_extra,
    )
    assert len(hdr_v0) == BOOT_IMG_HDR_V0_SIZE

    if header_version == 2:
        hdr_v12 = struct.pack(
            "<IQIIQ",
            0,                   # recovery_dtbo_size
            0,                   # recovery_dtbo_offset
            BOOT_IMG_HDR_V2_SIZE,
            len(dtb),
            dtb_addr,
        )
        header = hdr_v0 + hdr_v12
        assert len(header) == BOOT_IMG_HDR_V2_SIZE
    else:
        header = hdr_v0

    chunks = [
        pad_to_page(header, page_size),
        pad_to_page(kernel, page_size),
        pad_to_page(ramdisk, page_size),
        pad_to_page(second, page_size),
    ]
    if header_version == 2:
        chunks.append(pad_to_page(dtb, page_size))

    return b"".join(chunks)


def verify_boot_image(img_bytes: bytes) -> dict:
    if len(img_bytes) < BOOT_IMG_HDR_V0_SIZE:
        raise ValueError("Olusturulan boot.img cok kucuk")
    magic, ksz, kaddr, rsz, raddr, ssz, saddr, taddr, psz, hver = struct.unpack_from(
        "<8sIIIIIIIII", img_bytes, 0
    )
    if magic != BOOT_MAGIC:
        raise ValueError(f"Gecersiz boot.img sihri: {magic!r}")
    dtb_sz = 0
    dtb_addr = 0
    if hver >= 2:
        _, _, hdr_sz, dtb_sz, dtb_addr = struct.unpack_from("<IQIIQ", img_bytes, BOOT_IMG_HDR_V0_SIZE)
        if hdr_sz != BOOT_IMG_HDR_V2_SIZE:
            raise ValueError(f"Beklenmeyen v2 baslik boyutu: {hdr_sz}")
    return {
        "magic": magic.decode("ascii"),
        "header_version": hver,
        "page_size": psz,
        "kernel_size": ksz,
        "kernel_addr": kaddr,
        "ramdisk_size": rsz,
        "tags_addr": taddr,
        "dtb_size": dtb_sz,
        "dtb_addr": dtb_addr,
        "total_size": len(img_bytes),
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Arctian Mobile saf Python 3 Android boot.img (v0/v2) olusturucu."
    )
    parser.add_argument(
        "--kernel",
        default=str(DEFAULT_KERNEL),
        help=f"ARM64 Image yolu (varsayilan: {DEFAULT_KERNEL})",
    )
    parser.add_argument("--dtb", help="Opsiyonel Device Tree Blob (.dtb) yolu (v2 gerektirir)")
    parser.add_argument("--ramdisk", help="Opsiyonel ramdisk.cpio.gz yolu")
    parser.add_argument("--second", help="Opsiyonel second stage bootloader yolu")
    parser.add_argument("--cmdline", default="", help="Kernel komut satiri")
    parser.add_argument("--board", default="ARCTIAN_MOBILE", help="Board/urun adi (en fazla 15 bayt)")
    parser.add_argument("--pagesize", type=parse_int_auto, default=4096, help="Sayfa boyutu (varsayilan: 4096)")
    parser.add_argument("--base", type=parse_int_auto, default=0x00000000, help="Fiziksel taban adresi")
    parser.add_argument("--kernel-offset", type=parse_int_auto, default=0x00080000)
    parser.add_argument("--ramdisk-offset", type=parse_int_auto, default=0x01000000)
    parser.add_argument("--second-offset", type=parse_int_auto, default=0x00F00000)
    parser.add_argument("--tags-offset", type=parse_int_auto, default=0x00000100)
    parser.add_argument("--dtb-offset", type=parse_int_auto, default=0x01F00000)
    parser.add_argument(
        "--header-version",
        type=int,
        choices=(0, 2),
        default=None,
        help="Android boot header surumu (0 veya 2; --dtb verilirse otomatik 2)",
    )
    parser.add_argument("--os-version", help="Android surumu (ornek: 14.0.0)")
    parser.add_argument("--os-patch-level", help="Guvenlik yama tarihi (ornek: 2025-01)")
    parser.add_argument(
        "-o",
        "--out",
        default=str(DEFAULT_OUT),
        help=f"Cikti boot.img yolu (varsayilan: {DEFAULT_OUT})",
    )
    args = parser.parse_args()

    kernel_path = Path(args.kernel)
    if not kernel_path.is_file():
        sys.stderr.write(f"HATA: Kernel Image bulunamadi: {kernel_path}\n")
        return 1

    kernel_bytes = kernel_path.read_bytes()
    try:
        arm64_info = verify_arm64_image(kernel_bytes, kernel_path)
    except ValueError as exc:
        sys.stderr.write(f"HATA: {exc}\n")
        return 1

    dtb_bytes = b""
    if args.dtb:
        dtb_path = Path(args.dtb)
        if not dtb_path.is_file():
            sys.stderr.write(f"HATA: DTB dosyasi bulunamadi: {dtb_path}\n")
            return 1
        dtb_bytes = dtb_path.read_bytes()

    ramdisk_bytes = b""
    if args.ramdisk:
        rd_path = Path(args.ramdisk)
        if not rd_path.is_file():
            sys.stderr.write(f"HATA: Ramdisk bulunamadi: {rd_path}\n")
            return 1
        ramdisk_bytes = rd_path.read_bytes()

    second_bytes = b""
    if args.second:
        sec_path = Path(args.second)
        if not sec_path.is_file():
            sys.stderr.write(f"HATA: Second stage bulunamadi: {sec_path}\n")
            return 1
        second_bytes = sec_path.read_bytes()

    header_version = args.header_version
    if header_version is None:
        header_version = 2 if dtb_bytes else 0

    try:
        os_ver_word = encode_os_version(args.os_version, args.os_patch_level)
        boot_bytes = build_boot_image(
            kernel=kernel_bytes,
            ramdisk=ramdisk_bytes,
            second=second_bytes,
            dtb=dtb_bytes,
            cmdline=args.cmdline,
            board=args.board,
            page_size=args.pagesize,
            base=args.base,
            kernel_offset=args.kernel_offset,
            ramdisk_offset=args.ramdisk_offset,
            second_offset=args.second_offset,
            tags_offset=args.tags_offset,
            dtb_offset=args.dtb_offset,
            header_version=header_version,
            os_version_word=os_ver_word,
        )
        summary = verify_boot_image(boot_bytes)
    except ValueError as exc:
        sys.stderr.write(f"HATA: {exc}\n")
        return 1

    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(boot_bytes)

    print("=== Arctian Mobile boot.img Olusturuldu ===")
    print(f"Kernel Image   : {kernel_path} ({arm64_info['file_size']} bayt, ARM\\x64 dogrulandi)")
    print(f"Cikti Dosyasi  : {out_path} ({summary['total_size']} bayt)")
    print(f"Header Surumu  : v{summary['header_version']} (page_size={summary['page_size']})")
    print(f"DTB Boyutu     : {summary['dtb_size']} bayt")
    print(f"Cmdline        : {args.cmdline or '(bos)'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
