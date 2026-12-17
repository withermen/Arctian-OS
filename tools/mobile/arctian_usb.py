#!/usr/bin/env python3
"""PC client for Arctian OS Mobile (MT6580) native USB bridge (`arctian_bridge`).

Auto-detects the phone's USB CDC-ACM COM port (VID 0x0E8D), authenticates via
the on-screen trust dialog ("Bu Cihaza Guven"), and runs debug / deployment
commands over /dev/ttyGS0.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import socket
import struct
import sys
import time
import uuid
import zlib
from pathlib import Path

try:
    import serial
    import serial.tools.list_ports
except ImportError as exc:
    sys.stderr.write(f"HATA: pyserial bulunamadi ({exc}). 'pip install pyserial' ile kurun.\n")
    sys.exit(1)


def get_host_identity() -> tuple[str, str]:
    """Return a stable (host_id, host_name) pair for this PC."""
    hostname = socket.gethostname() or "ArctianPC"
    hostname = " ".join(hostname.splitlines()).strip() or "ArctianPC"

    machine_guid = ""
    if os.name == "nt":
        try:
            import winreg  # type: ignore

            with winreg.OpenKey(
                winreg.HKEY_LOCAL_MACHINE,
                r"SOFTWARE\Microsoft\Cryptography",
            ) as key:
                val, _ = winreg.QueryValueEx(key, "MachineGuid")
                if isinstance(val, str):
                    machine_guid = val.strip()
        except OSError:
            pass

    if not machine_guid:
        machine_guid = f"{uuid.getnode():012x}-{hostname}"

    host_id = hashlib.sha256(machine_guid.encode("utf-8")).hexdigest()[:16]
    return host_id, hostname


def find_arctian_port(explicit_port: str | None) -> str:
    """Locate the COM / ttyACM port for the MT6580 Arctian USB CDC-ACM gadget."""
    if explicit_port:
        return explicit_port

    ports = list(serial.tools.list_ports.comports())
    candidates: list[tuple[int, str]] = []
    for p in ports:
        hwid = (p.hwid or "").upper()
        desc = (p.description or "").upper()
        manu = (getattr(p, "manufacturer", None) or "").upper()
        is_mtk = (p.vid == 0x0E8D) or ("VID_0E8D" in hwid) or ("VID:PID=0E8D" in hwid)
        if is_mtk:
            score = 10
            if "ARCTIAN" in desc or "ARCTIAN" in manu:
                score += 20
            if p.pid in (0x2007, 0x2006) or "PID_2007" in hwid or "PID_2006" in hwid:
                score += 5
            candidates.append((score, p.device))

    if candidates:
        candidates.sort(key=lambda item: item[0], reverse=True)
        return candidates[0][1]

    avail = ", ".join(f"{p.device} ({p.hwid})" for p in ports) or "(yok)"
    raise RuntimeError(
        "Arctian Mobile USB COM portu (VID_0E8D) bulunamadi. "
        f"Mevcut portlar: {avail}. '--port COMx' ile manuel belirtebilirsiniz."
    )


def read_line_raw(ser: serial.Serial, timeout_s: float) -> str | None:
    """Read a single '\\n'-terminated line with an explicit deadline."""
    deadline = time.monotonic() + timeout_s
    buf = bytearray()
    while time.monotonic() < deadline:
        ch = ser.read(1)
        if ch:
            if ch == b"\n":
                return buf.rstrip(b"\r").decode("utf-8", errors="replace")
            buf.extend(ch)
        else:
            time.sleep(0.005)
    return None


def read_exact_raw(ser: serial.Serial, size: int, timeout_s: float = 30.0) -> bytes:
    """Read exactly `size` raw bytes from the serial stream."""
    out = bytearray()
    deadline = time.monotonic() + timeout_s
    while len(out) < size:
        if time.monotonic() >= deadline:
            raise TimeoutError(
                f"Veri okuma zaman asimi ({len(out)}/{size} bayt alindi)"
            )
        chunk = ser.read(min(65536, size - len(out)))
        if chunk:
            out.extend(chunk)
        else:
            time.sleep(0.005)
    return bytes(out)


def authenticate(ser: serial.Serial) -> None:
    """Perform HELLO handshake and wait for on-screen user trust if needed."""
    host_id, host_name = get_host_identity()
    ser.reset_input_buffer()
    ser.write(f"HELLO {host_id} {host_name}\n".encode("utf-8"))
    ser.flush()

    resp = read_line_raw(ser, timeout_s=0.35)
    if resp is None:
        print("Telefon ekraninda 'Bu Cihaza Guven' onayini verin...")
        resp = read_line_raw(ser, timeout_s=65.0)

    if resp is None:
        raise TimeoutError("Telefon onay yaniti zaman asimina ugradi.")
    if resp.strip() != "AUTH_OK":
        raise PermissionError(f"Baglanti reddedildi: {resp}")


def write_xrgb8888_png(out_path: Path, width: int, height: int, raw: bytes) -> None:
    """Save little-endian XRGB8888 (BGRX in memory) raw pixels as a PNG image."""
    expected = width * height * 4
    if len(raw) != expected:
        raise ValueError(f"Eksik piksel verisi: {len(raw)} != {expected}")

    try:
        from PIL import Image  # type: ignore

        img = Image.frombytes("RGB", (width, height), raw, "raw", "BGRX")
        img.save(out_path, format="PNG")
        return
    except ImportError:
        pass

    # Pure-Python PNG fallback (filter 0 + RGB24)
    rows = bytearray()
    stride = width * 4
    for y in range(height):
        rows.append(0)
        row_off = y * stride
        for x in range(width):
            px_off = row_off + x * 4
            # ARMv7 little-endian 0x00RRGGBB -> bytes [B, G, R, X]
            rows.append(raw[px_off + 2])
            rows.append(raw[px_off + 1])
            rows.append(raw[px_off + 0])

    def png_chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(bytes(rows), level=6)
    png_bytes = (
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", ihdr)
        + png_chunk(b"IDAT", idat)
        + png_chunk(b"IEND", b"")
    )
    out_path.write_bytes(png_bytes)


def cmd_ping(ser: serial.Serial) -> int:
    ser.write(b"PING\n")
    ser.flush()
    resp = read_line_raw(ser, timeout_s=5.0)
    if resp is None:
        raise TimeoutError("PING yaniti alinamadi.")
    print(resp)
    return 0 if resp == "PONG" else 1


def cmd_info(ser: serial.Serial) -> int:
    ser.write(b"INFO\n")
    ser.flush()
    resp = read_line_raw(ser, timeout_s=5.0)
    if resp is None:
        raise TimeoutError("INFO yaniti alinamadi.")
    print(resp)
    return 0 if resp.startswith("INFO ") else 1


def cmd_stream_end(
    ser: serial.Serial,
    wire_cmd: str,
    timeout_s: float = 30.0,
    line_timeout_s: float = 15.0,
    err_label: str | None = None,
) -> int:
    ser.write(f"{wire_cmd}\n".encode("utf-8"))
    ser.flush()
    deadline = time.monotonic() + timeout_s
    rc = 0
    while time.monotonic() < deadline:
        rem = max(0.2, min(line_timeout_s, deadline - time.monotonic()))
        line = read_line_raw(ser, timeout_s=rem)
        if line is None:
            break
        if line == "END":
            return rc
        if line.startswith("ERR "):
            rc = 1
        print(line)
    label = err_label or wire_cmd.split(" ", 1)[0]
    raise TimeoutError(f"{label} END belirteci alinamadi.")


def cmd_dmesg(ser: serial.Serial) -> int:
    return cmd_stream_end(ser, "DMESG", timeout_s=15.0, line_timeout_s=5.0, err_label="DMESG")


def cmd_reboot(ser: serial.Serial, bootloader: bool = False) -> int:
    cmd = "REBOOT_BOOTLOADER\n" if bootloader else "REBOOT\n"
    ser.write(cmd.encode("ascii"))
    ser.flush()
    resp = read_line_raw(ser, timeout_s=5.0)
    if resp is None:
        raise TimeoutError("Reboot yaniti alinamadi.")
    print(resp)
    return 0 if resp == "OK" else 1


def cmd_push(ser: serial.Serial, local_path: Path, remote_path: str) -> int:
    if not local_path.is_file():
        raise FileNotFoundError(f"Yerel dosya bulunamadi: {local_path}")
    data = local_path.read_bytes()
    size = len(data)
    ser.write(f"PUSH {remote_path} {size}\n".encode("utf-8"))
    ser.flush()

    ready = read_line_raw(ser, timeout_s=10.0)
    if ready != "READY":
        raise RuntimeError(f"Cihaz PUSH icin hazir degil: {ready}")

    chunk_sz = 16384
    for off in range(0, size, chunk_sz):
        ser.write(data[off : off + chunk_sz])
    ser.flush()

    done = read_line_raw(ser, timeout_s=30.0)
    if done is None or not done.startswith("OK "):
        raise RuntimeError(f"PUSH basarisiz: {done}")
    print(f"Gonderildi: {local_path} -> {remote_path} ({size} bayt)")
    return 0


def cmd_exec(ser: serial.Serial, command: str) -> int:
    return cmd_stream_end(ser, f"EXEC {command}", timeout_s=30.0, line_timeout_s=10.0, err_label="EXEC")


def cmd_wifi_status(ser: serial.Serial) -> int:
    return cmd_stream_end(ser, "WIFI_STATUS", timeout_s=15.0, line_timeout_s=10.0, err_label="WIFI_STATUS")


def cmd_wifi_scan(ser: serial.Serial) -> int:
    return cmd_stream_end(ser, "WIFI_SCAN", timeout_s=45.0, line_timeout_s=45.0, err_label="WIFI_SCAN")


def cmd_wifi_connect(ser: serial.Serial, ssid: str, password: str) -> int:
    return cmd_stream_end(
        ser,
        f"WIFI_CONNECT {ssid}|{password}",
        timeout_s=60.0,
        line_timeout_s=60.0,
        err_label="WIFI_CONNECT",
    )


def cmd_http_test(ser: serial.Serial, host: str) -> int:
    return cmd_stream_end(ser, f"HTTP_TEST {host}", timeout_s=35.0, line_timeout_s=35.0, err_label="HTTP_TEST")


def cmd_ls(ser: serial.Serial, path: str) -> int:
    return cmd_stream_end(ser, f"LS {path}", timeout_s=15.0, line_timeout_s=10.0, err_label="LS")


def cmd_shell(ser: serial.Serial, command: str) -> int:
    return cmd_stream_end(ser, f"SHELL {command}", timeout_s=30.0, line_timeout_s=15.0, err_label="SHELL")


def cmd_screencap(ser: serial.Serial, out_path: Path) -> int:
    ser.write(b"SCREENCAP\n")
    ser.flush()
    hdr = read_line_raw(ser, timeout_s=10.0)
    if hdr is None or not hdr.startswith("RAW "):
        raise RuntimeError(f"SCREENCAP basarisiz: {hdr}")
    parts = hdr.split()
    if len(parts) != 3:
        raise RuntimeError(f"Gecersiz SCREENCAP basligi: {hdr}")
    w, h = int(parts[1]), int(parts[2])
    raw = read_exact_raw(ser, w * h * 4, timeout_s=45.0)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    write_xrgb8888_png(out_path, w, h, raw)
    print(f"Ekran goruntusu kaydedildi: {out_path} ({w}x{h})")
    return 0


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description="Arctian OS Mobile (MT6580) native USB bridge client"
    )
    ap.add_argument(
        "-p", "--port",
        default=None,
        help="Seri port adi (orn. COM5 veya /dev/ttyACM0); verilmezse VID_0E8D otomatik aranir.",
    )
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("ping", help="Baglanti testi (PING -> PONG)")
    sub.add_parser("info", help="Cihaz surum, ekran, pil ve Wi-Fi bilgisi")
    sub.add_parser("dmesg", help="Son 4 KB cekirdek/init gunlugu")
    sub.add_parser("reboot", help="Cihazi yeniden baslat")
    sub.add_parser("reboot-bootloader", help="Cihazi Fastboot (bootloader) modunda yeniden baslat")

    p_push = sub.add_parser("push", help="Yerel dosyayi cihaza gonder")
    p_push.add_argument("local", type=Path)
    p_push.add_argument("remote")

    p_exec = sub.add_parser("exec", help="Cihazda komut calistir")
    p_exec.add_argument("command", nargs=argparse.REMAINDER)

    sub.add_parser("wifi-status", help="wlan0 durumu, IP, SSID, moduller ve son hata")
    sub.add_parser("wifi-scan", help="Wi-Fi aglarini tara (SSID + RSSI)")

    p_wconn = sub.add_parser("wifi-connect", help="Wi-Fi agina baglan + DHCP + DNS")
    p_wconn.add_argument("ssid", help="Ag adi (tam veya kismi/buyuk-kucuk harf duyarsiz)")
    p_wconn.add_argument("password", nargs="?", default="", help="Parola (acik ag icin bos)")

    p_http = sub.add_parser("http-test", help="DNS + TCP + TLS/HTTP baglanti testi")
    p_http.add_argument("host", help="Hedef alan adi veya URL (orn. github.com)")

    p_ls = sub.add_parser("ls", help="Cihazdaki dizini listele")
    p_ls.add_argument("path", nargs="?", default="/")

    p_sh = sub.add_parser("shell", help="Cihazda kabuk/yerlesik inceleme komutu calistir")
    p_sh.add_argument("command", nargs=argparse.REMAINDER)

    p_cap = sub.add_parser("screencap", help="Canli ekran goruntusunu PNG olarak kaydet")
    p_cap.add_argument("out", type=Path)
    return ap


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        port = find_arctian_port(args.port)
        with serial.Serial(port, baudrate=115200, timeout=0.2, write_timeout=15.0) as ser:
            ser.dtr = True
            ser.rts = True
            authenticate(ser)

            if args.cmd == "ping":
                return cmd_ping(ser)
            if args.cmd == "info":
                return cmd_info(ser)
            if args.cmd == "dmesg":
                return cmd_dmesg(ser)
            if args.cmd == "reboot":
                return cmd_reboot(ser, bootloader=False)
            if args.cmd == "reboot-bootloader":
                return cmd_reboot(ser, bootloader=True)
            if args.cmd == "push":
                return cmd_push(ser, args.local, args.remote)
            if args.cmd == "exec":
                cmdline = " ".join(args.command).strip()
                if not cmdline:
                    raise ValueError("exec icin komut belirtmelisiniz.")
                return cmd_exec(ser, cmdline)
            if args.cmd == "wifi-status":
                return cmd_wifi_status(ser)
            if args.cmd == "wifi-scan":
                return cmd_wifi_scan(ser)
            if args.cmd == "wifi-connect":
                return cmd_wifi_connect(ser, args.ssid, args.password)
            if args.cmd == "http-test":
                return cmd_http_test(ser, args.host)
            if args.cmd == "ls":
                return cmd_ls(ser, args.path)
            if args.cmd == "shell":
                cmdline = " ".join(args.command).strip()
                if not cmdline:
                    raise ValueError("shell icin komut belirtmelisiniz.")
                return cmd_shell(ser, cmdline)
            if args.cmd == "screencap":
                return cmd_screencap(ser, args.out)
    except Exception as exc:
        sys.stderr.write(f"HATA: {exc}\n")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
