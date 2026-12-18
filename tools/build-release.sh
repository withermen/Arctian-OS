#!/bin/bash
# build.bat bunu cagirir: build-release.sh <repo-wsl-yolu>
# /mnt/c (9P) uzerinde make D-state hang yapabildigi icin ext4 kopyada
# derler, ISO/IMG/BOOTX64.EFI'yi repo build/ klasorune geri kopyalar.
set -e
SRC="$1"
if [ -z "$SRC" ] || [ ! -d "$SRC" ]; then
  echo "HATA: proje yolu bos/gecersiz: '$SRC'"
  exit 1
fi
DST="$HOME/arctian-build"
mkdir -p "$DST"
rsync -a --delete \
  --exclude='/build' --exclude='/.git' --exclude='/browser_gemini' \
  --exclude='/.qwen' --exclude='/release' --exclude='/.orch' \
  "$SRC/" "$DST/"
cd "$DST"
rm -f /tmp/GMfifo*
if [ -d "$SRC/build/wlf" ]; then
  mkdir -p build/wlf
  cp -f "$SRC/build/wlf/"*.wlf build/wlf/ 2>/dev/null || true
fi
if [ -f "$SRC/build/firefox.wlf" ]; then
  cp -f "$SRC/build/firefox.wlf" build/firefox.wlf
fi
make -j4 efi
make -j4 pack
mkdir -p "$SRC/build" "$SRC/build/uefi"
cp -f build/arctian.iso build/arctian.img "$SRC/build/"
if [ -f build/uefi/BOOTX64.EFI ]; then
  cp -f build/uefi/BOOTX64.EFI "$SRC/build/uefi/BOOTX64.EFI"
fi
echo "BUILD_EXT4_OK ISO=$SRC/build/arctian.iso"
