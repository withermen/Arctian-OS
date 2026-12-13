#!/usr/bin/env python3
"""Arctian OS guncelleme varliklari uretir: imzali update.txt + moduller.

Sozlesme (GitHub varlik kipi, bkz. include/arctian/update.h):
  - OS, en son surumden "update.txt" varligini ceker.
  - Manifestte package=<ad.wlf> ile anilan her modul yine ayni surumde
    varlik olarak durur; OS taban adrese ekleyip indirir.
  - Manifest govdesi (sig= satiri hariç) mağaza anahtarıyla
    RSA/SHA-256 imzalanir; OS imzasiz manifesti kabul etmez.

Kullanim (repo kokunden):
  python3 tools/make_update.py --version 0.8.2 --notes "duzeltmeler" \
      [--out build/update] murekkep=build/wlf/murekkep.wlf \
      [--system kernel_plus=build/obj/kernel_plus.bin] ...

  --version OS surumudur; kullanici update_check()'te kendi surumuyle
  karsilastirir. Moduller .wlf olmali (imzali) — kurulumda OS tarafinda
  da imza + CRC dogrulanir, bozuk/ruuzgarli paket kurulmaz.

  --system cekirdek guncellemesi dosyasidir (0.8.2): duz .bin ikilisi.
  Boyut/CRC yaninda AMOD icin gerekli load/bss/type/flags de manifesta
  yazilir (layout.json + elf'ten); dosya B yuvasina akisla indirilir.

Cikt: build/update/update.txt ve build/update/<ad>.wlf (oldugu gibi
kopyalanir; release'e hepsi birlikte yuklenir).
"""
import argparse
import hashlib
import os
import sys
import time
import zlib

_HERE = os.path.dirname(os.path.abspath(__file__))
_ROOT = os.path.dirname(_HERE)
sys.path.insert(0, os.path.join(_ROOT, "store", "common"))
import wlflib  # noqa: E402
sys.path.insert(0, _HERE)
from arctianpack import elf_bss_size  # noqa: E402


def layout_module(mid):
    """layout.json'daki modul kaydi (load/type/flags/elf yollari)."""
    import json
    cfg = json.load(open(os.path.join(_ROOT, "config", "layout.json"), encoding="utf-8"))
    objdir = os.environ.get("ARCTIAN_OBJ", "build/obj").replace("\\", "/")
    def _fix(v):
        if isinstance(v, str) and v.startswith("build/obj/"):
            return objdir + v[len("build/obj"):]
        return v
    for m in cfg.get("modules", []):
        if m["name"] == mid:
            for k in ("bin", "elf"):
                if k in m:
                    m[k] = _fix(m[k])
            return m
    return None


def resolve_signing_key():
    """ARCTIAN_SIGN_KEY env varsa kullan; yoksa yerel dev anahtarina uyari ile dus."""
    env_key = os.environ.get("ARCTIAN_SIGN_KEY", "").strip()
    if env_key:
        if not os.path.isfile(env_key):
            raise SystemExit("ARCTIAN_SIGN_KEY dosyasi yok: %s" % env_key)
        return wlflib.load_key(env_key)
    dev_key = os.environ.get("DUCKSTORE_SIGN_KEY", "").strip() or wlflib.default_key_path()
    print("[WARN] using local dev signing key: %s" % dev_key, file=sys.stderr)
    return wlflib.load_key(dev_key)


def build_manifest(version, notes, modules, system=(), image=None, key=None):
    """modules: [(id, dosya_yolu)] -> (govde, icerik_listesi).
    system:  [(id, dosya_yolu)] cekirdek guncellemesi ikilileri (0.8.2).
    image:   (id, dosya_yolu) opsiyonel UEFI ESP @image (1.1+, 1.0 guvenle yoksayar)."""
    if key is None:
        key = resolve_signing_key()
    lines = ["#arctian-update 1\n",
             "version=" + wlflib.enc(version) + "\n",
             "notes=" + wlflib.enc(notes) + "\n",
             "released=%d\n" % int(time.time())]
    staged = []
    for mid, path in modules:
        with open(path, "rb") as f:
            data = f.read()
        if not wlflib.verify_pkg(data, key=key):
            raise SystemExit("modul imzali/gecerli degil: %s" % path)
        crc = zlib.crc32(data) & 0xFFFFFFFF
        asset = mid + ".wlf"
        lines.append("@file\n")
        lines.append("id=" + wlflib.enc(mid) + "\n")
        lines.append("version=" + wlflib.enc(version) + "\n")
        lines.append("size=%d\n" % len(data))
        lines.append("crc=%08x\n" % crc)
        lines.append("package=" + asset + "\n")   # varlik adi: taban + ad
        staged.append((asset, data))
    for mid, path in system:
        with open(path, "rb") as f:
            data = f.read()
        lay = layout_module(mid)
        if not lay:
            raise SystemExit("layout.json'da sistem modulu yok: %s" % mid)
        bss = elf_bss_size(lay["elf"]) if lay.get("elf") else 0
        crc = zlib.crc32(data) & 0xFFFFFFFF
        asset = mid + ".bin"
        lines.append("@file\n")
        lines.append("id=" + wlflib.enc(mid) + "\n")
        lines.append("version=" + wlflib.enc(version) + "\n")
        lines.append("kind=system\n")
        lines.append("size=%d\n" % len(data))
        lines.append("crc=%08x\n" % crc)
        lines.append("package=" + asset + "\n")
        # AMOD basligi icin alanlar (onluk taban; desktop u_atoi ile okur)
        lines.append("type=%d\n" % lay.get("type", 1))
        lines.append("load=%d\n" % int(lay["load_addr"], 16))
        lines.append("bss=%d\n" % bss)
        lines.append("flags=%d\n" % lay.get("flags", 0))
        staged.append((asset, data))
    if image:
        img_id, img_path = image
        with open(img_path, "rb") as f:
            data = f.read()
        asset = os.path.basename(img_path)
        sha = hashlib.sha256(data).hexdigest()
        lines.append("@image\n")
        lines.append("id=" + wlflib.enc(img_id) + "\n")
        lines.append("size=%d\n" % len(data))
        lines.append("sha256=" + sha + "\n")
        lines.append("package=" + asset + "\n")
        staged.append((asset, data))
    body = "".join(lines)
    text = body + "sig=" + wlflib.sign_hex(body.encode("utf-8"), key=key) + "\n"
    return text, staged


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--version", required=True, help="surum, orn. 0.8.2")
    ap.add_argument("--notes", default="", help="kisa aciklama")
    ap.add_argument("--out", default=os.path.join(_ROOT, "build", "update"))
    ap.add_argument("--system", action="append", default=[],
                    metavar="id=yol.bin",
                    help="cekirdek guncellemesi dosyasi (tekrarlanabilir)")
    ap.add_argument("--image", default=None, metavar="id=yol",
                    help="opsiyonel @image varligi (orn. KERNEL.ELF=build/uefi/KERNEL.ELF)")
    ap.add_argument("modules", nargs="*", metavar="id=yol.wlf")
    a = ap.parse_args()

    mods = []
    for m in a.modules:
        if "=" not in m:
            raise SystemExit("modul bicimi id=yol.wlf: %s" % m)
        mid, path = m.split("=", 1)
        if not os.path.isfile(path):
            raise SystemExit("dosya yok: %s" % path)
        mods.append((mid, path))
    sysmods = []
    for m in a.system:
        if "=" not in m:
            raise SystemExit("sistem bicimi id=yol.bin: %s" % m)
        mid, path = m.split("=", 1)
        if not os.path.isfile(path):
            raise SystemExit("dosya yok: %s" % path)
        sysmods.append((mid, path))
    img_pair = None
    if a.image:
        if "=" not in a.image:
            raise SystemExit("image bicimi id=yol: %s" % a.image)
        iid, ipath = a.image.split("=", 1)
        if not os.path.isfile(ipath):
            raise SystemExit("dosya yok: %s" % ipath)
        img_pair = (iid, ipath)
    if not mods and not sysmods and not img_pair:
        raise SystemExit("en az bir modul, --system veya --image verilmeli")

    os.makedirs(a.out, exist_ok=True)
    text, staged = build_manifest(a.version, a.notes, mods, sysmods, img_pair)
    with open(os.path.join(a.out, "update.txt"), "w", newline="") as f:
        f.write(text)
    for asset, data in staged:
        with open(os.path.join(a.out, asset), "wb") as f:
            f.write(data)
    print("yazildi: %s (%d modul, %d sistem, %d bayt manifest)"
          % (os.path.join(a.out, "update.txt"), len(mods), len(sysmods), len(text)))


if __name__ == "__main__":
    main()
