#!/usr/bin/env python3
"""
html2wlf.py — Package a standalone HTML5/WebGL file into a signed Ring-3 .wlf app.

Packages build/userland/html_runner.elf + embedded HTML + metadata + ARCHTML1
footer inside a standard WLF1 (WLF_FLAG_RING3_ELF) container signed with the
store RSA-2048 key (tools/keys/dev_rsa2048.txt).
"""
import argparse
import html
import os
import struct
import sys

ARCHTML_MAGIC = b"ARCHTML1"
FOOTER_FMT = "<QQQQ8s"
FOOTER_SIZE = struct.calcsize(FOOTER_FMT)  # 40 bytes


def default_repo_root() -> str:
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def make_default_svg(title: str) -> bytes:
    clean = "".join(ch for ch in title.strip() if ch.isalnum())
    badge = (clean[:2] if clean else "HT").upper()
    badge_esc = html.escape(badge, quote=True)
    svg = (
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
        '<rect x="4" y="4" width="40" height="40" rx="9" fill="#141824" '
        'stroke="#F97316" stroke-width="2.2"/>'
        '<path d="M12 14h24v20H12z" fill="none" stroke="#38BDF8" stroke-width="1.5" opacity="0.45"/>'
        f'<text x="24" y="29" text-anchor="middle" font-family="sans-serif" '
        f'font-size="14" font-weight="bold" fill="#F8FAFC">{badge_esc}</text>'
        '</svg>'
    )
    return svg.encode("utf-8")


def build_wlf(
    html_path: str,
    out_wlf: str,
    app_id: str,
    title: str,
    category: str = "Genel",
    icon_path: str = "",
    version: str = "1.0",
    publisher: str = "Arctian OS",
    width: int = 1200,
    height: int = 760,
    elf_path: str = "",
    key_path: str = "",
) -> dict:
    root = default_repo_root()
    sys.path.insert(0, os.path.join(root, "store", "common"))
    import wlflib

    if not elf_path:
        elf_path = os.path.join(root, "build", "userland", "html_runner.elf")
    if not os.path.isfile(elf_path):
        raise FileNotFoundError(
            f"html_runner.elf not found at {elf_path}; run sdk/html_runner/build_runner.sh first"
        )
    if not os.path.isfile(html_path):
        raise FileNotFoundError(f"input HTML file not found: {html_path}")

    with open(elf_path, "rb") as f:
        elf_bytes = f.read()
    with open(html_path, "rb") as f:
        html_bytes = f.read()
    if not html_bytes:
        raise ValueError(f"input HTML file is empty: {html_path}")

    if icon_path:
        with open(icon_path, "rb") as f:
            icon_bytes = f.read()
    else:
        icon_bytes = make_default_svg(title)

    key = wlflib.load_key(key_path or None)

    meta = {
        "name": app_id,
        "title": title,
        "version": version,
        "publisher": publisher,
        "category": category,
        "role": "ui",
        "w": width,
        "h": height,
        "resizable": True,
        "system": False,
        "permissions": ["fs", "net", "exec"],
    }

    mblk = wlflib._pack_meta(meta)
    payload_off = wlflib.HDR_SIZE + len(mblk) + len(icon_bytes)

    html_offset = payload_off + len(elf_bytes)
    html_size = len(html_bytes)
    meta_bytes = (
        f"id={app_id}\ntitle={title}\ncategory={category}\n".encode("utf-8")
    )
    meta_offset = html_offset + html_size
    meta_size = len(meta_bytes)

    footer = struct.pack(
        FOOTER_FMT, html_offset, html_size, meta_offset, meta_size, ARCHTML_MAGIC
    )
    assert len(footer) == FOOTER_SIZE

    combined_payload = elf_bytes + html_bytes + meta_bytes + footer
    total_est = payload_off + len(combined_payload) + wlflib.SIG_TRAILER_LEN
    if total_est > wlflib.WLF_MAX_PACKAGE:
        raise ValueError(f"package size {total_est} exceeds WLF_MAX_PACKAGE")

    blob = wlflib.pack_ring3_elf(
        meta, combined_payload, icon=icon_bytes, key=key, sign_pkg=True
    )

    out_dir = os.path.dirname(os.path.abspath(out_wlf))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    with open(out_wlf, "wb") as f:
        f.write(blob)

    # Verify WLF1 container, RSA-2048 signature, and ARCHTML1 footer
    info = wlflib.validate(blob)
    if not wlflib.verify_pkg(blob, key):
        raise RuntimeError("RSA-2048 signature verification failed!")
    if blob[-wlflib.SIG_TRAILER_LEN:-wlflib.SIG_RSA_LEN] != wlflib.SIG_MAGIC:
        raise RuntimeError("Missing ASG1 signature trailer!")

    ftr_start = len(blob) - wlflib.SIG_TRAILER_LEN - FOOTER_SIZE
    ftr_end = len(blob) - wlflib.SIG_TRAILER_LEN
    got_hoff, got_hsz, got_moff, got_msz, got_magic = struct.unpack(
        FOOTER_FMT, blob[ftr_start:ftr_end]
    )
    if got_magic != ARCHTML_MAGIC or got_hoff != html_offset or got_hsz != html_size:
        raise RuntimeError("ARCHTML1 footer verification failed!")
    if got_moff != meta_offset or got_msz != meta_size:
        raise RuntimeError("ARCHTML1 metadata offset/size mismatch!")

    return {
        "out": out_wlf,
        "total_bytes": len(blob),
        "elf_bytes": len(elf_bytes),
        "html_bytes": html_size,
        "meta_bytes": meta_size,
        "html_offset": html_offset,
        "flags": info["flags"],
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Package a standalone HTML file into a signed Arctian OS .wlf app."
    )
    parser.add_argument("input_html", help="Path to standalone HTML file")
    parser.add_argument("-o", "--output", required=True, help="Output .wlf path")
    parser.add_argument("--id", required=True, help="App ID (a-z, 0-9, -, _)")
    parser.add_argument("--title", required=True, help="App display title")
    parser.add_argument("--category", default="Genel", help="App category (default: Genel)")
    parser.add_argument("--icon", default="", help="Optional SVG icon path")
    parser.add_argument("--version", default="1.0", help="App version (default: 1.0)")
    parser.add_argument("--publisher", default="Arctian OS", help="Publisher name")
    parser.add_argument("--width", type=int, default=1200, help="Window width (default: 1200)")
    parser.add_argument("--height", type=int, default=760, help="Window height (default: 760)")
    parser.add_argument("--elf", default="", help="Override html_runner.elf path")
    parser.add_argument("--key", default="", help="Override RSA-2048 signing key path")
    args = parser.parse_args()

    res = build_wlf(
        html_path=args.input_html,
        out_wlf=args.output,
        app_id=args.id,
        title=args.title,
        category=args.category,
        icon_path=args.icon,
        version=args.version,
        publisher=args.publisher,
        width=args.width,
        height=args.height,
        elf_path=args.elf,
        key_path=args.key,
    )
    print(
        f"[html2wlf] OK {res['out']}: total={res['total_bytes']} B | "
        f"runner={res['elf_bytes']} B | html={res['html_bytes']} B | "
        f"html_off={res['html_offset']} | flags=0x{res['flags']:04x} | "
        f"RSA2048=OK | ARCHTML1=OK"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
