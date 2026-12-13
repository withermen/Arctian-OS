# Arctian OS 1.5

**x86_64 mimarisi için sıfırdan geliştirilen, BIOS + UEFI hibrit önyüklemeli, çok çekirdekli (SMP) modüler işletim sistemi.**

Arctian OS; kendi önyükleyicisi, 64-bit çekirdeği, AFS v7 / FAT32 / exFAT dosya sistemleri, ağ/TLS yığını, Ring-3 POSIX ELF64 + `.wlf` uygulama yalıtımı ve LVGL tabanlı masaüstü kabuğuyla harici bir çekirdek veya Linux katmanı olmadan geliştirilmiştir.

**Sürüm:** `1.5.0` ([`version.json`](version.json)) · **Arayüzsüz çekirdek hattı:** [`withermen/Arctian-core`](https://github.com/withermen/Arctian-core) · **Lisans:** [CC BY 4.0](LICENSE)

---

## Genel Bakış (v1.5.0)

- **Ayrık Çekirdek (`Arctian-core`) & Masaüstü Sınırı:** Çekirdek ve çekirdek-artı katmanı (`main_kernel/`, `kernel_plus/`) LVGL ve masaüstü bağımlılıklarından ayrıldı; çekirdek doğrudan headless `core_shell` ile UI olmadan da çalışabilir. Bağımsız çekirdek deposu: [`https://github.com/withermen/Arctian-core`](https://github.com/withermen/Arctian-core).
- **Modüler `lib/` Yapısı:** Ortak çekirdek ve kütüphane kodu [`lib/`](lib/) altında 7 alt modüle ayrıldı (`core`, `drivers`, `storage`, `fs`, `gfx`, `crypto`, `wolf`).
- **Ring-3 POSIX & `.wlf` Ekosistemi:** `SYSCALL/SYSRET` Linux x86-64 System V ABI uyumluluğu, dinamik ELF64 (`PT_INTERP` / `ld-musl-x86_64.so.1`), RSA-2048 imzalı `.wlf` paketleri, Wayland (`arctian-wayland`), OpenGL 1.x / EGL 1.4, SDL2, `html2wlf`, WebView ve Firefox / WPE WebKit çalışma zamanları.
- **Depo ve Derleme Hijyeni:** Temiz checkout üzerinde CI ve release akışlarının eksiksiz çalışması için [`tools/`](tools/) derleme/yayın betikleri izlemeye alındı; ölü stub (`wolf_engine`), eski `.dpk` kalıntıları ve koşulsuz açılış öz-testleri temizlendi.

---

## Mimari Özeti

| Bileşen | Sorumluluk Alanı | Dizin |
|---|---|---|
| **Önyükleme (BIOS + UEFI)** | MBR (`stage1.asm`), El Torito (`stage1_iso.asm`), `stage2.asm` ve PE/COFF `BOOTX64.EFI` (GOP, ACPI RSDP, Live-USB RAMDisk) | [`boot/`](boot/) |
| **Çekirdek Giriş & Bellek** | GDT/IDT/ISR, 4-seviyeli sayfalama (`VMM3`, `CR0.WP`, `NX`), per-CPU `vmm_space`, `syscall`, `ring3` ve `wlf_user` yükleyicisi | [`main_kernel/`](main_kernel/) |
| **Çekirdek Alt Sistemleri** | SMP zamanlayıcı, `core_shell`, VirtIO/Intel/NVIDIA/BGA GPU, HDA/VirtIO-Snd/AC97 ses, xHCI USB 3.0, TCP/IPv4/IPv6 + TLS 1.3, Ring-3 POSIX (`posix/`), Arctian Shield (`av`) | [`kernel_plus/`](kernel_plus/) |
| **Modüler Kütüphane Katmanı** | `core/` (alloc, klog, printf, util), `drivers/` (ATA/AHCI/NVMe, serial, mmio, netdev), `storage/` (blockdev, media, diskcrypt başlık), `fs/` (AFS v7, FAT32 RW, exFAT RO, ISO9660), `gfx/` (PNG, SVG, imgdec, miniz), `crypto/` (mbedTLS portu), `wolf/` (libWolf köprüsü) | [`lib/`](lib/) |
| **Masaüstü Kabuğu** | LVGL 9.6.0 tabanlı Liquid Glass arayüz, pencere yöneticisi, görev çubuğu, başlat menüsü, OOBE, OOM kurtarma, A/B OTA güncelleyici ve `posix_win` köprüsü | [`desktop/`](desktop/) |
| **Ring-3 SDK & Runtimes** | Statik-PIE & dinamik ELF64 `.wlf` araçları, `wf` CLI, Wayland (`arctian_wayland`), OpenGL 1.x / EGL 1.4 (`libarctian_gl`), SDL2 (`libarctian_sdl2`), `html2wlf`, WebView (`libarctian_webview`), Firefox / WebKit çalışma zamanları, Ofis ve kullanıcı alanı uygulamaları | [`sdk/`](sdk/) |
| **Kurulum & Araçlar** | Grafiksel BIOS/UEFI + Dual-Boot disk kurulumu ([`install/`](install/)), imaj/ISO paketleme ve imzalama ([`tools/`](tools/)), QEMU doğrulama betikleri ([`tests/`](tests/)) | [`install/`](install/), [`tools/`](tools/), [`tests/`](tests/) |

---

## Kaynaktan Derleme ve QEMU ile Çalıştırma

Derleme ortamı **Linux** veya **WSL (Debian)** üzerinde `gcc`, `nasm`, `binutils`, `xorriso`, `mtools`, `dosfstools` ve `python3` gerektirir.

```sh
# 1. Tam derleme (Hibrit BIOS + UEFI ISO ve disk imajı -> build/arctian.iso, build/arctian.img)
make -j4 pack

# 2. Çekirdek öz-testleri etkin derleme (isteğe bağlı doğrulama için)
make -j4 pack SELFTEST=1

# 3. Kurulum/hesap ekranlarını atlayan hızlı geliştirici ISO'su (build/arctian-debug.iso)
make -j4 debug

# 4. QEMU ile çalıştırma (varsayılan disk imajı)
make qemu
```

Alternatif QEMU çalıştırma seçenekleri:

```sh
# ISO'dan BIOS önyükleme
make qemu-iso

# UEFI (OVMF) + SMP + VirtIO GPU/Ağ + xHCI fare ile test
qemu-system-x86_64 -bios /usr/share/OVMF/OVMF_CODE_4M.fd -cdrom build/arctian.iso \
  -m 2048M -smp 4 -vga std -device qemu-xhci -device usb-tablet \
  -nic user,model=virtio-net-pci -serial stdio -no-reboot
```

Windows üzerinde WSL Debian kullanarak tek adımda derlemek için [`build.bat`](build.bat) çalıştırılabilir (`tools/build-release.sh` aracılığıyla ext4 üzerinde derler). Doğrulama hedefleri: `make test-uefi`, `make test-smp`, `make test-isolation`, `make test-net`.

---

## Yaklaşan Sürümler (Roadmap)

- **`v1.5.1` — Raspberry Pi 4 (BCM2711) ARM64 (AArch64) Portu:**
  Raspberry Pi 4 donanımı için AArch64 tabanlı ilk sürüm; ARM64 önyükleme, PL011/Mini UART, GIC-400 kesme denetleyicisi, ARMv8 MMU sayfalama, SDHCI/eMMC, USB ve framebuffer desteği.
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
