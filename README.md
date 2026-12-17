# Arctian OS 1.5.2 / 1.5.3

**AMD64 (`x86_64`), ARM64 (`aarch64`) ve ARMv7 Mobil (`armv7l`) hedefli, modüler çekirdekli ve çok çekirdekli (SMP) işletim sistemi.**

Arctian OS; masaüstü PC, Raspberry Pi tek kartlı bilgisayarlar ve MediaTek MT6580 tabanlı mobil cihazlar için ortak bir uygulama ekosistemiyle geliştirilmiştir. `x86_64` tarafında BIOS + UEFI hibrit önyükleme, `aarch64` tarafında FDT tabanlı çoklu SBC desteği (**Raspberry Pi 3 / BCM2837**, **Raspberry Pi 4 / BCM2711**, **Raspberry Pi 5 / BCM2712** ve **QEMU `virt`**), `armv7l` mobil tarafında ise Android kullanıcı katmanı olmadan doğrudan **`PID 1`** olarak açılan saf dokunmatik kabuk sunar; ortak AFS v7 / FAT32 / exFAT / ext4 dosya sistemleri, ağ/TLS 1.3 yığını, POSIX çalışma zamanı, `.wlf` uygulama yalıtımı ve LVGL 9.6.0 arayüzüyle çalışır.

**Sürüm:** `1.5.2 / 1.5.3` ([`version.json`](version.json)) · **İndirmeler:** [GitHub Releases](https://github.com/withermen/Arctian-OS/releases) · **Arayüzsüz çekirdek hattı:** [`withermen/Arctian-core`](https://github.com/withermen/Arctian-core) · **Lisans:** [CC BY 4.0](LICENSE)

---

## Platformlar ve Öne Çıkan Özellikler (v1.5.2 / v1.5.3)

### 1. Arctian OS Desktop (`x86_64` / AMD64)
- **Hibrit BIOS + UEFI ISO (`arctian.iso`):** MBR, El Torito ve `BOOTX64.EFI` ile tek imajda hem klasik BIOS hem UEFI sistemlerde önyükleme, Live-USB RAMDisk ve grafiksel disk kurulumu (`install/`).
- **Modern Masaüstü Arayüzü:** LVGL 9.6.0 tabanlı cam efektli modern masaüstü, pencere yöneticisi, görev çubuğu, başlat menüsü, kilit ekranı ve A/B OTA güncelleyici (`desktop/`).
- **Yerleşik Sistem Uygulamaları:**
  - **Dosya Yöneticisi** (`desktop/apps/filemanager/`): Çoklu depolama ve dosya işlemleri.
  - **DuckStore** (`desktop/apps/duckstore/`): **Desktop / ARM64 / Mobil** olmak üzere **3 platformlu filtreleme** desteğiyle `.wlf` uygulama keşfi ve kurulumu.
  - **Sistem Bilgisi** (`desktop/apps/systools/`): Donanım, bellek, CPU ve sürüm tanı görünümü.
  - **Hızlı Ayarlar (Quick Panel) Wi-Fi** (`desktop/quickctl.c`, `desktop/network_panel.c`): Görev çubuğundan açılan panel üzerinden doğrudan Wi-Fi açma/kapama, ağ tarama ve bağlantı yönetimi.

### 2. Arctian OS ARM64 (`Raspberry Pi 3 / 4 / 5` & `QEMU virt`)
- **`kernel8.img` + `arctian-rpi4.img`:** FDT tabanlı donanım keşfiyle (`arch/aarch64/fdt.c`) Raspberry Pi 3 (`BCM2837`), Raspberry Pi 4 (`BCM2711`), Raspberry Pi 5 (`BCM2712`) ve QEMU `virt` hedefleri için doğrudan çekirdek (`kernel8.img`) ve Raspberry Pi Imager uyumlu disk imajı (`arctian-rpi4.img`).
- **AArch64 `EL0` İş Parçacığı ve Senkronizasyon (`arch/aarch64/el0_posix.c`):** `CLONE_THREAD` ve `futex` sistem çağrıları ile çok iş parçacıklı Ring-3 POSIX uyumluluğu.
- **Dinamik `ld-musl-aarch64` & `AF_INET` Soket Köprüsü:** Dinamik ELF64 `PT_INTERP` (`/lib/ld-musl-aarch64.so.1`) yükleyici, `kernel_plus/net/` + `mbedTLS` TLS 1.3 yığınına bağlı `AF_INET` / `AF_INET6` soket köprüsü (`arch/aarch64/net_glue.c`), GENET v5 Gigabit Ethernet ve SDIO Wi-Fi desteği.
- **Ön Yüklü AArch64 `.wlf` Uygulamaları:** VFS üzerinde hazır gelen `rpi_diag`, `terminal`, `dosya`, `metin`, `sistem`, `foto`, `takvim`, `hesap`, `medya`, `gl_cube` uygulamaları ve `firefox-aarch64.wlf` çalışma zamanı.

### 3. Arctian OS Mobile (`armv7l` / MT6580 Android'siz `PID 1`)
- **Saf Android'siz Önyükleme (`stage1_init` + `arctian_init`):** Android `init`, Zygote veya Bionic sistem servisleri olmadan MediaTek MT6580 üzerinde doğrudan çalışan 32-bit ARMv7 **`PID 1`** mimarisi (`mobile/mt6580_pid1/stage1_init.c` ön yükleyici + statik `arctian_init` sistem/kabuk ikilisi).
- **`480x800` Dokunmatik Arayüz (`desktop/mobile_shell.c`):**
  - **Kavisli kenardan çekmeli geri hareketleri** (curved edge-pull back gestures).
  - **Elastik ana ekran hapı** (elastic home pill) ve kaydırmalı **açık pencereler değiştiricisi** (active windows switcher).
  - **Sade Kilit Ekranı + PIN Parolası** ve tüm uygulamalarda çalışan **Global Ekran Klavyesi** (On-Screen Keyboard).
- **Uygulama Mağazası Tarzı DuckStore & Roca `.wlf`:** Tek dokunuşla **Roca `.wlf`** uygulama indirme ve kurulumu.
- **32-bit ARMv7 WebKit2GTK 2.44.1 Tarayıcı (`Arctian WebKit`):** MT6580 Linux `3.18.79` çekirdeği üzerinde yazılımsal framebuffer IPC ile çalışan `musl` tabanlı 32-bit ARMv7 **WebKit2GTK 2.44.1** motoru (`desktop/apps/browser/main.c`, `tools/mobile/build_webkit_armv7.py`).
- **USB Hata Ayıklama Köprüsü & Fastboot Sparse İmaj Yazımı:** USB CDC-ACM (`/dev/ttyGS0`) üzerinden güven onayı ve dosya/komut aktarımı sağlayan **`arctian_usb.py`** (`tools/mobile/arctian_usb.py`) ile MT6580 bootloader sınırlarına uyumlu **`arctian-mt6580-boot.img`** ve sparse **`arctian-mt6580-system.simg`** imajları.

---

## Sürümler ve İndirmeler (Releases & Downloads)

Tüm hazır imajlar ve imzalı paketler [GitHub Releases](https://github.com/withermen/Arctian-OS/releases) sayfasında yayınlanır:

| Platform | Mimari | İndirilecek İmaj / Paket | Açıklama ve Kurulum / Yazdırma Yöntemi |
|---|---|---|---|
| **Arctian OS Desktop** | `x86_64` (AMD64) | `arctian.iso` / `arctian-<sürüm>.iso` *(ayrıca geliştirici için `arctian-debug.iso`)* | Hibrit BIOS + UEFI canlı/kurulum ISO'su. USB belleğe yazdırıp PC'de başlatın veya QEMU ile çalıştırın. |
| **Arctian OS ARM64 (Raspberry Pi 4)** | `aarch64` (ARM64) | `arctian-rpi4.img` / `arctian-<sürüm>-rpi4.img` + `kernel8.img` | Raspberry Pi 3 / 4 / 5 SD kart imajı (`Raspberry Pi Imager` / `dd` ile yazdırılır; `kernel8.img` doğrudan boot bölümü veya `qemu-system-aarch64` içindir). |
| **Arctian OS Mobile (MT6580)** | `armv7l` (ARMv7) | `arctian-mt6580-boot.img` + `arctian-mt6580-system.simg` | MediaTek MT6580 Android'siz `PID 1` mobil imajları. Bootloader modunda `fastboot flash boot` ve `fastboot flash system` ile yazdırılır. |

---

## Mimari Özeti

| Bileşen | Sorumluluk Alanı | Dizin |
|---|---|---|
| **Önyükleme (`x86_64` BIOS + UEFI)** | MBR (`stage1.asm`), El Torito (`stage1_iso.asm`), `stage2.asm` ve PE/COFF `BOOTX64.EFI` (GOP, ACPI RSDP, Live-USB RAMDisk) | [`boot/`](boot/) |
| **ARM64 (`aarch64`) Çekirdek & SBC Portu** | EL2→EL1 önyükleme, ARMv8 MMU, GIC, çoklu SBC FDT (`BCM2837` / `BCM2711` / `BCM2712` / QEMU `virt`), GENET v5 / xHCI / SDIO / HDMI, `EL0` `CLONE_THREAD`/futex, `ld-musl-aarch64` `PT_INTERP`, `AF_INET` soket köprüsü ve `.wlf` çalıştırıcı | [`arch/aarch64/`](arch/aarch64/) |
| **ARMv7 Mobil (`MT6580` Android'siz `PID 1`)** | `stage1_init` C `PID 1` ön yükleyici, statik ARMv7 `arctian_init` derleyicisi, Roca çalışma zamanı, Wi-Fi/BT firmware ve donanım profilleri | [`mobile/`](mobile/) |
| **Çekirdek Giriş & Bellek (`x86_64`)** | GDT/IDT/ISR, 4-seviyeli sayfalama (`VMM3`, `CR0.WP`, `NX`), per-CPU `vmm_space`, `syscall`, `ring3` ve `wlf_user` yükleyicisi | [`main_kernel/`](main_kernel/) |
| **Çekirdek Alt Sistemleri** | SMP zamanlayıcı, `core_shell`, GPU (VirtIO/Intel/NVIDIA/BGA), ses (HDA/VirtIO-Snd/AC97), xHCI USB 3.0, TCP/IPv4/IPv6 + TLS 1.3 (`net/`), Ring-3 POSIX (`posix/`), Arctian Shield (`av`) | [`kernel_plus/`](kernel_plus/) |
| **Modüler Kütüphane Katmanı** | `core/`, `drivers/`, `storage/`, `fs/` (AFS v7, FAT32 RW, exFAT RO, ISO9660), `gfx/` (PNG, SVG, imgdec, miniz), `crypto/` (mbedTLS portu), `wolf/` (libWolf köprüsü) | [`lib/`](lib/) |
| **Masaüstü & Mobil Kabuk** | LVGL 9.6.0 tabanlı modern masaüstü kabuğu, Quick Panel Wi-Fi, Dosya Yöneticisi, Sistem Bilgisi, 3 platformlu DuckStore, `480x800` `mobile_shell.c` (kenardan çekmeli geri hareketleri, elastik ana ekran hapı, pencere değiştirici, kilit ekranı + PIN, Global Ekran Klavyesi) ve `Arctian WebKit` | [`desktop/`](desktop/) |
| **Ring-3 SDK & Runtimes** | Statik-PIE & dinamik ELF64 `.wlf` araçları (`x86_64` + `aarch64`), `wf` CLI, Wayland (`arctian_wayland`), OpenGL 1.x / EGL 1.4, SDL2, `html2wlf`, WebView, `rpi_diag` ve `firefox` / `firefox-aarch64` | [`sdk/`](sdk/) |
| **Kurulum, Mobil Paketleme & Araçlar** | BIOS/UEFI disk kurulumu ([`install/`](install/)), ISO/RPi imaj paketleme ([`tools/`](tools/)), MT6580 `boot.img` / sparse `system.simg` / `WebKit2GTK` ARMv7 / `arctian_usb.py` araçları ([`tools/mobile/`](tools/mobile/)), doğrulama betikleri ([`tests/`](tests/)) | [`install/`](install/), [`tools/`](tools/), [`tests/`](tests/) |

---

## Kaynaktan Derleme ve Çalıştırma

Derleme ortamı **Linux** veya **WSL (Debian)** üzerinde `gcc`, `nasm`, `binutils`, `xorriso`, `mtools`, `dosfstools`, `python3`; ARM64 hedefi için `gcc-aarch64-linux-gnu` (`binutils-aarch64-linux-gnu`); MT6580 ARMv7 mobil hedefi için ise Android NDK Clang araç zinciri (`NDK_BIN`), `e2fsprogs` (`mke2fs`/`e2fsck`) ve `pyserial` (`arctian_usb.py`) gerektirir.

### Desktop (`x86_64`) & ARM64 (`Raspberry Pi 3/4/5`)

```sh
# 1. AMD64 (x86_64) hibrit BIOS + UEFI ISO ve disk imajı (-> build/arctian.iso, build/arctian.img)
make -j4 pack

# 2. x86_64 kurulum/hesap ekranlarını atlayan hızlı geliştirici ISO'su (-> build/arctian-debug.iso)
make -j4 debug

# 3. ARM64 (aarch64) kernel8.img ve Raspberry Pi Imager .img imajı (-> build/rpi4/kernel8.img, build/arctian-*-rpi4.img)
make -j4 rpi4
make -j4 rpi4-img

# 4. QEMU ile çalıştırma (x86_64 varsayılan disk imajı / ARM64 raspi4b çekirdek)
make qemu
make qemu-rpi4
```

Alternatif QEMU çalıştırma seçenekleri ve mimari duyarlı paket kurulumu:

```sh
# x86_64 UEFI (OVMF) + SMP + VirtIO GPU/Ağ + xHCI fare ile test
qemu-system-x86_64 -bios /usr/share/OVMF/OVMF_CODE_4M.fd -cdrom build/arctian.iso \
  -m 2048M -smp 4 -vga std -device qemu-xhci -device usb-tablet \
  -nic user,model=virtio-net-pci -serial stdio -no-reboot

# Arctian OS terminalinde mimariye göre (x86_64 -> firefox.wlf, aarch64 -> firefox-aarch64.wlf) kurulum
wf install firefox
```

### Mobil (`armv7l` / MT6580 Android'siz `PID 1`)

```sh
# 1. 32-bit ARMv7 WebKit2GTK 2.44.1 çalışma zamanını hazırla (-> build/mobile_mt6580/webkit_stage/)
python3 tools/mobile/build_webkit_armv7.py

# 2. Statik ARMv7 stage1_init + arctian_init ikililerini derle
python3 mobile/mt6580_pid1/build_mt6580.py

# 3. Android'siz boot.img ve sparse /system imajını paketle
python3 tools/mobile/pack_mt6580_bootimg.py
python3 tools/mobile/pack_mt6580_system.py

# 4. Fastboot ile cihaza yazdır (bootloader modunda)
fastboot flash boot build/mobile_mt6580/arctian-mt6580-boot.img
fastboot flash system build/mobile_mt6580/arctian-mt6580-system.simg

# 5. USB CDC-ACM hata ayıklama ve komut köprüsü ile bağlan
python3 tools/mobile/arctian_usb.py
```

Windows üzerinde WSL Debian kullanarak `x86_64` derlemek için [`build.bat`](build.bat) çalıştırılabilir (`tools/build-release.sh` aracılığıyla ext4 üzerinde derler). Doğrulama hedefleri: `make test-uefi`, `make test-smp`, `make test-isolation`, `make test-net`.

---

## Yaklaşan Sürümler (Roadmap)

- **`v2.0` — `Arctian-core` için Roca Geçişi & Yeni Firefox:**
  [`Arctian-core`](https://github.com/withermen/Arctian-core) çekirdeğinin **Roca** (`.rca`) programlama diline geçişi ve güncellenmiş Firefox çalışma zamanı.

---

## Belgeler ve Sınırlar

- [docs/mimari.md](docs/mimari.md) — bellek haritası, önyükleme, AFS v7, `.wlf` ve Ring-3 POSIX tasarımı
- [docs/derleme.md](docs/derleme.md) — araç zinciri kurulumu, hedefler ve QEMU testleri
- [docs/uygulama-gelistirme.md](docs/uygulama-gelistirme.md) — `.wlf` ve Ring-3 C/C++20 API referansı
- [docs/1.0-durum.md](docs/1.0-durum.md) & [docs/bilinen-hatalar.md](docs/bilinen-hatalar.md) — mevcut durum ve bilinen sınırlar
- [mobile/README.md](mobile/README.md) — mobil donanım tarama ve `.wlf` paketleme notları
- [CHANGELOG.md](CHANGELOG.md) — tüm sürüm geçmişi
- [sdk/README.md](sdk/README.md) — `libWolf` ve `wf` CLI rehberi

**Bilinen teknik sınırlar:** `BOOTX64.EFI` imzasız olduğu için gerçek UEFI donanımda Secure Boot kapalı olmalıdır; `firefox.wlf` ISO boyutunu büyütmemek için gerektiğinde `wf install firefox` ile kurulur; Intel `iwl_ax201` kablosuz yolu gerçek donanımda ek doğrulama gerektirir; Release ISO'su canlı masaüstü yerine kurulum sihirbazına açılır (`make debug` ile doğrudan masaüstü test edilebilir); MT6580 mobil imajı SIM/hücresel modem ve kamera olmadan çalışır.

---

## Lisans

**CC BY 4.0** — ayrıntılar için [LICENSE](LICENSE). Ticari kullanım dahil her kullanımda atıf zorunludur (`Arctian OS — Copyright 2026 Arctian Developers`). `third_party/` altındaki bileşenler (LVGL MIT, Mbed TLS Apache-2.0, doomgeneric GPL-2.0) kendi lisanslarına tabidir; bkz. [third_party/README.md](third_party/README.md).
