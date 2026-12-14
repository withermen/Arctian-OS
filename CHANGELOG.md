# Sürüm kayıtları

Sürüm numarasının tek kaynağı [`version.json`](version.json)'dur; `Makefile` derleme
anında okuyup `ARCTIAN_VERSION_STR` olarak gömer.

## 1.5.1 — ARM64 (`aarch64`) Çift Mimari, Multi-SBC FDT, TLS 1.3 Ağ & `EL0` `.wlf` / Firefox

- **ARM64 `kernel_plus/net/` + `mbedTLS` TLS 1.3 Yığını (`arch/aarch64/net_glue.c`, `kernel_plus/net/`, `kernel_plus/tls/`, `lib/crypto/mbedtls_port.c`, `Makefile`):** AArch64 çekirdek derlemesi ortak `kernel_plus/net/` (IPv4/IPv6/ARP/TCP/DNS/HTTP/HTTPS/güvenlik duvarı) ve `mbedTLS` TLS 1.3 yığınına bağlandı; BCM2711 GENET v5 Gigabit Ethernet (`genet_rpi4.c`) ve BCM43455 Wi-Fi (`sdio_brcm_rpi4.c`) adaptörleriyle tam ağ bağlantısı sağlandı.
- **`PT_INTERP` `ld-musl-aarch64.so.1` & AArch64 `EL0` Sistem Çağrıları (`arch/aarch64/el0_posix.c`):** AArch64 `EL0` Ring-3 POSIX katmanına dinamik bağlayıcı (`PT_INTERP` → `/lib/ld-musl-aarch64.so.1`) yükleme ve Linux AArch64 `EL0` syscall dağıtımı (`openat`, `read`/`write`/`pread64`/`pwrite64`, `statx`/`newfstatat`/`getdents64`, `mmap`/`munmap`/`mprotect`/`brk`, `memfd_create`, `pipe2`, `dup3`, `fallocate`, `ftruncate` vb.) eklendi.
- **Yerel `.wlf` Ring-3 Çalıştırıcısı & `/apps/rpi_diag.wlf` (`arch/aarch64/el0_posix.c`, `arch/aarch64/asi_arm64.c`, `sdk/rpi_diag/rpi_diag.c`):** `arm64_wlf_run_path` / `arm64_wlf_run_path_argv` ile AArch64 `EL0` alanında yerel `.wlf` yürütmesi eklendi; VFS başlangıç tohumu olarak `/apps/rpi_diag.wlf` yerleştirildi ve `/tmp/rpi_diag_report.txt` doğrulama raporu üretildi.
- **Multi-SBC FDT Desteği (`arch/aarch64/fdt.c`):** Devicetree (`FDT`) ayrıştırıcısı ile **Raspberry Pi 3 (`BCM2837`)**, **Raspberry Pi 4 (`BCM2711`)**, **Raspberry Pi 5 (`BCM2712`)** ve **QEMU `virt`** kartları için donanım/MMIO taban adresi keşfi ve `make rpi4-img` Raspberry Pi Imager `.img` paketlemesi sağlandı.
- **`firefox-aarch64.wlf` & Mimari Duyarlı Paket Çözümleme (`sdk/firefox/`, `desktop/wlf.c`, `desktop/apps/duckstore/main.c`):** Alpine `aarch64` çalışma zamanı, `arctian-wayland-aarch64.elf` ve `firefox_launcher-aarch64.elf` ile tek dosya `firefox-aarch64.wlf` derleme hattı eklendi; masaüstü `.wlf` başlatıcısı, `wf install` ve DuckStore katalog çözümleyicisi `x86_64` / `aarch64` mimarisine göre doğru paketi seçip kuracak şekilde güncellendi.

## 1.5.0 — Modüler `lib/` Yapısı, Arayüzsüz `Arctian-core` Ayrımı & Depo Hijyeni

- **Modüler `lib/` Yeniden Yapılanması (`lib/{core,drivers,storage,fs,gfx,crypto,wolf}/`):** Ortak çekirdek ve kütüphane kaynakları sorumluluk alanlarına göre 7 alt modüle ayrıldı (`core`, `drivers`, `storage`, `fs`, `gfx`, `crypto`, `wolf`).
- **Arayüzsüz `Arctian-core` Çekirdek Ayrımı:** Çekirdek katmanı (`CORE_INCLUDES`, `main_kernel/`, `kernel_plus/`) LVGL ve masaüstü kabuğundan ayrıldı; headless `core_shell` desteği ve bağımsız [`Arctian-core`](https://github.com/withermen/Arctian-core) çekirdek hattı oluşturuldu.
- **Ölü Kod & Test Temizliği:** Kullanılmayan `wolf_engine` yer tutucusu, eski `.dpk` kalıntıları ve normal açılışta koşan koşulsuz öz-testler temizlendi (çekirdek öz-testleri `SELFTEST=1` ile isteğe bağlı çalışır).
- **Temiz Checkout Derleme & CI Düzeltmeleri:** `.gitignore` içindeki `tools/*` engeli kaldırılarak gerçek derleme/CI/yayın betikleri (`gen_apps.py`, `build_office.sh`, `make_update.py`, `sig_keygen.py`, `arctianpack.py`, `bin2c.py`, `html2wlf.py`, `build-release.sh`) izlemeye alındı (`tools/keys/*.txt` gizli kalır); kullanılmayan `tools/rust_compile_stub.sh` ve önceden derlenmiş `sdk/` `.a`/`.wlf` çıktıları depodan çıkarıldı; `build.bat` çok satırlı `version.json` ayrıştırması PowerShell `ConvertFrom-Json` ile düzeltildi.
- **Yaklaşan Sürümler (Roadmap):**
  - **`v1.5.1`:** **Raspberry Pi 4 (BCM2711)** için **ARM64 (AArch64)** portu (ARM64 önyükleme, UART/GIC/MMU/SDHCI/USB/framebuffer).
  - **`v2.0`:** `Arctian-core` çekirdeğinin **Roca** (`.rca`) programlama diline geçişi ve yeni Firefox sürümü.

## 1.4.2 — `html2wlf`, Firefox ISO Kurulumu, Gömülü WebView API & AFS SMP Kilidi

- **`html2wlf` Sistemi & `sobrerive.wlf` (`sdk/html_runner/`, `tools/html2wlf.py`):** Tek dosyalık `.html` oyun ve uygulamalarını `ARCHTML1` gövdesiyle RSA-2048 imzalı `.wlf` paketine dönüştüren araç ve Ring-3 başlatıcı eklendi; `SOBRERIVE_Standalone.html` → `sobrerive.wlf` ISO kurulumuna ön yüklü olarak bağlandı.
- **Firefox ISO Kurulumu & WebGL Desteği (`tools/arctianpack.py`, `install/installer.c`, `sdk/firefox/firefox_launcher.c`):** `FIREFOX.WLF` doğrudan ISO kurulumuna (`C:/apps/firefox.wlf`) eklendi; `--extract-only`, `LIBGL_ALWAYS_SOFTWARE=1`, `webgl.force-enabled`, `gfx.webrender.software` ve `userChrome.css` uygulama penceresi desteği eklendi.
- **Gömülü WebView API (`sdk/webview/`):** Ring-3 C uygulamalarının kendi içinde izole Firefox/HTML görünümü açabilmesi için `arctian_webview.h` (`libarctian_webview.a`) ve `webview_demo.wlf` eklendi.
- **AFS SMP Yarış Durumu Düzeltmesi (`lib/afs.c`):** Çok iş parçacıklı Firefox yükü altında `-smp 2` çalışmasında oluşan `#GP` hatasını önlemek için tüm 50 genel `afs_*` API fonksiyonu özyinelemeli atomik kilitle (`afs_mtx_lock` / `afs_mtx_unlock`) korundu.

## 1.4.1 — Performans, Liquid Glass UI/UX + TrueType, Ses Mikseri, POSIX Sinyaller, DuckStore & OpenGL/EGL Sürümü

**Ağ, TCP & VirtIO-Net Hızlandırma (`kernel_plus/drivers/virtio_net.c`, `kernel_plus/net/`, `kernel_plus/posix/posix_sock.c`, `sdk/userland/fetch/`)**

- **TCP Pencere & Gönderim Patlaması (`tcp.h`, `tcp.c`, `net_task.c`):** RX tamponu `512 KB`, TX tamponu `256 KB` ve `TCP_WSCALE_SHIFT=4` (×16) olarak genişletildi; `tcp_send()` 4 segmentlik TX patlaması (burst) ile güncellendi, 3 dup-ACK hızlı yeniden gönderim bayrağı eklendi ve `net_task` 16 turluk boşaltma döngüsüyle güncellendi.
- **VirtIO-Net & Ring-3 `fetch`:** `VNET_RX_BATCH` `32` → `64` pakete çıkarıldı; `posix_sock_read` tek çağrı limiti `64 KB`'a yükseltilip non-blocking boş spin yerine adaptif `ipv4_poll()`/`sched_yield()` eklendi; `fetch.c` (`IO_BUF_SIZE=65536`, `setvbuf` 64 KB tam tamponlama ve 250 ms ilerleme azaltma) güncellendi.

**Depolama, AFS v7 & DMA Optimizasyonları (`lib/afs.c`, `lib/blk_ata.c`, `lib/blk_ahci.c`, `kernel_plus/posix/posix_fd.c`, `kernel_plus/init.c`)**

- **AFS v7 Gecikmeli Commit, O(1) Hash & Ön-Ayırma:** Ham ad ve uzun yol aramaları için FNV-1a dinamik hash indeksleri eklendi; `AFS_DEFER_WRITES=128` / `AFS_DEFER_SECS=80` gecikmeli metadata commit ve ardışık yazmalar için 1 MiB (`2048` sektör) ön-ayırma (`v7_trim_prealloc`) eklendi.
- **Dayanıklılık (`fsync`/Kapatma) & Blok DMA:** `posix_sys_fsync` (`NR_fsync`/`NR_fdatasync`) ile `sys_shutdown`/`sys_reboot` yollarına `afs_flush()` bağlandı; `blk_ata.c` LBA48 DMA komutu `512 KB` (`1024` sektör), `blk_ahci.c` PRDT komutu `1 MiB` (`256` PRDT / `2048` sektör) kapasitesine çıkarıldı.

**Wayland Birleştirici, VM & Masaüstü Kare Aktarımı (`sdk/wayland/arctian_wayland.c`, `kernel_plus/posix/posix_elf.c`, `kernel_plus/posix/posix_vm.c`, `desktop/posix_win.c`)**

- **Hasar Alanı (Damage-Only) Wayland & 8-Dikdörtgen `posix_win`:** `arctian_wayland.c` içinde kirli bölge (damage-only) 64-bit piksel aktarımlı birleştirme, `desktop/posix_win.c` içinde ise `PW_MAX_DIRTY_RECTS=8` çoklu kirli dikdörtgen birleştirme uygulandı.
- **`.so` `mmap` & RO-ELF Önbelleği:** `posix_vm.c` içinde AFS dosya eşlemeleri için `256 KB` bounce okuma tamponu eklendi; `posix_elf.c` Salt-Okunur ELF sayfa önbelleği `32768` kova / `1024` yığın (~`1 GiB`, RAM/3 sınırı) ve `32` sayfalık toplu ekleme desteğiyle büyütüldü.

**Liquid Glass UI/UX & Ring-3 TrueType Yazı Tipi Motoru (`desktop/`, `sdk/userland/apps/`)**

- **Liquid Glass Arayüz İyileştirmeleri (`startmenu.c`, `taskbar.c`, `quickctl.c`, `network_panel.c`, `windows.c`, `lock.c`, `oobe.h`, `settings/main.c`):** Üst çubuk, dock ve açılır menüler konum duyarlı `overshoot` animasyonlu cam panellere taşındı; görsel `Alt+Tab` pencere değiştiricisi, `Görünüm` tema önizleme kartları, pürüzsüz kilit ekranı avatarı ve taşmasız ayar kaydırıcıları eklendi.
- **Ring-3 Anti-Aliased TrueType (`stb_truetype.h`, `arctian_ui.h`, `filemanager_r3.c`):** Tüm Ring-3 grafik `.wlf` uygulamalarında pikselli bitmap yazı tipi yerine `DejaVuSans.ttf` tabanlı yumuşatılmış TrueType metin çizimi etkinleştirildi.

**Yeni Çekirdek & Masaüstü Yetenekleri (`kernel_plus/`, `desktop/apps/duckstore/`, `sdk/gl/`)**

- **Çok Kanallı Yazılım Ses Mikseri (`audio.h`, `audio.c`, `posix_fd.c`):** `/dev/dsp` üzerinde `AUDIO_MIX_SLOTS=8` eşzamanlı akış, `48 kHz` çıkışa `16.16` sabit noktalı doğrusal enterpolasyonlu yeniden örnekleme (`8000..96000 Hz`), `U8`/`S16_LE` ve mono→stereo karıştırma (HDA, VirtIO-Sound, AC97, PC Speaker).
- **Gerçek POSIX Sinyal İletimi & `Ctrl+C` (`posix.h`, `posix_proc.c`, `posix_syscall.c`, `terminal_r3.c`):** `kill`, `tkill`, `tgkill`, `rt_sigreturn`, `setpgid`/`getpgrp`/`setsid`, `SIGCHLD` ve x86-64 `ucontext_t`/`sigframe` teslimi eklendi; Terminal'de `Ctrl+C` ile çalışan alt süreçlere `SIGINT`/`SIGTERM` gönderimi sağlandı.
- **DuckStore v1.4 Kataloğu (`desktop/apps/duckstore/main.c`):** GitHub `apps-v1/catalog.txt` üzerinden Mozilla Firefox 161, DOOM, 3D Raycaster, Medya Oynatıcı, Python, Lua 5.4, SQLite 3, GNU Make, Nano, Fetch, TCC, BusyBox ve 5 Office uygulaması kataloğa bağlandı; `WLF_FLAG_SYSTEM` sistem koruması rozetleri eklendi.
- **Arctian OpenGL 1.x + EGL 1.4 Uyumluluk Katmanı (`sdk/gl/`):** `GL/gl.h`, `GL/glu.h`, `EGL/egl.h`, yazılım 3D rasterizer (`libarctian_gl.a` — Z-buffer, perspektif düzeltmeli doku kaplama, Gouraud aydınlatma, alfa harmanlama) ve `gl_cube.wlf` 3D dönen küp demosu ISO/AFS paketine eklendi.

## 1.4 — Dinamik ELF64 (`PT_INTERP`) & Firefox 161.0.1, Wayland Birleştirici, Liquid Glass Masaüstü & `wf` Paket Kurulumu

**Dinamik Bağlama (`PT_INTERP`), Ring-3 Çekirdek ABI & Wayland Birleştirici (`main_kernel/`, `kernel_plus/posix/`, `sdk/wayland/`, `sdk/firefox/`)**

- **Dinamik ELF64 & `musl` Çalışma Zamanı:** `posix_elf.c` ve `wlf_user.c` içine `PT_INTERP` (`ld-musl-x86_64.so.1`) yükleme desteği eklendi; `syscall_entry.S`, `isr.asm`, `ring3_user.asm`, `percpu.c` ve `sched.c` üzerinde `swapgs` / `IA32_GS_BASE` bağlam geçişi ile `CLONE_SETTLS` düzeltildi.
- **Yeni POSIX / Linux Uyumluluk Çağrıları (`posix_fd.c`, `posix_proc.c`, `posix_sock.c`, `posix_vm.c`):** `memfd_create` + `F_ADD_SEALS`/`F_GET_SEALS` (`memfd` sealing), `FIONREAD`, `fallocate`, `AF_UNIX` `SOCK_SEQPACKET` ve `/proc/self/fd` eklendi.
- **Wayland & Tek Dosya Firefox 161.0.1 (`sdk/wayland/arctian_wayland.c`, `sdk/firefox/`):** Ring-3 `wl_shm` Wayland sunucusu `arctian-wayland.elf` ve AppImage tarzı `ARCFX1\0\0` gömülü payload ile tek dosya **Firefox 161.0.1** (`firefox.wlf`, 169.64 MiB) paketi hazırlandı.

**Liquid Glass Masaüstü, Popover Animasyonları & Kilit Ekranı (`desktop/`)**

- `desktop/dsk.h`, `main.c`, `taskbar.c`, `startmenu.c`, `quickctl.c`, `network_panel.c`, `lock.c`: macOS Liquid Glass görünümü, 4 sütunlu Başlat Menüsü, üst çubuk/dock konumuna duyarlı (location-aware) yönlü overshoot animasyonlu popover pencereleri (Başlat Menüsü, Hızlı Ayarlar, Bildirimler, Ağ Paneli) ve Kilit Ekranı Wi-Fi simgesi düzeltmesi.

**Tarayıcı, DOOM, Ofis `.wlf` Uygulamaları & Ağ Akış Optimizasyonu (`desktop/posix_win.c`, `sdk/doom/`, `kernel_plus/drivers/`, `kernel_plus/net/`)**

- **WebKit, DOOM & Ofis Uygulamaları:** `posix_win.c` içinde WebKit titreme (flicker) sorunu giderildi; `doomgeneric_arctian.c` için `W/A/S/D` + `E` + `Shift` kontrolleri ve 2 saniyelik `Z` imleç gizleme bildirimi (toast) eklendi; 5 yerleşik Ofis `.wlf` uygulaması (`safak`, `murekkep`, `abakus`, `sahne`, `mercek`) onarıldı.
- **Ağ Verimliliği:** `virtio_net.c`, `net.c`, `net_task.c`, `tcp.c`, `ipv4.c` ve `dns.c` üzerinde büyük indirme/akış throughput optimizasyonu yapıldı.
- **Ring-3 Terminal Paket Yöneticisi (`sdk/userland/apps/terminal_r3.c`):** `terminal.wlf` içine `/apps/` listeleme (`wf list`), `apps-v1/catalog.txt` veya doğrudan URL üzerinden `/apps/fetch.wlf` ile kurulum (`wf install <ad|url>`) ve korumalı inode uyumlu kaldırma (`wf remove <ad>`) komutları eklendi.

## 1.3 — Ring-3 `.wlf` Uygulama Mimarisi, 18 Bağımsız Araç & Uygulama, Arctian Shield & Masaüstü Performansı

**Ring-3 `.wlf` Yürütülebilir Mimarisi & Geriye Dönük Uyumluluk (`include/arctian/wlf.h`, `main_kernel/wlf_user.c`, `desktop/wlf*.c`, `store/common/wlflib.py`)**

- `WLF_FLAG_RING3_ELF` (`0x0400`) bayrağı ile `.wlf` paketleri doğrudan statik-PIE Ring-3 ELF64 ikilisi taşıyacak biçimde genişletildi; `wlf_user.c` Ring-3 bellek yalıtımı ve `wolf_bridge` köprüsü düzeltildi.
- Mevcut yerleşik Ofis `.wlf` paketleri (`safak.wlf`, `murekkep.wlf`, `abakus.wlf`, `sahne.wlf`, `mercek.wlf`) için geriye dönük uyumluluk korundu.

**18 Bağımsız Ring-3 `.wlf` Uygulaması & Taşınan Araçlar (`sdk/userland/`, `sdk/sdl/`, `sdk/doom/`, `tools/arctianpack.py`)**

- **Masaüstü & Medya Uygulamaları:** Çok sekmeli Ring-3 POSIX kabuğu `terminal.wlf`, `dosya.wlf`, `metin.wlf`, `sistem.wlf`, `stb_image.h` ile PNG/JPG/GIF/BMP/TGA/PPM destekli `foto.wlf`, `dr_mp3`/`dr_wav` + `/dev/dsp` tabanlı `medya.wlf`, `takvim.wlf` ve `hesap.wlf`.
- **Geliştirici & CLI Araçları:** `busybox.wlf`, `tcc.wlf`, `python.wlf` (MicroPython), `lua.wlf` (Lua 5.4.7), `sqlite3.wlf` (SQLite 3.54.1), `make.wlf` (GNU Make 4.4.1), `nano.wlf` ve Mbed TLS 3.6.2 ile HTTPS TLS 1.2/1.3 destekli `fetch.wlf`.
- **Oyunlar & SDL2 Uyumluluk Katmanı:** `sdk/sdl/` içinde yeni `libarctian_sdl2.a` SDL2 uyumluluk katmanı, bunun üzerinde çalışan `raycaster.wlf` ve Pointer Lock + tam ekran destekli `doom.wlf` (`third_party/doomgeneric/`, `doom1.wad`).

**Güvenlik, İzin Kapısı & Arctian Shield (`kernel_plus/system/av.{c,h}`, `lib/afs.c`, `desktop/consent.c`, `desktop/apps/settings/main.c`)**

- **3 Katmanlı Sistem Uygulaması Silme Koruması:** `AFS_INODE_PROTECTED` (`0x02`) + `WLF_FLAG_SYSTEM` (`0x0800`) + masaüstü/Ayarlar/Dosya Yöneticisi arayüz koruması.
- **Ring-3 POSIX İzin & Onay Kapısı:** `sec_consent_gate_proc()` + `consent_ask()` üzerinden dosya yolu (`SEC_T_PATH`), çalıştırma (`SEC_T_EXEC`) ve ağ (`SEC_T_NET`) erişimleri için thread-safe onay akışı.
- **Arctian Shield Antivirüs:** EICAR test imzası, yıkıcı komut kalıpları, ELF64 `PT_LOAD` RWX sezgiseli, çalıştırma öncesi on-access denetim kapısı ve `C:/karantina/` karantina desteği.
- **Ayarlar Koruma Kilidi:** Shield/güvenlik değişiklikleri için hesap parolası doğrulaması ve zorunlu 10 dakikalık (`600000 ms`) bekleme kilidi (`SHIELD_COOLDOWN_MS`).

**Masaüstü UX & Performans (`kernel_plus/drivers/gpu_simd.c`, `desktop/port/lv_port.c`, `desktop/main.c`, `desktop/windows.c`, `desktop/taskbar.c`, `desktop/clock.c`)**

- Kirli dikdörtgen (dirty-rect) SIMD VRAM blit iyileştirmesi (dikdörtgen başına tek `sfence`), uyarlanabilir ana döngü ve `clock_tick()` içinde `1000 ms` RTC okuma kısıtlaması.
- Ring-3 pencere karelerinde 60 Hz frame coalescing, CPU-0 UI iş parçacığı önceliği, küçültülmüş imleç, üst çubukta Simge Durumuna Küçült/Büyüt/Kapat düğmeleri ve maksimize pencerelerde tek çubuklu görünüm.

## 1.2 — Gerçek PC Stabilizasyonu, 60 FPS Masaüstü, RO-ELF 3× RAM Diyeti, USB Tethering & Güvenli OTA

**Boot, UEFI Live-USB RAMDisk & OVMF Çok Çekirdek (SMP) (`boot/`, `kernel_plus/system/`, `lib/media.c`)**

- `boot/uefi/loader.c` & `uefi_info.h`: UEFI Canlı ISO'da `0x7100` `ARCTIAN_UEFIINFO_MAGIC` ezilmesi giderildi (`ARCTIAN_UEFI_FLAG_LIVECD` bayrağına taşındı); UEFI `ExitBootServices` öncesi `INSTALL.BIN`/`KPLUS.BIN`/`DESKTOP.BIN` RAMDisk staging ile gerçek PC'de USB/AHCI/NVMe canlı kurulum desteği eklendi.
- `kernel_plus/system/cpu.c`: UEFI RSDP (`0x7100+0x28`) ve 64-bit >4 GB XSDT/MADT desteğiyle OVMF UEFI üzerinde tam çok çekirdek (`[smp] AP online=3/3`) açıldı.
- `boot/stage2.asm`, `stage1_iso.asm`, `tools/arctianpack.py`: BIOS `0x7000..0x7050` tam sıfırlama, ISO önyükleme tavanı `0x20000` → `0x40000`, `Makefile` içinde zorunlu `efi` + `OUT_DIR` + `?=`, `kernel_plus`/`desktop` linker BSS `ASSERT` korumaları ve `.github/workflows/{ci,release}.yml` eklendi.

**Çekirdek Güvenliği, SMP, RO-ELF Sayfa Önbelleği & `vfork` (`main_kernel/`, `kernel_plus/`)**

- `CR0.WP=1`, `IA32_EFER.NXE=1`, 64-bit AP `CR3` yükleme (`ap_trampoline.asm`), `#DF`/`#NMI` için çekirdek başına 8 KB `IST1` yığınları (`percpu_gdt.c`, `idt.c`) ve `isr.c` sınır denetimli yığın dökümü.
- `percpu.c`: `percpu_self_index()` içindeki 4× `cpuid` VMEXIT fırtınası kaldırıldı → anlık `%gs:20` okuma.
- `sched.c` & `paging.c`: `on_cpu` runqueue yarışı düzeltildi, AP ACK beklemeli `smp_tlb_shootdown_all()`, toplu aralık TLB temizliği ve `VMM_PCPU_MAX_CPUS=64`.
- `posix_proc.c` & `posix_elf.c`: Çıkan `pthread` 32 KB yığın sızıntısı ve `futex_waiter_t` sızıntısı giderildi; **Salt-Okunur (RO) ELF Sayfa Önbelleği** (3 WPE WebKit sürecinde `.text`/`.rodata` paylaşımı) + gerçek `vfork` (`CLONE_VFORK`) + `posix_proc_t` `uid/gid/cap_mask` + `NR_statx` eklendi.

**Depolama, AFS v7 Akışlı Yazma, FAT32 ESP & AES-256-XTS (`lib/`, `kernel_plus/system/`)**

- `lib/afs.c`: Disk formatını bozmadan `afs_write_at`, atomik `afs_rename_replace` ve >120 kirli sektörde parçalı günlük (`v7_commit`) eklendi; `posix_fd.c`'deki **4 MiB yazma tavanı** kaldırıldı, `ftruncate` ve 255 bayt `getdents64` düzeltildi; `caps.c` fail-closed yapıldı.
- `lib/blockdev.c`: IRQ-güvenli `s_bk` kilidi, 448 KiB önbellek (`BC_BYPASS=512`), 32 sektör ardışık ön-okuma.
- `lib/fat32.c`, `blk_nvme.c`, `blk_ahci.c`, `blk_ata.c`: GPT EFI System Partition GUID (`C12A7328-...`) eşleştirmesi, çökme-güvenli FAT32 küme silme sırası, 4Kn NVMe RMW desteği, AHCI timeout hata dönüşü ve 64-bit ATA LBA48 DMA.
- `kernel_plus/system/diskcrypt.c`: Gerçek 512-bit **AES-256-XTS** (`keybits=512`), HMAC-SHA256 doğrulayıcı (açık `SHA256(key)` kaldırıldı), 64-bit LBA sınırları ve `volatile` bellek temizleme.

**Gerçek PC Donanım, Girdi, Ağ, USB Tethering & Güvenli OTA (`kernel_plus/drivers/`, `net/`, `desktop/update.c`)**

- `gpu_intel.c` & `gpu_nvidia.c`: >4 GB UEFI GOP (`0x7150`) ve `RGBX8`/`BGRX8` kanal eşleştirmesi; `hda.c` çoklu denetleyicide analog ses önceliği; `acpi.c` SMBus çoklu-fonksiyon düzeltmesi.
- `usb.c`, `usb_xhci.c`, `keyboard.c`: USB klavyede `0xE0` yön/AltGr tuşlarının yutulması giderildi, dinamik xHCI scratchpad, kompozit USB arayüzleri, `TR-F` klavyede ters `Ctrl+C`/`Ctrl+V` düzeltmesi, `Win` tap/chord ayrımı ve kısayol bazlı debounce.
- `tcp.c`, `posix_sock.c`, `net.c`, `ath9k.c`, `usb_net.c`: 128 KB dinamik TCP TX halkası, Jacobson SRTT/RTTVAR, 8'li `listen()` kuyruğu, `net_lock`, `isock_poll` dinleyici düzeltmesi, `memcpy` loopback, `ath9k` 64-bit `pn`/MIC düzeltmesi, çoklu-NIC önceliği ve **USB CDC-ECM/RNDIS Tethering**; `roots.c` (`659 KB` → `8.3 KB`) + çalışma zamanı `C:/etc/ssl/certs/ca-certificates.crt` birleşimi.
- `desktop/update.c`, `boot/uefi/fs.c`, `main_kernel/loader.c`: Gerçek **A↔B Slot ping-pong**, `@image` SHA-256 doğrulaması, UEFI `KERNEL.OLD` yedek/geri alma, LZ4 AMOD açıcı, `ARCTIAN_SIGN_KEY` desteği ve eski `798 KB` `desktop/apps/browser/` çıkarımı (`desktop.bin` -476 KB).

**60 FPS Masaüstü, Hayalet Fare Düzeltmesi, Uygulamalar & WebKit 1.2 (`desktop/`, `sdk/`)**

- **Performans & Hayalet Fare:** `wallpaper.c` tema/renk değişiminde `lv_layer_sys()` üzerinde kalan hayalet fare giderildi; `launch.c`'deki **2.000 ms yapay uygulama açılış beklemesi `16 ms`'ye indirildi**; `LV_DEF_REFR_PERIOD 16` (60 FPS), `LV_PORT_BUF_ROWS 160`, `memcpy` flush, gölge önbelleği (`256`), çoklu kirli dikdörtgen listesi ve aktif boyutlandırmada 60 Hz / gölge optimizasyonu.
- **Kabuk & Uygulamalar:** Merkezi `adl_font_get` önbelleği (OOM sırasında TTF ayırmama), yıkıcı olmayan `shell_apply_resolution`, Gece Modu görünür kehribar tonu, `"vol"`/`"volume"` birleşimi, `SET_KV_MAX=96`, `Ctrl+Shift+*` yutulma düzeltmesi, Ayarlar `"Kur"` düzeltmesi + Güvenlik Duvarı UI, Dosya Yöneticisi USB Güvenli Çıkar + ZIP önizleme, `Medya` otomatik sonraki parça, `Metin` 512 KB, `Terminal` çoklu Tab tamamlama, Ofis `.wlf` (`32 KB`, `idx % 10`, `D:/` seçici, `Sahne` sunum modu).
- **WebKit 1.2 & Fontlar:** `on_wpe_frame` sekme bazlı kare yalıtımı, yerleşik **Reklam/İzleyici Engelleyici (`WebKitUserContentFilterStore`)**, `Ctrl+Tab`/`Ctrl+R`/`Alt+Ok`/`F12` Inspector/`Ctrl+Shift+N` Gizli Sekme/`Ctrl+M` Sessiz, `posix_win` sürükleme yakalama ve `Unifont.otf` + `/etc/fonts/fonts.conf` CJK/Emoji desteği.

## 1.1 — UEFI/Dual-Boot Kurulum, AFS v7, xHCI USB 3.0, Masaüstü UX & Günlük Uygulamalar

Güncel 1.1 durum özeti: [docs/1.0-durum.md](docs/1.0-durum.md).

**Tam UTF-8 Türkçe Klavye, Fare & I2C-HID (`kernel_plus/drivers/`)**

- `keyboard.c`: `TR-Q` (TS 2118), `TR-F` (TS 2117) ve `EN-Q` için tam Unicode/UTF-8
  karakter haritaları (`ğ, Ğ, ü, Ü, ş, Ş, ı, İ, ö, Ö, ç, Ç, €, ₺`).
- `mouse.c` & `i2c_hid.h`: Synaptics mutlak koordinat + iki parmak kaydırma desteği
  ve Intel LPSS I2C-HID sürücü başlığı.

**Sınırsız AFS v7 & Güvenli Disk Şifreleme (`lib/afs.c`, `lib/storage.c`, `kernel_plus/system/diskcrypt.c`)**

- **AFS v7:** 1.024 dosya sınırı kaldırıldı → **65.536 dosya** kapasiteli dinamik parçalı
  inode blokları (256×256) ve **çoklu-extent** (`EXT7` = `0x37545845`) dosya depolama;
  mevcut AFS v6 diskleriyle geriye dönük uyumlu.
- Gerçek `uid`/`gid`/`mode` çoklu kullanıcı dosya yalıtımı (`caps.c`, `afs_set_subject`),
  GPT/MBR dinamik bölüm keşfi (`storage.c`) ve `diskcrypt.c` içinde OTA Slot B
  (`32768..65535`) koruma sınırı.

**xHCI USB 3.0, FAT32 RW & exFAT (`kernel_plus/drivers/`, `lib/`, `kernel_plus/system/volfs.c`)**

- Çalışan **xHCI USB 3.0** denetleyicisi (`usb_xhci.c`, `qemu-xhci` doğrulamalı),
  USB HID klavye/fare (`usb_hid.c`) ve USB yığın depolama (`usb_msd.c`).
- MBR/GPT bölümlü **FAT32 okuma & yazma** + UTF-8 Türkçe LFN (`lib/fat32.c`),
  **exFAT okuma** (`lib/exfat.h`) ve `D:/` sıcak takma (*hot-plug*, `volfs.c`).

**UEFI Disk Kurulumu, Dual-Boot ("Yanına Kur") & Temiz Önyükleme (`install/`, `boot/`)**

- Temiz UEFI kurulumunda GPT + **64 MiB FAT32 ESP** (`BOOTX64.EFI` + `KERNEL.ELF`) ile
  kurulum sonrası doğrudan UEFI SSD önyükleme (`install/installer.c`, `boot/uefi/`).
- Mevcut GPT diskindeki Windows/Linux bölümlerini ve ESP'yi koruyup `>= 5.0 GiB` boş
  alanda yeni Arctian bölümü açan **"Yanına Kur (Dual-Boot)"** modu.
- Kurulum arayüzünde (`install/inst_ui.h`) Türkçe bitmap font ve PS/2 fare desteği;
  `boot/stage1.asm` içinde tüm yapay bekleme/sahte boot mesajları kaldırıldı.

**Gerçek PC Ağ, Ses (`/dev/dsp`) & Laptop Güç (`kernel_plus/drivers/`, `kernel_plus/posix/`)**

- Gerçek donanım register/DMA **RTL8169** (`rtl8169.c`), Intel **I225/I219-V/I226-V**
  PCI kimlikleri (`pci.c`) + 64-bit adresli **e1000** (`e1000.c`), dürüst DHCP hata
  bildirimi (`net.c`), `iwl_ax201.c` UMAC tarama/WPA2 CCMP kod yolu ve `ath9k.c`
  çoklu hız desteği.
- Ring-3 POSIX OSS `/dev/dsp` ve `/dev/audio` PCM akış arayüzü (`posix_fd.c`), çok pinli
  HDA jack-sense (`hda.c`), `virtio_snd.c` S16 PCM ses ölçekleme (`virtio_snd_scale_pcm_s16`),
  Intel PWM ekran parlaklığı (`gpu_intel.c`: `BLC_PCH_SPLIT`/`BLC_PCH_PAIR`/`BLC_CPU_PAIR`/
  `BLC_LEGACY`), SMBus BAR4 ve geçerli FACS waking vector denetimli güvenli S3 uyku
  koruması (`acpi.c`).

**Masaüstü UX 1.1 & VirtualBox Düzeltmesi (`desktop/`, `kernel_plus/`)**

- 8 yönlü kenar/köşe pencere boyutlandırma (`desktop/windows.c`), 4 adımlı **OOBE İlk
  Kurulum Sihirbazı** (`desktop/oobe.h`: klavye düzeni, saat dilimi, tema/vurgu,
  masaüstü turu), VirtualBox `VBoxVGA`/`VMSVGA` ilk-kare `Y_OFFSET` düzeltmesi (`gpu_bga.c`,
  `gpu.c`), PNG ekran görüntüsü (`desktop/quickctl.c`), %100 UTF-8 Türkçe arayüz, çoklu
  kullanıcı kilit/oturum yalıtımı (`lock.c`, `caps.c`), UEFI ESP OTA güncellemesi (`update.c`)
  ve gerçek süreç RAM/CPU metrikleri (`proc.c`).

**Günlük Uygulamalar, ZIP, ISO'ya Hazır Ofis & WebKit 1.1 (`desktop/apps/*`, `lib/`, `sdk/`)**

- **Yeni ve güncellenmiş yerleşik uygulamalar:** Kaydet/Geri Al/Bul-Değiştir destekli `metin`;
  `imgdec.h` ile PNG/JPEG/GIF/BMP + yakınlaştırma/döndürmeli `foto`;
  WAV/MP3/OGG/FLAC + ses/sarma/duraklatmalı `medya`; yeni **Hesap Makinesi** (`hesap`) ve
  **Saat/Kronometre/Zamanlayıcı** (`saat`); `miniz.h` PKZIP sıkıştır/çıkar
  destekli responsive Dosya Yöneticisi ve Terminal; çalışan aramalı & kullanıcı hesaplı Ayarlar;
  gerçek Performans sekmeli Görev Yöneticisi; `C:/etc/calendar.txt` kalıcı etkinlikli Takvim;
  özgün yola geri yükleyen Çöp Kovası; birleşik HTTPS + çevrimdışı DuckStore.
- **ISO'ya hazır Ofis paketi (`sdk/office/`):** `safak.wlf`, `murekkep.wlf`, `abakus.wlf`,
  `sahne.wlf` ve `mercek.wlf` paketleri kurulum ISO'suna (`tools/arctianpack.py`) ve
  kurulum akışına (`installer.c`) eklendi; ortak Aç/Farklı Kaydet dosya seçicisi (`office_picker.h`).
- **Sistem içi WebKit 1.1 (`sdk/webkit/`, `desktop/posix_win.c`):** 8 sekmeye kadar çoklu sekme,
  `Ctrl+C/V` sistem panosu köprüsü, canlı pencere boyutlandırma, Türkçe UTF-8 girdi, kalıcı
  çerezler, yer imleri, geçmiş, `C:/indirilenler/` indirme yöneticisi, yakınlaştırma ve sayfada bul.

## 1.0 — Donanım Hızlandırma, Dinamik Ölçekleme, Ağ & OOM Kurtarma

**Bellek Yönetimi, Dinamik Görev Ölçekleme & OOM Kurtarma**

- `vmm_init()` ile `1 GB` üstü kurulu RAM için 2 MB huge page dinamik kimlik eşlemesi ve
  `>4 GB` yüksek fiziksel bellek havuzu; per-CPU çerçeve önbelleği (`VMM_PCPU_MAX_CPUS = 16`)
  ve `PAT` Write-Combining (`vmm_map_wc_range`).
- Bellek haritası (`include/arctian/memory_map.h`): çekirdek heap `HEAP_BASE = 0x0A100000`
  (63 MB) ve Ring-3 fiziksel çerçeve havuzu `VMM_POOL_BASE = 0x0E000000` (96 MB yedek
  varsayılan + dinamik yüksek RAM havuzu) ayrıldı.
- Dinamik RAM-ölçekli görev ve süreç tabloları: `sched.c` (`SCHED_MAX_TASKS = 16384`,
  `SCHED_TASK_HARD_CAP = 4096`), `proc.c` dinamik dilimli süreç tablosu (8192 sürece kadar),
  `posix_proc.c` dinamik dilimli POSIX tabloları (2048 süreç, 8192 thread, 1024 pencere).
- **"RAM Doldu!" OOM Kurtarma Arayüzü (`desktop/oom_ui.c`, `sched.c`, `proc.c`):** Kritik bellek
  eşiğinde (`VMM_OOM_CRITICAL`) veya `Ctrl+Shift+M` ile açılır; kullanıcı/WLF/POSIX görevlerini
  `TASK_FROZEN` ile dondurup masaüstünü ayakta tutar, uygulamaları RAM kullanımına göre sıralayıp
  sonlandırmaya veya bellek açılınca masaüstüne geri çözmeye izin verir.

**Grafik, GPU & Ses Alt Sistemi**

- Modüler GPU yöneticisi (`kernel_plus/drivers/gpu*.c`): PCI Display sınıfı taramasıyla
  **VirtIO-GPU 2D** (`gpu_virtio.c`), **Intel UHD/Iris Xe/Arc** (`gpu_intel.c`), **NVIDIA**
  (`gpu_nvidia.c`), **Bochs/QEMU BGA** (`gpu_bga.c`) ve UEFI GOP / BIOS VBE LFB yedeği;
  SSE2/AVX2 hızlandırmalı blitter (`gpu_simd.c`), VSync `flip()` ve kirli bölge `present_rect()`.
- Ses arka uçları (`kernel_plus/drivers/audio.c`): **Intel HDA** (`hda.c`), **VirtIO-Sound**
  (`virtio_snd.c`), **AC97** (`ac97.c`) ve **PC Speaker** yedek yolu.

**Depolama & AFS v6**

- **AHCI** (`lib/blk_ahci.c`): 64-PRDT 64-bit scatter-gather DMA (`AHCI_MAX_PRDT = 64`).
- **NVMe** (`lib/blk_nvme.c`): 64-bit PRP1/PRP2/PRP-List DMA ve dinamik `kmalloc` kuyrukları.
- **AFS v6 (`lib/afs.c`):** Bellek içi sıralı boş-alan (`free-extent`) geri kazanımı (bitişik
  blok birleştirme + `data_next` kuyruk geri çekme), **255 bayta** kadar uzun yol desteği
  (`AFS_PATH_MAX = 256`, `.afs_longnames` tablosu) ve 1024 dosyaya kadar dinamik `kmalloc` tablosu.

**Ağ Yığını & Sürücüler**

- **VirtIO-Net (`kernel_plus/drivers/virtio_net.c`):** Modern (1.0/1.2) + Transitional PCI sürücüsü.
- **IPv6 Dual-Stack Temeli (`kernel_plus/net/ipv6.c`):** EUI-64 link-local, ICMPv6 Echo, NDP
  NS/NA/RS/RA ve otomatik SLAAC önek yapılandırması.
- **TCP (`kernel_plus/net/tcp.c`):** RFC 6582 NewReno tıkanıklık denetimi, dinamik sıra dışı
  (OOO) yeniden birleştirme (`TCP_OOO_SLOTS = 8`), entropi tabanlı ISN, **64 eşzamanlı TCP
  bağlantısı** (`TCP_MAX_CONNECTIONS = 64`) ve 128 KB dairesel RX halkası (`TCP_RXBUF_SIZE`).
- **HTTP/HTTPS & WebSocket (`kernel_plus/tls/https.c`):** Tam HTTP yöntemleri (`http_request`),
  `gzip`/`deflate` açma (`inflate_gzip.h`) ve RFC 6455 WebSocket (`ws_open`/`ws_send`/`ws_recv`).

**UEFI, Hibrit ISO, Kurulum & Uygulamalar**

- **UEFI & Hibrit ISO (`boot/uefi/`, `tools/arctianpack.py`):** 64-bit `>4 GB` GOP çerçeve
  tamponu (`uefi_info.fb_phys/fb_size`), Çift El Torito + ISOHybrid MBR/GPT **Hibrit BIOS+UEFI ISO**
  (FAT32 ESP içinde `BOOTX64.EFI` + `KERNEL.ELF`) ve isteğe bağlı kurulum paketleri
  (`WEBKIT.ELF`, `DEJAVU.TTF`, `CACERT.PEM`).
- **Kurulum Sihirbazı (`install/installer.c`):** Grafiksel disk seçimi ve ilerleme ekranı, en az
  **5 GiB** (`10485760` sektör) kurulum diski denetimi, kurulum sonrası LBA 0/superblock/tablo/AFS
  doğrulaması ve isteğe bağlı `C:/webkit.elf` kurulumu.
- **Masaüstü, SDK & Tarayıcı:** Pencere kaydı limiti `MAX_WINS = 256` + geri dönüşüm havuzu
  (`desktop/windows.c`); `sdk/webkit/` WPE WebKit köprüsü + `arctian-pkg-config` / `arctian.cmake`;
  yerleşik Tarayıcı için JPEG/GIF/BMP çözücü (`browser_img.h`), `<canvas>` 2D rasterizer
  (`browser_canvas.h`), yerleşik PDF görüntüleyici (`browser_pdf.h`) ve `PAGE_RAW_MAX = 2 MB`.

## 0.9.2 — POSIX/C++20, B3 İzolasyonu ve Ağ Hızlandırma

Güncel 1.0 durum özeti: [docs/1.0-durum.md](docs/1.0-durum.md).

**Ring-3 POSIX & C++20 Alt Sistemi (`kernel_plus/posix/`, `sdk/toolchain/`)**

- `SYSCALL/SYSRET` (`EFER.SCE`, `STAR`, `LSTAR`, `FMASK`, `KERNEL_GS_BASE`) Linux x86-64 System V ABI
  dağıtıcısı; mevcut `int 0x80` `.wlf` yolunu bozmadan birlikte çalışır.
- ELF64 yükleyici (`ET_DYN` statik PIE + `ET_EXEC`), `fork`/`vfork`, `execve`, `wait4`, `exit_group`
  ve terminalde `elfrun <dosya.elf>` komutu.
- Sanal bellek: `mmap` (anonim, dosya, `MAP_SHARED` sayfa refcount), `munmap`, `mprotect`
  (`PROT_EXEC` JIT uyumlu), `brk`.
- İş parçacıkları & senkronizasyon: `clone`, `arch_prctl(ARCH_SET_FS)` TLS, `futex` (`WAIT`/`WAKE`),
  `libstdc++` `std::thread`, `mutex`, `condition_variable` ve POSIX `sem_t`.
- Çapraz araç zinciri (`sdk/toolchain/`): Alpine v3.21 pure-musl 1.2.5 + `libstdc++` 14.2 (C++20,
  istisnalar ve RTTI destekli) + `arctian-cc` / `arctian-cxx`.
- Dosya, zaman & olaylar: `openat`, `pipe2`, `dup2`/`dup3`, `fcntl(O_NONBLOCK)`, `getdents64`,
  `poll`/`ppoll`, `epoll_create1`/`epoll_ctl`/`epoll_wait`, `clock_gettime`, `nanosleep`, `getrandom`.
- Soket & IPC: `AF_UNIX` (`socketpair`, `SCM_RIGHTS`, `bind`/`listen`/`accept`) ve `AF_INET`
  TCP (`getaddrinfo`, non-blocking + `epoll`).
- Paylaşımlı grafik & girdi köprüsü (`posix_gfx.c`, `desktop/posix_win.c`, `arctian/gfx.h`):
  ARGB8888 `mmap` pencere tamponu, `present_rect` ve fare/klavye/tekerlek/kapanma olay akışı.
- Doğrulama: `tests/posix/test_suite.cpp` **23/23 PASS**, `EXC=0`.

**`.wlf` B3 Ring-3 GUI İzolasyonu**

- Native GUI `.wlf` uygulamaları ayrı CR3 / Ring-3 alanında çalışır: kullanıcı uzayında
  94-API `wolf_api_t` trampoline köprüsü, `SYS_WOLF_CALL`/`SYS_WOLF_WAIT`, LVGL masaüstü broker
  kuyruğu ve `wolf_main` dönüş kancalı olay döngüsü (mevcut paketler yeniden derlenmeden çalışır).

**Ağ Performansı**

- 4 MB HTTP indirme QEMU'da **76 sn (55 KB/sn) → 1,11 sn (3,77 MB/sn, 68× hızlanma)**.
- TCP: 128 KB dairesel alıcı halkası (sıfır `memmove`), SYN `MSS=1460` + RFC 7323 pencere ölçekleme
  (`shift=3`), 32-bit `peer_window`, birleştirilmiş ACK.
- e1000: 128 RX / 32 TX halka, toplu RDT (16'lı) ve ITR=256µs, `netbg` 16 ms yield, bekleme
  döngülerinde `sched_sleep_ms(1)`.
- TLS: CPUID leaf1 ECX bit25 AES-NI çalışma zamanı şifre sırası (TCG'de ChaCha20, AES-NI'da AES-GCM).

**SMP, Önyükleme, Giriş & Güvenlik**

- `-smp 4` `mutex`/`sem`/`pipe`/`mq`/`kthread` yarış koşulları kapatıldı (`on_cpu` yığın koruması,
  AP `s_ap_idle`), `lib/serial.c` IRQ-güvenli spinlock eklendi (`EXC=0`).
- UEFI Paket 3: OVMF altında GOP + ACPI RSDP (`0x7100`) + ESP'den `KERNEL.ELF` + `ExitBootServices`
  ile 64-bit çekirdeğe atlama doğrulandı.
- Giriş ekranları (`giris.md`) Manrope TTF fontlarıyla iki ekran akışına geçirildi; öz-testler
  `SELFTEST=1` / `WFL_SELFTEST=1` bayraklarına ayrıldı; `rtc.c` CMOS kilidi eklendi.
- `build.bat` ext4 kopya derleme (`tools/build-release.sh`); QuickJS tamamen kaldırıldı (`wolf_engine`
  yer tutucu ABI stub'a indirildi); `tools/sig_keygen.py` (`secrets.SystemRandom`) ile RSA-2048
  anahtar çifti yenilendi.

## 0.9 — UEFI iskeleti, DPI ölçekleme, SMP, açılış animasyonu ve AX201 ürün yazılımı

Bu bölüm 0.9 dalgasında tamamlanan altyapıyı toplar. Güncel 1.0 hazırlık durumu için
[docs/1.0-durum.md](docs/1.0-durum.md).

**UEFI ve grafik**

- UEFI önyükleyici iskeleti (`boot/uefi/`): PE/COFF `x86_64` girişi, kendi
  `entry.asm`/`linker.ld` düzeni ve COM1 üzerinden `ARCTIAN-UEFI-OK` test işareti.
- GOP (Graphics Output Protocol) keşfi ve mod bilgisinin (genişlik, yükseklik,
  stride, piksel biçimi) ortak bootinfo sözleşmesine yazılması; BIOS ve UEFI
  yolları aynı ekran sözleşmesini paylaşıyor.
- PE/COFF başlığında alt sistem `10` (EFI uygulaması) ve sabit image base
  (`0x400000`) düzeltmesi; firmware imajı artık geçerli bir EFI uygulaması olarak
  yükleyebiliyor.
- `tests/uefi/run.sh`: `make efi` → MBR + FAT32 ESP imajı (mtools) → OVMF/QEMU →
  COM1'de `ARCTIAN-UEFI-OK` doğrulaması. Yalnızca QEMU/OVMF üzerinde çalıştırıldı.

**DPI ölçekleme**

- Ölçekleme çekirdeği: 100/125/150 yüzdeleri için `px`/`unpx` ve font boyutu
  dönüşümleri; sabit ekran boyutu varsayımı kaldırıldı, ayar `kv` üzerinden
  `uiscale` olarak saklanıyor ve açılış öncesi `dpi_init` ile okunuyor.
- Masaüstü metrikleri (pencere başlığı, düğme boyutu, varsayılan pencere ölçüsü,
  snap mesafesi, sürükleme sınırları) ölçek çarpanına bağlandı; yoğunluk seçimi
  arayüzü de ölçekleniyor.
- Birim testleri host `gcc` ile geçti (round-trip dönüşümleri dahil).

**SMP**

- CPUID ve MADT ile topoloji keşfi (x2APIC kimlikleri MADT type 9'dan), LAPIC
  etkinleştirme ve IPI temelleri; per-CPU veri, BSP kaydı, spinlock ve atomik
  ilkelleri.
- AP trampoline blob'u (16→32→64 bit geçişi) ve AP başlatma sürücüsü; AP'ler için
  per-CPU GDT/TSS ve IDT devri. QEMU `-smp 4` altında 3/3 AP çevrimiçi.
- `tests/smp/run.sh`: derleme, trampoline boyut/sembol kontrolü ve QEMU `-smp 4`
  çalıştırmasında `AP online=` satırının doğrulanması.

**Açılış animasyonu**

- Metin logu ve yaylı yükleme ekranı kaldırıldı. Çekirdek yüklenmeye başladığında
  1280×720 "Arctian OS" sahnesi geliyor: 288 parçalı arka plan, logo, başlık ve altta
  ilerleme çubuğu. Çizim tamamen C tarafında, çekirdeğin kendi arka tampon
  rasterleştiricisiyle yapılıyor; LVGL veya tarayıcı yok.
- İlerleme çubuğu gerçek init adımlarına bağlı: her adım ağırlığı kadar ilerletiyor,
  uydurma zamanlayıcı yok. En az gösterim süresi dolduktan sonra sahne sönüyor ve
  masaüstüne geçiliyor.
- Animasyon ayrı bir görevde ~16 ms kareyle dönüyor; ana init iş parçacığı yalnızca
  ilerleme bildiriyor. Tam ekran kopyalama 64 bitlik depolara çevrildi, TCG altında
  kare süresi ~340 ms'den ~45 ms'ye indi.
- Parça geometrisi, renkleri ve zamanlamaları derleme anında üretiliyor
  (`tools/bootanim_gen.py` → `kernel_plus/system/bootanim_data.c`); çekirdekte
  kayan nokta yok.

**İlk açılış**

- "Hadi seni tanıyalım!" 5 slaytlık özelleştirme sihirbazı kaldırıldı; kod, Makefile
  girdileri, `dsk.h` bildirimleri ve tasarım varlıkları birlikte gitti. Disk kurulum
  sihirbazı ve hoş geldin turu yerinde duruyor.

**Intel AX201**

- Sürücü ürün yazılımını gerçek gen3 akışıyla yüklüyor: TLV ayrıştırma, DMA'ya
  yerleştirme, ALIVE el sıkışması (durum yalnızca RX halkasındaki `0xCAFE`
  işaretinden okunuyor), FH/UMAC yapılandırması.
- Tarama ve bağlantı adımları henüz iskelet; ALIVE dışında sahte bir hazır durumu
  bildirilmiyor. Gerçek donanımda doğrulanmayı bekliyor.

## 0.8.2 — Çekirdek güncellemesi ve disk yerleşimi düzeltmesi

**Çekirdek güncellemesi (`update kur` → B yuvası)**

- Manifestoda `kind=system` ile anılan sistem dosyaları (örn. `kernel_plus`) B
  yuvasına akışla indirilir: gövde RAM'den geçmeden disk sektörlerine yazılır,
  HTTPS tamponunun 320 KB tavanı çekirdek boyutunu artık sınır değildir. Boyut +
  CRC32 doğrulanır, AMOD başlığı manifestodaki yük/bss/type alanlarıyla yerinde
  üretilir.
- Yuva devri en son yapılır: veri → B tablosu (LBA 32768) → durum kaydı. Hangi
  adımda elektrik kesilirse kesilsin eski çekirdek boot eder. Yeni çekirdek
  masaüstüne ulaşamazsa iki denemede otomatik olarak eski yuvaya dönülür; bu
  bekçi artık yükleyicinin erken adımıdır, çekirdek erken çökerse de çalışır.
  Ayarlar ve uç birim aynı `update kur` yolunu kullanır; kurulumdan sonra
  yeniden başlatma beklenir.
- Eski düzen disklerde (AFS 20000'den formatlı) B bölgesi kullanıcı dosyalarına
  denk gelir; çekirdek güncellemesi o disklerde yazmadan "temiz kurulum gerekir"
  der.
- `make_update.py --system kernel_plus=<bin>` alanları manifestsize yazar
  (layout.json + ELF'ten); `tools/publish_os_update.sh` ile aynı şekilde
  yayınlanır.

**Disk yerleşimi (kritik düzeltme)**

- AFS 20000'den formatlanıyordu ama modül bölgesi 27836'da bitiyor: yeni
  kurulan diskte kullanıcı dosyaları diskteki desktop modülünün üstüne
  yazılabiliyordu. Yeni kurulumlarda AFS 65536'dan formatlanır (başlık sürümü
  6); eski diskler 20000'den mount edilmeye devam eder, ilk açılışta yalnız
  sürüm kayıtları yenilenir, veri yerinden kıpırdamaz.
- Paketleyici bekçisi: modül bölgesi 32768'i aşarsa paketleme hata verir.
- Kurulum temiz yuva durumu yazar: diske bulaşmış eski `pending=B` kaydı yeni
  kuruluma miras kalmaz.
- `slot_switch_pending` her geçişte deneme sayacını 1'e çeker; sayaç
  biriktiğinde bir sonraki güncelleme hiç denenmeden geri alınıyordu.
- Uç birimde `touch <yol>` düzeltmesi: tam yol "ad" olarak verildiği için
  `C:/C:/...` kaydı oluşuyor, dosya hiçbir klasör listesinde görünmüyordu.

## 0.8 — Yeni arayüz dili, yeni uygulamalar, CC BY lisansı

**Arayüz: tasarım şartnamesi 8 ekrana uygulandı**

- Tema jetonları ve pencere çerçevesi tasarım şartnamesine çekildi; Ayarlar, Medya,
  Görev Yöneticisi, Dosya Yöneticisi ve DuckStore aynı dille yeniden yazıldı.
- DuckStore: hero kutusu kısaltıldı, ikon kutusu ve düğmeler küçültüldü.
- Görev Yöneticisi: sürücüsünde ölçüm bulunmayan değerlerde (bellek/disk/ağ) uydurma
  sayı yerine dürüst "-" gösterilir; CPU kullanım yüzdesi gerçektir.

**Yeni uygulamalar**

- Ofis paketi (`.wlf`, GitHub sürümünden kurulur): **Şafak** (toplayıcı), **Mürekkep**
  (belge), **Abaküs** (tablo), **Sahne** (sunum), **Mercek** (PDF). Hepsi tam ekran
  kendi başlık çubuğuyla çalışır, 1280×720 referanslı ölçekleme her çözünürlükte net.
- Tam ekran uygulama desteği: bayraklı `.wlf` penceresi çerçevesiz açılır, dock gizlenir.
- `wf install <ad>` uygulamayı katalogdan indirir; katalog adresi `wf store` ile değişir.
  Katalog GitHub sürümünde durur, yeni uygulama için sistemi yeniden derlemek gerekmez.
- Beş ofis uygulaması artık gerçek fotoğraflardan üretilen ikonlarla geliyor (128 px
  PNG, paketin içinde taşınır; eski kutu çizimi ikonlar kalktı).
- `.wlf` paket tavanı kalktı: eski 256 KB sınırı yok; paketler dosya boyutu kadar
  dinamik okunuyor. Biçimin kendi tavanı ~4 GB (32 bitlik kaydırmalar), pratikte
  sınır artık bellek ve disk. 2,2 MB'lık test paketi HTTP üzerinden kurulup
  çalıştırıldı; indirmeden önce HEAD ile boy soruluyor, tampon baştan doğru ayrılıyor.
- Metin: düz metin düzenleyici (birlikte açma ve dosya argümanını destekler).
- Takvim: aylık ızgara, gün adları ve bugün vurgusu.
- Foto: görüntü görüntüleyici, dosya listesi ve ayrıntı satırıyla.

**Tarayıcı kaplaması**

- 36 px sekme şeridi (tek gerçek sekme, canlı sayfa başlığı), 52 px hap biçimli adres
  satırı, SVG simge düğmeleri ve 28 px alt durum çubuğu; pencere 880×560.

**Sistem güncellemesi GitHub sürümlerinden**

- Güncelleme kaynağı DuckStore sunucusundan bu deponun GitHub sürümlerine taşındı:
  OS en son sürümdeki `update.txt` varlığını (imzalı manifest) çeker, modülleri aynı
  sürümden indirir; boyut + CRC ve imza doğrulanır. Yeni sürüm yayınlamak için
  `tools/publish_os_update.sh <sürüm> <not> <modüller>` yeter — OS'i yeniden derlemek
  gerekmez. Eski DuckStore beslemesi (`/v1/update`) taban adresiyle korunur.
- Terminal `update url <adres|varsayilan>`: kaynağı değiştirir, `C:/etc/update.cfg`
  içinde kalıcıdır. Modüller kurulurken tek tek imza + CRC doğrulandığından yanlış
  bir ayna sahte sürüm üretemez; adresi açmak bu yüzden güvenlidir.
- Yerel HTTP sunucunun GitHub varlık düzenini taklit ettiği testte `update kontrol`
  → `update kur` akışı uçtan uca doğrulandı (kurulum, kalıcı sürüm, yeniden
  açılışta "Sistem guncel"). İlk taban sürüm olarak `os-0.8` yayınlandı; varlıklar
  ve imza OS'un sabitlediği anahtarla dışarıdan doğrulandı. Gerçek GitHub'a HTTPS
  el sıkışması aynı gün bulunan bir TLS hatası yüzünden takılıyordu; düzeltmeden
  sonra `update kontrol` canlı GitHub kaynağıyla uçtan uca doğrulandı (aşağıya
  bakınız).

**Düzeltmeler**

- Her yerde "bağlantı hatası" veren HTTPS düzeltildi: TLS gönderim BIO'su 1400
  bayttan küçük kayıtları (ClientHello dahil) fiilen göndermeden "tamam" dönüyordu;
  el sıkışma boşta bekleyip zaman aşımına düşüyordu. Hata, want_write sayaçlarının
  eklendiği parçalama yeniden yazımında girmişti.
- Yönlendirme tamponları 512'den 1024 bayta çıkarıldı: GitHub'ın imzalı varlık
  bağlantıları bu sığaya sığmayıp kesiliyor, sunucu "jwt-not-provided" dönüyordu;
  artık GitHub'dan modül indirme de aynı yoldan yürüyor.
- TR-Q ve EN klavye haritalarında eksi ile eşit tuşu yer değiştirmişti (AT set1'de
  0x0C "-/*", 0x0D "=?"); "-" yazan her yerde "*" çıkıyordu.

- Onay penceresi açıkken uygulama isteklerinin otomatik reddedilmesine yol açan izin
  bayrağı hatası düzeltildi; bayrak artık yalnız diyalog pompalanırken devrede.
- C'nin açgözlü onaltılık kaçışları (`\xHH` sonrasındaki onaltılık karakteri yutar)
  kaynak genelinde tarandı ve temizlendi; Takvim'de "Çar" etiketini bozan hata buydu.
- AFS: dosya büyüyen bir yazım aldığında komşusunun LBA'si yeni aralığın içinde
  kalıyordu ve komşunun üstüne yazılıp o bozuluyordu (örneğin yeni sürüm `.wlf`
  kurulumunda). Artık komşu çakışıyorsa dosya boş bölgeye taşınıyor; kurulum
  zinciri bozulmadan tamamlanıyor.

**Lisans**

- Apache-2.0 → **CC BY 4.0**: ticari kullanım dahil her türlü kullanımda atıf
  zorunlu; `third_party/` altındaki kütüphaneler kendi lisanslarında kalmaya devam eder.

## 0.7 — Koruma sınırı, güncelleme ve `.wlf` uygulama modeli

**Güvenlik / koruma sınırı**

- Her açılan uygulamaya bir **özne** (kimlik) kaydı: kaynak (gömülü / kutulu / güvenilir)
  + ad + yetenek maskesi. Kutulu paket varsayılan olarak `CAP_ALL` **almaz**; paket ne
  bildirdiyse o.
- **Karar deposu:** (özne, tür, kaynak) anahtarıyla *bir kez / her zaman / reddet*
  kararları; "bir kez" kararları çağrı bitince silinir.
- **Onay penceresi:** kullanıcıya "Bir kez / Her zaman / Reddet" seçenekleriyle ulaşan
  gerçek bir pencere; olay döngüsü gerçek zamanda ilerler (eskiden pencere kullanıcı
  görmeden kapanıyordu).
- **Dosya kapısı:** tüm dosya erişimi tek noktadan (`caps_fs_guard`) geçer; tutamac
  açıldığı yola bağlıdır, bu yüzden `read`/`write` çağrıları da kapıdan geçer.
- **Komut kapısı:** ağ ve komut çağrıları aynı politikaya bağlandı; uygulama başına tek
  ağ izni.
- **İmza:** `.wlf`/manifesto gövdesi RSA-2048 + SHA-256 ile imzalanır; imzasız paket ve
  imzasız manifesto kabul edilmez.

**Güncelleme ve A/B yuva**

- Ayarlar → Güncelleme sekmesi: otomatik kontrol + gecikme sınırı ayarı.
- İmzalı sürüm manifestosu (modül başına boyut + CRC32); imzasız manifesto reddedilir.
- Kurulum kapanışta/açılışta yapılır; yarım kalan kurulum açılışta tamamlanır.
- **A/B sistem yuvası:** kesik yuva algılanırsa önceki yuvaya otomatik geri dönüş;
  kullanıcı diski yuvalardan bağımsızdır.

**Uygulama modeli: yalnızca `.wlf`**

- Gömülü çekirdek uygulamalar dışında uygulama biçimi tek: `.wlf`. `.dpk` tarama, kurulum
  ve uzantısı kaldırıldı; `C:/apps` yalnızca `.wlf` taşır.
- Başlığa `role` alanı eklendi: `ui` (pencere), `cli` (terminalde koşar), `runtime`
  (yalnızca "birlikte aç" ile dosya alarak koşar).
- Meta bloğu (`"WLFM" + key=value`): `role`, `handles`, `entry`, `terminal`. Dosya
  eşleştirmesi `appviewer` kategorisi yerine `handles` üzerinden yapılır; tek aday varsa
  doğrudan açılır, birden fazlaysa seçim penceresi çıkar.
- `wf` komutları: `wf list/info` rol ve uzantı listesi gösterir, `wf run <ad> [dosya]`
  role göre çalıştırır, `wf build <ad> [ui|cli|runtime] [uzantılar]` meta bloğunu üretir.
- SDK: `wlfpack.py` rol/meta yazar ve `--inspect` ile gösterir; `wolf_api_t` sonuna
  `arg()` eklendi (çalışma zamanı dosya argümanı).
- Örnekler: `uidemo` (ui), `sayac` (cli), `pyrt` (runtime, `handles=py,pyw`).

**Masaüstü ve arayüz**

- Dock, arayüz şartnamesine göre yeniden yazıldı: 1600×900 referanslı `dk_s()` ölçek
  birimi, düz opak zemin, 44×44 düğmeler, durum göstergeleri, seviyeye göre çizilen pil
  ikonu, `IBM Plex Sans` saat/tarih.
- Yeni imlec: 32×32 SVG'den, piksel başına 8×8 alt örnekleme ile kenar yumuşatma; işaretçi
  ucu tam fare konumuna oturur.
- Varsayılan çözünürlük 1280×720; 720p'de arayüz taban ölçeği 0.7, masaüstü simgeleri ayrı
  ölçeklenir, satır aralıkları yazı yüksekliğinden hesaplanır.
- Asistan ayrı bir uygulama olarak da açılır (başlat menüsünde "Asistan", `run asistan`).
- Dosya yöneticisi: çizili 16px klasör/dosya ikonları (eksik TTF glyph'leri yüzünden boş
  kutu çiziyordu), uzantıya göre renk, ayırt edilebilir hover/seçim rengi, geri oku, arama
  kutusu, boyut sütunu ve detay paneli.

**Düzeltilen hatalar**

- **Sürüm 0.0 görünüyordu:** komut satırından `EXTRA_CFLAGS=...` verildiğinde GNU make,
  Makefile içindeki `EXTRA_CFLAGS +=` satırlarını yok sayıyordu; sürüm ayrı bir değişkende
  (`VERSION_CFLAGS`) tutuluyor.
- **Hedefsiz `make` hiçbir şey derlemeden başarılı dönüyordu:** `-include $(shell find build
  -name '*.d')` satırı `all:` hedefinden önce durduğu için GNU Make 4.x `.d` dosyasındaki ilk
  hedefi varsayılan hedef sayıyordu; imaj hiç yenilenmiyordu. Makefile başına
  `.DEFAULT_GOAL := all` eklendi, `-include` kapsamı `$(BUILD)` ile sınırlandı.
- **ISO sessizce atlanıyordu:** paketleyici `xorriso` hatasını yutup RC=0 dönüyordu. Artık
  hata derlemeyi durdurur; `.img` ve `.iso` `.part` üzerinden atomik taşınır + boyut
  doğrulaması yapılır. `build.bat` da RC=0'a güvenmez, ISO'nun bu derlemeden sonra
  yenilendiğini işaret dosyasıyla doğrular.
- **Saat yanlış saat dilimindeydi:** RTC/NTP UTC tutarken masaüstü UTC gösteriyordu;
  `clock_set_tz_offset()` eklendi (varsayılan `Europe/Istanbul`), saat artık
  saat/dakika/saniyeyi birlikte karşılaştırıyor.
- **Masaüstü ikonları kayboluyordu:** ikon katmanı sabit indekse taşınıyordu; perde
  nesneleri arka plana alınınca katman duvar kâğıdının altına düşüyordu. Artık katman her
  zaman duvar kâğıdının hemen üstüne taşınır.
- **Parlaklık/gece modu hiç görünmüyordu:** perdeler arka plana alınıyordu; etkin perdeler
  en öne alınır, ayar yazıldıktan hemen sonra uygulanır.
- **Hızlı ayarlar/bildirim listesi tek satıra yığılıyordu:** LVGL'de varsayılan layout
  olmadığı için flex flow gerekiyordu.
- **`ls C:/` alt klasör dosyalarını gösteriyordu:** AFS'de torun yollar kök listesine
  sızıyordu; yalnızca gerçek doğrudan çocuklar listelenir.
- **Türkçe metinler bozuk görünüyordu:** birkaç kaynak dosyada UTF-8 → CP1252 → UTF-8
  zinciriyle iki kez kodlanmış 68 metin geri çevrildi; kurulum ve hesap ekranı doğru
  çiziliyor.
- **Uygulama ikonları testere kenarlıydı:** en yakın komşu ile küçültme yerine alan
  ortalaması (`scale_hq`) kullanılıyor.
- **Asistan yanıt üretmiyordu:** giriş metni temizlendikten *sonra* okunuyordu; artık önce
  kopyalanıyor.
- Terminal yol çözümlemesi (`path_resolve` / `path_normalize`) sürücü harfli mutlak yol,
  ters bölü ve `..` için sağlamlaştırıldı.

**Yapılmayanlar (bilerek açık)**

- Ring 3 + süreç başına ayrı adres alanı ve çizim mesaj kuyruğu bu sürümde açılmadı: mevcut
  uygulama modeli tüm kodu masaüstüyle aynı adres alanında çalıştırıyor ve bu, çekirdek +
  çekirdek artısı + kabuğun birlikte yeniden yazılmasını gerektiriyor. Yarım bir izolasyon
  güvenlik vaadi vermez. Sıradaki adım: syscall ABI + çizim kuyruğu, sonra süreç başına
  adres alanı.

## 0.6 — Ağdan kurulum, ABI koruması, arayüz cila

- Ağdan `.wlf`/`.dpk` kurulumu, depo feed iyileştirmeleri.
- **ABI imzası:** paketler masaüstü sembol adreslerine mutlak linklendiği için, masaüstü her
  derlendiğinde ABI imzası değişir ve paketler yeniden üretilir; aksi hâlde eski paketler
  sayfa hatası veriyordu.
- `.wlf` native uygulamalar için `APP_BASE`'den ayrı bir yükleme bölgesi: üçüncü paket ile
  adres çakışması giderildi.
- Dock arama kutusu gerçek arama yapıyor (menüyü açıyor ama klavye odağını çalmıyor).
- Açık tema paleti; LVGL taban teması da doğru değiştiriliyor.
- Tarayıcı: yer imleri, indirme yöneticisi, ileri yığını, `fetch`/`XMLHttpRequest` köprüsü.
- AFS'de yerel yeniden adlandırma; dosya yeniden adlandırma/taşıma akışı.
- Çalışma alanı göstergesi, pencereyi çalışma alanına taşıma (Ctrl+Alt+Shift+,/.), kare hızı
  HUD'u, klavye düzeni seçimi, Özellikler penceresi, 0.6 öz-testleri.

## 0.5 — Kullanıcı deneyimi

- Kurulum sihirbazı (Kur / Dene, dil-klavye-saat seçimi, disk seçimi, kalıcı AFS).
- Keşfedilebilirlik: "Tümü" uygulamalar, kategoriler, sağ tık menüleri.
- Dosya deneyimi: uzantı ilişkilendirme, kopyala/taşı, sürükle-bırak, geri al, arama.
- Hızlı Ayarlar + OSD + bildirim merkezi.
- Pencere yönetimi: snapping reflow, Alt+Tab önizleme, boyut hatırlama.
- Pano ve metin düzenleme kısayolları (Ctrl+C/V/X/A, geri al).
- Sistem özelliklerini arayüze taşıma (NTP, yazdırma, dmesg, sürücüler).
- Erişilebilirlik: yazı ölçeği, yüksek kontrast, odak halkası, büyük simge.
- İlk kullanım: hoş geldin turu, yardım paneli, boş durum ekranları.
- Sürücü çalışması: Atheros ath9k (AR928x) uçtan uca (EEPROM/reset/halka/kanal/tarama/
  auth-assoc/WPA2 el sıkışma/CCMP); Intel AX201 firmware + tarama-bağlantı iskeleti.

## 0.4 ve öncesi — çekirdek işlevler

Önyükleyici (MBR/El Torito), uzun mod + sayfalama, modüler imaj biçimi, temel sürücüler
(PCI, VESA, blok aygıtları, klavye-fare), AFS, LVGL tabanlı kabuk, ASI arayüzü, ses,
ağ yığını ve kurulum akışının çekirdeği.
