#!/usr/bin/env python3
"""
Pack Android-free Arctian OS Mobile /system ext4 image for MediaTek MT6580 (M9/s13).

Features:
  - Dynamically sizes ext4 system.img from payload size + 32 MiB headroom (capped at 2.5 GiB
    for M9's 3.0 GiB /system partition, mmcblk0p21).
  - Stages /arctian_init, MT6580 Wi-Fi/BT kernel modules (/lib/modules/*.ko),
    firmware blobs (/lib/firmware/, /etc/firmware/, /vendor/firmware/),
    /etc/arctian-release, /bin/arctian_ota.sh, and optional /webkit/ from
    build/mobile_mt6580/webkit_stage/ with +x preserved on ELF binaries and .so libs.
  - Builds Linux 3.18.79-compatible ext4 via mke2fs (-O ^metadata_csum,^metadata_csum_seed,
    ^64bit,^orphan_file) and verifies integrity with `e2fsck -fn`.
  - Converts raw ext4 images > 100 MiB (or when --sparse always) into an Android Sparse
    Image (`arctian-mt6580-system.simg`) for chunked `fastboot flash system` within
    MT6580 LK's 128 MiB max-download-size limit, using WSL `img2simg` or a built-in
    streaming Python sparse generator.
"""

from __future__ import annotations

import argparse
import json
import os
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import uuid
from pathlib import Path
from typing import Optional

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BUILD_DIR = REPO_ROOT / "build" / "mobile_mt6580"
DEFAULT_INIT = DEFAULT_BUILD_DIR / "arctian_init"
DEFAULT_BLOBS = REPO_ROOT / "mobile" / "mt6580_blobs"
DEFAULT_WEBKIT_STAGE = DEFAULT_BUILD_DIR / "webkit_stage"
DEFAULT_OUT_IMG = DEFAULT_BUILD_DIR / "arctian-mt6580-system.img"

EXT4_BLOCK_SIZE = 4096
DEFAULT_HEADROOM_MIB = 32
DEFAULT_SPARSE_THRESHOLD_MIB = 100
DEFAULT_MAX_SIZE_MIB = 2560  # 2.5 GiB (M9 /system partition is 3.0 GiB = 0xc0000000)
MIN_IMAGE_MIB = 48

SPARSE_MAGIC = 0xED26FF3A
SPARSE_HEADER_FMT = "<IHHHHIIII"
SPARSE_CHUNK_FMT = "<HHII"
SPARSE_HEADER_SIZE = 28
SPARSE_CHUNK_HEADER_SIZE = 12
CHUNK_TYPE_RAW = 0xCAC1
CHUNK_TYPE_FILL = 0xCAC2
CHUNK_TYPE_DONT_CARE = 0xCAC3
CHUNK_TYPE_CRC32 = 0xCAC4
MAX_RAW_CHUNK_BLOCKS = 4096    # 16 MiB per RAW chunk (well below 128 MiB fastboot limit)
MAX_FILL_CHUNK_BLOCKS = 16384  # 64 MiB per FILL chunk

FALLBACK_OTA_SCRIPT = """#!/bin/sh
# Arctian OS Mobile (MT6580) OTA check helper
API_URL="https://api.github.com/repos/withermen/Arctian-OS/releases/latest"

cmd="${1:-check}"
if [ "$cmd" != "check" ]; then
    echo "Usage: $0 check" >&2
    exit 2
fi

json=""
if command -v curl >/dev/null 2>&1; then
    json="$(curl -fsSL -H 'User-Agent: Arctian-MT6580-OTA' "$API_URL" 2>/dev/null)" || exit 1
elif command -v wget >/dev/null 2>&1; then
    json="$(wget -qO- "$API_URL" 2>/dev/null)" || exit 1
else
    exit 1
fi

tag="$(printf '%s\\n' "$json" | sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\\([^"]*\\)".*/\\1/p' | head -n 1)"
url="$(printf '%s\\n' "$json" | sed -n 's/.*"html_url"[[:space:]]*:[[:space:]]*"\\([^"]*\\)".*/\\1/p' | head -n 1)"
[ -n "$tag" ] || exit 1
printf 'TAG=%s\\n' "$tag"
[ -n "$url" ] && printf 'URL=%s\\n' "$url"
exit 0
"""

OTA_CANDIDATES = (
    DEFAULT_BUILD_DIR / "arctian_ota.sh",
    REPO_ROOT / "mobile" / "mt6580_pid1" / "arctian_ota.sh",
    DEFAULT_BLOBS / "bin" / "arctian_ota.sh",
    DEFAULT_BLOBS / "arctian_ota.sh",
    REPO_ROOT / "tools" / "mobile" / "arctian_ota.sh",
)


def is_windows() -> bool:
    return os.name == "nt"


def windows_to_wsl_path(path: Path) -> str:
    resolved = path.resolve()
    if not is_windows():
        return resolved.as_posix()
    drive = resolved.drive.rstrip(":").lower()
    if not drive:
        return resolved.as_posix()
    parts = resolved.parts[1:]
    rel = "/".join(parts)
    return f"/mnt/{drive}/{rel}" if rel else f"/mnt/{drive}"


def wsl_cmd_prefix(wsl_distro: Optional[str]) -> list[str]:
    if not is_windows():
        return []
    cmd = ["wsl"]
    if wsl_distro:
        cmd.extend(["-d", wsl_distro])
    cmd.append("--")
    return cmd


def run_linux_bash(
    script: str,
    wsl_distro: Optional[str] = None,
    check: bool = True,
) -> subprocess.CompletedProcess[str]:
    cmd = wsl_cmd_prefix(wsl_distro) + ["bash", "-s"]
    res_bytes = subprocess.run(
        cmd,
        input=script.encode("utf-8"),
        capture_output=True,
    )
    stdout = res_bytes.stdout.decode("utf-8", errors="replace")
    stderr = res_bytes.stderr.decode("utf-8", errors="replace")
    res = subprocess.CompletedProcess(cmd, res_bytes.returncode, stdout, stderr)
    if check and res.returncode != 0:
        detail = (stderr or stdout or "").strip()
        raise RuntimeError(f"Linux/WSL command failed (rc={res.returncode}):\n{detail}")
    return res


def read_version(repo_root: Path = REPO_ROOT) -> str:
    vf = repo_root / "version.json"
    if vf.is_file():
        try:
            return str(json.loads(vf.read_text(encoding="utf-8")).get("version", "0.0"))
        except Exception:
            pass
    return "0.0"


def find_ota_script(explicit: Optional[Path]) -> Optional[Path]:
    if explicit is not None:
        if not explicit.is_file():
            raise FileNotFoundError(f"Specified OTA script not found: {explicit}")
        return explicit
    for cand in OTA_CANDIDATES:
        if cand.is_file():
            return cand
    return None


def check_linux_tools(wsl_distro: Optional[str]) -> dict[str, Optional[str]]:
    tools = ("mke2fs", "e2fsck", "debugfs", "dumpe2fs", "img2simg")
    script = (
        "export PATH=\"/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH\"\n"
        + "\n".join(f"echo \"{t}=$(command -v {t} 2>/dev/null || true)\"" for t in tools)
        + "\n"
    )
    res = run_linux_bash(script, wsl_distro=wsl_distro, check=False)
    found: dict[str, Optional[str]] = {t: None for t in tools}
    if res.returncode != 0 and not res.stdout:
        return found
    for line in res.stdout.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            k = k.strip()
            v = v.strip()
            if k in found:
                found[k] = v or None
    return found


def is_executable_payload_file(path: Path, rel_posix: str) -> bool:
    name = path.name
    if (
        name.endswith(".so")
        or ".so." in name
        or name.endswith(".sh")
        or "/bin/" in f"/{rel_posix}"
        or "/libexec/" in f"/{rel_posix}"
    ):
        return True
    try:
        with path.open("rb") as f:
            hdr = f.read(4)
        if hdr == b"\x7fELF" or hdr[:2] == b"#!":
            return True
    except OSError:
        pass
    if os.name != "nt":
        try:
            if path.stat().st_mode & 0o111:
                return True
        except OSError:
            pass
    return False


def _aligned_blocks_size(size: int) -> int:
    if size <= 0:
        return EXT4_BLOCK_SIZE
    return ((size + EXT4_BLOCK_SIZE - 1) // EXT4_BLOCK_SIZE) * EXT4_BLOCK_SIZE


def collect_payload_plan(
    init_bin: Path,
    blobs_dir: Path,
    webkit_stage: Optional[Path],
    ota_script: Optional[Path],
    headroom_mib: int,
    max_size_mib: int,
) -> dict:
    if not init_bin.is_file():
        raise FileNotFoundError(f"arctian_init not found: {init_bin}")

    modules_dir = blobs_dir / "modules"
    firmware_dir = blobs_dir / "firmware"
    modules = sorted(p for p in modules_dir.glob("*.ko") if p.is_file()) if modules_dir.is_dir() else []
    firmwares = sorted(p for p in firmware_dir.iterdir() if p.is_file()) if firmware_dir.is_dir() else []

    raw_bytes = 0
    aligned_bytes = 0
    entry_count = 16  # base dirs (/bin, /etc, /lib, /lib/modules, /lib/firmware, /etc/firmware, /vendor, /vendor/firmware, ...)

    def add_file_size(sz: int, count: int = 1) -> None:
        nonlocal raw_bytes, aligned_bytes, entry_count
        raw_bytes += sz * count
        aligned_bytes += _aligned_blocks_size(sz) * count
        entry_count += count

    init_sz = init_bin.stat().st_size
    add_file_size(init_sz)

    mod_bytes = 0
    for m in modules:
        sz = m.stat().st_size
        mod_bytes += sz
        add_file_size(sz)

    fw_bytes = 0
    for fw in firmwares:
        sz = fw.stat().st_size
        fw_bytes += sz
        # Copied into /lib/firmware, /etc/firmware, and /vendor/firmware
        add_file_size(sz, count=3)

    ota_bytes = ota_script.stat().st_size if ota_script else len(FALLBACK_OTA_SCRIPT.encode("utf-8"))
    add_file_size(ota_bytes)
    add_file_size(256)  # /etc/arctian-release

    webkit_files = 0
    webkit_dirs = 0
    webkit_symlinks = 0
    webkit_execs = 0
    webkit_raw_bytes = 0
    webkit_aligned_bytes = 0

    has_webkit = bool(webkit_stage and webkit_stage.is_dir())
    if has_webkit and webkit_stage is not None:
        for root, dirs, files in os.walk(webkit_stage, followlinks=False):
            root_path = Path(root)
            for d in dirs:
                dp = root_path / d
                entry_count += 1
                if dp.is_symlink():
                    webkit_symlinks += 1
                else:
                    webkit_dirs += 1
                    webkit_aligned_bytes += EXT4_BLOCK_SIZE
            for fn in files:
                fp = root_path / fn
                entry_count += 1
                if fp.is_symlink():
                    webkit_symlinks += 1
                    continue
                sz = fp.stat().st_size
                webkit_files += 1
                webkit_raw_bytes += sz
                webkit_aligned_bytes += _aligned_blocks_size(sz)
                rel_posix = fp.relative_to(webkit_stage).as_posix()
                if is_executable_payload_file(fp, rel_posix):
                    webkit_execs += 1
        if (webkit_files + webkit_symlinks) == 0:
            has_webkit = False

    total_raw_bytes = raw_bytes + webkit_raw_bytes
    total_aligned_bytes = aligned_bytes + webkit_aligned_bytes

    headroom_bytes = headroom_mib * 1024 * 1024
    journal_reserve = (32 if total_aligned_bytes >= 512 * 1024 * 1024 else 8) * 1024 * 1024
    inode_count = max(4096, entry_count + 2048)
    # 256 bytes per inode + ~6% metadata/indirect blocks + journal reserve
    metadata_reserve = max(8 * 1024 * 1024, int(total_aligned_bytes * 0.06)) + journal_reserve + (inode_count * 256)

    needed_bytes = total_aligned_bytes + headroom_bytes + metadata_reserve
    align_4m = 4 * 1024 * 1024
    img_bytes = ((needed_bytes + align_4m - 1) // align_4m) * align_4m
    img_bytes = max(img_bytes, MIN_IMAGE_MIB * 1024 * 1024)
    img_mib = img_bytes // (1024 * 1024)

    if img_mib > max_size_mib:
        raise ValueError(
            f"Computed system.img size ({img_mib} MiB) exceeds cap ({max_size_mib} MiB / "
            f"M9 /system partition is 3072 MiB). Trim webkit_stage or pass --max-size-mib."
        )

    # Ensure inode count is at least default ratio (1 inode per 16 KiB)
    inode_count = max(inode_count, img_bytes // 16384)

    return {
        "init_bin": init_bin,
        "init_bytes": init_sz,
        "modules": modules,
        "modules_bytes": mod_bytes,
        "firmwares": firmwares,
        "firmware_bytes": fw_bytes,
        "ota_script": ota_script,
        "ota_bytes": ota_bytes,
        "has_webkit": has_webkit,
        "webkit_stage": webkit_stage,
        "webkit_files": webkit_files,
        "webkit_dirs": webkit_dirs,
        "webkit_symlinks": webkit_symlinks,
        "webkit_execs": webkit_execs,
        "webkit_raw_bytes": webkit_raw_bytes,
        "payload_raw_bytes": total_raw_bytes,
        "payload_aligned_bytes": total_aligned_bytes,
        "entry_count": entry_count,
        "inode_count": inode_count,
        "img_bytes": img_bytes,
        "img_mib": img_mib,
    }


def build_ext4_image(
    plan: dict,
    out_img: Path,
    version: str,
    wsl_distro: Optional[str],
) -> dict:
    tools = check_linux_tools(wsl_distro)
    if not tools["mke2fs"] or not tools["e2fsck"]:
        raise RuntimeError(
            "Required ext4 tools (`mke2fs`, `e2fsck`) not found in WSL/Linux. "
            f"Detected: {tools}"
        )

    out_img.parent.mkdir(parents=True, exist_ok=True)
    tmp_tag = f"arctian_sys_{os.getpid()}_{uuid.uuid4().hex[:8]}"

    init_wsl = windows_to_wsl_path(plan["init_bin"])
    out_img_wsl = windows_to_wsl_path(out_img)
    size_kib = plan["img_bytes"] // 1024
    inodes = plan["inode_count"]

    release_content = (
        f"ARCTIAN_OS={version}\n"
        "ARCH=armv7l\n"
        "DEVICE=M9_MT6580\n"
        "OTA_REPO=withermen/Arctian-OS\n"
    )

    lines: list[str] = [
        "set -euo pipefail",
        "export PATH=\"/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH\"",
        f"WORK=$(mktemp -d /tmp/{shlex.quote(tmp_tag)}.XXXXXX)",
        "STAGE=\"$WORK/stage\"",
        "RAW_TMP=\"$WORK/system.img\"",
        "cleanup() { rm -rf \"$WORK\"; }",
        "trap cleanup EXIT",
        "mkdir -p \"$STAGE/bin\" \"$STAGE/etc/firmware\" \"$STAGE/lib/modules\" \"$STAGE/lib/firmware\" \"$STAGE/vendor/firmware\"",
        "chmod 0755 \"$STAGE\" \"$STAGE/bin\" \"$STAGE/etc\" \"$STAGE/etc/firmware\" \"$STAGE/lib\" \"$STAGE/lib/modules\" \"$STAGE/lib/firmware\" \"$STAGE/vendor\" \"$STAGE/vendor/firmware\"",
        f"cp -f {shlex.quote(init_wsl)} \"$STAGE/arctian_init\"",
        "chmod 0755 \"$STAGE/arctian_init\"",
    ]

    for mod in plan["modules"]:
        mod_wsl = windows_to_wsl_path(mod)
        lines.append(f"cp -f {shlex.quote(mod_wsl)} \"$STAGE/lib/modules/{shlex.quote(mod.name)}\"")
        lines.append(f"chmod 0644 \"$STAGE/lib/modules/{shlex.quote(mod.name)}\"")

    for fw in plan["firmwares"]:
        fw_wsl = windows_to_wsl_path(fw)
        for dest_dir in ("lib/firmware", "etc/firmware", "vendor/firmware"):
            lines.append(f"cp -f {shlex.quote(fw_wsl)} \"$STAGE/{dest_dir}/{shlex.quote(fw.name)}\"")
            lines.append(f"chmod 0644 \"$STAGE/{dest_dir}/{shlex.quote(fw.name)}\"")

    lines.append("cat > \"$STAGE/etc/arctian-release\" <<'__ARCTIAN_REL__'")
    lines.append(release_content.rstrip("\n"))
    lines.append("__ARCTIAN_REL__")
    lines.append("chmod 0644 \"$STAGE/etc/arctian-release\"")

    if plan["ota_script"] is not None:
        ota_wsl = windows_to_wsl_path(plan["ota_script"])
        lines.append(f"tr -d '\\r' < {shlex.quote(ota_wsl)} > \"$STAGE/bin/arctian_ota.sh\"")
    else:
        lines.append("cat > \"$STAGE/bin/arctian_ota.sh\" <<'__ARCTIAN_OTA__'")
        lines.append(FALLBACK_OTA_SCRIPT.rstrip("\n"))
        lines.append("__ARCTIAN_OTA__")
    lines.append("chmod 0755 \"$STAGE/bin/arctian_ota.sh\"")

    if plan["has_webkit"] and plan["webkit_stage"] is not None:
        wk_wsl = windows_to_wsl_path(plan["webkit_stage"])
        lines.extend([
            "mkdir -p \"$STAGE/webkit\"",
            f"cp -a {shlex.quote(wk_wsl)}/. \"$STAGE/webkit/\"",
            "find \"$STAGE/webkit\" -type d -exec chmod 0755 {} +",
            # Set 0644 baseline on regular files, then +x on ELF binaries, .so/.so.*, #!, .sh, and bin/libexec
            "python3 - \"$STAGE/webkit\" <<'__ARCTIAN_WK_PERMS__'",
            "import os, sys",
            "root = sys.argv[1]",
            "for dirpath, _, filenames in os.walk(root, followlinks=False):",
            "    rel_dir = '/' + os.path.relpath(dirpath, root).replace('\\\\', '/')",
            "    in_bin = ('/bin' in rel_dir.split('/')) or ('/libexec' in rel_dir.split('/'))",
            "    for fn in filenames:",
            "        fp = os.path.join(dirpath, fn)",
            "        if os.path.islink(fp):",
            "            continue",
            "        is_exec = in_bin or fn.endswith('.so') or ('.so.' in fn) or fn.endswith('.sh')",
            "        if not is_exec:",
            "            try:",
            "                with open(fp, 'rb') as f:",
            "                    hdr = f.read(4)",
            "                if hdr == b'\\x7fELF' or hdr[:2] == b'#!':",
            "                    is_exec = True",
            "            except OSError:",
            "                pass",
            "        os.chmod(fp, 0o755 if is_exec else 0o644)",
            "__ARCTIAN_WK_PERMS__",
        ])

    # Linux 3.18.79-safe ext4 flags: disable metadata_csum, metadata_csum_seed, 64bit, orphan_file
    lines.extend([
        f"mke2fs -q -t ext4 -b {EXT4_BLOCK_SIZE} -m 0 -N {inodes} -L arctian_sys "
        "-O ^metadata_csum,^metadata_csum_seed,^64bit,^orphan_file "
        f"-d \"$STAGE\" \"$RAW_TMP\" {size_kib}K",
        "e2fsck -fn \"$RAW_TMP\"",
        "echo \"=== DUMPE2FS ===\"",
        "dumpe2fs -h \"$RAW_TMP\" 2>/dev/null | grep -E 'Filesystem features:|Block count:|Free blocks:|Inode count:|Free inodes:|Block size:' || true",
        f"cp -f \"$RAW_TMP\" {shlex.quote(out_img_wsl)}",
    ])

    res = run_linux_bash("\n".join(lines) + "\n", wsl_distro=wsl_distro, check=True)
    return {
        "tools": tools,
        "output": res.stdout.strip(),
        "raw_bytes": out_img.stat().st_size,
    }


def raw_to_sparse_python(raw_path: Path, sparse_path: Path, blk_sz: int = EXT4_BLOCK_SIZE) -> dict:
    """Convert raw ext4 image into an Android Sparse Image (v1.0) without external img2simg."""
    raw_size = raw_path.stat().st_size
    if raw_size == 0 or raw_size % blk_sz != 0:
        raise ValueError(f"Raw image size ({raw_size}) must be a positive multiple of {blk_sz}")

    total_blks = raw_size // blk_sz
    total_chunks = 0
    raw_blocks_emitted = 0
    fill_blocks_emitted = 0

    sparse_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_sparse = sparse_path.with_suffix(sparse_path.suffix + ".tmp")

    # Read 1024 blocks (4 MiB) per I/O batch for speed + low memory footprint
    batch_bytes = blk_sz * 1024
    zero_block = b"\x00" * blk_sz

    pending_type: Optional[int] = None
    pending_fill: bytes = b""
    pending_raw = bytearray()
    pending_blks = 0

    def flush_pending(out_f) -> None:
        nonlocal pending_type, pending_fill, pending_raw, pending_blks, total_chunks
        nonlocal raw_blocks_emitted, fill_blocks_emitted
        if pending_type is None or pending_blks == 0:
            return
        if pending_type == CHUNK_TYPE_FILL:
            out_f.write(struct.pack(SPARSE_CHUNK_FMT, CHUNK_TYPE_FILL, 0, pending_blks, SPARSE_CHUNK_HEADER_SIZE + 4))
            out_f.write(pending_fill)
            fill_blocks_emitted += pending_blks
        elif pending_type == CHUNK_TYPE_RAW:
            payload_len = len(pending_raw)
            out_f.write(struct.pack(SPARSE_CHUNK_FMT, CHUNK_TYPE_RAW, 0, pending_blks, SPARSE_CHUNK_HEADER_SIZE + payload_len))
            out_f.write(pending_raw)
            raw_blocks_emitted += pending_blks
        total_chunks += 1
        pending_type = None
        pending_fill = b""
        pending_raw.clear()
        pending_blks = 0

    try:
        with raw_path.open("rb") as in_f, tmp_sparse.open("wb") as out_f:
            out_f.write(b"\x00" * SPARSE_HEADER_SIZE)
            while True:
                buf = in_f.read(batch_bytes)
                if not buf:
                    break
                mv = memoryview(buf)
                for off in range(0, len(buf), blk_sz):
                    blk = mv[off : off + blk_sz]
                    if blk == zero_block:
                        blk_type = CHUNK_TYPE_FILL
                        fill_word = b"\x00\x00\x00\x00"
                    else:
                        first4 = bytes(blk[:4])
                        if bytes(blk) == first4 * (blk_sz // 4):
                            blk_type = CHUNK_TYPE_FILL
                            fill_word = first4
                        else:
                            blk_type = CHUNK_TYPE_RAW
                            fill_word = b""

                    if blk_type == CHUNK_TYPE_FILL:
                        if (
                            pending_type == CHUNK_TYPE_FILL
                            and pending_fill == fill_word
                            and pending_blks < MAX_FILL_CHUNK_BLOCKS
                        ):
                            pending_blks += 1
                        else:
                            flush_pending(out_f)
                            pending_type = CHUNK_TYPE_FILL
                            pending_fill = fill_word
                            pending_blks = 1
                    else:
                        if pending_type == CHUNK_TYPE_RAW and pending_blks < MAX_RAW_CHUNK_BLOCKS:
                            pending_raw.extend(blk)
                            pending_blks += 1
                        else:
                            flush_pending(out_f)
                            pending_type = CHUNK_TYPE_RAW
                            pending_raw.extend(blk)
                            pending_blks = 1

            flush_pending(out_f)
            out_f.seek(0)
            out_f.write(
                struct.pack(
                    SPARSE_HEADER_FMT,
                    SPARSE_MAGIC,
                    1,
                    0,
                    SPARSE_HEADER_SIZE,
                    SPARSE_CHUNK_HEADER_SIZE,
                    blk_sz,
                    total_blks,
                    total_chunks,
                    0,
                )
            )
        os.replace(tmp_sparse, sparse_path)
    finally:
        if tmp_sparse.exists():
            try:
                tmp_sparse.unlink()
            except OSError:
                pass

    return {
        "method": "python-libsparse",
        "total_blks": total_blks,
        "total_chunks": total_chunks,
        "raw_blks": raw_blocks_emitted,
        "fill_blks": fill_blocks_emitted,
        "sparse_bytes": sparse_path.stat().st_size,
    }


def verify_sparse_image(sparse_path: Path, expected_raw_bytes: int) -> dict:
    file_size = sparse_path.stat().st_size
    if file_size < SPARSE_HEADER_SIZE:
        raise ValueError(f"Sparse image too small: {file_size}")

    with sparse_path.open("rb") as f:
        hdr = f.read(SPARSE_HEADER_SIZE)
        magic, maj, minv, file_hdr_sz, chunk_hdr_sz, blk_sz, total_blks, total_chunks, _ = struct.unpack(
            SPARSE_HEADER_FMT, hdr
        )
        if magic != SPARSE_MAGIC:
            raise ValueError(f"Invalid sparse magic: 0x{magic:08x}")
        if maj != 1 or file_hdr_sz < SPARSE_HEADER_SIZE or chunk_hdr_sz < SPARSE_CHUNK_HEADER_SIZE:
            raise ValueError(f"Unexpected sparse header v{maj}.{minv} ({file_hdr_sz}/{chunk_hdr_sz})")
        if total_blks * blk_sz != expected_raw_bytes:
            raise ValueError(
                f"Sparse expanded size mismatch: {total_blks * blk_sz} != {expected_raw_bytes}"
            )
        if file_hdr_sz > SPARSE_HEADER_SIZE:
            f.seek(file_hdr_sz)

        seen_blks = 0
        for idx in range(total_chunks):
            ch = f.read(chunk_hdr_sz)
            if len(ch) != chunk_hdr_sz:
                raise ValueError(f"Truncated chunk header at index {idx}")
            ctype, _res, chunk_sz, total_sz = struct.unpack_from(SPARSE_CHUNK_FMT, ch, 0)
            data_sz = total_sz - chunk_hdr_sz
            if data_sz < 0:
                raise ValueError(f"Invalid chunk {idx} total_sz={total_sz}")
            if ctype == CHUNK_TYPE_RAW and data_sz != chunk_sz * blk_sz:
                raise ValueError(f"RAW chunk {idx} size mismatch: {data_sz} != {chunk_sz * blk_sz}")
            elif ctype == CHUNK_TYPE_FILL and data_sz != 4:
                raise ValueError(f"FILL chunk {idx} data_sz={data_sz} != 4")
            elif ctype == CHUNK_TYPE_DONT_CARE and data_sz != 0:
                raise ValueError(f"DONT_CARE chunk {idx} data_sz={data_sz} != 0")
            elif ctype == CHUNK_TYPE_CRC32 and data_sz != 4:
                raise ValueError(f"CRC32 chunk {idx} data_sz={data_sz} != 4")
            elif ctype not in (CHUNK_TYPE_RAW, CHUNK_TYPE_FILL, CHUNK_TYPE_DONT_CARE, CHUNK_TYPE_CRC32):
                raise ValueError(f"Unknown sparse chunk type 0x{ctype:04x} at index {idx}")
            f.seek(data_sz, os.SEEK_CUR)
            seen_blks += chunk_sz

        if seen_blks != total_blks:
            raise ValueError(f"Sparse chunk block sum mismatch: {seen_blks} != {total_blks}")
        if f.tell() != file_size:
            raise ValueError(f"Sparse trailing bytes detected: {f.tell()} != {file_size}")

    return {
        "blk_sz": blk_sz,
        "total_blks": total_blks,
        "total_chunks": total_chunks,
        "sparse_bytes": file_size,
    }


def convert_to_sparse(
    raw_img: Path,
    sparse_img: Path,
    tools: dict[str, Optional[str]],
    wsl_distro: Optional[str],
) -> dict:
    if tools.get("img2simg"):
        raw_wsl = windows_to_wsl_path(raw_img)
        sparse_wsl = windows_to_wsl_path(sparse_img)
        run_linux_bash(
            f"img2simg {shlex.quote(raw_wsl)} {shlex.quote(sparse_wsl)} {EXT4_BLOCK_SIZE}\n",
            wsl_distro=wsl_distro,
            check=True,
        )
        info = verify_sparse_image(sparse_img, raw_img.stat().st_size)
        info["method"] = f"wsl:{tools['img2simg']}"
        return info

    info = raw_to_sparse_python(raw_img, sparse_img, blk_sz=EXT4_BLOCK_SIZE)
    verify_sparse_image(sparse_img, raw_img.stat().st_size)
    return info


def default_sparse_path(out_img: Path) -> Path:
    if out_img.suffix == ".img":
        return out_img.with_suffix(".simg")
    return Path(str(out_img) + ".simg")


def pack_system_image(
    init_bin: Path = DEFAULT_INIT,
    blobs_dir: Path = DEFAULT_BLOBS,
    webkit_stage: Optional[Path] = DEFAULT_WEBKIT_STAGE,
    ota_script: Optional[Path] = None,
    out_img: Path = DEFAULT_OUT_IMG,
    sparse_out: Optional[Path] = None,
    sparse_mode: str = "auto",
    sparse_threshold_mib: int = DEFAULT_SPARSE_THRESHOLD_MIB,
    headroom_mib: int = DEFAULT_HEADROOM_MIB,
    max_size_mib: int = DEFAULT_MAX_SIZE_MIB,
    wsl_distro: Optional[str] = None,
    dry_run: bool = False,
) -> dict:
    version = read_version(REPO_ROOT)
    resolved_ota = find_ota_script(ota_script)
    resolved_simg = sparse_out if sparse_out is not None else default_sparse_path(out_img)

    plan = collect_payload_plan(
        init_bin=init_bin,
        blobs_dir=blobs_dir,
        webkit_stage=webkit_stage,
        ota_script=resolved_ota,
        headroom_mib=headroom_mib,
        max_size_mib=max_size_mib,
    )
    tools = check_linux_tools(wsl_distro)

    will_sparse = (
        sparse_mode == "always"
        or (sparse_mode == "auto" and plan["img_mib"] > sparse_threshold_mib)
    )

    print("=== Arctian OS Mobile MT6580 system.img Pack Plan ===")
    print(f"Version       : {version}")
    print(f"arctian_init  : {plan['init_bin']} ({plan['init_bytes'] / 1048576:.2f} MiB)")
    print(f"Modules (.ko) : {len(plan['modules'])} files ({plan['modules_bytes'] / 1048576:.2f} MiB) -> /lib/modules/")
    print(f"Firmware      : {len(plan['firmwares'])} files ({plan['firmware_bytes'] / 1024:.1f} KiB) -> /lib/firmware/, /etc/firmware/, /vendor/firmware/")
    ota_label = str(plan["ota_script"]) if plan["ota_script"] else "(built-in fallback POSIX check helper)"
    print(f"OTA script    : {ota_label} -> /bin/arctian_ota.sh")
    if plan["has_webkit"]:
        print(
            f"WebKit stage  : {plan['webkit_stage']} -> /webkit/ "
            f"({plan['webkit_files']} files, {plan['webkit_dirs']} dirs, {plan['webkit_symlinks']} symlinks, "
            f"{plan['webkit_execs']} +x exec/libs, {plan['webkit_raw_bytes'] / 1048576:.2f} MiB)"
        )
    else:
        print(f"WebKit stage  : {webkit_stage} (not present / empty -> skipped)")
    print(
        f"Dynamic ext4  : {plan['img_mib']} MiB "
        f"(payload {plan['payload_raw_bytes'] / 1048576:.2f} MiB + {headroom_mib} MiB headroom + ext4 metadata, "
        f"inodes={plan['inode_count']}, cap={max_size_mib} MiB)"
    )
    print(
        "WSL/Linux tools: "
        + ", ".join(f"{k}={v or 'MISSING'}" for k, v in tools.items())
    )
    if not tools.get("img2simg"):
        print("Sparse tool   : `img2simg` absent in WSL -> built-in Python Android sparse generator ready")
    print(
        f"Sparse mode   : {sparse_mode} (threshold={sparse_threshold_mib} MiB) -> "
        + (f"WILL CONVERT to {resolved_simg}" if will_sparse else "raw ext4 fits <= threshold (no .simg)")
    )

    if dry_run:
        print("[dry-run] No images written.")
        return {
            "dry_run": True,
            "plan": plan,
            "tools": tools,
            "will_sparse": will_sparse,
            "out_img": out_img,
            "sparse_img": resolved_simg if will_sparse else None,
        }

    ext4_res = build_ext4_image(plan, out_img, version=version, wsl_distro=wsl_distro)
    if ext4_res["output"]:
        print(ext4_res["output"])
    print(f"[system] verified raw ext4: {out_img} ({ext4_res['raw_bytes'] / 1048576:.2f} MiB)")

    simg_info = None
    if will_sparse:
        simg_info = convert_to_sparse(out_img, resolved_simg, tools=tools, wsl_distro=wsl_distro)
        ratio = (simg_info["sparse_bytes"] / ext4_res["raw_bytes"]) * 100.0
        print(
            f"[system] verified Android sparse ({simg_info['method']}): {resolved_simg} "
            f"({simg_info['sparse_bytes'] / 1048576:.2f} MiB, {simg_info['total_chunks']} chunks, {ratio:.1f}% of raw)"
        )
        print(f"Fastboot cmd  : fastboot flash system \"{resolved_simg}\"")
    else:
        if resolved_simg.is_file() and sparse_mode == "auto":
            try:
                resolved_simg.unlink()
            except OSError:
                pass
        print(f"Fastboot cmd  : fastboot flash system \"{out_img}\"")

    return {
        "dry_run": False,
        "plan": plan,
        "tools": tools,
        "out_img": out_img,
        "raw_bytes": ext4_res["raw_bytes"],
        "sparse_img": resolved_simg if will_sparse else None,
        "sparse_info": simg_info,
    }


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description="Pack dynamic ext4 (+ Android sparse .simg) /system image for MT6580 Arctian OS Mobile"
    )
    ap.add_argument("--init", type=Path, default=DEFAULT_INIT, help="Path to static ARMv7 arctian_init")
    ap.add_argument("--blobs", type=Path, default=DEFAULT_BLOBS, help="Path to mt6580_blobs (modules/ and firmware/)")
    ap.add_argument("--webkit-stage", type=Path, default=DEFAULT_WEBKIT_STAGE, help="Optional WebKit staging dir to pack into /webkit/")
    ap.add_argument("--ota-script", type=Path, default=None, help="Optional path to arctian_ota.sh")
    ap.add_argument("-o", "--out", type=Path, default=DEFAULT_OUT_IMG, help="Output raw ext4 system.img path")
    ap.add_argument("--sparse-out", type=Path, default=None, help="Output Android sparse .simg path")
    ap.add_argument(
        "--sparse",
        choices=("auto", "always", "never"),
        default="auto",
        help="When to emit Android sparse .simg (auto: raw > threshold MiB)",
    )
    ap.add_argument(
        "--sparse-threshold-mib",
        type=int,
        default=DEFAULT_SPARSE_THRESHOLD_MIB,
        help=f"Raw size threshold in MiB for auto sparse conversion (default: {DEFAULT_SPARSE_THRESHOLD_MIB})",
    )
    ap.add_argument(
        "--headroom-mib",
        type=int,
        default=DEFAULT_HEADROOM_MIB,
        help=f"Free space headroom in MiB added to payload size (default: {DEFAULT_HEADROOM_MIB})",
    )
    ap.add_argument(
        "--max-size-mib",
        type=int,
        default=DEFAULT_MAX_SIZE_MIB,
        help=f"Maximum ext4 image size in MiB (default: {DEFAULT_MAX_SIZE_MIB})",
    )
    ap.add_argument("--wsl-distro", default=None, help="Specific WSL distro name to invoke (default: system default)")
    ap.add_argument("--dry-run", action="store_true", help="Inspect inputs, calculate sizes, and check WSL tools without writing images")
    return ap


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        pack_system_image(
            init_bin=args.init,
            blobs_dir=args.blobs,
            webkit_stage=args.webkit_stage,
            ota_script=args.ota_script,
            out_img=args.out,
            sparse_out=args.sparse_out,
            sparse_mode=args.sparse,
            sparse_threshold_mib=args.sparse_threshold_mib,
            headroom_mib=args.headroom_mib,
            max_size_mib=args.max_size_mib,
            wsl_distro=args.wsl_distro,
            dry_run=args.dry_run,
        )
    except Exception as exc:
        sys.stderr.write(f"ERROR: {exc}\n")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
