#!/usr/bin/env python3
"""
Build standalone static 32-bit ARMv7 (MT6580) PID 1 /init binary:
  build/mobile_mt6580/arctian_init
Compiles Arctian Mobile One UI 9 (desktop/*.c, desktop/apps/*/main.c,
desktop/port/lv_port.c, desktop/theme/adl_wolf.c, third_party/lvgl,
lib/gfx/*.c, embedded font/wallpaper/logo assets) + mt6580_asi.c.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import subprocess
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
PID1_DIR  = Path(__file__).resolve().parent
OUT_DIR   = REPO_ROOT / "build" / "mobile_mt6580"
OBJ_DIR   = OUT_DIR / "obj"
OUT_BIN   = OUT_DIR / "arctian_init"
OUT_UNSTRIPPED = OUT_DIR / "arctian_init.unstripped"

DEFAULT_NDK_BIN = Path(
    r"C:\Users\bekir\AppData\Local\Android\Sdk\ndk\28.2.13676358\toolchains\llvm\prebuilt\windows-x86_64\bin"
)

ASSETS = [
    ("design/font/Inter.ttf",               "font_data",         "font_ttf"),
    ("design/font/ArimoBold.ttf",           "font_arimo",        "font_arimo"),
    ("design/font/Anton-Regular.ttf",       "font_anton",        "font_anton"),
    ("design/font/AbrilFatface-Regular.ttf","font_abril",        "font_abril"),
    ("design/font/DejaVuSerif-Bold.ttf",    "font_serif",        "font_serif"),
    ("design/font/IBMPlexSans-Regular.ttf", "font_plex",         "font_plex"),
    ("design/font/IBMPlexSans-SemiBold.ttf","font_plex_sb",      "font_plex_sb"),
    ("design/font/Manrope-Thin.ttf",        "font_manrope_thin", "font_manrope_thin"),
    ("design/font/Manrope-SemiBold.ttf",    "font_manrope_sb",   "font_manrope_sb"),
    ("design/font/Manrope-Bold.ttf",        "font_manrope_bold", "font_manrope_bold"),
    ("design/wallpaper/back.png",           "wallpaper_data",    "wallpaper_png"),
    ("design/logo/logo.png",                "logo_data",         "logo_png"),
]

DESKTOP_EXCLUDES = {"t06test.c", "t07test.c", "selftest.c"}

LVGL_EXCLUDES = (
    "/osal/lv_linux.c",
    "/osal/lv_pthread.c",
    "/osal/lv_windows.c",
    "/osal/lv_sdl2.c",
    "/osal/lv_freertos.c",
    "/osal/lv_rtthread.c",
    "/osal/lv_cmsis_rtos2.c",
    "/osal/lv_mqx.c",
    "/drivers/",
    "/draw/nanovg/",
    "/draw/vg_lite/",
    "/draw/nema_gfx/",
    "/draw/opengles/",
    "/draw/sdl/",
    "/draw/dma2d/",
    "/draw/nxp/",
    "/draw/renesas/",
    "/draw/eve/",
    "/draw/sifli/",
    "/debugging/vg_lite_tvg/",
    "/debugging/profiler/",
    "/debugging/sysmon/",
    "/debugging/test/",
    "/debugging/monkey/",
    "/libs/",
    "/fs/lv_fs_stdio.c",
    "/fs/lv_fs_posix.c",
    "/fs/lv_fs_win32.c",
    "/fs/lv_fs_uefi.c",
    "/fs/lv_fs_frogfs.c",
    "/fs/lv_fs_littlefs.c",
    "/fs/lv_fs_fatfs.c",
    "/font/freetype/",
)


def find_ndk_tool(name: str) -> Path:
    ndk_bin = Path(os.environ.get("NDK_BIN", str(DEFAULT_NDK_BIN)))
    for ext in (".cmd", ".exe", ""):
        cand = ndk_bin / f"{name}{ext}"
        if cand.is_file():
            return cand
    raise FileNotFoundError(f"NDK tool not found: {name} in {ndk_bin}")


def read_version() -> str:
    vf = REPO_ROOT / "version.json"
    if vf.is_file():
        try:
            return str(json.loads(vf.read_text(encoding="utf-8")).get("version", "0.0"))
        except Exception:
            pass
    return "0.0"


def needs_rebuild(src: Path, obj: Path) -> bool:
    if not obj.is_file():
        return True
    if src.stat().st_mtime > obj.stat().st_mtime:
        return True
    dep = obj.with_suffix(".d")
    if dep.is_file():
        try:
            txt = dep.read_text(encoding="utf-8", errors="ignore")
            tokens = txt.replace("\\\n", " ").split()
            for tok in tokens[1:]:
                if tok == "\\":
                    continue
                p = Path(tok)
                if not p.is_absolute():
                    p = REPO_ROOT / p
                if p.is_file() and p.stat().st_mtime > obj.stat().st_mtime:
                    return True
        except Exception:
            pass
    return False


def run_checked(cmd: list[str], cwd: Path = REPO_ROOT) -> None:
    res = subprocess.run(cmd, cwd=str(cwd), capture_output=True, text=True)
    if res.returncode != 0:
        sys.stderr.write(f"FAILED: {' '.join(cmd)}\n")
        if res.stdout:
            sys.stderr.write(res.stdout + "\n")
        if res.stderr:
            sys.stderr.write(res.stderr + "\n")
        raise RuntimeError(f"Command failed with exit code {res.returncode}")


def generate_assets() -> list[Path]:
    asset_cs: list[Path] = []
    bin2c = REPO_ROOT / "tools" / "bin2c.py"
    for rel_src, c_name, sym in ASSETS:
        src_path = REPO_ROOT / rel_src
        if not src_path.is_file():
            raise FileNotFoundError(f"Missing asset: {src_path}")
        out_c = OBJ_DIR / "desktop" / "assets" / f"{c_name}.c"
        out_c.parent.mkdir(parents=True, exist_ok=True)
        if not out_c.is_file() or src_path.stat().st_mtime > out_c.stat().st_mtime or bin2c.stat().st_mtime > out_c.stat().st_mtime:
            run_checked([sys.executable, str(bin2c), str(src_path), str(out_c), sym])
        asset_cs.append(out_c)
    return asset_cs


def generate_apps_registry() -> Path:
    gen_apps = REPO_ROOT / "tools" / "gen_apps.py"
    env = os.environ.copy()
    env["ARCTIAN_OBJ"] = str(OBJ_DIR.relative_to(REPO_ROOT)).replace("\\", "/")
    res = subprocess.run([sys.executable, str(gen_apps)], cwd=str(REPO_ROOT), env=env, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"gen_apps.py failed: {res.stderr}\n{res.stdout}")
    if res.stdout:
        print(res.stdout.strip())
    reg_c = OBJ_DIR / "desktop" / "apps_registry.c"
    if not reg_c.is_file():
        raise FileNotFoundError(f"gen_apps.py did not produce {reg_c}")
    return reg_c


def collect_lvgl_sources() -> list[Path]:
    lvgl_src = REPO_ROOT / "third_party" / "lvgl" / "src"
    out: list[Path] = []
    for p in sorted(lvgl_src.rglob("*.c")):
        posix = "/" + p.relative_to(REPO_ROOT).as_posix()
        if any(ex in posix for ex in LVGL_EXCLUDES):
            continue
        out.append(p)
    return out


def run_system_packer(
    *,
    sparse_mode: str = "auto",
    wsl_distro: str | None = None,
    dry_run: bool = False,
) -> int:
    pack_script = REPO_ROOT / "tools" / "mobile" / "pack_mt6580_system.py"
    if not pack_script.is_file():
        raise FileNotFoundError(f"System packer not found: {pack_script}")
    if not OUT_BIN.is_file():
        raise FileNotFoundError(
            f"arctian_init not found at {OUT_BIN}. Build without --pack-only first."
        )

    cmd = [
        sys.executable,
        str(pack_script),
        "--init",
        str(OUT_BIN),
        "--sparse",
        sparse_mode,
    ]
    if wsl_distro:
        cmd.extend(["--wsl-distro", wsl_distro])
    if dry_run:
        cmd.append("--dry-run")

    res = subprocess.run(cmd, cwd=str(REPO_ROOT))
    return res.returncode


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description="Build MT6580 arctian_init and pack arctian-mt6580-system.img (+ .simg)"
    )
    ap.add_argument(
        "--pack-only",
        action="store_true",
        help="Skip compiling arctian_init and only pack arctian-mt6580-system.img/.simg",
    )
    ap.add_argument(
        "--no-pack",
        action="store_true",
        help="Compile/link arctian_init only without packing system.img",
    )
    ap.add_argument(
        "--sparse",
        choices=("auto", "always", "never"),
        default="auto",
        help="Android sparse .simg conversion mode passed to pack_mt6580_system.py",
    )
    ap.add_argument(
        "--wsl-distro",
        default=None,
        help="Optional WSL distro name passed to pack_mt6580_system.py",
    )
    ap.add_argument(
        "--dry-run",
        action="store_true",
        help="Pass --dry-run to pack_mt6580_system.py (when combined with --pack-only, skips compile)",
    )
    return ap


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    if args.pack_only:
        return run_system_packer(
            sparse_mode=args.sparse,
            wsl_distro=args.wsl_distro,
            dry_run=args.dry_run,
        )

    t0 = time.time()
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    OBJ_DIR.mkdir(parents=True, exist_ok=True)

    cc = find_ndk_tool("armv7a-linux-androideabi27-clang")
    strip_tool = find_ndk_tool("llvm-strip")
    readelf_tool = find_ndk_tool("llvm-readelf")

    ver = read_version()
    print(f"[mt6580] compiler : {cc}")
    print(f"[mt6580] version  : {ver}")

    asset_cs = generate_assets()
    apps_reg_c = generate_apps_registry()

    includes = [
        "-Iinclude/arctian",
        "-Imain_kernel",
        "-Ikernel_plus/drivers",
        "-Ikernel_plus/net",
        "-Ikernel_plus/tls",
        "-Ikernel_plus/posix",
        "-Ikernel_plus/system",
        "-Iinstall",
        "-Ilib",
        "-Ilib/core",
        "-Ilib/drivers",
        "-Ilib/storage",
        "-Ilib/fs",
        "-Ilib/crypto",
        "-Ilib/wolf",
        "-Ithird_party",
        "-Ithird_party/mbedtls/include",
        "-Ilib/gfx",
        "-Idesktop",
        "-Idesktop/port",
        "-Idesktop/theme",
        "-Ithird_party/lvgl",
    ]

    common_cflags = [
        "-std=gnu11",
        "-O2",
        "-ffunction-sections",
        "-fdata-sections",
        "-DNDEBUG",
        "-MMD",
        "-MP",
        "-DARCTIAN_MOBILE_BUILD=1",
        "-DARCTIAN_AUTOUSER=1",
        "-DARCTIAN_DEBUG_BOOT=1",
        f'-DARCTIAN_VERSION_STR="{ver}"',
        "-DLV_CONF_INCLUDE_SIMPLE",
        "-Wall",
        "-Wextra",
    ] + includes

    # Build compilation jobs: (src, obj, extra_flags)
    jobs: list[tuple[Path, Path, list[str]]] = []

    # 1. MT6580 PID 1 ASI & ARM32 recover assembly
    jobs.append((
        PID1_DIR / "recover_arm32.S",
        OBJ_DIR / "mt6580_pid1" / "recover_arm32.o",
        ["-MMD", "-MP"],
    ))
    jobs.append((
        PID1_DIR / "mt6580_asi.c",
        OBJ_DIR / "mt6580_pid1" / "mt6580_asi.o",
        common_cflags + ["-fno-stack-protector", "-Werror"],
    ))

    # 2. Desktop core files
    desktop_srcs = [
        p for p in sorted((REPO_ROOT / "desktop").glob("*.c"))
        if p.name not in DESKTOP_EXCLUDES
    ]
    desktop_srcs += [
        REPO_ROOT / "desktop" / "port" / "lv_port.c",
        REPO_ROOT / "desktop" / "theme" / "adl_wolf.c",
        REPO_ROOT / "lib" / "gfx" / "png.c",
        REPO_ROOT / "lib" / "gfx" / "svg.c",
    ]
    for src in desktop_srcs:
        rel = src.relative_to(REPO_ROOT)
        extra = ["-O3"] if src.name in ("png.c", "svg.c", "wallpaper.c") else []
        jobs.append((src, OBJ_DIR / rel.with_suffix(".o"), common_cflags + extra))

    # 3. Embedded assets & apps registry
    for src in asset_cs:
        rel = src.relative_to(OBJ_DIR)
        jobs.append((src, OBJ_DIR / "asset_objs" / rel.with_suffix(".o"), common_cflags))
    jobs.append((apps_reg_c, OBJ_DIR / "desktop" / "apps_registry.o", common_cflags))

    # 4. Built-in desktop apps (desktop/apps/*/main.c)
    for app_dir in sorted((REPO_ROOT / "desktop" / "apps").iterdir()):
        if not app_dir.is_dir() or app_dir.name == "wolf_engine":
            continue
        main_c = app_dir / "main.c"
        if main_c.is_file():
            jobs.append((
                main_c,
                OBJ_DIR / "apps" / f"{app_dir.name}.o",
                common_cflags + [f"-Dapp_entry=app_{app_dir.name}_entry"],
            ))

    # 5. LVGL
    lvgl_srcs = collect_lvgl_sources()
    lvgl_cflags = [f for f in common_cflags if f not in ("-Wall", "-Wextra")] + ["-w"]
    for src in lvgl_srcs:
        rel = src.relative_to(REPO_ROOT)
        extra = ["-O3"] if "draw/sw/" in rel.as_posix() else []
        jobs.append((src, OBJ_DIR / rel.with_suffix(".o"), lvgl_cflags + extra))

    to_compile = [(s, o, fl) for (s, o, fl) in jobs if needs_rebuild(s, o)]
    print(f"[mt6580] total units: {len(jobs)}, compiling: {len(to_compile)}")

    def compile_one(item: tuple[Path, Path, list[str]]) -> str:
        src, obj, flags = item
        obj.parent.mkdir(parents=True, exist_ok=True)
        cmd = [str(cc)] + flags + ["-c", str(src), "-o", str(obj)]
        res = subprocess.run(cmd, cwd=str(REPO_ROOT), capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"Compile failed for {src}:\n{res.stdout}\n{res.stderr}")
        if res.stderr.strip():
            # Surface warnings for non-LVGL files only
            if "third_party/lvgl" not in src.as_posix():
                return f"WARN {src.relative_to(REPO_ROOT)}:\n{res.stderr.strip()}"
        return ""

    workers = min(12, max(2, os.cpu_count() or 4))
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
        futs = [ex.submit(compile_one, j) for j in to_compile]
        for fut in concurrent.futures.as_completed(futs):
            warn = fut.result()
            if warn:
                print(warn)

    # Write response file for linking (avoids Windows command line length limits)
    objs = [str(o) for (_, o, _) in jobs]
    rsp_file = OBJ_DIR / "link_objs.rsp"
    rsp_file.write_text("\n".join(p.replace("\\", "/") for p in objs) + "\n", encoding="utf-8")

    print(f"[mt6580] linking {OUT_UNSTRIPPED} ({len(objs)} objects)...")
    link_cmd = [
        str(cc),
        "-static",
        "-Wl,--gc-sections",
        "-Wl,--wrap=lv_obj_send_event",
        "-Wl,--wrap=__libc_init",
        f"@{rsp_file}",
        "-lm",
        "-o",
        str(OUT_UNSTRIPPED),
    ]
    run_checked(link_cmd)

    # Strip debug symbols into final arctian_init for compact initramfs footprint
    run_checked([str(strip_tool), "--strip-unneeded", str(OUT_UNSTRIPPED), "-o", str(OUT_BIN)])

    size_bytes = OUT_BIN.stat().st_size
    elapsed = time.time() - t0
    print(f"[mt6580] built {OUT_BIN} ({size_bytes} bytes / {size_bytes / (1024*1024):.2f} MiB) in {elapsed:.1f}s")

    # Quick ELF header verification
    hdr = subprocess.run([str(readelf_tool), "-h", str(OUT_BIN)], capture_output=True, text=True)
    if hdr.returncode == 0:
        print(hdr.stdout)

    if args.no_pack:
        return 0

    return run_system_packer(
        sparse_mode=args.sparse,
        wsl_distro=args.wsl_distro,
        dry_run=args.dry_run,
    )


if __name__ == "__main__":
    raise SystemExit(main())
