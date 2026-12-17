#ifndef ARCTIAN_AARCH64_ARCH_H
#define ARCTIAN_AARCH64_ARCH_H

#include <stdint.h>
#include <stddef.h>
#include "fdt.h"
#include "posix_gfx.h"

/* BCM2711 (Raspberry Pi 4 Model B Rev 1.4) Peripheral Map */
#define BCM2711_PERIPH_BASE   0xFE000000UL
#define BCM2711_GPIO_BASE     0xFE200000UL
#define BCM2711_UART0_BASE    0xFE201000UL  /* PL011 UART0 */
#define BCM2711_UART1_BASE    0xFE215040UL  /* Mini UART1 */
#define BCM2711_MBOX_BASE     0xFE00B880UL  /* VideoCore Property Mailbox */
#define BCM2711_PM_BASE       0xFE100000UL  /* Power Management / Watchdog */
#define BCM2711_PM_RSTC       (BCM2711_PM_BASE + 0x1CUL)
#define BCM2711_PM_WDOG       (BCM2711_PM_BASE + 0x24UL)
#define BCM2711_SDIO_BASE     0xFE300000UL  /* BCM43455 Wi-Fi SDIO */
#define BCM2711_EMMC2_BASE    0xFE340000UL  /* SDHCI / EMMC2 */

#define BCM2711_GICD_BASE     0xFF841000UL  /* GIC-400 Distributor */
#define BCM2711_GICC_BASE     0xFF842000UL  /* GIC-400 CPU Interface */

#define BCM2711_PCIE_RC_BASE  0xFD500000UL  /* PCIe RC (VL805 xHCI) */
#define BCM2711_GENET_BASE    0xFD580000UL  /* GENET v5 Ethernet */

/* Memory barriers & CPU hints */
static inline void dsb(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static inline void dmb(void) { __asm__ volatile("dmb sy" ::: "memory"); }
static inline void isb(void) { __asm__ volatile("isb" ::: "memory"); }
static inline void wfe(void) { __asm__ volatile("wfe" ::: "memory"); }
static inline void wfi(void) { __asm__ volatile("wfi" ::: "memory"); }
static inline void nop(void) { __asm__ volatile("nop"); }

/* MMIO helpers */
static inline uint32_t mmio_read32(uintptr_t addr) {
    uint32_t val = *(volatile uint32_t *)addr;
    dmb();
    return val;
}

static inline void mmio_write32(uintptr_t addr, uint32_t val) {
    dmb();
    *(volatile uint32_t *)addr = val;
}

static inline uint64_t mmio_read64(uintptr_t addr) {
    uint64_t val = *(volatile uint64_t *)addr;
    dmb();
    return val;
}

static inline void mmio_write64(uintptr_t addr, uint64_t val) {
    dmb();
    *(volatile uint64_t *)addr = val;
}

/* Clean & invalidate data cache lines by VA to PoC */
static inline void dcache_clean_inv(volatile const void *addr, size_t len) {
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    size_t line_size = (size_t)(4U << ((ctr >> 16) & 0xFU));
    if (line_size < 16U) {
        line_size = 64U;
    }
    uintptr_t start = (uintptr_t)addr & ~(uintptr_t)(line_size - 1U);
    uintptr_t end   = ((uintptr_t)addr + len + line_size - 1U) & ~(uintptr_t)(line_size - 1U);
    dsb();
    for (uintptr_t p = start; p < end; p += line_size) {
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    }
    dsb();
    isb();
}

/* Freestanding string & memory helpers */
static inline size_t kstrlen(const char *s) {
    size_t n = 0;
    while (s && s[n]) {
        n++;
    }
    return n;
}

static inline int kstrcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static inline int kstrncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == '\0') {
            return (int)(unsigned char)a[i] - (int)(unsigned char)b[i];
        }
    }
    return 0;
}

static inline void *kmemset(void *dst, int c, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) {
        p[i] = (uint8_t)c;
    }
    return dst;
}

static inline void *kmemcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) {
        d[i] = s[i];
    }
    return dst;
}

/* Subsystem APIs */
void uart_init(void);
void uart_putc(char c);
void uart_puts(const char *s);
int  uart_try_getc(char *out);
char uart_getc(void);
void uart_printf(const char *fmt, ...);

#define MBOX_CH_PROP 8U
extern volatile uint32_t mbox_buf[64];
int mbox_call(uint8_t ch);

typedef struct {
    uint32_t board_rev;
    uint32_t arm_mem_base;
    uint32_t arm_mem_size;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t depth;
    uint64_t fb_phys;
    uint32_t fb_size;
    uint8_t  edid_ok;
    uint8_t  edid_valid_hdr;
    char     edid_mfr[4];
    int      ready;
} rpi4_hdmi_info_t;

int  hdmi_init(void);
int  hdmi_init_mode(uint32_t width, uint32_t height);
void hdmi_clear(uint32_t color);
void hdmi_draw_header(void);
void hdmi_putc(char c);
void hdmi_puts(const char *s);
void hdmi_printf(const char *fmt, ...);
const rpi4_hdmi_info_t *hdmi_get_info(void);

/* Mobile simple-framebuffer display driver (arch/aarch64/mobile_fb.c) */
typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t bpp;
    uint64_t fb_phys;
    uint64_t fb_size;
    char     format[16];
    int      is_bgrx;
    int      ready;
} mobile_fb_info_t;

int  mobile_fb_init(void);
const mobile_fb_info_t *mobile_fb_info(void);
void mobile_fb_present(void);
void mobile_fb_present_rect(int x, int y, int w, int h);
void mobile_fb_clear(uint32_t color);
void mobile_fb_draw_header(void);
void mobile_fb_putc(char c);
void mobile_fb_puts(const char *s);
void mobile_fb_printf(const char *fmt, ...);

/* Mobile capacitive touch input abstraction (arch/aarch64/mobile_input.c) */
typedef struct {
    int32_t  x;
    int32_t  y;
    uint8_t  pressed;
    uint8_t  finger_id;
    uint16_t reserved;
    uint64_t timestamp_us;
} mobile_touch_event_t;

void mobile_touch_init(void);
int  mobile_touch_push(int32_t x, int32_t y, uint8_t pressed, uint8_t finger_id);
int  mobile_touch_poll(mobile_touch_event_t *out);
int  mobile_touch_pending(void);
void mobile_touch_clear(void);

/* Dual-output logger (UART + active display when ready) */
void rpi4_printf(const char *fmt, ...);

void gic_init(void);
void gic_enable_irq(uint32_t irq);
uint32_t gic_read_iar(void);
void gic_eoi(uint32_t iar);
uint32_t gic_get_iidr(void);
uint32_t gic_get_typer(void);
uint32_t gic_get_num_irqs(void);

void     timer_init(void);
uint64_t timer_freq(void);
uint64_t timer_ticks(void);
uint64_t timer_uptime_us(void);
uint64_t timer_uptime_ms(void);
void     udelay(uint64_t us);
void     msleep(uint32_t ms);

typedef struct {
    int      genet_ok;
    uint32_t genet_rev;
    uint32_t genet_mac_hi;
    uint32_t genet_mac_lo;
    int      pcie_ok;
    uint32_t pcie_id;
    uint32_t pcie_rev;
    uint32_t pcie_status;
    int      emmc2_ok;
    uint32_t emmc2_ver;
    uint32_t emmc2_present;
    uint32_t emmc2_caps0;
    int      sdio_ok;
    uint32_t sdio_ver;
    uint32_t sdio_present;
    uint32_t sdio_caps0;
} rpi4_hw_info_t;

void hw_probe_all(void);
const rpi4_hw_info_t *hw_probe_get_info(void);
int arch_safe_read32(uintptr_t addr, uint32_t *out);

/* BCM2711 PCIe RC + VL805 xHCI USB Mouse & Keyboard (arch/aarch64/xhci_rpi4.c) */
int  xhci_rpi4_init(void);
void xhci_rpi4_poll(void);

/* BCM2711 GENET v5 Gigabit Ethernet (arch/aarch64/genet_rpi4.c) */
int  genet_rpi4_init(void);
int  genet_rpi4_present(void);
int  genet_rpi4_link_up(void);
void genet_rpi4_get_mac(uint8_t mac_out[6]);
int  genet_rpi4_send(const void *data, uint32_t len);
int  genet_rpi4_recv(void *buf, uint32_t maxlen);

/* BCM2711 SDIO + BCM43455 2.4/5 GHz Wi-Fi (arch/aarch64/sdio_brcm_rpi4.c) */
#define BRCM_WIFI_BAND_2GHZ   0
#define BRCM_WIFI_BAND_5GHZ   1

#define BRCM_WIFI_STATE_OFF        0
#define BRCM_WIFI_STATE_CONNECTING 1
#define BRCM_WIFI_STATE_CONNECTED  2
#define BRCM_WIFI_STATE_FAILED     3

typedef struct {
    char     ssid[33];
    uint8_t  bssid[6];
    uint8_t  channel;
    uint8_t  band;      /* BRCM_WIFI_BAND_2GHZ / BRCM_WIFI_BAND_5GHZ */
    uint16_t freq_mhz;  /* 2412..2484 or 5180..5825 */
    int16_t  rssi;      /* dBm */
    uint8_t  secure;    /* 1 = WPA/WPA2/WPA3, 0 = Open */
} brcm_wifi_scan_result_t;

typedef struct {
    int      hw_present;
    int      fw_loaded;
    int      state;     /* BRCM_WIFI_STATE_* */
    uint16_t chip_id;   /* 0x4345 */
    uint16_t chip_rev;
    uint8_t  band;      /* BRCM_WIFI_BAND_2GHZ / BRCM_WIFI_BAND_5GHZ */
    uint8_t  channel;
    uint16_t freq_mhz;
    int16_t  rssi;
    uint8_t  mac[6];
    uint8_t  bssid[6];
    char     ssid[33];
} brcm_wifi_status_t;

int  brcm_wifi_init(void);
int  brcm_wifi_hw_present(void);
int  brcm_wifi_scan(brcm_wifi_scan_result_t *out, int max_results);
int  brcm_wifi_connect(const char *ssid, const char *pass);
int  brcm_wifi_disconnect(void);
int  brcm_wifi_status(brcm_wifi_status_t *out);
void brcm_wifi_get_mac(uint8_t mac_out[6]);
int  brcm_wifi_send(const void *data, uint32_t len);
int  brcm_wifi_recv(void *buf, uint32_t maxlen);
void brcm_wifi_set_fw_blobs(const void *fw_bin, uint32_t fw_len,
                            const void *nvram_txt, uint32_t nvram_len,
                            const void *clm_blob, uint32_t clm_len);

/* Clean data cache lines by VA to PoC (for DMA / VideoCore framebuffer) */
static inline void dcache_clean(volatile const void *addr, size_t len) {
    if (len == 0) {
        return;
    }
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    size_t line_size = (size_t)(4U << ((ctr >> 16) & 0xFU));
    if (line_size < 16U) {
        line_size = 64U;
    }
    uintptr_t start = (uintptr_t)addr & ~(uintptr_t)(line_size - 1U);
    uintptr_t end   = ((uintptr_t)addr + len + line_size - 1U) & ~(uintptr_t)(line_size - 1U);
    dsb();
    for (uintptr_t p = start; p < end; p += line_size) {
        __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory");
    }
    dsb();
}

/* MMU identity map (arch/aarch64/mmu.c) */
void  mmu_init(void);

/* Heap allocator (arch/aarch64/heap.c) */
void  heap_init(uintptr_t start, uintptr_t end);
void *kmalloc(size_t size);
void  kfree(void *ptr);
void *kcalloc(size_t nmemb, size_t size);
void *krealloc(void *ptr, size_t new_size);
void  heap_get_stats(size_t *total_out, size_t *used_out, size_t *free_out);

/* EL0 POSIX syscall ABI, ELF64 & .wlf loader (arch/aarch64/el0_posix.c) */
int      arm64_elf64_load_and_run(const void *elf_data, uint64_t elf_size, const char **argv, int argc);
int      arm64_wlf_run_bytes(const uint8_t *wlf_data, uint32_t wlf_size, const char *argv0);
int      arm64_wlf_run_bytes_argv(const uint8_t *wlf_data, uint32_t wlf_size, const char **argv, int argc);
int      arm64_wlf_run_path(const char *path);
int      arm64_wlf_run_path_argv(const char *path, const char **argv, int argc);
uint32_t arm64_el0_log_pos(void);
uint32_t arm64_el0_log_read_since(uint32_t start_pos, char *out, uint32_t cap);
int      el0_posix_selftest(void);

/* ASI backend & VFS helpers (arch/aarch64/asi_arm64.c + desktop/main.c) */
void    *asi_arm64_init(void);
int      arm64_vfs_ensure_dir(const char *path);
int      arm64_vfs_seed_file(const char *path, const void *data, uint32_t size);
int      arm64_vfs_stat(const char *path, uint32_t *size_out, int *is_dir_out);
int      arm64_vfs_open_file(const char *path, int flags, char *norm_out, size_t norm_cap);
int64_t  arm64_vfs_pread(const char *path, uint64_t offset, void *buf, size_t len);
int64_t  arm64_vfs_pwrite(const char *path, uint64_t offset, const void *buf, size_t len);
int      arm64_vfs_unlink(const char *path, int flags);
int      arm64_vfs_mkdir(const char *path);
int      arm64_vfs_truncate(const char *path, uint32_t new_size);
int      arm64_vfs_rename(const char *from, const char *to);
int      arm64_vfs_list_dir(const char *path, int idx, char *name_out, size_t name_cap, int *is_dir_out);
uint32_t arm64_vfs_read_path(const char *path, void *buf, uint32_t size);
void     arm64_input_inject_key(uint32_t cp);
void  arm64_input_inject_mouse(int x, int y, int buttons, int scroll);
void  arm64_input_set_mods(int ctrl, int shift, int alt, int win);
void  arm64_input_poll(void);
void  desktop_main(void *arg);

/* AArch64 EL0 posix_gfx Wayland/LVGL/HDMI bridge (arch/aarch64/el0_gfx_arm64.c) */
void     arm64_gfx_bridge_init(void);
void     arm64_gfx_register_desktop(
             void *(*on_open)(int win_id, const char *title, uint32_t w, uint32_t h),
             void  (*on_blit)(void *handle, int win_id, int32_t x, int32_t y, int32_t w, int32_t h),
             void  (*on_close)(void *handle));
void     arm64_gfx_register_set_flags(void (*on_set_flags)(void *handle, uint32_t flags));
int      arm64_gfx_copy_rect(int win_id, uint32_t *dst_argb, uint32_t dst_stride_px,
                             int32_t x, int32_t y, int32_t w, int32_t h);
void     arm64_gfx_push_event(int win_id, const arctian_gfx_event_t *ev);
void     arm64_gfx_drain(void);
int      arm64_gfx_resize_win(int win_id, uint32_t w, uint32_t h);
uint32_t arm64_gfx_clip_seq(void);
int      arm64_gfx_clip_get(char *out, uint32_t cap);
void     arm64_gfx_clip_set(const char *str, uint32_t len, uint32_t *seq_out);
int      arm64_gfx_has_active_windows(void);
int      arm64_gfx_is_pumping(void);
void     arm64_gfx_pump_compositor(int force_present);
int      arm64_gfx_win_create(const char *title, uint32_t w, uint32_t h, uint32_t flags);
int      arm64_gfx_win_mmap_info(int win_id, uint64_t *phys_base_out, uint64_t *byte_size_out);
int      arm64_gfx_win_present(int win_id, int32_t x, int32_t y, int32_t w, int32_t h);
int      arm64_gfx_win_poll(int win_id, arctian_gfx_event_t *ev_out, int timeout_ms);
int      arm64_gfx_win_resize(int win_id, uint32_t w, uint32_t h);
int      arm64_gfx_win_set_flags(int win_id, uint32_t flags);
void     arm64_gfx_win_close(int win_id);
uint32_t arm64_gfx_win_poll_mask(int win_id);
int64_t  arm64_gfx_win_read_events(int win_id, arctian_gfx_event_t *dst,
                                   size_t max_events, int nonblock);

#endif /* ARCTIAN_AARCH64_ARCH_H */
