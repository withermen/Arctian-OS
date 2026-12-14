#!/usr/bin/env bash
# Fetch & extract official Alpine Linux (x86_64 or aarch64, musl) Firefox + GTK3 + Wayland
# runtime bundle into $RUNTIME_DIR/rootfs/ and compress into
# $RUNTIME_DIR/firefox_bundle.tar.gz (outside the git repo).
# Runs cleanly without sudo or Alpine chroot.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
ARCH="${ARCH:-x86_64}"
case "$ARCH" in
    x86_64|aarch64) ;;
    *)
        echo "ERROR: Unsupported ARCH='$ARCH' (expected x86_64 or aarch64)" >&2
        exit 1
        ;;
esac

if [ -n "${FIREFOX_RUNTIME_DIR:-}" ]; then
    RUNTIME_DIR="$FIREFOX_RUNTIME_DIR"
elif [ "$ARCH" = "aarch64" ]; then
    RUNTIME_DIR="/home/duck/firefox-runtime-aarch64"
else
    RUNTIME_DIR="/home/duck/firefox-runtime"
fi

DL_DIR="$RUNTIME_DIR/dl"
ROOTFS="$RUNTIME_DIR/rootfs"
BUNDLE_TAR="$RUNTIME_DIR/firefox_bundle.tar.gz"
ALPINE_BRANCH="${ALPINE_BRANCH:-edge}"
MIRROR="${ALPINE_MIRROR:-https://dl-cdn.alpinelinux.org/alpine}"
MAIN_URL="$MIRROR/$ALPINE_BRANCH/main/$ARCH"
COMM_URL="$MIRROR/$ALPINE_BRANCH/community/$ARCH"
TRIM_MESA_LLVM="${TRIM_MESA_LLVM:-1}"

TOOLCHAIN_DIR="${ARCTIAN_TOOLCHAIN:-$HOME/arctian-toolchain}"

mkdir -p "$DL_DIR" "$ROOTFS"

echo "=== [1/7] Fetching Alpine $ALPINE_BRANCH $ARCH APKINDEX ==="
curl -fsSL "$MAIN_URL/APKINDEX.tar.gz" -o "$DL_DIR/APKINDEX.$ALPINE_BRANCH.$ARCH.main.tar.gz"
curl -fsSL "$COMM_URL/APKINDEX.tar.gz" -o "$DL_DIR/APKINDEX.$ALPINE_BRANCH.$ARCH.comm.tar.gz"
tar -xzOf "$DL_DIR/APKINDEX.$ALPINE_BRANCH.$ARCH.main.tar.gz" APKINDEX > "$DL_DIR/APKINDEX.$ALPINE_BRANCH.$ARCH.main"
tar -xzOf "$DL_DIR/APKINDEX.$ALPINE_BRANCH.$ARCH.comm.tar.gz" APKINDEX > "$DL_DIR/APKINDEX.$ALPINE_BRANCH.$ARCH.comm"

echo "=== [2/7] Resolving complete dependency closure ($ARCH) ==="
PKG_LIST_FILE="$RUNTIME_DIR/resolved_packages.tsv"

FF_VER=$(python3 - "$DL_DIR/APKINDEX.$ALPINE_BRANCH.$ARCH.main" "$DL_DIR/APKINDEX.$ALPINE_BRANCH.$ARCH.comm" "$MAIN_URL" "$COMM_URL" "$PKG_LIST_FILE" <<'PY'
import sys

main_idx, comm_idx, main_url, comm_url, out_path = sys.argv[1:6]

def parse_idx(path, repo_url):
    pkgs = {}
    prov = {}
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        text = f.read()
    for blk in text.split("\n\n"):
        d = {}
        for line in blk.splitlines():
            if ":" in line:
                k, v = line.split(":", 1)
                d[k] = v
        p = d.get("P")
        if not p:
            continue
        d["_url"] = repo_url
        pkgs[p] = d
        prov.setdefault(p, p)
        for pr in d.get("p", "").split():
            name = pr.split("=")[0].split(">")[0].split("<")[0]
            prov.setdefault(name, p)
    return pkgs, prov

p_m, pr_m = parse_idx(main_idx, main_url)
p_c, pr_c = parse_idx(comm_idx, comm_url)
pkgs = {**p_c, **p_m}
prov = {**pr_c, **pr_m}

required_roots = [
    "firefox",
    "gtk+3.0",
    "wayland-libs-client",
    "wayland-libs-cursor",
    "wayland-libs-egl",
    "cairo",
    "pango",
    "harfbuzz",
    "freetype",
    "fontconfig",
    "gdk-pixbuf",
    "libxkbcommon",
    "nss",
    "nspr",
    "icu-libs",
    "ffmpeg-libavcodec",
    "libstdc++",
    "musl",
    "adwaita-icon-theme",
    "xkeyboard-config",
]

optional_roots = [
    "firefox-l10n-tr",
    "ttf-dejavu",
    "font-dejavu",
    "font-noto",
    "gtk+3.0-demo",
    "shared-mime-info",
]

roots = list(required_roots)
for opt in optional_roots:
    if opt in pkgs:
        roots.append(opt)
    elif opt in prov:
        roots.append(prov[opt])
    else:
        print(f"[resolve] optional package not in index (skipping): {opt}", file=sys.stderr)

seen = set()
queue = list(roots)
unresolved = []

while queue:
    cur = queue.pop(0)
    if cur in seen:
        continue
    if cur not in pkgs:
        unresolved.append(cur)
        continue
    seen.add(cur)
    for dep in pkgs[cur].get("D", "").split():
        if dep.startswith("!"):
            continue
        dname = dep.split("=")[0].split(">")[0].split("<")[0].split("~")[0]
        target = prov.get(dname, dname)
        if target not in seen:
            queue.append(target)

if unresolved:
    print(f"[resolve] WARNING: unresolved dependencies: {unresolved}", file=sys.stderr)

total_dl = sum(int(pkgs[p].get("S", 0)) for p in seen)
total_inst = sum(int(pkgs[p].get("I", 0)) for p in seen)
ff_ver = pkgs["firefox"]["V"]
print(f"[resolve] Firefox version: {ff_ver}", file=sys.stderr)
print(f"[resolve] Resolved {len(seen)} packages (dl={total_dl/1e6:.1f} MB, inst={total_inst/1e6:.1f} MB)", file=sys.stderr)

with open(out_path, "w", encoding="utf-8") as out:
    for p in sorted(seen):
        d = pkgs[p]
        apk = f"{p}-{d['V']}.apk"
        out.write(f"{p}\t{d['V']}\t{d['_url']}/{apk}\t{apk}\n")

print(ff_ver.split("-")[0])
PY
)

echo "=== [3/7] Downloading and extracting APKs into $ROOTFS ==="
rm -rf "$ROOTFS"
mkdir -p "$ROOTFS"

while IFS=$'\t' read -r pkg ver url apk; do
    if [ ! -f "$DL_DIR/$apk" ]; then
        echo "  [dl] $apk"
        curl -fsSL "$url" -o "$DL_DIR/$apk.part"
        mv "$DL_DIR/$apk.part" "$DL_DIR/$apk"
    fi
    tar -xzf "$DL_DIR/$apk" -C "$ROOTFS" 2>/dev/null || true
done < "$PKG_LIST_FILE"

rm -f "$ROOTFS"/.PKGINFO "$ROOTFS"/.SIGN.* "$ROOTFS"/.pre-* "$ROOTFS"/.post-* "$ROOTFS"/.trigger 2>/dev/null || true

# Ensure /etc/ld-musl-${ARCH}.path includes both /opt/firefox/* and /*
mkdir -p "$ROOTFS/etc"
cat > "$ROOTFS/etc/ld-musl-${ARCH}.path" <<'EOF'
/opt/firefox/usr/lib/firefox
/opt/firefox/usr/lib
/opt/firefox/lib
/usr/lib/firefox
/usr/lib
/lib
EOF

# Configure Fontconfig to locate bundled DejaVu fonts under /opt/firefox
if [ -d "$ROOTFS/etc/fonts" ]; then
    cat > "$ROOTFS/etc/fonts/local.conf" <<'EOF'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<fontconfig>
  <dir>/opt/firefox/usr/share/fonts</dir>
  <cachedir>/tmp/fontconfig-cache</cachedir>
</fontconfig>
EOF
fi

# Install arctian-wayland compositor inside the self-contained runtime bundle
if [ "$ARCH" = "aarch64" ]; then
    WAYLAND_ELF="$REPO_ROOT/build/userland/arctian-wayland-aarch64.elf"
    if [ ! -x "$WAYLAND_ELF" ] && [ -f "$REPO_ROOT/sdk/wayland/arctian_wayland.c" ]; then
        AARCH64_CC="${AARCH64_CC:-aarch64-linux-gnu-gcc}"
        AARCH64_STRIP="${AARCH64_STRIP:-aarch64-linux-gnu-strip}"
        if command -v "$AARCH64_CC" >/dev/null 2>&1; then
            echo "  Building arctian-wayland-aarch64.elf..."
            mkdir -p "$REPO_ROOT/build/userland"
            "$AARCH64_CC" -O2 -std=c11 -D_GNU_SOURCE -static -Wall -Wextra -Werror \
                -I"$REPO_ROOT/sdk/toolchain/include" -I"$REPO_ROOT/include/arctian" \
                -ffunction-sections -fdata-sections -Wl,--gc-sections \
                -Wl,-Ttext-segment=0x40000000 -Wl,-z,max-page-size=4096 \
                "$REPO_ROOT/sdk/wayland/arctian_wayland.c" -o "$WAYLAND_ELF"
            "$AARCH64_STRIP" --strip-all "$WAYLAND_ELF" 2>/dev/null || true
        fi
    fi
else
    WAYLAND_ELF="$REPO_ROOT/build/userland/arctian-wayland.elf"
    if [ ! -x "$WAYLAND_ELF" ] && [ -x "$REPO_ROOT/sdk/wayland/build_wayland.sh" ]; then
        echo "  Building arctian-wayland.elf..."
        bash "$REPO_ROOT/sdk/wayland/build_wayland.sh"
    fi
fi
if [ -f "$WAYLAND_ELF" ]; then
    mkdir -p "$ROOTFS/usr/bin"
    cp "$WAYLAND_ELF" "$ROOTFS/usr/bin/arctian-wayland"
    chmod +x "$ROOTFS/usr/bin/arctian-wayland"
    echo "  Staged arctian-wayland at $ROOTFS/usr/bin/arctian-wayland ($(stat -c%s "$ROOTFS/usr/bin/arctian-wayland") bytes)"
else
    echo "ERROR: $WAYLAND_ELF not found!" >&2
    exit 1
fi

# Install hello_dyn.elf if built
if [ -f "$RUNTIME_DIR/hello_dyn.elf" ]; then
    mkdir -p "$ROOTFS/usr/bin"
    cp "$RUNTIME_DIR/hello_dyn.elf" "$ROOTFS/usr/bin/hello_dyn.elf"
    chmod +x "$ROOTFS/usr/bin/hello_dyn.elf"
fi

echo "=== [4/7] Installing official Mozilla Turkish (tr) language pack for Firefox $FF_VER ==="
TR_XPI="$DL_DIR/tr-$FF_VER.xpi"
if [ ! -f "$TR_XPI" ]; then
    if [ "$ARCH" = "aarch64" ]; then
        curl -fsSL "https://archive.mozilla.org/pub/firefox/releases/$FF_VER/linux-aarch64/xpi/tr.xpi" -o "$TR_XPI.part" || true
    fi
    if [ ! -s "$TR_XPI.part" ]; then
        curl -fsSL "https://archive.mozilla.org/pub/firefox/releases/$FF_VER/linux-x86_64/xpi/tr.xpi" -o "$TR_XPI.part" || true
    fi
    if [ -s "$TR_XPI.part" ]; then
        mv "$TR_XPI.part" "$TR_XPI"
    else
        rm -f "$TR_XPI.part"
    fi
fi

if [ -s "$TR_XPI" ]; then
    mkdir -p "$ROOTFS/usr/lib/firefox/distribution/extensions" "$ROOTFS/usr/lib/firefox/defaults/pref"
    cp "$TR_XPI" "$ROOTFS/usr/lib/firefox/distribution/extensions/langpack-tr@firefox.mozilla.org.xpi"
    cat > "$ROOTFS/usr/lib/firefox/defaults/pref/arctian.js" <<'EOF'
// Arctian OS Firefox defaults (Turkish UI + full Proton desktop experience)
pref("intl.locale.requested", "tr,en-US");
pref("extensions.autoDisableScopes", 0);
pref("extensions.enabledScopes", 15);
EOF
    echo "  Installed Turkish langpack ($FF_VER): langpack-tr@firefox.mozilla.org.xpi"
else
    echo "  WARNING: Could not download Mozilla tr.xpi for $FF_VER; keeping en-US only" >&2
fi

echo "=== [5/7] Compiling GLib GSettings schemas & runtime caches ==="
SCHEMA_DIR="$ROOTFS/usr/share/glib-2.0/schemas"
if [ -d "$SCHEMA_DIR" ]; then
    GLIB_COMPILE_SCHEMAS=""
    if [ -x "$TOOLCHAIN_DIR/host/usr/bin/glib-compile-schemas" ]; then
        export LD_LIBRARY_PATH="$TOOLCHAIN_DIR/host/usr/lib/x86_64-linux-gnu:$TOOLCHAIN_DIR/host/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
        GLIB_COMPILE_SCHEMAS="$TOOLCHAIN_DIR/host/usr/bin/glib-compile-schemas"
    elif command -v glib-compile-schemas >/dev/null 2>&1; then
        GLIB_COMPILE_SCHEMAS="$(command -v glib-compile-schemas)"
    fi

    if [ -n "$GLIB_COMPILE_SCHEMAS" ]; then
        "$GLIB_COMPILE_SCHEMAS" "$SCHEMA_DIR"
        echo "  Compiled: $SCHEMA_DIR/gschemas.compiled ($(stat -c%s "$SCHEMA_DIR/gschemas.compiled") bytes)"
    else
        echo "ERROR: glib-compile-schemas not found on host or in $TOOLCHAIN_DIR/host!" >&2
        exit 1
    fi
fi

MIME_DIR="$ROOTFS/usr/share/mime"
if [ -d "$MIME_DIR" ]; then
    if command -v update-mime-database >/dev/null 2>&1; then
        update-mime-database "$MIME_DIR"
        echo "  Generated: $MIME_DIR/mime.cache ($(stat -c%s "$MIME_DIR/mime.cache") bytes)"
    elif [ -f /usr/share/mime/mime.cache ] && [ ! -f "$MIME_DIR/mime.cache" ]; then
        cp /usr/share/mime/mime.cache "$MIME_DIR/mime.cache"
        echo "  WARNING: update-mime-database missing; copied host /usr/share/mime/mime.cache" >&2
    fi
    if [ ! -f "$MIME_DIR/mime.cache" ]; then
        echo "ERROR: $MIME_DIR/mime.cache missing and update-mime-database not found!" >&2
        exit 1
    fi
fi

PIXBUF_DIR="$ROOTFS/usr/lib/gdk-pixbuf-2.0/2.10.0"
HOST_ARCH="$(uname -m)"
if [ -d "$PIXBUF_DIR/loaders" ] && compgen -G "$PIXBUF_DIR/loaders/*.so" >/dev/null; then
    LD_MUSL="$ROOTFS/lib/ld-musl-${ARCH}.so.1"
    QEMU_USER=""
    if [ "$HOST_ARCH" != "$ARCH" ] && [ "$ARCH" = "aarch64" ]; then
        if command -v qemu-aarch64-static >/dev/null 2>&1; then
            QEMU_USER="qemu-aarch64-static"
        elif command -v qemu-aarch64 >/dev/null 2>&1; then
            QEMU_USER="qemu-aarch64"
        fi
    fi

    if [ -x "$LD_MUSL" ] && [ -x "$ROOTFS/usr/bin/gdk-pixbuf-query-loaders" ] && { [ "$HOST_ARCH" = "$ARCH" ] || [ -n "$QEMU_USER" ]; }; then
        ${QEMU_USER:+"$QEMU_USER"} "$LD_MUSL" \
            --library-path "$ROOTFS/usr/lib:$ROOTFS/lib" \
            "$ROOTFS/usr/bin/gdk-pixbuf-query-loaders" \
            "$PIXBUF_DIR/loaders"/*.so \
            | sed "s|$ROOTFS|/opt/firefox|g" > "$PIXBUF_DIR/loaders.cache"
        echo "  Generated: $PIXBUF_DIR/loaders.cache ($(stat -c%s "$PIXBUF_DIR/loaders.cache") bytes)"
    elif [ "$HOST_ARCH" = "$ARCH" ] && command -v gdk-pixbuf-query-loaders >/dev/null 2>&1; then
        gdk-pixbuf-query-loaders "$PIXBUF_DIR/loaders"/*.so \
            | sed "s|$ROOTFS|/opt/firefox|g" > "$PIXBUF_DIR/loaders.cache"
        echo "  Generated: $PIXBUF_DIR/loaders.cache ($(stat -c%s "$PIXBUF_DIR/loaders.cache") bytes)"
    elif [ "$HOST_ARCH" != "$ARCH" ]; then
        echo "  WARNING: Cross-arch ($ARCH on $HOST_ARCH) without qemu-aarch64; skipping loaders.cache generation" >&2
    else
        echo "ERROR: gdk-pixbuf-query-loaders not found in rootfs or on host!" >&2
        exit 1
    fi
fi

GLYCIN_CONF_DIR="$ROOTFS/usr/share/glycin-loaders/2+/conf.d"
if [ -d "$GLYCIN_CONF_DIR" ]; then
    for conf in "$GLYCIN_CONF_DIR"/*.conf; do
        [ -f "$conf" ] || continue
        sed -i -E 's|^Exec=/usr/libexec/glycin-loaders/|Exec=/opt/firefox/usr/libexec/glycin-loaders/|' "$conf"
        echo "  Patched glycin loader config: $conf"
    done
fi

echo "=== [6/7] Trimming non-essential development, doc, locale, and extra files ==="
BEFORE_KB="$(du -sk "$ROOTFS" | awk '{print $1}')"

# 1) Headers, static libs, libtool/pkgconfig metadata
rm -rf "$ROOTFS/usr/include" "$ROOTFS/usr/lib/pkgconfig" "$ROOTFS/usr/share/pkgconfig"
find "$ROOTFS" -type f \( -name '*.a' -o -name '*.la' \) -delete 2>/dev/null || true

# 2) Documentation, manpages, info, gtk-doc, bash-completion, desktop files
rm -rf "$ROOTFS/usr/share/man" "$ROOTFS/usr/share/doc" "$ROOTFS/usr/share/gtk-doc" \
       "$ROOTFS/usr/share/info" "$ROOTFS/usr/share/bash-completion" \
       "$ROOTFS/usr/share/applications"

# 3) Unused gettext locales (preserve only tr* and en*)
if [ -d "$ROOTFS/usr/share/locale" ]; then
    find "$ROOTFS/usr/share/locale" -mindepth 1 -maxdepth 1 -type d \
        ! -name 'tr' ! -name 'tr_*' ! -name 'en' ! -name 'en_*' -exec rm -rf {} +
fi

# 4) Unused GObject Introspection typelibs, VDPAU, and redundant extra demo binaries
rm -rf "$ROOTFS/usr/lib/girepository-1.0" "$ROOTFS/usr/lib/vdpau"
rm -f "$ROOTFS/usr/bin/gtk3-demo-application" \
      "$ROOTFS/usr/bin/gtk3-widget-factory" \
      "$ROOTFS/usr/bin/gtk3-icon-browser"

# 5) Keep busybox /bin/sh and trim redundant bash binary/plugins if busybox is present
if [ -x "$ROOTFS/bin/busybox" ]; then
    ln -sf busybox "$ROOTFS/bin/sh"
    rm -rf "$ROOTFS/bin/bash" "$ROOTFS/usr/bin/bash" "$ROOTFS/usr/lib/bash"
fi

# Optional aggressive trim (only when TRIM_MESA_LLVM=1, for pure wl_shm Software WebRender)
if [ "$TRIM_MESA_LLVM" = "1" ]; then
    echo "  [trim] TRIM_MESA_LLVM=1: stripping Mesa/LLVM software GL, Noto fonts, Adwaita cursors"
    rm -rf "$ROOTFS/usr/lib/libLLVM"* "$ROOTFS/usr/lib/libgallium"* \
           "$ROOTFS/usr/lib/libGL"* "$ROOTFS/usr/lib/libEGL"* \
           "$ROOTFS/usr/lib/libGLES"* "$ROOTFS/usr/lib/libSPIRV"* \
           "$ROOTFS/usr/lib/dri" "$ROOTFS/usr/share/drirc.d" \
           "$ROOTFS/usr/share/fonts/noto" "$ROOTFS/usr/share/icons/Adwaita/cursors"
fi

AFTER_KB="$(du -sk "$ROOTFS" | awk '{print $1}')"
echo "  Trimmed rootfs: $((BEFORE_KB / 1024)) MiB -> $((AFTER_KB / 1024)) MiB (saved $(((BEFORE_KB - AFTER_KB) / 1024)) MiB)"

echo "=== [7/7] Verifying recursive ELF DT_NEEDED closure (readelf -d) ==="
python3 - "$ROOTFS" "$TRIM_MESA_LLVM" <<'PY'
import os
import subprocess
import sys

rootfs = sys.argv[1]
trim_mesa = sys.argv[2] == "1"

search_dirs = [
    os.path.join(rootfs, "usr/lib/firefox"),
    os.path.join(rootfs, "usr/lib"),
    os.path.join(rootfs, "lib"),
]

def find_lib(name):
    for d in search_dirs:
        cand = os.path.join(d, name)
        if os.path.exists(cand):
            return os.path.realpath(cand)
    return None

def get_needed(elf_path):
    out = subprocess.check_output(
        ["readelf", "-d", elf_path],
        stderr=subprocess.DEVNULL,
        text=True,
    )
    libs = []
    for line in out.splitlines():
        if "(NEEDED)" in line and "[" in line and "]" in line:
            libs.append(line.split("[", 1)[1].rsplit("]", 1)[0])
    return libs

roots = [
    os.path.join(rootfs, "usr/lib/firefox/firefox"),
    os.path.join(rootfs, "usr/lib/firefox/libxul.so"),
]
ff_dir = os.path.join(rootfs, "usr/lib/firefox")
for r, _, fs in os.walk(ff_dir):
    for fn in fs:
        if fn.endswith(".so"):
            roots.append(os.path.join(r, fn))

for extra in ("usr/bin/gtk3-demo", "usr/bin/hello_dyn.elf"):
    p = os.path.join(rootfs, extra)
    if os.path.exists(p):
        roots.append(p)

if not trim_mesa:
    for gl in ("usr/lib/libGL.so.1", "usr/lib/libEGL.so.1"):
        p = os.path.join(rootfs, gl)
        if os.path.exists(p):
            roots.append(p)

visited_files = set()
missing = []
resolved_map = {}

queue = list(roots)
while queue:
    cur = os.path.realpath(queue.pop(0))
    if cur in visited_files:
        continue
    if not os.path.exists(cur):
        missing.append(("ROOT", cur))
        continue
    visited_files.add(cur)
    for lib in get_needed(cur):
        target = find_lib(lib)
        if target is None:
            missing.append((cur, lib))
        else:
            resolved_map[lib] = target
            if target not in visited_files:
                queue.append(target)

print(f"[closure] Checked {len(visited_files)} ELF objects, {len(resolved_map)} unique DT_NEEDED libraries")
if missing:
    print("[closure] MISSING LIBRARIES:", file=sys.stderr)
    for src, lib in missing:
        print(f"  {lib} (needed by {src})", file=sys.stderr)
    sys.exit(1)
else:
    print("[closure] OK: 0 missing .so libraries!")
PY

echo "=== Final rootfs summary ==="
du -sh "$ROOTFS"

echo "=== [8/8] Compressing runtime bundle (gzip -6) -> $BUNDLE_TAR ==="
tar -C "$ROOTFS" --numeric-owner --owner=0 --group=0 -cf - . | gzip -6 > "$BUNDLE_TAR.part"
mv "$BUNDLE_TAR.part" "$BUNDLE_TAR"
BUNDLE_BYTES="$(stat -c%s "$BUNDLE_TAR")"
BUNDLE_MB="$(python3 -c "print(f'{int($BUNDLE_BYTES) / (1024*1024):.2f}')")"
echo "[firefox_bundle.tar.gz] ${BUNDLE_BYTES} bytes (${BUNDLE_MB} MiB)"
