#!/usr/bin/env python3
"""
Arctian Mobile (No-SIM, No-Camera) - Safe ADB/Fastboot deployment CLI.

Supports:
  --probe          Run tools/mobile/adb_probe.py (read-only hardware probe)
  --push-apps      Push staged AArch64 .wlf apps from build/mobile/apps/ to
                   /data/local/tmp/arctian/apps/ on the phone via ADB
  --mode fastboot  Check fastboot devices, optionally reboot via ADB into
                   bootloader, and RAM-boot build/mobile/arctian-mobile-boot.img
                   (`fastboot boot`, non-destructive unless `--flash` is given)
  --mode preview   Check build/mobile/arctian-mobile-boot.img, staged .wlf
                   apps, and print the step-by-step evening test commands
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import List, Optional, Tuple


SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parents[1]
PROBE_SCRIPT = SCRIPT_DIR / "adb_probe.py"
DEFAULT_BOOTIMG = REPO_ROOT / "build" / "mobile" / "arctian-mobile-boot.img"
DEFAULT_IMAGE = REPO_ROOT / "build" / "mobile" / "Image"
DEFAULT_PROFILE = REPO_ROOT / "mobile" / "device_profile.json"
DEFAULT_APPS_DIR = REPO_ROOT / "build" / "mobile" / "apps"
DEVICE_APPS_DIR = "/data/local/tmp/arctian/apps"


def is_wsl() -> bool:
    if sys.platform != "linux":
        return False
    try:
        with open("/proc/version", "r", encoding="utf-8", errors="ignore") as f:
            ver = f.read().lower()
        return "microsoft" in ver or "wsl" in ver
    except OSError:
        return False


def find_tool(name: str, explicit: Optional[str] = None) -> Optional[str]:
    if explicit:
        return shutil.which(explicit) or (explicit if Path(explicit).exists() else None)

    for cand in (name, f"{name}.exe"):
        found = shutil.which(cand)
        if found:
            return found

    exe = f"{name}.exe"
    candidates: List[Path] = []
    if os.name == "nt":
        local_app = os.environ.get("LOCALAPPDATA")
        if local_app:
            candidates.append(Path(local_app) / "Android" / "Sdk" / "platform-tools" / exe)
        user_prof = os.environ.get("USERPROFILE")
        if user_prof:
            candidates.append(Path(user_prof) / "scoop" / "shims" / exe)
        candidates.append(Path("C:/platform-tools") / exe)
    elif is_wsl():
        users_dir = Path("/mnt/c/Users")
        if users_dir.is_dir():
            for entry in users_dir.iterdir():
                if entry.is_dir():
                    candidates.append(
                        entry / "AppData" / "Local" / "Android" / "Sdk" / "platform-tools" / exe
                    )
        candidates.append(Path("/mnt/c/platform-tools") / exe)

    for path in candidates:
        if path.is_file():
            return str(path)
    return None


def run_cmd(cmd: List[str], timeout: int = 30) -> Tuple[int, str, str]:
    try:
        proc = subprocess.run(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
        )
        return proc.returncode, proc.stdout.strip(), proc.stderr.strip()
    except subprocess.TimeoutExpired:
        return 124, "", "Zaman asimi (timeout)"
    except OSError as exc:
        return 127, "", str(exc)


def list_fastboot_devices(fb_bin: str) -> List[Tuple[str, str]]:
    rc, out, err = run_cmd([fb_bin, "devices"])
    if rc != 0:
        raise RuntimeError(f"fastboot devices basarisiz oldu: {err or out}")
    devs: List[Tuple[str, str]] = []
    for line in out.splitlines():
        line = line.strip()
        if not line:
            continue
        parts = line.split()
        if len(parts) >= 2:
            devs.append((parts[0], parts[1]))
    return devs


def list_adb_devices(adb_bin: str) -> List[Tuple[str, str]]:
    rc, out, err = run_cmd([adb_bin, "devices"])
    if rc != 0:
        raise RuntimeError(f"adb devices basarisiz oldu: {err or out}")
    devs: List[Tuple[str, str]] = []
    for line in out.splitlines():
        line = line.strip()
        if not line or line.startswith("List of devices"):
            continue
        parts = line.split()
        if len(parts) >= 2:
            devs.append((parts[0], parts[1]))
    return devs


def get_staged_apps(apps_dir: Path) -> Tuple[List[Path], bool, int]:
    if not apps_dir.is_dir():
        return [], False, 0
    wlf_files = sorted(p for p in apps_dir.glob("*.wlf") if p.is_file())
    has_firefox = any(p.name == "firefox-aarch64.wlf" for p in wlf_files)
    total_bytes = sum(p.stat().st_size for p in wlf_files)
    return wlf_files, has_firefox, total_bytes


def select_adb_device(adb_bin: str, requested_device: Optional[str]) -> str:
    adb_devs = list_adb_devices(adb_bin)
    ready_adb = [d for d, st in adb_devs if st == "device"]
    if requested_device:
        matched = [(d, st) for d, st in adb_devs if d == requested_device]
        if not matched:
            raise RuntimeError(f"Belirtilen ADB cihazi bulunamadi: {requested_device}")
        if matched[0][1] != "device":
            raise RuntimeError(
                f"ADB cihazi hazir degil ({requested_device}: durum={matched[0][1]}). "
                "USB Hata Ayiklama iznini onaylayin."
            )
        return requested_device
    if len(ready_adb) > 1:
        raise RuntimeError(
            "Birden fazla ADB cihazi bagli. `-s <seri>` ile hedef cihazi belirtin."
        )
    if not ready_adb:
        raise RuntimeError(
            "Bagli ve hazir ('device') ADB cihazi bulunamadi. "
            "USB Hata Ayiklama'yi acip cihazi baglayin."
        )
    return ready_adb[0]


def cmd_probe(args: argparse.Namespace) -> int:
    if not PROBE_SCRIPT.is_file():
        sys.stderr.write(f"HATA: Probe betigi bulunamadi: {PROBE_SCRIPT}\n")
        return 1
    cmd = [sys.executable, str(PROBE_SCRIPT)]
    if args.device:
        cmd.extend(["-s", args.device])
    if args.adb:
        cmd.extend(["--adb", args.adb])
    return subprocess.call(cmd)


def cmd_preview(args: argparse.Namespace) -> int:
    bootimg = Path(args.image)
    img_ok = bootimg.is_file()
    raw_ok = DEFAULT_IMAGE.is_file()
    prof_ok = DEFAULT_PROFILE.is_file()

    print("\n=== Arctian Mobile (No-SIM, No-Camera) Aksam Test Onizlemesi ===")
    print(f"Kernel Image    : {DEFAULT_IMAGE} -> {'MEVCUT' if raw_ok else 'EKSIK'}")
    if img_ok:
        sz_mb = bootimg.stat().st_size / (1024 * 1024)
        print(f"Boot Imaji      : {bootimg} -> HAZIR ({sz_mb:.2f} MiB)")
    else:
        print(f"Boot Imaji      : {bootimg} -> EKSIK")

    if prof_ok:
        try:
            prof = json.loads(DEFAULT_PROFILE.read_text(encoding="utf-8"))
            dev = prof.get("device", {})
            bl = prof.get("bootloader", {})
            print(
                f"Cihaz Profili   : {dev.get('manufacturer', '')} {dev.get('model', '')} "
                f"(platform={dev.get('board_platform') or '-'}, unlocked={bl.get('unlocked')})"
            )
        except (OSError, json.JSONDecodeError):
            print(f"Cihaz Profili   : {DEFAULT_PROFILE} (okunamadi)")
    else:
        print(f"Cihaz Profili   : {DEFAULT_PROFILE} -> HENUZ OLUSTURULMADI")

    apps_dir = Path(args.apps_dir)
    wlf_files, has_firefox, total_bytes = get_staged_apps(apps_dir)
    manifest_ok = (apps_dir / "manifest.json").is_file()
    if wlf_files:
        apps_mb = total_bytes / (1024 * 1024)
        ff_txt = "MEVCUT" if has_firefox else "EKSIK"
        man_txt = "manifest.json var" if manifest_ok else "manifest.json eksik"
        print(
            f"Mobil .WLF App  : {apps_dir} -> {len(wlf_files)} uygulama hazir "
            f"({apps_mb:.2f} MiB, {man_txt}), firefox-aarch64.wlf: {ff_txt}"
        )
    else:
        print(
            f"Mobil .WLF App  : {apps_dir} -> HAZIR DEGIL "
            "(0 uygulama; firefox-aarch64.wlf: EKSIK)"
        )

    print("\n--- Adim Adim Aksam Test Komutlari ---")
    print("1) Telefonu USB Hata Ayiklama acik sekilde baglayip salt-okunur tarama yapin:")
    print("   python3 tools/mobile/adb_probe.py")
    print("\n2) AArch64 .WLF uygulama paketlerini hazirlayip telefona gonderin:")
    print("   python3 tools/mobile/pack_mobile_wlf.py")
    print("   python3 tools/mobile/adb_deploy.py --push-apps")
    print("\n3) Arctian Mobile AArch64 cekirdegini derleyin:")
    print("   make mobile")
    print("\n4) Android boot.img olusturun (eger make mobile otomatik paketlemediyse):")
    print("   python3 tools/mobile/mk_mobile_bootimg.py --kernel build/mobile/Image --out build/mobile/arctian-mobile-boot.img")
    print("\n5) Telefonu bootloader/fastboot moduna alip RAM uzerinden kalici olmayan baslatma yapin:")
    print("   python3 tools/mobile/adb_deploy.py --mode fastboot --reboot-bootloader")
    print("   (Dogrudan fastboot modundaysa: python3 tools/mobile/adb_deploy.py --mode fastboot)")
    print("\nNot: Varsayilan davranis `fastboot boot` kullanir; telefonun `boot` bolumune")
    print("     kalici yazma yapmaz. Telefon yeniden baslatildiginda orijinal Android geri gelir.")
    print("     SIM ve Kamera bilesenleri bilerek devre disidir.\n")
    return 0


def cmd_push_apps(args: argparse.Namespace) -> int:
    apps_dir = Path(args.apps_dir)
    wlf_files, has_firefox, total_bytes = get_staged_apps(apps_dir)
    if not wlf_files:
        sys.stderr.write(
            f"HATA: Gonderilecek .wlf uygulamasi bulunamadi: {apps_dir}\n"
            "Once `python3 tools/mobile/pack_mobile_wlf.py` calistirin.\n"
        )
        return 1

    adb_bin = find_tool("adb", args.adb)
    if not adb_bin:
        if args.dry_run:
            adb_bin = "adb"
        else:
            sys.stderr.write(
                "HATA: `adb` bulunamadi. Android Platform-Tools'u kurun ve PATH'e ekleyin.\n"
            )
            return 1

    if args.dry_run:
        try:
            serial = select_adb_device(adb_bin, args.device) if adb_bin != "adb" else (args.device or "<ADB_SERIAL>")
        except RuntimeError:
            serial = args.device or "<ADB_SERIAL>"
    else:
        try:
            serial = select_adb_device(adb_bin, args.device)
        except RuntimeError as exc:
            sys.stderr.write(f"HATA: {exc}\n")
            return 1

    total_mb = total_bytes / (1024 * 1024)
    print(
        f"\n=== Arctian Mobile .WLF Uygulama Gonderimi ({len(wlf_files)} dosya, {total_mb:.2f} MiB) ==="
    )
    print(f"Kaynak Klasor   : {apps_dir}")
    print(f"Hedef Cihaz     : {serial}")
    print(f"Cihaz Dizini    : {DEVICE_APPS_DIR}/")
    print(f"Firefox AArch64 : {'DAHIL' if has_firefox else 'EKSIK'}")

    mkdir_cmd = [adb_bin, "-s", serial, "shell", "mkdir", "-p", DEVICE_APPS_DIR]
    if args.dry_run:
        print(f"[dry-run] {' '.join(mkdir_cmd)}")
    else:
        rc, out, err = run_cmd(mkdir_cmd, timeout=30)
        if rc != 0:
            sys.stderr.write(f"HATA: Cihazda hedef klasor olusturulamadi: {err or out}\n")
            return 1

    pushed_count = 0
    for idx, wlf_path in enumerate(wlf_files, start=1):
        remote_path = f"{DEVICE_APPS_DIR}/{wlf_path.name}"
        size_mb = wlf_path.stat().st_size / (1024 * 1024)
        print(f"[{idx}/{len(wlf_files)}] Gonderiliyor: {wlf_path.name} ({size_mb:.2f} MiB) -> {remote_path}")
        push_cmd = [adb_bin, "-s", serial, "push", str(wlf_path), remote_path]
        if args.dry_run:
            print(f"[dry-run] {' '.join(push_cmd)}")
            pushed_count += 1
            continue
        rc, out, err = run_cmd(push_cmd, timeout=300)
        if rc != 0:
            sys.stderr.write(
                f"HATA: {wlf_path.name} cihaza gonderilemedi (kod={rc}): {err or out}\n"
            )
            return 1
        pushed_count += 1

    manifest_path = apps_dir / "manifest.json"
    if manifest_path.is_file():
        remote_manifest = f"{DEVICE_APPS_DIR}/manifest.json"
        m_cmd = [adb_bin, "-s", serial, "push", str(manifest_path), remote_manifest]
        if args.dry_run:
            print(f"[dry-run] {' '.join(m_cmd)}")
        else:
            rc, out, err = run_cmd(m_cmd, timeout=30)
            if rc != 0:
                sys.stderr.write(f"UYARI: manifest.json gonderilemedi: {err or out}\n")

    if args.dry_run:
        print(
            f"[dry-run] Dogrulama komutu: {adb_bin} -s {serial} shell ls -1 {DEVICE_APPS_DIR}/"
        )
        print(f"[dry-run] Toplam {pushed_count}/{len(wlf_files)} .wlf dosyasi simule edildi.\n")
        return 0

    rc, out, err = run_cmd([adb_bin, "-s", serial, "shell", "ls", "-1", DEVICE_APPS_DIR], timeout=30)
    if rc != 0:
        sys.stderr.write(f"HATA: Cihazdaki .wlf dosya sayisi dogrulanamadi: {err or out}\n")
        return 1

    remote_wlfs = {
        line.strip().rsplit("/", 1)[-1]
        for line in out.splitlines()
        if line.strip().lower().endswith(".wlf")
    }
    expected_names = {p.name for p in wlf_files}
    missing = sorted(expected_names - remote_wlfs)

    print(
        f"\nDogrulama: Gonderilen={pushed_count}/{len(wlf_files)}, "
        f"Telefondaki .wlf sayisi={len(remote_wlfs)}/{len(wlf_files)}"
    )
    if missing:
        sys.stderr.write(
            "HATA: Telefonda eksik .wlf dosyalari tespit edildi: " + ", ".join(missing) + "\n"
        )
        return 1

    print(
        f"BASARILI: Tum {len(wlf_files)} .wlf uygulamasi {DEVICE_APPS_DIR}/ dizinine aktarildi ve dogrulandi.\n"
    )
    return 0


def cmd_fastboot(args: argparse.Namespace) -> int:
    bootimg = Path(args.image)
    if not bootimg.is_file():
        sys.stderr.write(
            f"HATA: Boot imaji bulunamadi: {bootimg}\n"
            "Once `make mobile` veya `python3 tools/mobile/mk_mobile_bootimg.py` calistirin.\n"
        )
        return 1

    fb_bin = find_tool("fastboot", args.fastboot)
    if not fb_bin:
        sys.stderr.write(
            "HATA: `fastboot` bulunamadi. Android Platform-Tools'u kurun ve PATH'e ekleyin.\n"
        )
        return 1

    try:
        fb_devs = list_fastboot_devices(fb_bin)
    except RuntimeError as exc:
        sys.stderr.write(f"HATA: {exc}\n")
        return 1

    if not fb_devs and args.reboot_bootloader:
        adb_bin = find_tool("adb", args.adb)
        if not adb_bin:
            sys.stderr.write("HATA: `--reboot-bootloader` icin `adb` bulunamadi.\n")
            return 1
        try:
            adb_devs = list_adb_devices(adb_bin)
        except RuntimeError as exc:
            sys.stderr.write(f"HATA: {exc}\n")
            return 1

        ready_adb = [d for d, st in adb_devs if st == "device"]
        target_adb = args.device or (ready_adb[0] if len(ready_adb) == 1 else None)
        if not target_adb:
            sys.stderr.write(
                "HATA: Bootloader'a gecirmek icin hazir tek bir ADB cihazi bulunamadi.\n"
            )
            return 1

        print(f"ADB cihazi ({target_adb}) bootloader moduna yeniden baslatiliyor...")
        if not args.dry_run:
            rc, out, err = run_cmd([adb_bin, "-s", target_adb, "reboot", "bootloader"])
            if rc != 0:
                sys.stderr.write(f"HATA: adb reboot bootloader basarisiz: {err or out}\n")
                return 1
            deadline = time.monotonic() + args.wait_seconds
            while time.monotonic() < deadline:
                time.sleep(1.5)
                fb_devs = list_fastboot_devices(fb_bin)
                if fb_devs:
                    break

    if args.dry_run and not fb_devs:
        fb_serial = args.device or "<FASTBOOT_SERIAL>"
    else:
        if not fb_devs:
            sys.stderr.write(
                "HATA: Bagli `fastboot` cihazi bulunamadi.\n"
                "Cihazi bootloader moduna alin veya `--reboot-bootloader` bayragiyla tekrar deneyin.\n"
            )
            return 1
        if args.device:
            matched = [d for d, _ in fb_devs if d == args.device]
            if not matched:
                sys.stderr.write(f"HATA: Fastboot cihazi bulunamadi: {args.device}\n")
                return 1
            fb_serial = matched[0]
        elif len(fb_devs) > 1:
            sys.stderr.write(
                "HATA: Birden fazla fastboot cihazi bagli. `-s <seri>` ile belirtin.\n"
            )
            return 1
        else:
            fb_serial = fb_devs[0][0]

    if args.flash:
        print(
            "\nUYARI: `--flash` secenegi telefonun kalici `boot` bolumune yazacaktir!\n"
            f"Hedef cihaz: {fb_serial}\n"
            f"Imaj       : {bootimg}"
        )
        if not args.yes and not args.dry_run:
            ans = input("Devam etmek icin 'FLASH' yazin: ").strip()
            if ans != "FLASH":
                print("Iptal edildi. Kalici yazma yapilmadi.")
                return 1
        fb_cmd = [fb_bin, "-s", fb_serial, "flash", "boot", str(bootimg)]
        action_desc = "Kalici boot bolumune yaziliyor (`fastboot flash boot`)"
    else:
        fb_cmd = [fb_bin, "-s", fb_serial, "boot", str(bootimg)]
        action_desc = "RAM uzerinden kalici olmayan baslatma yapiliyor (`fastboot boot`)"

    print(f"{action_desc}: {' '.join(fb_cmd)}")
    if args.dry_run:
        print("[dry-run] Komut calistirilmadi.")
        return 0

    proc = subprocess.run(fb_cmd)
    if proc.returncode != 0:
        sys.stderr.write(f"HATA: fastboot komutu basarisiz oldu (kod={proc.returncode}).\n")
        return proc.returncode

    print("Islem tamamlandi.")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Arctian Mobile (No-SIM, No-Camera) ADB/Fastboot dagitim araci."
    )
    parser.add_argument(
        "--probe",
        action="store_true",
        help="Salt-okunur ADB donanim taramasini (adb_probe.py) calistir",
    )
    parser.add_argument(
        "--push-apps",
        action="store_true",
        help=f"build/mobile/apps/ altindaki .wlf uygulamalarini telefona ({DEVICE_APPS_DIR}/) gonder",
    )
    parser.add_argument(
        "--apps-dir",
        default=str(DEFAULT_APPS_DIR),
        help=f"Mobil .wlf uygulamalari klasoru (varsayilan: {DEFAULT_APPS_DIR})",
    )
    parser.add_argument(
        "--mode",
        choices=("fastboot", "preview"),
        help="Dagitim modu: fastboot (RAM boot) veya preview (adim adim rehber)",
    )
    parser.add_argument("-s", "--device", help="Hedef cihaz seri numarasi")
    parser.add_argument("--adb", help="Ozel adb ikili yolu")
    parser.add_argument("--fastboot", help="Ozel fastboot ikili yolu")
    parser.add_argument(
        "--image",
        default=str(DEFAULT_BOOTIMG),
        help=f"Boot imaji yolu (varsayilan: {DEFAULT_BOOTIMG})",
    )
    parser.add_argument(
        "--reboot-bootloader",
        action="store_true",
        help="Fastboot cihazi yoksa `adb reboot bootloader` ile bootloader'a gec",
    )
    parser.add_argument(
        "--wait-seconds",
        type=int,
        default=30,
        help="Bootloader bekleme suresi (saniye, varsayilan: 30)",
    )
    parser.add_argument(
        "--flash",
        action="store_true",
        help="TEHLIKELI: RAM boot yerine kalici `fastboot flash boot` calistir",
    )
    parser.add_argument(
        "--yes",
        action="store_true",
        help="`--flash` onay istemini atla",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Komutlari calistirmadan ekrana yaz",
    )

    args = parser.parse_args()

    if not args.probe and not args.mode and not args.push_apps:
        parser.print_help()
        return 1

    if args.probe:
        rc = cmd_probe(args)
        if rc != 0:
            return rc

    if args.push_apps:
        rc = cmd_push_apps(args)
        if rc != 0:
            return rc

    if args.mode == "preview":
        return cmd_preview(args)
    if args.mode == "fastboot":
        return cmd_fastboot(args)

    return 0


if __name__ == "__main__":
    sys.exit(main())
