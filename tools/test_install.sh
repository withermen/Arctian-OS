#!/bin/bash
# Arctian kurulum testi: ISO + sanal hedef disk ile QEMU baslatir.
# WSL icinde calistirin:  bash tools/test_install.sh [--uefi]
set -e
cd "$(dirname "$0")/.."
IMG=build/target.img
UEFI=0

for arg in "$@"; do
  case "$arg" in
    --uefi) UEFI=1 ;;
    *) echo "Kullanim: $0 [--uefi]"; exit 1 ;;
  esac
done

[ -f build/arctian.iso ] || { echo "Once derleyin: make"; exit 1; }
[ -f "$IMG" ] || { echo "Hedef disk olusturuluyor: $IMG (6G sparse)"; truncate -s 6G "$IMG"; }

echo "================================================"
echo " Kurulum testi basliyor (mod: $([ "$UEFI" -eq 1 ] && echo UEFI || echo BIOS))"
echo " - Kurulum ekraninda hedef diski secin (1,2,... tuslayin)"
echo " - Kurulum bitince makine otomatik yeniden baslar"
echo " - Sonra diskten acmak icin: bash tools/run_installed.sh"
echo "================================================"

if [ "$UEFI" -eq 1 ]; then
  BIOS_ARGS=""
  if [ -f /usr/share/ovmf/OVMF.fd ]; then
    BIOS_ARGS="-bios /usr/share/ovmf/OVMF.fd"
  elif [ -f /usr/share/OVMF/OVMF_CODE_4M.fd ] && [ -f /usr/share/OVMF/OVMF_VARS_4M.fd ]; then
    cp -f /usr/share/OVMF/OVMF_VARS_4M.fd build/ovmf-vars.fd
    BIOS_ARGS="-drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd -drive if=pflash,format=raw,file=build/ovmf-vars.fd"
  else
    echo "HATA: OVMF bulunamadi (/usr/share/ovmf/OVMF.fd)"
    exit 1
  fi
  # shellcheck disable=SC2086
  qemu-system-x86_64 -machine q35 $BIOS_ARGS \
    -cdrom build/arctian.iso \
    -drive file="$IMG",format=raw,if=none,id=hd0 \
    -device ahci,id=ahci -device ide-hd,drive=hd0,bus=ahci.0 \
    -m 1G -vga std -serial stdio
else
  qemu-system-x86_64 -cdrom build/arctian.iso \
    -drive file="$IMG",format=raw,index=0,media=disk \
    -m 512M -vga std -serial stdio
fi
