# Arctian OS 1.5.1

**AMD64 (`x86_64`) + ARM64 (`aarch64`) çift mimarili, modüler çekirdekli ve çok çekirdekli (SMP) işletim sistemi.**

Arctian OS; harici bir Linux çekirdeği veya alt katman olmadan sıfırdan geliştirilmiştir. `x86_64` tarafında BIOS + UEFI hibrit önyükleme, `aarch64` tarafında ise FDT tabanlı çoklu SBC desteği (**Raspberry Pi 3 / BCM2837**, **Raspberry Pi 4 / BCM2711**, **Raspberry Pi 5 / BCM2712** ve **QEMU `virt`**) sunar; ortak AFS v7 / FAT32 / exFAT dosya sistemleri, ağ/TLS 1.3 yığını, Ring-3 POSIX ELF64 + `.wlf` uygulama yalıtımı ve LVGL masaüstü kabuğuyla çalışır.

**Sürüm:** `1.5.1` ([`version.json`](version.json)) · **Arayüzsüz çekirdek hattı:** [`withermen/Arctian-core`](https://github.com/withermen/Arctian-core) · **Lisans:** [CC BY 4.0](LICENSE)

---

## Genel Bakış (v1.5.1)

- **Çift Mimari (`x86_64` + `aarch64`) & Çoklu SBC FDT:** `x86_64` masaüstü/PC hattına ek olarak `arch/aarch64/` altında FDT tabanlı donanım keşfiyle Raspberry Pi 3 (`BCM2837`), Raspberry Pi 4 (`BCM2711`), Raspberry Pi 5 (`BCM2712`) ve QEMU `virt` hedefleri desteklenir.
- **ARM64 Ağ, TLS 1.3 & `EL0` Ring-3 POSIX:** AArch64 üzerinde `kernel_plus/net/` + `mbedTLS` TLS 1.3 yığını, AArch64 `EL0` POSIX sistem çağrıları, dinamik `PT_INTERP` (`/lib/ld-musl-aarch64.so.1`), yerel `.wlf` Ring-3 çalıştırıcı (`/apps/rpi_diag.wlf`) ve `firefox-aarch64.wlf` paketi etkinleştirildi.
- **Ayrık Çekirdek (`Arctian-core`) & Modüler `lib/`:** Çekirdek katmanı (`main_kernel/`, `kernel_plus/`) LVGL masaüstü kabuğundan ayrılarak headless `core_shell` ile çalışabilir hâle getirildi; ortak kütüphane [`lib/`](lib/) altında 7 alt modüle (`core`, `drivers`, `storage`, `fs`, `gfx`, `crypto`, `wolf`) bölündü.
- **Ring-3 POSIX, `.wlf` Ekosistemi & Mimari Duyarlı `wf install`:** `x86_64` (`ld-musl-x86_64.so.1`) ve `aarch64` (`ld-musl-aarch64.so.1`) için dinamik ELF64, RSA-2048 imzalı `.wlf` paketleri, Wayland (`arctian-wayland`), OpenGL 1.x / EGL 1.4, SDL2, `html2wlf`, WebView ve mimariye göre doğru ikiliyi çeken `wf install` / DuckStore desteği sunar.

---

## Mimari Özeti

| Bileşen | Sorumluluk Alanı | Dizin |
|---|---|---|
| **Önyükleme (`x86_64` BIOS + UEFI)** | MBR (`stage1.asm`), El Torito (`stage1_iso.asm`), `stage2.asm` ve PE/COFF `BOOTX64.EFI` (GOP, ACPI RSDP, Live-USB RAMDisk) | [`boot/`](boot/) |
| **ARM64 (`aarch64`) Çekirdek & SBC Portu** | EL2→EL1 önyükleme, ARMv8 MMU, GIC, çoklu SBC FDT (`BCM2837` / `BCM2711` / `BCM2712` / QEMU `virt`), GENET v5 / xHCI / SDIO / HDMI, `EL0` POSIX + `PT_INTERP` + `.wlf` çalıştırıcı ve `net_glue` | [`arch/aarch64/`](arch/aarch64/) |
| **Çekirdek Giriş & Bellek (`x86_64`)** | GDT/IDT/ISR, 4-seviyeli sayfalama (`VMM3`, `CR0.WP`, `NX`), per-CPU `vmm_space`, `syscall`, `ring3` ve `wlf_user` yükleyicisi | [`main_kernel/`](main_kernel/) |
| **Çekirdek Alt Sistemleri** | SMP zamanlayıcı, `core_shell`, GPU (VirtIO/Intel/NVIDIA/BGA), ses (HDA/VirtIO-Snd/AC97), xHCI USB 3.0, TCP/IPv4/IPv6 + TLS 1.3 (`net/`), Ring-3 POSIX (`posix/`), Arctian Shield (`av`) | [`kernel_plus/`](kernel_plus/) |
| **Modüler Kütüphane Katmanı** | `core/`, `drivers/`, `storage/`, `fs/` (AFS v7, FAT32 RW, exFAT RO, ISO9660), `gfx/` (PNG, SVG, imgdec, miniz), `crypto/` (mbedTLS portu), `wolf/` (libWolf köprüsü) | [`lib/`](lib/) |
| **Masaüstü Kabuğu** | LVGL 9.6.0 tabanlı Liquid Glass arayüz, pencere yöneticisi, görev çubuğu, başlat menüsü, OOBE, OOM kurtarma, A/B OTA güncelleyici, mimari duyarlı `.wlf`/DuckStore çözümleyici ve `posix_win` köprüsü | [`desktop/`](desktop/) |
| **Ring-3 SDK & Runtimes** | Statik-PIE & dinamik ELF64 `.wlf` araçları (`x86_64` + `aarch64`), `wf` CLI, Wayland (`arctian_wayland`), OpenGL 1.x / EGL 1.4, SDL2, `html2wlf`, WebView, `rpi_diag` ve `firefox` / `firefox-aarch64` | [`sdk/`](sdk/) |
| **Kurulum & Araçlar** | Grafiksel BIOS/UEFI + Dual-Boot disk kurulumu ([`install/`](install/)), ISO/RPi imaj paketleme ve imzalama ([`tools/`](tools/)), doğrulama betikleri ([`tests/`](tests/)) | [`install/`](install/), [`tools/`](tools/), [`tests/`](tests/) |

---

## Kaynaktan Derleme ve Çalıştırma

Derleme ortamı **Linux** veya **WSL (Debian)** üzerinde `gcc`, `nasm`, `binutils`, `xorriso`, `mtools`, `dosfstools`, `python3` ve ARM64 hedefi için `gcc-aarch64-linux-gnu` (`binutils-aarch64-linux-gnu`) gerektirir.

```sh
# 1. AMD64 (x86_64) hibrit BIOS + UEFI ISO ve disk imajı (-> build/arctian.iso, build/arctian.img)
make -j4 pack

# 2. ARM64 (aarch64) Raspberry Pi Imager .img imajı (-> build/arctian-1.5.1-rpi4.img)
make -j4 rpi4-img

# 3. x86_64 kurulum/hesap ekranlarını atlayan hızlı geliştirici ISO'su (build/arctian-debug.iso)
make -j4 debug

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
- [CHANGELOG.md](CHANGELOG.md) — tüm sürüm geçmişi
- [sdk/README.md](sdk/README.md) — `libWolf` ve `wf` CLI rehberi

**Bilinen teknik sınırlar:** `BOOTX64.EFI` imzasız olduğu için gerçek UEFI donanımda Secure Boot kapalı olmalıdır; `firefox.wlf` ISO boyutunu büyütmemek için gerektiğinde `wf install firefox` ile kurulur; Intel `iwl_ax201` kablosuz yolu gerçek donanımda ek doğrulama gerektirir; Release ISO'su canlı masaüstü yerine kurulum sihirbazına açılır (`make debug` ile doğrudan masaüstü test edilebilir).

---

## Lisans

**CC BY 4.0** — ayrıntılar için [LICENSE](LICENSE). Ticari kullanım dahil her kullanımda atıf zorunludur (`Arctian OS — Copyright 2026 Arctian Developers`). `third_party/` altındaki bileşenler (LVGL MIT, Mbed TLS Apache-2.0, doomgeneric GPL-2.0) kendi lisanslarına tabidir; bkz. [third_party/README.md](third_party/README.md).
