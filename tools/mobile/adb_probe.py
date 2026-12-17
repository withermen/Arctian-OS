#!/usr/bin/env python3
"""
Arctian Mobile (No-SIM, No-Camera) - Read-only ADB hardware prober.

Works on both Windows and WSL. Safely probes a connected Android phone using
read-only `adb` commands, saves the hardware profile to:
    <repo>/mobile/device_profile.json
and prints a concise Turkish summary.
"""

from __future__ import annotations

import argparse
import datetime
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_OUT_PATH = REPO_ROOT / "mobile" / "device_profile.json"

TOUCH_NAME_HINTS = (
    "touch",
    "ts",
    "fts",
    "synaptics",
    "goodix",
    "elan",
    "atmel",
    "novatek",
    "focaltech",
    "himax",
    "ilitek",
    "sec_touch",
    "himax",
    "gt9",
    "mxt",
)


def is_wsl() -> bool:
    if sys.platform != "linux":
        return False
    try:
        with open("/proc/version", "r", encoding="utf-8", errors="ignore") as f:
            ver = f.read().lower()
        return "microsoft" in ver or "wsl" in ver
    except OSError:
        return False


def find_adb(explicit: Optional[str] = None) -> Optional[str]:
    if explicit:
        return shutil.which(explicit) or (explicit if Path(explicit).exists() else None)

    for cand in ("adb", "adb.exe"):
        found = shutil.which(cand)
        if found:
            return found

    candidates: List[Path] = []
    if os.name == "nt":
        local_app = os.environ.get("LOCALAPPDATA")
        if local_app:
            candidates.append(Path(local_app) / "Android" / "Sdk" / "platform-tools" / "adb.exe")
        user_prof = os.environ.get("USERPROFILE")
        if user_prof:
            candidates.append(Path(user_prof) / "scoop" / "shims" / "adb.exe")
        candidates.append(Path("C:/platform-tools/adb.exe"))
    elif is_wsl():
        users_dir = Path("/mnt/c/Users")
        if users_dir.is_dir():
            for entry in users_dir.iterdir():
                if entry.is_dir():
                    candidates.append(
                        entry / "AppData" / "Local" / "Android" / "Sdk" / "platform-tools" / "adb.exe"
                    )
        candidates.append(Path("/mnt/c/platform-tools/adb.exe"))

    for path in candidates:
        if path.is_file():
            return str(path)
    return None


def run_adb(
    adb_bin: str,
    args: List[str],
    serial: Optional[str] = None,
    timeout: int = 15,
) -> Tuple[int, str, str]:
    cmd = [adb_bin]
    if serial:
        cmd.extend(["-s", serial])
    cmd.extend(args)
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


def list_adb_devices(adb_bin: str) -> List[Tuple[str, str]]:
    rc, out, err = run_adb(adb_bin, ["devices"])
    if rc != 0:
        raise RuntimeError(f"adb devices basarisiz oldu: {err or out}")
    devices: List[Tuple[str, str]] = []
    for line in out.splitlines():
        line = line.strip()
        if not line or line.startswith("List of devices"):
            continue
        parts = line.split()
        if len(parts) >= 2:
            devices.append((parts[0], parts[1]))
    return devices


def adb_shell(adb_bin: str, serial: Optional[str], shell_cmd: str) -> Tuple[int, str, str]:
    return run_adb(adb_bin, ["shell", shell_cmd], serial=serial)


def getprop(adb_bin: str, serial: Optional[str], prop: str) -> str:
    rc, out, _ = adb_shell(adb_bin, serial, f"getprop {prop}")
    if rc != 0:
        return ""
    return out.strip()


def parse_wm_size(raw: str) -> Dict[str, Any]:
    res: Dict[str, Any] = {"raw": raw, "physical": None, "override": None, "width": None, "height": None}
    for line in raw.splitlines():
        m_phys = re.search(r"Physical size:\s*(\d+)\s*x\s*(\d+)", line, re.IGNORECASE)
        if m_phys:
            w, h = int(m_phys.group(1)), int(m_phys.group(2))
            res["physical"] = f"{w}x{h}"
            res["width"], res["height"] = w, h
        m_ov = re.search(r"Override size:\s*(\d+)\s*x\s*(\d+)", line, re.IGNORECASE)
        if m_ov:
            w, h = int(m_ov.group(1)), int(m_ov.group(2))
            res["override"] = f"{w}x{h}"
            res["width"], res["height"] = w, h
    return res


def parse_wm_density(raw: str) -> Dict[str, Any]:
    res: Dict[str, Any] = {"raw": raw, "physical": None, "override": None, "effective": None}
    for line in raw.splitlines():
        m_phys = re.search(r"Physical density:\s*(\d+)", line, re.IGNORECASE)
        if m_phys:
            d = int(m_phys.group(1))
            res["physical"] = d
            res["effective"] = d
        m_ov = re.search(r"Override density:\s*(\d+)", line, re.IGNORECASE)
        if m_ov:
            d = int(m_ov.group(1))
            res["override"] = d
            res["effective"] = d
    return res


def probe_fb0(adb_bin: str, serial: Optional[str]) -> Dict[str, Any]:
    fb_info: Dict[str, Any] = {
        "virtual_size": None,
        "bits_per_pixel": None,
        "readable": False,
    }
    rc_vs, out_vs, _ = adb_shell(
        adb_bin, serial, "cat /sys/class/graphics/fb0/virtual_size 2>/dev/null"
    )
    if rc_vs == 0 and out_vs and "Permission denied" not in out_vs:
        fb_info["virtual_size"] = out_vs.strip()
        fb_info["readable"] = True

    rc_bpp, out_bpp, _ = adb_shell(
        adb_bin, serial, "cat /sys/class/graphics/fb0/bits_per_pixel 2>/dev/null"
    )
    if rc_bpp == 0 and out_bpp and "Permission denied" not in out_bpp:
        val = out_bpp.strip()
        fb_info["bits_per_pixel"] = int(val) if val.isdigit() else val
        fb_info["readable"] = True

    return fb_info


def parse_getevent_pl(raw: str) -> List[Dict[str, Any]]:
    devices: List[Dict[str, Any]] = []
    cur: Optional[Dict[str, Any]] = None

    for line in raw.splitlines():
        m_dev = re.match(r"^\s*add device \d+:\s*(/dev/input/\S+)", line)
        if m_dev:
            if cur is not None:
                devices.append(cur)
            cur = {
                "device": m_dev.group(1),
                "name": "",
                "has_abs_mt_position_x": False,
                "has_abs_mt_position_y": False,
                "abs_mt_position_x": None,
                "abs_mt_position_y": None,
                "input_props": [],
                "source": "getevent -pl",
            }
            continue

        if cur is None:
            continue

        m_name = re.match(r'^\s*name:\s*"([^"]*)"', line)
        if m_name:
            cur["name"] = m_name.group(1)
            continue

        if "ABS_MT_POSITION_X" in line or re.match(r"^\s*0035\s*:", line):
            cur["has_abs_mt_position_x"] = True
            cur["abs_mt_position_x"] = _parse_abs_range(line)
        elif "ABS_MT_POSITION_Y" in line or re.match(r"^\s*0036\s*:", line):
            cur["has_abs_mt_position_y"] = True
            cur["abs_mt_position_y"] = _parse_abs_range(line)
        elif "INPUT_PROP_DIRECT" in line:
            cur["input_props"].append("INPUT_PROP_DIRECT")

    if cur is not None:
        devices.append(cur)

    filtered: List[Dict[str, Any]] = []
    for d in devices:
        lname = d["name"].lower()
        is_touch = (
            d["has_abs_mt_position_x"]
            or d["has_abs_mt_position_y"]
            or any(h in lname for h in TOUCH_NAME_HINTS)
        )
        if is_touch:
            filtered.append(d)
    return filtered


def _parse_abs_range(line: str) -> Dict[str, Any]:
    info: Dict[str, Any] = {"raw": line.strip()}
    for key in ("value", "min", "max", "fuzz", "flat", "resolution"):
        m = re.search(rf"{key}\s+(-?\d+)", line)
        if m:
            info[key] = int(m.group(1))
    return info


def parse_proc_input_devices(raw: str) -> List[Dict[str, Any]]:
    blocks = [b.strip() for b in raw.split("\n\n") if b.strip()]
    touch_devs: List[Dict[str, Any]] = []

    for blk in blocks:
        name = ""
        handlers: List[str] = []
        bus = ""
        abs_mask = ""
        prop_mask = ""
        for line in blk.splitlines():
            if line.startswith("N: Name="):
                name = line.split("=", 1)[1].strip().strip('"')
            elif line.startswith("H: Handlers="):
                handlers = line.split("=", 1)[1].strip().split()
            elif line.startswith("I: "):
                bus = line[3:].strip()
            elif line.startswith("B: ABS="):
                abs_mask = line.split("=", 1)[1].strip()
            elif line.startswith("B: PROP="):
                prop_mask = line.split("=", 1)[1].strip()

        lname = name.lower()
        # Bit 0x35 (53) in ABS bitmask corresponds to ABS_MT_POSITION_X
        has_mt_bit = _abs_mask_has_mt_x(abs_mask)
        if has_mt_bit or any(h in lname for h in TOUCH_NAME_HINTS):
            event_nodes = [f"/dev/input/{h}" for h in handlers if h.startswith("event")]
            touch_devs.append(
                {
                    "name": name,
                    "bus": bus,
                    "handlers": handlers,
                    "device": event_nodes[0] if event_nodes else "",
                    "abs_bitmask": abs_mask,
                    "prop_bitmask": prop_mask,
                    "has_abs_mt_position_x": has_mt_bit,
                    "source": "/proc/bus/input/devices",
                }
            )
    return touch_devs


def _abs_mask_has_mt_x(abs_mask: str) -> bool:
    """Check if /proc/bus/input/devices B: ABS= hex words have bit 0x35 (ABS_MT_POSITION_X)."""
    if not abs_mask:
        return False
    words = abs_mask.split()
    # Words are printed most-significant word first; each word is 32 or 64 bits.
    # On 64-bit kernels (16 hex chars per word), bit 53 is in word[-1] bit 53.
    # On 32-bit kernels (8 hex chars per word), bit 53 is in word[-2] bit 21.
    try:
        val = int("".join(w.zfill(8) for w in words), 16)
        return bool((val >> 0x35) & 1)
    except ValueError:
        return False


def probe_touch_devices(adb_bin: str, serial: Optional[str]) -> Dict[str, Any]:
    rc_ge, out_ge, _ = adb_shell(adb_bin, serial, "getevent -pl 2>/dev/null")
    ge_devs = parse_getevent_pl(out_ge) if rc_ge == 0 and out_ge else []

    rc_pi, out_pi, _ = adb_shell(adb_bin, serial, "cat /proc/bus/input/devices 2>/dev/null")
    pi_devs = parse_proc_input_devices(out_pi) if rc_pi == 0 and out_pi else []

    merged: List[Dict[str, Any]] = []
    by_dev: Dict[str, Dict[str, Any]] = {}
    for d in ge_devs:
        key = d.get("device") or d.get("name")
        merged.append(d)
        if key:
            by_dev[key] = d

    for d in pi_devs:
        key = d.get("device") or d.get("name")
        if key and key in by_dev:
            by_dev[key].setdefault("handlers", d.get("handlers", []))
            by_dev[key].setdefault("bus", d.get("bus", ""))
            by_dev[key].setdefault("abs_bitmask", d.get("abs_bitmask", ""))
        else:
            merged.append(d)

    return {
        "count": len(merged),
        "devices": merged,
    }


def probe_devicetree(adb_bin: str, serial: Optional[str]) -> Dict[str, Any]:
    rc_dt, out_dt, _ = adb_shell(
        adb_bin,
        serial,
        "tr '\\0' '\\n' < /proc/device-tree/compatible 2>/dev/null",
    )
    compat_list = [s.strip() for s in out_dt.splitlines() if s.strip()] if rc_dt == 0 else []

    rc_model, out_model, _ = adb_shell(
        adb_bin,
        serial,
        "tr '\\0' ' ' < /proc/device-tree/model 2>/dev/null",
    )
    dt_model = out_model.strip() if rc_model == 0 else ""

    rc_fdt, out_fdt, _ = adb_shell(
        adb_bin,
        serial,
        "if [ -e /sys/firmware/fdt ]; then ls -l /sys/firmware/fdt 2>/dev/null; "
        "if [ -r /sys/firmware/fdt ]; then echo READABLE=1; else echo READABLE=0; fi; "
        "else echo MISSING; fi",
    )
    fdt_exists = rc_fdt == 0 and "MISSING" not in out_fdt and bool(out_fdt)
    fdt_readable = "READABLE=1" in out_fdt

    return {
        "model": dt_model or None,
        "compatible": compat_list,
        "sys_firmware_fdt": {
            "exists": fdt_exists,
            "readable": fdt_readable,
            "detail": out_fdt.strip(),
        },
    }


def probe_bootloader(adb_bin: str, serial: Optional[str]) -> Dict[str, Any]:
    flash_locked = getprop(adb_bin, serial, "ro.boot.flash.locked")
    verified_state = getprop(adb_bin, serial, "ro.boot.verifiedbootstate")
    vbmeta_state = getprop(adb_bin, serial, "ro.boot.vbmeta.device_state")
    oem_unlock_allowed = getprop(adb_bin, serial, "sys.oem_unlock_allowed")

    unlocked: Optional[bool] = None
    if flash_locked == "0" or vbmeta_state == "unlocked":
        unlocked = True
    elif flash_locked == "1" or vbmeta_state == "locked":
        unlocked = False

    return {
        "unlocked": unlocked,
        "ro.boot.flash.locked": flash_locked or None,
        "ro.boot.verifiedbootstate": verified_state or None,
        "ro.boot.vbmeta.device_state": vbmeta_state or None,
        "sys.oem_unlock_allowed": oem_unlock_allowed or None,
    }


def build_profile(adb_bin: str, serial: Optional[str]) -> Dict[str, Any]:
    _, uname_out, _ = adb_shell(adb_bin, serial, "uname -a")
    _, wm_size_out, _ = adb_shell(adb_bin, serial, "wm size")
    _, wm_dens_out, _ = adb_shell(adb_bin, serial, "wm density")

    profile: Dict[str, Any] = {
        "schema": "arctian.mobile.device_profile.v1",
        "probed_at_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "adb_serial": serial,
        "sim_supported": False,
        "camera_supported": False,
        "capabilities": {
            "sim_supported": False,
            "camera_supported": False,
            "wifi_target": True,
            "touch_target": True,
            "simplefb_target": True,
        },
        "device": {
            "model": getprop(adb_bin, serial, "ro.product.model"),
            "manufacturer": getprop(adb_bin, serial, "ro.product.manufacturer"),
            "brand": getprop(adb_bin, serial, "ro.product.brand"),
            "device": getprop(adb_bin, serial, "ro.product.device"),
            "android_version": getprop(adb_bin, serial, "ro.build.version.release"),
            "android_sdk": getprop(adb_bin, serial, "ro.build.version.sdk"),
            "board_platform": getprop(adb_bin, serial, "ro.board.platform"),
            "hardware": getprop(adb_bin, serial, "ro.hardware"),
            "cpu_abi": getprop(adb_bin, serial, "ro.product.cpu.abi"),
            "kernel_uname": uname_out,
        },
        "display": {
            "wm_size": parse_wm_size(wm_size_out),
            "wm_density": parse_wm_density(wm_dens_out),
            "fb0": probe_fb0(adb_bin, serial),
        },
        "touch_inputs": probe_touch_devices(adb_bin, serial),
        "devicetree": probe_devicetree(adb_bin, serial),
        "bootloader": probe_bootloader(adb_bin, serial),
    }
    return profile


def print_turkish_summary(profile: Dict[str, Any], out_path: Path) -> None:
    dev = profile["device"]
    disp = profile["display"]
    sz = disp["wm_size"]
    dn = disp["wm_density"]
    fb0 = disp["fb0"]
    touch = profile["touch_inputs"]
    dt = profile["devicetree"]
    bl = profile["bootloader"]

    print("\n=== Arctian Mobile Donanim Profili (ADB Salt-Okunur Tarama) ===")
    print(f"Cihaz            : {dev['manufacturer']} {dev['model']} ({dev['device']})")
    print(f"Android Surumu   : {dev['android_version']} (SDK {dev['android_sdk']})")
    print(f"Platform / SoC   : ro.board.platform={dev['board_platform'] or '-'} | ro.hardware={dev['hardware'] or '-'}")
    print(f"CPU ABI          : {dev['cpu_abi'] or '-'}")
    print(f"Kernel           : {dev['kernel_uname'] or '-'}")

    res_str = sz.get("override") or sz.get("physical") or "-"
    dens_str = str(dn.get("effective") or "-")
    print(f"Ekran Cozunurluk : {res_str} @ {dens_str} dpi")
    if fb0["readable"]:
        print(f"fb0 SimpleFB     : virtual_size={fb0['virtual_size']}, bpp={fb0['bits_per_pixel']}")
    else:
        print("fb0 SimpleFB     : /sys/class/graphics/fb0 okunamadi (root yetkisi gerekebilir)")

    print(f"Dokunmatik Aygit : {touch['count']} adet bulundu")
    for td in touch["devices"]:
        rng = ""
        if td.get("abs_mt_position_x") and td.get("abs_mt_position_y"):
            mx = td["abs_mt_position_x"].get("max", "?")
            my = td["abs_mt_position_y"].get("max", "?")
            rng = f" [X max={mx}, Y max={my}]"
        print(f"  - {td.get('device') or '?'} : {td.get('name') or 'isimsiz'}{rng}")

    if dt["compatible"]:
        print(f"Device Tree      : {', '.join(dt['compatible'][:4])}")
    else:
        print("Device Tree      : /proc/device-tree/compatible okunamadi veya bos")
    fdt = dt["sys_firmware_fdt"]
    print(f"/sys/firmware/fdt: {'var' if fdt['exists'] else 'yok'} ({'okunabilir' if fdt['readable'] else 'okunamiyor'})")

    if bl["unlocked"] is True:
        bl_text = "ACIK (unlocked)"
    elif bl["unlocked"] is False:
        bl_text = "KILITLI (locked) - fastboot boot icin OEM kilidi acilmalidir"
    else:
        bl_text = "Bilinmiyor"
    print(
        f"Bootloader Durum : {bl_text} "
        f"(flash.locked={bl['ro.boot.flash.locked']}, verifiedbootstate={bl['ro.boot.verifiedbootstate']})"
    )
    print(
        f"Donanim Politikasi: SIM desteklenmiyor (sim_supported={profile['sim_supported']}), "
        f"Kamera desteklenmiyor (camera_supported={profile['camera_supported']})"
    )
    print(f"Profil kaydedildi : {out_path}\n")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Arctian Mobile (No-SIM, No-Camera) salt-okunur ADB donanim tarayici."
    )
    parser.add_argument("-s", "--device", help="Hedef ADB cihaz seri numarasi")
    parser.add_argument("--adb", help="Kullanilacak adb ikili dosya yolu")
    parser.add_argument(
        "-o",
        "--out",
        default=str(DEFAULT_OUT_PATH),
        help=f"Cikti JSON dosyasi (varsayilan: {DEFAULT_OUT_PATH})",
    )
    args = parser.parse_args()

    adb_bin = find_adb(args.adb)
    if not adb_bin:
        sys.stderr.write(
            "HATA: `adb` bulunamadi. Android Platform-Tools'u kurun ve PATH'e ekleyin.\n"
        )
        return 1

    try:
        devices = list_adb_devices(adb_bin)
    except RuntimeError as exc:
        sys.stderr.write(f"HATA: {exc}\n")
        return 1

    if not devices:
        sys.stderr.write(
            "HATA: Bagli ADB cihazi bulunamadi. USB Hata Ayiklama (USB Debugging) acik mi?\n"
        )
        return 1

    serial = args.device
    if serial:
        matched = [st for dev_id, st in devices if dev_id == serial]
        if not matched:
            sys.stderr.write(f"HATA: Belirtilen cihaz bulunamadi: {serial}\n")
            return 1
        state = matched[0]
    else:
        ready = [(dev_id, st) for dev_id, st in devices if st == "device"]
        if len(ready) == 1:
            serial, state = ready[0]
        elif len(ready) > 1:
            sys.stderr.write(
                "HATA: Birden fazla ADB cihazi bagli. Lutfen `-s <seri>` ile secin:\n"
            )
            for dev_id, st in devices:
                sys.stderr.write(f"  - {dev_id} ({st})\n")
            return 1
        else:
            serial, state = devices[0]

    if state != "device":
        sys.stderr.write(
            f"HATA: Cihaz ({serial}) hazir degil, durum='{state}'. "
            "Telefon ekraninda USB hata ayiklama onayini kabul edin.\n"
        )
        return 1

    profile = build_profile(adb_bin, serial)
    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(profile, f, indent=2, ensure_ascii=False)
        f.write("\n")

    print_turkish_summary(profile, out_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
