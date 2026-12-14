#!/usr/bin/env python3
"""Build a 64 MB (or 128 MB) MBR + FAT32 Raspberry Pi 4 boot image (Raspberry Pi Imager compatible)."""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

SECTOR_SIZE = 512
PART_START_LBA = 2048                                       # 1 MiB aligned

PREINSTALL_AARCH64_APPS = [
    ("rpi_diag-aarch64.wlf", "rpi_diag.wlf"),
    ("terminal-aarch64.wlf", "terminal.wlf"),
    ("dosya-aarch64.wlf",    "dosya.wlf"),
    ("metin-aarch64.wlf",    "metin.wlf"),
    ("sistem-aarch64.wlf",   "sistem.wlf"),
    ("foto-aarch64.wlf",     "foto.wlf"),
    ("takvim-aarch64.wlf",   "takvim.wlf"),
    ("hesap-aarch64.wlf",    "hesap.wlf"),
    ("medya-aarch64.wlf",    "medya.wlf"),
    ("gl_cube-aarch64.wlf",  "gl_cube.wlf"),
]


def build_mbr(part_start: int, part_sectors: int) -> bytes:
    mbr = bytearray(SECTOR_SIZE)
    # 4-byte disk signature at 0x1B8 ('ARCT')
    struct.pack_into("<I", mbr, 0x1B8, 0x54435241)
    # Partition 1 entry at 0x1BE (16 bytes): bootable FAT32 LBA (0x0C)
    entry = struct.pack(
        "<BBBBBBBBII",
        0x80,             # Boot indicator (active)
        0x20, 0x21, 0x00, # Start CHS (LBA 2048)
        0x0C,             # Partition type: W95 FAT32 (LBA)
        0xFE, 0xFF, 0xFF, # End CHS (LBA sentinel)
        part_start,       # First LBA
        part_sectors,     # Total sectors
    )
    mbr[0x1BE:0x1CE] = entry
    # MBR boot signature
    mbr[510] = 0x55
    mbr[511] = 0xAA
    return bytes(mbr)


def run_cmd(cmd):
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if res.returncode != 0:
        sys.stderr.write(f"Command failed ({res.returncode}): {' '.join(cmd)}\n")
        if res.stdout:
            sys.stderr.write(res.stdout + "\n")
        if res.stderr:
            sys.stderr.write(res.stderr + "\n")
        sys.exit(res.returncode)
    return res


def main():
    parser = argparse.ArgumentParser(description="Create MBR+FAT32 image for Raspberry Pi 4")
    parser.add_argument("--kernel", default="build/rpi4/kernel8.img", help="Path to kernel8.img")
    parser.add_argument("--config", default="boot/rpi4/config.txt", help="Path to config.txt")
    parser.add_argument("--fw-dir", default="boot/rpi4/firmware", help="Path to RPi4 firmware dir")
    parser.add_argument("--apps-dir", default="build/wlf", help="Path to built *-aarch64.wlf apps dir")
    parser.add_argument("--out", default="build/arctian-1.5.0-rpi4.img", help="Output .img path")
    args = parser.parse_args()

    boot_files = [
        os.path.join(args.fw_dir, "start4.elf"),
        os.path.join(args.fw_dir, "fixup4.dat"),
        os.path.join(args.fw_dir, "bcm2711-rpi-4-b.dtb"),
        args.config,
        args.kernel,
    ]
    for path in boot_files:
        if not os.path.isfile(path):
            sys.stderr.write(f"ERROR: Missing required boot file: {path}\n")
            sys.exit(1)

    brcm_dir = os.path.join(args.fw_dir, "brcm")
    brcm_files = []
    if os.path.isdir(brcm_dir):
        brcm_files = [
            os.path.join(brcm_dir, name)
            for name in sorted(os.listdir(brcm_dir))
            if os.path.isfile(os.path.join(brcm_dir, name))
        ]

    app_files = []
    if args.apps_dir and os.path.isdir(args.apps_dir):
        for src_name, dst_name in PREINSTALL_AARCH64_APPS:
            src_path = os.path.join(args.apps_dir, src_name)
            if os.path.isfile(src_path):
                app_files.append((src_path, dst_name))

    payload_bytes = (
        sum(os.path.getsize(p) for p in boot_files)
        + sum(os.path.getsize(p) for p in brcm_files)
        + sum(os.path.getsize(src) for src, _ in app_files)
    )
    img_size_mb = 128 if payload_bytes > (60 * 1024 * 1024) else 64
    total_sectors = (img_size_mb * 1024 * 1024) // SECTOR_SIZE
    part_sectors = total_sectors - PART_START_LBA

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    part_bytes = part_sectors * SECTOR_SIZE

    with tempfile.TemporaryDirectory() as tmpdir:
        part_img = os.path.join(tmpdir, "fat32_part.img")
        with open(part_img, "wb") as f:
            f.truncate(part_bytes)

        # Format FAT32 (1 sector/cluster ensures >65525 clusters on >=63 MiB partition)
        run_cmd(["mkfs.vfat", "-F", "32", "-n", "ARCTIANBOOT", "-s", "1", part_img])

        # Copy all boot files into root of FAT32 partition
        run_cmd(["mcopy", "-o", "-i", part_img, *boot_files, "::/"])

        # Copy optional BCM43455 Wi-Fi firmware files into ::/brcm/
        if brcm_files:
            run_cmd(["mmd", "-i", part_img, "::/brcm"])
            run_cmd(["mcopy", "-o", "-i", part_img, *brcm_files, "::/brcm/"])

        # Copy preinstalled AArch64 Ring-3 .wlf apps into ::/apps/
        if app_files:
            apps_stage = os.path.join(tmpdir, "apps")
            os.makedirs(apps_stage, exist_ok=True)
            staged_paths = []
            for src_path, dst_name in app_files:
                dst_path = os.path.join(apps_stage, dst_name)
                shutil.copyfile(src_path, dst_path)
                staged_paths.append(dst_path)
            run_cmd(["mmd", "-i", part_img, "::/apps"])
            run_cmd(["mcopy", "-o", "-i", part_img, *staged_paths, "::/apps/"])

        # Assemble final MBR + FAT32 disk image
        mbr = build_mbr(PART_START_LBA, part_sectors)
        pad_bytes = (PART_START_LBA * SECTOR_SIZE) - len(mbr)

        with open(args.out, "wb") as out_f:
            out_f.write(mbr)
            out_f.write(b"\x00" * pad_bytes)
            with open(part_img, "rb") as p_f:
                while True:
                    chunk = p_f.read(1024 * 1024)
                    if not chunk:
                        break
                    out_f.write(chunk)

    actual_size = os.path.getsize(args.out)
    expected_size = total_sectors * SECTOR_SIZE
    if actual_size != expected_size:
        sys.stderr.write(f"ERROR: Image size mismatch: {actual_size} != {expected_size}\n")
        sys.exit(1)

    print(
        f"[mk_rpi4_img] Built {args.out} ({actual_size} bytes / {img_size_mb} MB, "
        f"MBR + FAT32, {len(app_files)} apps in ::/apps/)"
    )


if __name__ == "__main__":
    main()
