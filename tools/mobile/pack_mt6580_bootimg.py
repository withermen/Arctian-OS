#!/usr/bin/env python3
"""Pack Android-free Arctian OS Mobile boot.img for MediaTek MT6580 (M9/s13).

Takes the device's original stock_boot.img (preserving its exact MT6580 zImage
kernel, load addresses, page_size, and cmdline), discards the Android ramdisk
completely, and builds a minimal initramfs containing ONLY:
  - /init                (our static 32-bit ARMv7 Arctian OS Mobile binary)
  - /lib/modules/*.ko    (MT6580 Wi-Fi / BT kernel modules)
  - /lib/firmware/*      (MT6580 Wi-Fi / BT firmware blobs)
  - /dev, /proc, /sys, /tmp, /userdata, /data mountpoints
"""

import argparse
import gzip
import hashlib
import io
import os
import struct
import sys
from pathlib import Path

BOOT_MAGIC = b"ANDROID!"


def parse_boot_img(data: bytes) -> dict:
    if len(data) < 608 or data[:8] != BOOT_MAGIC:
        raise ValueError("Gecersiz boot.img: ANDROID! basligi bulunamadi")

    (
        kernel_size,
        kernel_addr,
        ramdisk_size,
        ramdisk_addr,
        second_size,
        second_addr,
        tags_addr,
        page_size,
        header_version,
        os_version,
    ) = struct.unpack_from("<10I", data, 8)

    name = data[48:64].split(b"\x00", 1)[0].decode("latin1", errors="ignore")
    cmdline = data[64:576].split(b"\x00", 1)[0].decode("latin1", errors="ignore")
    extra_cmdline = data[608:1632].split(b"\x00", 1)[0].decode("latin1", errors="ignore") if len(data) >= 1632 else ""

    def align(n: int) -> int:
        return ((n + page_size - 1) // page_size) * page_size

    k_off = page_size
    r_off = k_off + align(kernel_size)
    s_off = r_off + align(ramdisk_size)

    return {
        "kernel": data[k_off : k_off + kernel_size],
        "kernel_addr": kernel_addr,
        "ramdisk_addr": ramdisk_addr,
        "second": data[s_off : s_off + second_size] if second_size else b"",
        "second_addr": second_addr,
        "tags_addr": tags_addr,
        "page_size": page_size,
        "header_version": header_version,
        "os_version": os_version,
        "name": name,
        "cmdline": (cmdline + (" " + extra_cmdline if extra_cmdline else "")).strip(),
    }


def _cpio_entry(path: str, mode: int, content: bytes = b"", ino: int = 1, rdevmaj: int = 0, rdevmin: int = 0) -> bytes:
    name_bytes = path.encode("utf-8") + b"\x00"
    filesize = len(content)
    hdr = (
        f"070701"
        f"{ino:08x}{mode:08x}{0:08x}{0:08x}"
        f"{1:08x}{0:08x}{filesize:08x}"
        f"{0:08x}{0:08x}{rdevmaj:08x}{rdevmin:08x}"
        f"{len(name_bytes):08x}{0:08x}"
    ).encode("ascii")
    out = hdr + name_bytes
    while len(out) % 4:
        out += b"\x00"
    out += content
    while len(out) % 4:
        out += b"\x00"
    return out


def build_initramfs(init_bin: Path, blobs_dir: Path) -> bytes:
    buf = io.BytesIO()
    ino = 1

    # Minimal POSIX directory layout for PID 1
    for d in ("dev", "dev/graphics", "dev/input", "dev/block", "proc", "sys", "tmp", "system", "userdata", "data", "lib", "lib/modules", "lib/firmware"):
        buf.write(_cpio_entry(d, 0o040755, b"", ino))
        ino += 1

    # Pre-create /dev/null and /dev/console so Bionic __libc_init never aborts as PID 1
    buf.write(_cpio_entry("dev/null", 0o020666, b"", ino, rdevmaj=1, rdevmin=3)); ino += 1
    buf.write(_cpio_entry("dev/console", 0o020600, b"", ino, rdevmaj=5, rdevmin=1)); ino += 1
    buf.write(_cpio_entry("dev/kmsg", 0o020644, b"", ino, rdevmaj=1, rdevmin=11)); ino += 1

    # /init -> static 32-bit ARMv7 Arctian OS Mobile binary
    buf.write(_cpio_entry("init", 0o100755, init_bin.read_bytes(), ino))
    ino += 1

    # Optional MT6580 Wi-Fi / BT kernel modules & firmware
    mod_dir = blobs_dir / "modules"
    if mod_dir.is_dir():
        for f in sorted(mod_dir.glob("*.ko")):
            buf.write(_cpio_entry(f"lib/modules/{f.name}", 0o100644, f.read_bytes(), ino))
            ino += 1

    fw_dir = blobs_dir / "firmware"
    if fw_dir.is_dir():
        for f in sorted(fw_dir.iterdir()):
            if f.is_file():
                buf.write(_cpio_entry(f"lib/firmware/{f.name}", 0o100644, f.read_bytes(), ino))
                ino += 1

    buf.write(_cpio_entry("TRAILER!!!", 0, b"", 0))
    raw = buf.getvalue()
    while len(raw) % 512:
        raw += b"\x00"
    return gzip.compress(raw, compresslevel=6)


def pack_boot_img(stock: dict, ramdisk: bytes) -> bytes:
    page_size = stock["page_size"]
    kernel = stock["kernel"]
    second = stock["second"]

    def pad(b: bytes) -> bytes:
        rem = len(b) % page_size
        return b if rem == 0 else b + b"\x00" * (page_size - rem)

    # Keep cmdline clean (preserve exact stock MT6580 kernel args)
    cmdline = stock["cmdline"]

    cmd_main = cmdline[:511].encode("latin1")
    cmd_extra = cmdline[511:1534].encode("latin1") if len(cmdline) > 511 else b""

    sha = hashlib.sha1()
    sha.update(kernel)
    sha.update(struct.pack("<I", len(kernel)))
    sha.update(ramdisk)
    sha.update(struct.pack("<I", len(ramdisk)))
    sha.update(second)
    sha.update(struct.pack("<I", len(second)))
    digest = sha.digest().ljust(32, b"\x00")

    hdr = bytearray(page_size)
    hdr[0:8] = BOOT_MAGIC
    struct.pack_into(
        "<10I",
        hdr,
        8,
        len(kernel),
        stock["kernel_addr"],
        len(ramdisk),
        stock["ramdisk_addr"],
        len(second),
        stock["second_addr"],
        stock["tags_addr"],
        page_size,
        0,  # header_version v0 (MT6580 LK compatible)
        stock["os_version"],
    )
    name_b = b"ArctianMobile"[:15]
    hdr[48 : 48 + len(name_b)] = name_b
    hdr[64 : 64 + len(cmd_main)] = cmd_main
    hdr[576:608] = digest
    if cmd_extra:
        hdr[608 : 608 + len(cmd_extra)] = cmd_extra

    out = bytes(hdr) + pad(kernel) + pad(ramdisk)
    if second:
        out += pad(second)
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description="Pack MT6580 Android-free Arctian OS Mobile boot.img")
    ap.add_argument("--stock-boot", required=True, type=Path)
    ap.add_argument("--init", default=Path("build/mobile_mt6580/arctian_init"), type=Path)
    ap.add_argument("--blobs", default=None, type=Path)
    ap.add_argument("--out", default=Path("build/mobile_mt6580/arctian-mt6580-boot.img"), type=Path)
    args = ap.parse_args()

    stock = parse_boot_img(args.stock_boot.read_bytes())
    ramdisk = build_initramfs(args.init, args.blobs if args.blobs else Path("__none__"))
    boot_img = pack_boot_img(stock, ramdisk)

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(boot_img)

    print("=== Arctian OS Mobile MT6580 boot.img Hazir ===")
    print(f"Stock Kernel : {len(stock['kernel'])} bayt @ 0x{stock['kernel_addr']:08x}")
    print(f"Arctian Ramd : {len(ramdisk)} bayt (gzip cpio, PID 1 = arctian_init)")
    print(f"Cikti        : {args.out} ({len(boot_img)} bayt / {len(boot_img)/1048576:.2f} MiB)")
    print(f"Cmdline      : {stock['cmdline']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
