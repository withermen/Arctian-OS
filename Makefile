# Arctian - moduler isletim sistemi build

# ONEMLI: varsayilan hedefi AÇIKÇA sabitle.
# Asagidaki `-include $(find ... -name '*.d')` satiri `all:` hedefinden ÖNCE
# duruyor; GNU Make 4.x bu durumda .d dosyasindaki ilk hedefi (orn.
# build/obj-.../apps/asistan.o) varsayilan hedef sayiyor ve `make` / `make -j4`
# gibi hedefsiz çagrilar HICBIR SEY DERLEMEDEN "is up to date" deyip RC=0
# donuyordu -> build.bat "hazir" diyor, ISO/imaj YENILENMIYORDU.
.DEFAULT_GOAL := all

NASM    ?= nasm
CC      ?= gcc
LD      ?= ld
AR      ?= ar
OBJCOPY ?= objcopy
QEMU    ?= qemu-system-x86_64
OUT_DIR ?= build

EXTRA_CFLAGS ?=

DEBUG ?= 0
ifeq ($(DEBUG),1)
override EXTRA_CFLAGS += -DARCTIAN_DEBUG_BOOT -DARCTIAN_AUTOUSER
endif
ifeq ($(NET_TEST),1)
override EXTRA_CFLAGS += -DARCTIAN_NET_SELFTEST   # acilista DNS/TCP/TLS sinari
endif

T06_TEST ?= 0
ifeq ($(T06_TEST),1)
override EXTRA_CFLAGS += -DARCTIAN_06_TEST
endif

T07_TEST ?= 0
ifeq ($(T07_TEST),1)
override EXTRA_CFLAGS += -DARCTIAN_07_TEST
endif

DS_TEST ?= 0
ifeq ($(DS_TEST),1)
override EXTRA_CFLAGS += -DARCTIAN_DS_TEST
endif

# 0.9.1: B1 ring 3 izolasyon selftesti. Normal acilista KAPALI: masaustu
# oncesi ring 3 gecisi zamanlayici gorev tablosunda bozulmaya yol acabiliyor.
# Kanit icin: make pack WFL_SELFTEST=1  (tests/isolation/run.sh bunu kullanir)
WFL_SELFTEST ?= 0
ifeq ($(WFL_SELFTEST),1)
override EXTRA_CFLAGS += -DARCTIAN_WLF_SELFTEST
endif

# 1.0: cekirdek oz-testleri (sched/proc/caps/afs/lab). Uretim acilisinda
# kosmazlar: ~1.5 sn maliyet + zamanlayici durumuna dokunma riski.
# Kanit icin: make pack SELFTEST=1  (tests/* betikleri).
SELFTEST ?= 0
ifeq ($(SELFTEST),1)
override EXTRA_CFLAGS += -DARCTIAN_KERNEL_SELFTESTS
endif

VERSION_STR := $(shell python3 -c "import json;print(json.load(open('version.json'))['version'])" 2>/dev/null)
ifeq ($(strip $(VERSION_STR)),)
VERSION_STR := 0.0
endif
# ONEMLI: komut satirindan `make EXTRA_CFLAGS=...` verildiginde GNU make,
# Makefile icindeki `EXTRA_CFLAGS += ...` satirlarini YOK SAYAR. Bu yuzden
# surum bayragi ayri bir degiskende tutulur; aksi halde surum hep "0.0"
# (version.h yedegi) olarak gomuluyordu.
VERSION_CFLAGS := -DARCTIAN_VERSION_STR='"$(VERSION_STR)"'

# Derleme bayraklari degisince TUM nesneler gecersiz olur: DEBUG, T06_TEST,
# AUTOUSER gibi -D'ler farkli kod uretir. Onceden bayrak degisimi mevcut .o'lari
# yeniden derlemiyor, karisik nesnelerden (or. testler devre disi) imaj
# uretiliyordu.
#
# Cozum: nesneler bayrak kumesine ozel dizinde tutulur (build/obj-<hash>).
# Onceki surumde .flags degisince butun .o'lar siliniyordu; 9p dosya sisteminde
# (WSL -> Windows) yuzlerce dosyayi silmek make'i kilitliyordu. Artik her bayrak
# kumesi kendi dizinini kullanir; gecis aninda silme islemi yoktur.
FLAGS_HASH := $(shell printf '%s' '$(EXTRA_CFLAGS) $(VERSION_CFLAGS)' | md5sum | cut -c1-8)
BUILD = $(OUT_DIR)/obj-$(FLAGS_HASH)
IMG_DIR = $(OUT_DIR)

# -MMD -MP: header bagimlilik izleme — .h degisince ilgili .o otomatik yeniden
# derlenir (yoksa eski nesneler yeni struct tanimiyla ABI uyumsuz kalir).
COMMON = -std=gnu11 -m64 -ffreestanding -nostdlib -nostartfiles -nodefaultlibs \
         -Wall -Wextra -O2 -fno-pic -fno-asynchronous-unwind-tables \
         -mno-red-zone -fno-stack-protector -DNDEBUG -MMD -MP \
         $(VERSION_CFLAGS) $(EXTRA_CFLAGS)

CORE_INCLUDES = -Iinclude/arctian -Imain_kernel -Ikernel_plus/drivers -Ikernel_plus/net \
                -Ikernel_plus/tls -Ikernel_plus/posix -Ikernel_plus/system \
                -Iinstall -Ilib -Ilib/core -Ilib/drivers -Ilib/storage -Ilib/fs \
                -Ilib/crypto -Ilib/wolf -Ithird_party -Ithird_party/mbedtls/include

DESKTOP_INCLUDES = $(CORE_INCLUDES) -Ilib/gfx -Idesktop -Idesktop/port -Idesktop/theme \
                   -Ithird_party/lvgl -DLV_CONF_INCLUDE_SIMPLE


# Uretilen .d (bagimlilik) dosyalarini dahil et — hic yoksa bos birakir.
# ONEMLI: yalnizca bu bayrak kumesinin nesne dizini (BUILD) taranir.
# `find build` kullanildiginda SDK emulatorunun (build/emu) kendi dizinine
# GORE yazilmis .d dosyalari da iceri aliniyor ve make
# "No rule to make target ../../desktop/port/lv_port.c" hatasiyla duruyordu.
ifneq ($(and $(MAKECMDGOALS),$(if $(filter-out rpi4 rpi4-img qemu-rpi4 mobile,$(MAKECMDGOALS)),,1)),1)
-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
endif

LIB_SRCS = lib/core/util.c lib/core/console.c lib/core/printf.c lib/core/alloc.c \
           lib/core/sbio.c lib/core/klog.c lib/core/diag.c \
           lib/drivers/serial.c lib/drivers/atapi.c lib/drivers/mmio.c \
           lib/drivers/blk_ata.c lib/drivers/blk_ahci.c lib/drivers/blk_nvme.c \
           lib/drivers/netdev.c lib/drivers/ec.c \
           lib/storage/storage.c lib/storage/media.c lib/storage/blockdev.c \
           lib/fs/iso9660.c lib/fs/fs.c lib/fs/afs.c lib/fs/fat32.c

# main_kernel (.wlf yukleyicisini TASIMAZ): vmm_space/wlf_user yalniz
# kernel_plus'a baglanir. Bu dosyalar main_kernel'e girdiginde bss buyuyup
# INSTALL_BASE (0x200000) bolgesine tasiyordu ve install modulu acilirken
# eziliyordu (linker.ld'deki ASSERT da bunu yakalar).
MAIN_C   = $(filter-out main_kernel/wlf_user.c main_kernel/vmm_space.c,$(wildcard main_kernel/*.c)) $(LIB_SRCS)
MAIN_ASM = $(filter-out main_kernel/isr.asm,$(wildcard main_kernel/*.asm))
ISR_STUB_OBJ = $(BUILD)/main_kernel/isr_stubs.o
RECOVER_OBJ  = $(BUILD)/lib/core/recover.o

INSTALL_C = install/installer.c $(LIB_SRCS)

KP_C = kernel_plus/init.c main_kernel/idt.c main_kernel/isr.c main_kernel/paging.c \
       main_kernel/syscall.c main_kernel/pic.c \
       main_kernel/loader.c main_kernel/vmm_space.c main_kernel/wlf_user.c \
       $(LIB_SRCS) lib/crypto/mbedtls_port.c \
       $(wildcard kernel_plus/drivers/*.c) \
       $(wildcard kernel_plus/net/*.c) \
       $(wildcard kernel_plus/tls/*.c) \
       $(wildcard kernel_plus/system/*.c) \
       $(wildcard kernel_plus/posix/*.c)

KP_ASM = $(sort $(wildcard kernel_plus/system/*.S) $(wildcard kernel_plus/posix/*.S) kernel_plus/drivers/iwl_fw.S)

# --- mbedTLS (TLS 1.3, Apache-2.0) ---
MBEDTLS_DIR  = third_party/mbedtls
MBEDTLS_SRCS = $(wildcard $(MBEDTLS_DIR)/library/*.c)
MBEDTLS_OBJS = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(BUILD)/mbedtls/%.o,$(MBEDTLS_SRCS))
MBEDTLS_LIB  = $(BUILD)/mbedtls/libmbedtls.a

DESKTOP_EXCLUDES := $(if $(filter 1,$(T06_TEST)),,desktop/t06test.c) \
                    $(if $(filter 1,$(T07_TEST)),,desktop/t07test.c) \
                    $(if $(filter 1,$(DS_TEST)),,desktop/selftest.c)
DESKTOP_C = $(filter-out $(DESKTOP_EXCLUDES),$(wildcard desktop/*.c)) \
            desktop/port/lv_port.c desktop/theme/adl_wolf.c \
            lib/core/crt.c lib/gfx/png.c lib/gfx/svg.c

ASSET_OBJS :=
define BIN2C_ASSET
ASSET_OBJS += $$(BUILD)/desktop/assets/$(2).o
$$(BUILD)/desktop/assets/$(2).c: $(1) tools/bin2c.py
	@mkdir -p $$(dir $$@)
	python3 tools/bin2c.py $(1) $$@ $(3)

$$(BUILD)/desktop/assets/$(2).o: $$(BUILD)/desktop/assets/$(2).c
	@mkdir -p $$(dir $$@)
	$$(CC) $$(COMMON) $$(DESKTOP_INCLUDES) -c -o $$@ $$<
endef

$(eval $(call BIN2C_ASSET,design/font/Inter.ttf,font_data,font_ttf))
$(eval $(call BIN2C_ASSET,design/font/ArimoBold.ttf,font_arimo,font_arimo))
$(eval $(call BIN2C_ASSET,design/font/Anton-Regular.ttf,font_anton,font_anton))
$(eval $(call BIN2C_ASSET,design/font/AbrilFatface-Regular.ttf,font_abril,font_abril))
$(eval $(call BIN2C_ASSET,design/font/DejaVuSerif-Bold.ttf,font_serif,font_serif))
# IBM Plex Sans (SIL OFL) - dock yazi tipi
$(eval $(call BIN2C_ASSET,design/font/IBMPlexSans-Regular.ttf,font_plex,font_plex))
$(eval $(call BIN2C_ASSET,design/font/IBMPlexSans-SemiBold.ttf,font_plex_sb,font_plex_sb))
# Manrope (SIL OFL) - giris ekranlari (giris.md sartnamesi)
$(eval $(call BIN2C_ASSET,design/font/Manrope-Thin.ttf,font_manrope_thin,font_manrope_thin))
$(eval $(call BIN2C_ASSET,design/font/Manrope-SemiBold.ttf,font_manrope_sb,font_manrope_sb))
$(eval $(call BIN2C_ASSET,design/font/Manrope-Bold.ttf,font_manrope_bold,font_manrope_bold))
$(eval $(call BIN2C_ASSET,design/wallpaper/back.png,wallpaper_data,wallpaper_png))
$(eval $(call BIN2C_ASSET,design/logo/logo.png,logo_data,logo_png))

# Kullanici uygulamalari (desktop/apps/*)
APP_DIRS    = $(filter-out wolf_engine,$(notdir $(wildcard desktop/apps/*)))
APP_OBJS    = $(addprefix $(BUILD)/apps/,$(addsuffix .o,$(APP_DIRS)))
APPS_REG_C  = $(BUILD)/desktop/apps_registry.c
APPS_REG_OBJ = $(BUILD)/desktop/apps_registry.o
# Sadece ihtiyacimiz olan LVGL kaynaklari (yazilim render + cekirdek + temel widget'lar).
# Platform/OS/GPU/arka uc ve harici lib bagimliliklari haric tutulur.
LVGL_C = $(shell find third_party/lvgl/src -name '*.c' \
           ! -path '*/osal/lv_linux.c' ! -path '*/osal/lv_pthread.c' \
           ! -path '*/osal/lv_windows.c' ! -path '*/osal/lv_sdl2.c' \
           ! -path '*/osal/lv_freertos.c' ! -path '*/osal/lv_rtthread.c' \
           ! -path '*/osal/lv_cmsis_rtos2.c' ! -path '*/osal/lv_mqx.c' \
           ! -path '*/drivers/*' \
           ! -path '*/draw/nanovg/*' ! -path '*/draw/vg_lite/*' \
           ! -path '*/draw/nema_gfx/*' ! -path '*/draw/opengles/*' \
           ! -path '*/draw/sdl/*' ! -path '*/draw/dma2d/*' \
           ! -path '*/draw/nxp/*' ! -path '*/draw/renesas/*' \
           ! -path '*/draw/eve/*' ! -path '*/draw/sifli/*' \
           ! -path '*/debugging/vg_lite_tvg/*' ! -path '*/debugging/profiler/*' \
           ! -path '*/debugging/sysmon/*' ! -path '*/debugging/test/*' \
           ! -path '*/debugging/monkey/*' \
           ! -path '*/libs/*' \
           ! -path '*/fs/lv_fs_stdio.c' ! -path '*/fs/lv_fs_posix.c' \
           ! -path '*/fs/lv_fs_win32.c' ! -path '*/fs/lv_fs_uefi.c' \
           ! -path '*/fs/lv_fs_frogfs.c' ! -path '*/fs/lv_fs_littlefs.c' \
           ! -path '*/fs/lv_fs_fatfs.c' \
           ! -path '*/font/freetype/*' )

MAIN_OBJS    = $(patsubst %.c,$(BUILD)/%.o,$(MAIN_C)) $(patsubst %.asm,$(BUILD)/%.o,$(MAIN_ASM)) $(ISR_STUB_OBJ) $(RECOVER_OBJ)
INSTALL_OBJS = $(patsubst %.c,$(BUILD)/%.o,$(INSTALL_C))
KP_OBJS      = $(patsubst %.c,$(BUILD)/%.o,$(KP_C)) $(patsubst %.S,$(BUILD)/%.o,$(KP_ASM)) $(BUILD)/main_kernel/ring3_user.o $(ISR_STUB_OBJ) $(RECOVER_OBJ)
DESKTOP_OBJS = $(patsubst %.c,$(BUILD)/%.o,$(DESKTOP_C)) $(patsubst %.c,$(BUILD)/%.o,$(LVGL_C)) $(ASSET_OBJS) $(APP_OBJS) $(APPS_REG_OBJ) $(RECOVER_OBJ)

.PHONY: all boot main_kernel install kernel_plus desktop pack qemu qemu-iso clean FORCE \
        efi verify-efi test-uefi test-isolation test-smp

all: pack

FORCE:


boot:        $(BUILD)/boot/stage1.bin $(BUILD)/boot/stage1_iso.bin $(BUILD)/boot/stage2.bin
main_kernel: $(BUILD)/main_kernel/main_kernel.bin
install:     $(BUILD)/install/install.bin
kernel_plus: $(BUILD)/kernel_plus/kernel_plus.bin
desktop:     $(BUILD)/desktop/desktop.bin

HAS_PE_LD := $(findstring i386pep,$(shell $(LD) -V 2>/dev/null))
PACK_EFI  := $(if $(HAS_PE_LD),efi,)

pack: boot main_kernel install kernel_plus desktop $(PACK_EFI)
	ARCTIAN_OBJ=$(BUILD) ARCTIAN_OUT_IMG=$(OUT_DIR)/arctian.img ARCTIAN_OUT_ISO=$(OUT_DIR)/arctian.iso ARCTIAN_UEFI_EFI=$(UEFI_EFI) python3 tools/arctianpack.py

debug:
	rm -f $(BUILD)/desktop/main.o $(BUILD)/desktop/lock.o $(BUILD)/install/installer.o $(BUILD)/kernel_plus/init.o
	$(MAKE) pack DEBUG=1
	cp -f $(OUT_DIR)/arctian.iso $(OUT_DIR)/arctian-debug.iso
	@echo "DEBUG ISO: $(OUT_DIR)/arctian-debug.iso (kurulum + hesap olusturma atlandi)"

$(BUILD)/boot/stage1.bin: boot/stage1.asm
	@mkdir -p $(dir $@)
	$(NASM) -f bin -o $@ $<

$(BUILD)/boot/stage1_iso.bin: boot/stage1_iso.asm
	@mkdir -p $(dir $@)
	$(NASM) -f bin -o $@ $<

$(BUILD)/boot/stage2.bin: boot/stage2.asm
	@mkdir -p $(dir $@)
	$(NASM) -f bin -o $@ $<

$(BUILD)/third_party/lvgl/src/draw/sw/%.o: third_party/lvgl/src/draw/sw/%.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) -O3 $(DESKTOP_INCLUDES) -c -o $@ $<

$(BUILD)/third_party/lvgl/%.o: third_party/lvgl/%.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) $(DESKTOP_INCLUDES) -c -o $@ $<

$(BUILD)/lib/gfx/png.o: lib/gfx/png.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) -O3 $(DESKTOP_INCLUDES) -c -o $@ $<

$(BUILD)/lib/gfx/svg.o: lib/gfx/svg.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) -O3 $(DESKTOP_INCLUDES) -c -o $@ $<

$(BUILD)/desktop/wallpaper.o: desktop/wallpaper.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) -O3 $(DESKTOP_INCLUDES) -c -o $@ $<

$(BUILD)/desktop/%.o: desktop/%.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) $(DESKTOP_INCLUDES) -c -o $@ $<

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) $(CORE_INCLUDES) -c -o $@ $<

$(BUILD)/%.o: %.asm
	@mkdir -p $(dir $@)
	$(NASM) -f elf64 -o $@ $<

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) -c -o $@ $<

$(BUILD)/kernel_plus/drivers/iwl_fw.o: third_party/firmware/iwlwifi-so-a0-hr-b0-86.ucode

$(BUILD)/kernel_plus/system/bootanim_art.o: design/bootanim/logo.argb design/bootanim/title.argb

$(ISR_STUB_OBJ): main_kernel/isr.asm
	@mkdir -p $(dir $@)
	$(NASM) -f elf64 -o $@ $<

LIBGCC = $(shell $(CC) -print-libgcc-file-name)

MBEDTLS_CFLAGS = $(filter-out -Wall -Wextra,$(COMMON)) -w -I$(MBEDTLS_DIR)/include

$(BUILD)/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c
	@mkdir -p $(dir $@)
	$(CC) $(MBEDTLS_CFLAGS) -c -o $@ $<

$(MBEDTLS_LIB): $(MBEDTLS_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^

# --- QuickJS kaldirildi (0.9.1) ---
# Tarayicinin JS motoru ayri yazilacak. desktop/apps/wolf_engine/main.c
# yalnizca ABI'yi koruyan bir yer tutucudur; harici kutuphane yok.

# 0.9.1: lexbor (Apache-2.0 HTML ayristirici) kaldirildi. Tek kullanicisi
# olan deneysel "lexbor" tarayici uygulamasi silindi; yerlesik Tarayici
# kendi HTML/CSS ayristiricisini kullanir. Kutuphane linklenmiyor.

$(APPS_REG_C): $(wildcard desktop/apps/*/app.json) $(wildcard desktop/apps/*/icon.*) tools/gen_apps.py
	@mkdir -p $(dir $@)
	ARCTIAN_OBJ=$(BUILD) python3 tools/gen_apps.py

$(APPS_REG_OBJ): $(APPS_REG_C)
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) $(DESKTOP_INCLUDES) -c -o $@ $<

# C ile yazilmis uygulama
$(BUILD)/apps/%.o: desktop/apps/%/main.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) $(DESKTOP_INCLUDES) -Dapp_entry=app_$*_entry -c -o $@ $<

# Zig ile yazilmis uygulama (freestanding x86_64). app_entry sembolu
# objcopy ile app_<isim>_entry olarak yeniden adlandirilir; boylece C
# uygulamalariyla tamamen ayni sekilde desktop'a linklenir.
$(BUILD)/apps/%.o: desktop/apps/%/main.zig
	@mkdir -p $(dir $@)
	$(ZIG) build-obj $< -target x86_64-freestanding -O ReleaseSmall -femit-bin=$@
	$(OBJCOPY) --redefine-sym app_entry=app_$*_entry $@

# Rust ile yazilmis uygulama (no_std, x86_64-unknown-none). Ayni sekilde
# app_entry sembolu app_<isim>_entry yapilir. Eksik core sembolleri icin
# tools/rust_compile_stub.sh kucuk stub'lar ekler.
$(BUILD)/apps/%.o: desktop/apps/%/main.rs
	@mkdir -p $(dir $@)
	bash tools/rust_compile_stub.sh $< $@
	$(OBJCOPY) --redefine-sym app_entry=app_$*_entry $@

$(BUILD)/main_kernel/main_kernel.elf: $(MAIN_OBJS) main_kernel/linker.ld
	$(LD) -m elf_x86_64 -nostdlib -T main_kernel/linker.ld -o $@ $(MAIN_OBJS)
$(BUILD)/main_kernel/main_kernel.bin: $(BUILD)/main_kernel/main_kernel.elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/install/install.elf: $(INSTALL_OBJS)
	$(LD) -m elf_x86_64 -nostdlib -T install/linker.ld -o $@ $^
$(BUILD)/install/install.bin: $(BUILD)/install/install.elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/kernel_plus/kernel_plus.elf: $(KP_OBJS) $(MBEDTLS_LIB)
	$(LD) -m elf_x86_64 -nostdlib -T kernel_plus/linker.ld -o $@ $^ $(LIBGCC)
$(BUILD)/kernel_plus/kernel_plus.bin: $(BUILD)/kernel_plus/kernel_plus.elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/desktop/desktop.elf: $(DESKTOP_OBJS)
	$(LD) -m elf_x86_64 -nostdlib --wrap=lv_obj_send_event -T desktop/linker.ld -o $@ $^ $(LIBGCC)
$(BUILD)/desktop/desktop.bin: $(BUILD)/desktop/desktop.elf
	$(OBJCOPY) -O binary $< $@

qemu: pack
	$(QEMU) -drive file=$(OUT_DIR)/arctian.img,format=raw -m 512M -vga std -serial stdio -no-reboot

qemu-iso: pack
	$(QEMU) -cdrom $(OUT_DIR)/arctian.iso -boot d -m 512M -vga std -serial stdio -no-reboot

# --- UEFI onyukleyici (0.9, S1) -------------------------------------------
# boot/uefi/*.c + *.asm -> PE/COFF. UEFI firmware'i Microsoft x64 ABI'sini
# kullanir; bu yuzden -mabi=ms zorunlu. -fshort-wchar: CHAR16 = 16 bit.
UEFI_DIR   = boot/uefi
UEFI_SRCS  = $(wildcard $(UEFI_DIR)/*.c)
UEFI_ASMS  = $(wildcard $(UEFI_DIR)/*.asm)
UEFI_OBJS  = $(patsubst $(UEFI_DIR)/%.c,$(BUILD)/uefi/%.o,$(UEFI_SRCS)) \
             $(patsubst $(UEFI_DIR)/%.asm,$(BUILD)/uefi/%.o,$(UEFI_ASMS))
UEFI_EFI   = $(OUT_DIR)/uefi/BOOTX64.EFI
UEFI_CFLAGS = $(COMMON) -mabi=ms -fshort-wchar -I$(UEFI_DIR) -Iinclude/arctian
MOK_KEY    ?= certs/arctian_mok.key
MOK_CERT   ?= certs/arctian_mok.crt
MOK_DER    ?= certs/arctian_mok.der

$(BUILD)/uefi/%.o: $(UEFI_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(UEFI_CFLAGS) -c -o $@ $<

$(BUILD)/uefi/%.o: $(UEFI_DIR)/%.asm
	@mkdir -p $(dir $@)
	$(NASM) -f win64 -o $@ $<

efi: $(UEFI_EFI)

verify-efi: $(UEFI_EFI)
	python3 tools/pe_sign.py --verify --in $(UEFI_EFI) --cert $(MOK_CERT)

$(UEFI_EFI): $(UEFI_OBJS) $(UEFI_DIR)/linker.ld tools/pe_sign.py
	@if [ -z "$(strip $(UEFI_OBJS))" ]; then \
	    echo "HATA: $(UEFI_DIR)/*.c bulunamadi (S1 hatti henuz dosya eklemedi)"; \
	    exit 1; \
	fi
	@mkdir -p $(dir $@)
	$(LD) -m i386pep -nostdlib --image-base=0x400000 --subsystem 10 \
	    -T $(UEFI_DIR)/linker.ld -o $@ $(UEFI_OBJS)
	@if [ -f "$(MOK_KEY)" ] && [ -f "$(MOK_CERT)" ]; then \
	    python3 tools/pe_sign.py --in $@ --out $@ --key "$(MOK_KEY)" --cert "$(MOK_CERT)"; \
	elif [ "$(ARCTIAN_REQUIRE_EFI_SIGN)" = "1" ]; then \
	    echo "HATA: UEFI imzalama anahtari bulunamadi ($(MOK_KEY) / $(MOK_CERT))"; \
	    exit 1; \
	else \
	    echo "UYARI: $(MOK_KEY) veya $(MOK_CERT) bulunamadi; $@ imzasiz birakildi"; \
	fi

# --- AP trampoline (S6, SMP) ----------------------------------------------
# 16-bit gercek mod blob'u; apboot.c icine .incbin ile gomulur. Yol sabit
# (build/obj-<hash> degil) cunku .incbin derleme aninda okunur.
AP_TRAMP_BIN = $(OUT_DIR)/ap_trampoline.bin

$(AP_TRAMP_BIN): kernel_plus/system/ap_trampoline.asm
	@mkdir -p $(dir $@)
	$(NASM) -f bin -o $@ $<

$(BUILD)/kernel_plus/system/apboot.o: $(AP_TRAMP_BIN) kernel_plus/system/apboot.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON) $(CORE_INCLUDES) -c -o $@ kernel_plus/system/apboot.c

# --- test hedefleri -------------------------------------------------------
# Her hat kendi betigini yazar; Makefile yalnizca cagirir. Boylece test
# betikleri cakismaz ve Makefile ortak dosyasi kilitlenmez.
test-uefi: efi
	@test -f tests/uefi/run.sh || { echo "HATA: tests/uefi/run.sh yok (S1)"; exit 1; }
	sh tests/uefi/run.sh

test-isolation:
	@test -f tests/isolation/run.sh || { echo "HATA: tests/isolation/run.sh yok (S5)"; exit 1; }
	bash tests/isolation/run.sh

test-smp:
	@test -f tests/smp/run.sh || { echo "HATA: tests/smp/run.sh yok (S6)"; exit 1; }
	sh tests/smp/run.sh

clean:
	rm -rf $(OUT_DIR)

# --- Raspberry Pi 4 (BCM2711 AArch64) --------------------------------------
AARCH64_CC      ?= aarch64-linux-gnu-gcc
AARCH64_LD      ?= aarch64-linux-gnu-ld
AARCH64_AR      ?= aarch64-linux-gnu-ar
AARCH64_OBJCOPY ?= aarch64-linux-gnu-objcopy
AARCH64_LIBGCC   = $(shell $(AARCH64_CC) -print-libgcc-file-name)

RPI4_DIR        = arch/aarch64
RPI4_BUILD      = $(OUT_DIR)/rpi4
RPI4_OBJ_DIR    = $(RPI4_BUILD)/obj
RPI4_ELF        = $(RPI4_BUILD)/kernel8.elf
RPI4_KERNEL     = $(RPI4_BUILD)/kernel8.img
RPI4_IMG        = $(OUT_DIR)/arctian-$(VERSION_STR)-rpi4.img

# Katman 2: FPU/NEON enabled (no -mgeneral-regs-only) so LVGL/tiny_ttf/svg/png floats work
RPI4_BASE_CFLAGS = -std=gnu11 -ffreestanding -nostdlib -nostartfiles -nodefaultlibs \
                   -fno-pic -fno-asynchronous-unwind-tables -fno-stack-protector \
                   -DNDEBUG -MMD -MP $(VERSION_CFLAGS) $(EXTRA_CFLAGS)
RPI4_CFLAGS      = $(RPI4_BASE_CFLAGS) -Wall -Wextra -Werror -O2 \
                   -I$(RPI4_DIR) -Iinclude/arctian -Ilib/core \
                   -Ikernel_plus/net -Ikernel_plus/tls -Ikernel_plus/drivers \
                   -Ikernel_plus/system -Ilib/drivers -Ilib/fs
RPI4_DSK_CFLAGS  = $(RPI4_BASE_CFLAGS) -Wall -Wextra -O2 $(DESKTOP_INCLUDES)

RPI4_C_SRCS     = $(sort $(wildcard $(RPI4_DIR)/*.c))
RPI4_S_SRCS     = $(sort $(wildcard $(RPI4_DIR)/*.S))
RPI4_DIAG_WLF   = $(wildcard $(OUT_DIR)/wlf/rpi_diag-aarch64.wlf)
RPI4_APP_WLF_IDS = terminal dosya metin sistem foto takvim hesap medya gl_cube
RPI4_MUSL_SO    = $(wildcard /tmp/arm64_musl/lib/ld-musl-aarch64.so.1)
RPI4_HELLO_DYN  = $(wildcard /tmp/hello_dyn_arm64.elf)
RPI4_ARCH_OBJS  = $(patsubst $(RPI4_DIR)/%.c,$(RPI4_OBJ_DIR)/arch/%.o,$(RPI4_C_SRCS)) \
                  $(patsubst $(RPI4_DIR)/%.S,$(RPI4_OBJ_DIR)/arch/%.o,$(RPI4_S_SRCS)) \
                  $(RPI4_OBJ_DIR)/arch/rpi_diag_wlf_blob.o \
                  $(RPI4_OBJ_DIR)/arch/el0_musl_blobs.o

RPI4_ASSET_OBJS :=
define RPI4_BIN2C_ASSET
RPI4_ASSET_OBJS += $$(RPI4_OBJ_DIR)/desktop/assets/$(2).o
$$(RPI4_OBJ_DIR)/desktop/assets/$(2).c: $(1) tools/bin2c.py
	@mkdir -p $$(dir $$@)
	python3 tools/bin2c.py $(1) $$@ $(3)

$$(RPI4_OBJ_DIR)/desktop/assets/$(2).o: $$(RPI4_OBJ_DIR)/desktop/assets/$(2).c
	@mkdir -p $$(dir $$@)
	$$(AARCH64_CC) $$(RPI4_DSK_CFLAGS) -c -o $$@ $$<
endef

$(eval $(call RPI4_BIN2C_ASSET,design/font/Inter.ttf,font_data,font_ttf))
$(eval $(call RPI4_BIN2C_ASSET,design/font/ArimoBold.ttf,font_arimo,font_arimo))
$(eval $(call RPI4_BIN2C_ASSET,design/font/Anton-Regular.ttf,font_anton,font_anton))
$(eval $(call RPI4_BIN2C_ASSET,design/font/AbrilFatface-Regular.ttf,font_abril,font_abril))
$(eval $(call RPI4_BIN2C_ASSET,design/font/DejaVuSerif-Bold.ttf,font_serif,font_serif))
$(eval $(call RPI4_BIN2C_ASSET,design/font/IBMPlexSans-Regular.ttf,font_plex,font_plex))
$(eval $(call RPI4_BIN2C_ASSET,design/font/IBMPlexSans-SemiBold.ttf,font_plex_sb,font_plex_sb))
$(eval $(call RPI4_BIN2C_ASSET,design/font/Manrope-Thin.ttf,font_manrope_thin,font_manrope_thin))
$(eval $(call RPI4_BIN2C_ASSET,design/font/Manrope-SemiBold.ttf,font_manrope_sb,font_manrope_sb))
$(eval $(call RPI4_BIN2C_ASSET,design/font/Manrope-Bold.ttf,font_manrope_bold,font_manrope_bold))
$(eval $(call RPI4_BIN2C_ASSET,design/wallpaper/back.png,wallpaper_data,wallpaper_png))
$(eval $(call RPI4_BIN2C_ASSET,design/logo/logo.png,logo_data,logo_png))

RPI4_APP_OBJS     = $(addprefix $(RPI4_OBJ_DIR)/apps/,$(addsuffix .o,$(APP_DIRS)))
RPI4_APPS_REG_C   = $(RPI4_OBJ_DIR)/desktop/apps_registry.c
RPI4_APPS_REG_OBJ = $(RPI4_OBJ_DIR)/desktop/apps_registry.o

RPI4_DSK_SRCS   = $(sort $(DESKTOP_C) desktop/mobile_shell.c)
RPI4_DSK_OBJS   = $(patsubst %.c,$(RPI4_OBJ_DIR)/%.o,$(RPI4_DSK_SRCS)) \
                  $(patsubst %.c,$(RPI4_OBJ_DIR)/%.o,$(LVGL_C)) \
                  $(RPI4_ASSET_OBJS) $(RPI4_APP_OBJS) $(RPI4_APPS_REG_OBJ)

RPI4_NET_C      = $(wildcard kernel_plus/net/*.c) \
                  $(wildcard kernel_plus/tls/*.c) \
                  kernel_plus/drivers/net.c \
                  lib/drivers/netdev.c \
                  lib/crypto/mbedtls_port.c
RPI4_NET_OBJS   = $(patsubst %.c,$(RPI4_OBJ_DIR)/%.o,$(RPI4_NET_C))

RPI4_MBEDTLS_OBJS   = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(RPI4_OBJ_DIR)/mbedtls/%.o,$(MBEDTLS_SRCS))
RPI4_MBEDTLS_LIB    = $(RPI4_OBJ_DIR)/mbedtls/libmbedtls.a
RPI4_MBEDTLS_CFLAGS = $(filter-out -Wall -Wextra,$(RPI4_BASE_CFLAGS)) -O2 -w -I$(MBEDTLS_DIR)/include

RPI4_OBJS       = $(RPI4_ARCH_OBJS) $(RPI4_DSK_OBJS) $(RPI4_NET_OBJS)

ifneq ($(filter rpi4 rpi4-img qemu-rpi4,$(MAKECMDGOALS)),)
-include $(shell find $(RPI4_OBJ_DIR)/arch $(RPI4_OBJ_DIR)/kernel_plus $(RPI4_OBJ_DIR)/lib $(RPI4_OBJ_DIR)/mbedtls -name '*.d' 2>/dev/null)
endif

.PHONY: rpi4 rpi4-img qemu-rpi4

$(RPI4_OBJ_DIR)/arch/rpi_diag_wlf_blob.c: $(RPI4_DIAG_WLF) tools/bin2c.py
	@mkdir -p $(dir $@)
	@if [ -n "$(RPI4_DIAG_WLF)" ]; then \
	    python3 tools/bin2c.py $(RPI4_DIAG_WLF) $@ g_rpi_diag_wlf; \
	else \
	    printf 'const unsigned char g_rpi_diag_wlf[] = {0};\nconst unsigned int g_rpi_diag_wlf_len = 0;\n' > $@; \
	fi

$(RPI4_OBJ_DIR)/arch/rpi_diag_wlf_blob.o: $(RPI4_OBJ_DIR)/arch/rpi_diag_wlf_blob.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_CFLAGS) -c -o $@ $<

define RPI4_WLF_BLOB
RPI4_WLF_SRC_$(1) := $$(wildcard $$(OUT_DIR)/wlf/$(1)-aarch64.wlf)
RPI4_ARCH_OBJS += $$(RPI4_OBJ_DIR)/arch/wlf_$(1)_blob.o

$$(RPI4_OBJ_DIR)/arch/wlf_$(1)_blob.c: $$(RPI4_WLF_SRC_$(1)) tools/bin2c.py
	@mkdir -p $$(dir $$@)
	@if [ -n "$$(RPI4_WLF_SRC_$(1))" ]; then \
	    python3 tools/bin2c.py $$(RPI4_WLF_SRC_$(1)) $$@ g_wlf_$(1); \
	else \
	    printf 'const unsigned char g_wlf_$(1)[] = {0};\nconst unsigned int g_wlf_$(1)_len = 0;\n' > $$@; \
	fi

$$(RPI4_OBJ_DIR)/arch/wlf_$(1)_blob.o: $$(RPI4_OBJ_DIR)/arch/wlf_$(1)_blob.c
	@mkdir -p $$(dir $$@)
	$$(AARCH64_CC) $$(RPI4_CFLAGS) -c -o $$@ $$<
endef

$(foreach id,$(RPI4_APP_WLF_IDS),$(eval $(call RPI4_WLF_BLOB,$(id))))

$(RPI4_OBJ_DIR)/arch/el0_musl_blobs.c: $(RPI4_MUSL_SO) $(RPI4_HELLO_DYN) tools/bin2c.py
	@mkdir -p $(dir $@)
	@if [ -n "$(RPI4_MUSL_SO)" ] && [ -n "$(RPI4_HELLO_DYN)" ]; then \
	    python3 tools/bin2c.py $(RPI4_MUSL_SO) $@.so.tmp g_el0_ld_musl && \
	    python3 tools/bin2c.py $(RPI4_HELLO_DYN) $@.dyn.tmp g_el0_hello_dyn && \
	    cat $@.so.tmp $@.dyn.tmp > $@ && \
	    rm -f $@.so.tmp $@.dyn.tmp; \
	else \
	    printf 'const unsigned char g_el0_ld_musl[] = {0};\nconst unsigned int g_el0_ld_musl_len = 0;\nconst unsigned char g_el0_hello_dyn[] = {0};\nconst unsigned int g_el0_hello_dyn_len = 0;\n' > $@; \
	fi

$(RPI4_OBJ_DIR)/arch/el0_musl_blobs.o: $(RPI4_OBJ_DIR)/arch/el0_musl_blobs.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_CFLAGS) -c -o $@ $<

$(RPI4_OBJ_DIR)/arch/%.o: $(RPI4_DIR)/%.c $(RPI4_DIR)/arch.h $(RPI4_DIR)/fdt.h $(RPI4_DIR)/font8x16.h
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_CFLAGS) -c -o $@ $<

$(RPI4_OBJ_DIR)/arch/%.o: $(RPI4_DIR)/%.S
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_CFLAGS) -c -o $@ $<

$(RPI4_OBJ_DIR)/third_party/lvgl/src/draw/sw/%.o: third_party/lvgl/src/draw/sw/%.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_DSK_CFLAGS) -O3 -c -o $@ $<

$(RPI4_OBJ_DIR)/third_party/lvgl/%.o: third_party/lvgl/%.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_DSK_CFLAGS) -c -o $@ $<

$(RPI4_OBJ_DIR)/lib/gfx/png.o: lib/gfx/png.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_DSK_CFLAGS) -O3 -c -o $@ $<

$(RPI4_OBJ_DIR)/lib/gfx/svg.o: lib/gfx/svg.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_DSK_CFLAGS) -O3 -c -o $@ $<

$(RPI4_OBJ_DIR)/desktop/wallpaper.o: desktop/wallpaper.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_DSK_CFLAGS) -O3 -c -o $@ $<

$(RPI4_OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_DSK_CFLAGS) -c -o $@ $<

$(RPI4_APPS_REG_C): $(wildcard desktop/apps/*/app.json) $(wildcard desktop/apps/*/icon.*) tools/gen_apps.py
	@mkdir -p $(dir $@)
	ARCTIAN_OBJ=$(RPI4_OBJ_DIR) python3 tools/gen_apps.py

$(RPI4_APPS_REG_OBJ): $(RPI4_APPS_REG_C)
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_DSK_CFLAGS) -c -o $@ $<

$(RPI4_OBJ_DIR)/apps/%.o: desktop/apps/%/main.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_DSK_CFLAGS) -Dapp_entry=app_$*_entry -c -o $@ $<

$(RPI4_OBJ_DIR)/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(RPI4_MBEDTLS_CFLAGS) -c -o $@ $<

$(RPI4_MBEDTLS_LIB): $(RPI4_MBEDTLS_OBJS)
	@mkdir -p $(dir $@)
	$(AARCH64_AR) rcs $@ $^

$(RPI4_ELF): $(RPI4_OBJS) $(RPI4_MBEDTLS_LIB) $(RPI4_DIR)/linker.ld
	@mkdir -p $(dir $@)
	$(AARCH64_LD) -nostdlib --no-warn-rwx-segments --wrap=lv_obj_send_event -T $(RPI4_DIR)/linker.ld -o $@ $(RPI4_OBJS) $(RPI4_MBEDTLS_LIB) $(AARCH64_LIBGCC)

$(RPI4_KERNEL): $(RPI4_ELF)
	$(AARCH64_OBJCOPY) -O binary $< $@

rpi4: $(RPI4_KERNEL)

$(RPI4_IMG): $(RPI4_KERNEL) boot/rpi4/config.txt tools/mk_rpi4_img.py \
             boot/rpi4/firmware/start4.elf boot/rpi4/firmware/fixup4.dat \
             boot/rpi4/firmware/bcm2711-rpi-4-b.dtb \
             $(wildcard boot/rpi4/firmware/brcm/*) \
             $(wildcard $(OUT_DIR)/wlf/*-aarch64.wlf)
	python3 tools/mk_rpi4_img.py \
	    --kernel $(RPI4_KERNEL) \
	    --config boot/rpi4/config.txt \
	    --fw-dir boot/rpi4/firmware \
	    --apps-dir $(OUT_DIR)/wlf \
	    --out $@

rpi4-img: $(RPI4_IMG)

qemu-rpi4: $(RPI4_KERNEL)
	qemu-system-aarch64 -M raspi4b -kernel $(RPI4_KERNEL) -serial stdio

# --- Arctian Mobile (ARM64 bare-metal Android Image) -------------------------
MOBILE_BUILD          = $(OUT_DIR)/mobile
MOBILE_OBJ_DIR        = $(MOBILE_BUILD)/obj
MOBILE_ELF            = $(MOBILE_BUILD)/arctian-mobile.elf
MOBILE_IMAGE          = $(MOBILE_BUILD)/Image

MOBILE_BASE_CFLAGS    = $(RPI4_BASE_CFLAGS) -DARCTIAN_MOBILE_BUILD=1
MOBILE_CFLAGS         = $(MOBILE_BASE_CFLAGS) -Wall -Wextra -Werror -O2 \
                        -I$(RPI4_DIR) -Iinclude/arctian -Ilib/core \
                        -Ikernel_plus/net -Ikernel_plus/tls -Ikernel_plus/drivers \
                        -Ikernel_plus/system -Ilib/drivers -Ilib/fs
MOBILE_DSK_CFLAGS     = $(MOBILE_BASE_CFLAGS) -Wall -Wextra -O2 $(DESKTOP_INCLUDES)
MOBILE_MBEDTLS_CFLAGS = $(filter-out -Wall -Wextra,$(MOBILE_BASE_CFLAGS)) -O2 -w -I$(MBEDTLS_DIR)/include

MOBILE_ARCH_OBJS      = $(patsubst $(RPI4_DIR)/%.c,$(MOBILE_OBJ_DIR)/arch/%.o,$(RPI4_C_SRCS)) \
                        $(patsubst $(RPI4_DIR)/%.S,$(MOBILE_OBJ_DIR)/arch/%.o,$(RPI4_S_SRCS)) \
                        $(MOBILE_OBJ_DIR)/arch/rpi_diag_wlf_blob.o \
                        $(MOBILE_OBJ_DIR)/arch/el0_musl_blobs.o

MOBILE_ASSET_OBJS :=
define MOBILE_BIN2C_ASSET
MOBILE_ASSET_OBJS += $$(MOBILE_OBJ_DIR)/desktop/assets/$(2).o
$$(MOBILE_OBJ_DIR)/desktop/assets/$(2).c: $(1) tools/bin2c.py
	@mkdir -p $$(dir $$@)
	python3 tools/bin2c.py $(1) $$@ $(3)

$$(MOBILE_OBJ_DIR)/desktop/assets/$(2).o: $$(MOBILE_OBJ_DIR)/desktop/assets/$(2).c
	@mkdir -p $$(dir $$@)
	$$(AARCH64_CC) $$(MOBILE_DSK_CFLAGS) -c -o $$@ $$<
endef

$(eval $(call MOBILE_BIN2C_ASSET,design/font/Inter.ttf,font_data,font_ttf))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/ArimoBold.ttf,font_arimo,font_arimo))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/Anton-Regular.ttf,font_anton,font_anton))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/AbrilFatface-Regular.ttf,font_abril,font_abril))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/DejaVuSerif-Bold.ttf,font_serif,font_serif))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/IBMPlexSans-Regular.ttf,font_plex,font_plex))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/IBMPlexSans-SemiBold.ttf,font_plex_sb,font_plex_sb))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/Manrope-Thin.ttf,font_manrope_thin,font_manrope_thin))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/Manrope-SemiBold.ttf,font_manrope_sb,font_manrope_sb))
$(eval $(call MOBILE_BIN2C_ASSET,design/font/Manrope-Bold.ttf,font_manrope_bold,font_manrope_bold))
$(eval $(call MOBILE_BIN2C_ASSET,design/wallpaper/back.png,wallpaper_data,wallpaper_png))
$(eval $(call MOBILE_BIN2C_ASSET,design/logo/logo.png,logo_data,logo_png))

MOBILE_APP_OBJS     = $(addprefix $(MOBILE_OBJ_DIR)/apps/,$(addsuffix .o,$(APP_DIRS)))
MOBILE_APPS_REG_C   = $(MOBILE_OBJ_DIR)/desktop/apps_registry.c
MOBILE_APPS_REG_OBJ = $(MOBILE_OBJ_DIR)/desktop/apps_registry.o

MOBILE_DSK_SRCS     = $(sort $(DESKTOP_C) desktop/mobile_shell.c)
MOBILE_DSK_OBJS     = $(patsubst %.c,$(MOBILE_OBJ_DIR)/%.o,$(MOBILE_DSK_SRCS)) \
                      $(patsubst %.c,$(MOBILE_OBJ_DIR)/%.o,$(LVGL_C)) \
                      $(MOBILE_ASSET_OBJS) $(MOBILE_APP_OBJS) $(MOBILE_APPS_REG_OBJ)

MOBILE_NET_OBJS     = $(patsubst %.c,$(MOBILE_OBJ_DIR)/%.o,$(RPI4_NET_C))
MOBILE_MBEDTLS_OBJS = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(MOBILE_OBJ_DIR)/mbedtls/%.o,$(MBEDTLS_SRCS))
MOBILE_MBEDTLS_LIB  = $(MOBILE_OBJ_DIR)/mbedtls/libmbedtls.a

define MOBILE_WLF_BLOB
MOBILE_WLF_SRC_$(1) := $$(wildcard $$(OUT_DIR)/wlf/$(1)-aarch64.wlf)
MOBILE_ARCH_OBJS += $$(MOBILE_OBJ_DIR)/arch/wlf_$(1)_blob.o

$$(MOBILE_OBJ_DIR)/arch/wlf_$(1)_blob.c: $$(MOBILE_WLF_SRC_$(1)) tools/bin2c.py
	@mkdir -p $$(dir $$@)
	@if [ -n "$$(MOBILE_WLF_SRC_$(1))" ]; then \
	    python3 tools/bin2c.py $$(MOBILE_WLF_SRC_$(1)) $$@ g_wlf_$(1); \
	else \
	    printf 'const unsigned char g_wlf_$(1)[] = {0};\nconst unsigned int g_wlf_$(1)_len = 0;\n' > $$@; \
	fi

$$(MOBILE_OBJ_DIR)/arch/wlf_$(1)_blob.o: $$(MOBILE_OBJ_DIR)/arch/wlf_$(1)_blob.c
	@mkdir -p $$(dir $$@)
	$$(AARCH64_CC) $$(MOBILE_CFLAGS) -c -o $$@ $$<
endef

$(foreach id,$(RPI4_APP_WLF_IDS),$(eval $(call MOBILE_WLF_BLOB,$(id))))

MOBILE_OBJS = $(MOBILE_ARCH_OBJS) $(MOBILE_DSK_OBJS) $(MOBILE_NET_OBJS)

ifneq ($(filter mobile,$(MAKECMDGOALS)),)
-include $(shell find $(MOBILE_OBJ_DIR)/arch $(MOBILE_OBJ_DIR)/kernel_plus $(MOBILE_OBJ_DIR)/lib $(MOBILE_OBJ_DIR)/mbedtls -name '*.d' 2>/dev/null)
endif

.PHONY: mobile

$(MOBILE_OBJ_DIR)/arch/rpi_diag_wlf_blob.c: $(RPI4_DIAG_WLF) tools/bin2c.py
	@mkdir -p $(dir $@)
	@if [ -n "$(RPI4_DIAG_WLF)" ]; then \
	    python3 tools/bin2c.py $(RPI4_DIAG_WLF) $@ g_rpi_diag_wlf; \
	else \
	    printf 'const unsigned char g_rpi_diag_wlf[] = {0};\nconst unsigned int g_rpi_diag_wlf_len = 0;\n' > $@; \
	fi

$(MOBILE_OBJ_DIR)/arch/rpi_diag_wlf_blob.o: $(MOBILE_OBJ_DIR)/arch/rpi_diag_wlf_blob.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_CFLAGS) -c -o $@ $<

$(MOBILE_OBJ_DIR)/arch/el0_musl_blobs.c: $(RPI4_MUSL_SO) $(RPI4_HELLO_DYN) tools/bin2c.py
	@mkdir -p $(dir $@)
	@if [ -n "$(RPI4_MUSL_SO)" ] && [ -n "$(RPI4_HELLO_DYN)" ]; then \
	    python3 tools/bin2c.py $(RPI4_MUSL_SO) $@.so.tmp g_el0_ld_musl && \
	    python3 tools/bin2c.py $(RPI4_HELLO_DYN) $@.dyn.tmp g_el0_hello_dyn && \
	    cat $@.so.tmp $@.dyn.tmp > $@ && \
	    rm -f $@.so.tmp $@.dyn.tmp; \
	else \
	    printf 'const unsigned char g_el0_ld_musl[] = {0};\nconst unsigned int g_el0_ld_musl_len = 0;\nconst unsigned char g_el0_hello_dyn[] = {0};\nconst unsigned int g_el0_hello_dyn_len = 0;\n' > $@; \
	fi

$(MOBILE_OBJ_DIR)/arch/el0_musl_blobs.o: $(MOBILE_OBJ_DIR)/arch/el0_musl_blobs.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_CFLAGS) -c -o $@ $<

$(MOBILE_OBJ_DIR)/arch/%.o: $(RPI4_DIR)/%.c $(RPI4_DIR)/arch.h $(RPI4_DIR)/fdt.h $(RPI4_DIR)/font8x16.h
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_CFLAGS) -c -o $@ $<

$(MOBILE_OBJ_DIR)/arch/%.o: $(RPI4_DIR)/%.S
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_CFLAGS) -c -o $@ $<

$(MOBILE_OBJ_DIR)/third_party/lvgl/src/draw/sw/%.o: third_party/lvgl/src/draw/sw/%.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_DSK_CFLAGS) -O3 -c -o $@ $<

$(MOBILE_OBJ_DIR)/third_party/lvgl/%.o: third_party/lvgl/%.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_DSK_CFLAGS) -c -o $@ $<

$(MOBILE_OBJ_DIR)/lib/gfx/png.o: lib/gfx/png.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_DSK_CFLAGS) -O3 -c -o $@ $<

$(MOBILE_OBJ_DIR)/lib/gfx/svg.o: lib/gfx/svg.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_DSK_CFLAGS) -O3 -c -o $@ $<

$(MOBILE_OBJ_DIR)/desktop/wallpaper.o: desktop/wallpaper.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_DSK_CFLAGS) -O3 -c -o $@ $<

$(MOBILE_OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_DSK_CFLAGS) -c -o $@ $<

$(MOBILE_APPS_REG_C): $(wildcard desktop/apps/*/app.json) $(wildcard desktop/apps/*/icon.*) tools/gen_apps.py
	@mkdir -p $(dir $@)
	ARCTIAN_OBJ=$(MOBILE_OBJ_DIR) python3 tools/gen_apps.py

$(MOBILE_APPS_REG_OBJ): $(MOBILE_APPS_REG_C)
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_DSK_CFLAGS) -c -o $@ $<

$(MOBILE_OBJ_DIR)/apps/%.o: desktop/apps/%/main.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_DSK_CFLAGS) -Dapp_entry=app_$*_entry -c -o $@ $<

$(MOBILE_OBJ_DIR)/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(MOBILE_MBEDTLS_CFLAGS) -c -o $@ $<

$(MOBILE_MBEDTLS_LIB): $(MOBILE_MBEDTLS_OBJS)
	@mkdir -p $(dir $@)
	$(AARCH64_AR) rcs $@ $^

$(MOBILE_ELF): $(MOBILE_OBJS) $(MOBILE_MBEDTLS_LIB) $(RPI4_DIR)/linker.ld
	@mkdir -p $(dir $@)
	$(AARCH64_LD) -nostdlib --no-warn-rwx-segments --wrap=lv_obj_send_event -T $(RPI4_DIR)/linker.ld -o $@ $(MOBILE_OBJS) $(MOBILE_MBEDTLS_LIB) $(AARCH64_LIBGCC)

$(MOBILE_IMAGE): $(MOBILE_ELF)
	$(AARCH64_OBJCOPY) -O binary $< $@

mobile: $(MOBILE_IMAGE)
	@if [ -f tools/mobile/mk_mobile_bootimg.py ]; then \
	    ARCTIAN_MOBILE_BUILD_DIR=$(MOBILE_BUILD) python3 tools/mobile/mk_mobile_bootimg.py; \
	fi



