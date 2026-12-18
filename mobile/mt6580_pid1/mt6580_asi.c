/**
 * Arctian Mobile OS — MediaTek MT6580 (ARMv7 32-bit) PID 1 /init + ASI Bridge
 *
 * Runs directly as Linux PID 1 (zero Android, zero Zygote, zero Java) on the
 * M9 MT6580 (480x800, armv7l) kernel, mounts /proc, /sys, /dev, /userdata,
 * wires /dev/graphics/fb0 + /dev/input/event2 (mtk-tpd) + real sysfs battery
 * and backlight into Arctian System Interface (asi_t), and boots desktop_main()
 * directly into the Arctian OS Mobile Home Screen.
 */

#define _GNU_SOURCE
#include "asi.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <linux/input.h>
#include <linux/reboot.h>
#include <linux/wireless.h>
#include <net/if.h>
#include <net/route.h>
#include <netinet/in.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#ifndef SYS_finit_module
#ifdef __NR_finit_module
#define SYS_finit_module __NR_finit_module
#else
#define SYS_finit_module 379
#endif
#endif

extern void desktop_main(void *arg);

/* =========================================================================
 * Pre-libc PID 1 bootstrap (--wrap=__libc_init)
 * Android Bionic static __libc_init checks stdio and /dev/null very early.
 * Ensure devtmpfs (or fallback /dev/null + /dev/console) exists via raw ARM
 * Linux EABI syscalls before Bionic initializes TLS or stdio.
 * ========================================================================= */

#if defined(__arm__)
#define RAW_NR_getpid 20
#define RAW_NR_mkdir  39
#define RAW_NR_mount  21
#define RAW_NR_mknod  14
#define RAW_NR_open   5
#define RAW_NR_dup2   63
#define RAW_NR_close  6

__attribute__((noinline))
static long raw_sys0(long nr) {
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0");
    __asm__ volatile("svc #0" : "=r"(r0) : "r"(r7) : "memory");
    return r0;
}

__attribute__((noinline))
static long raw_sys2(long nr, long a0, long a1) {
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0") = a0;
    register long r1 __asm__("r1") = a1;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
    return r0;
}

__attribute__((noinline))
static long raw_sys3(long nr, long a0, long a1, long a2) {
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0") = a0;
    register long r1 __asm__("r1") = a1;
    register long r2 __asm__("r2") = a2;
    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

__attribute__((noinline))
static long raw_sys5(long nr, long a0, long a1, long a2, long a3, long a4) {
    register long r7 __asm__("r7") = nr;
    register long r0 __asm__("r0") = a0;
    register long r1 __asm__("r1") = a1;
    register long r2 __asm__("r2") = a2;
    register long r3 __asm__("r3") = a3;
    register long r4 __asm__("r4") = a4;
    __asm__ volatile("svc #0"
                     : "+r"(r0)
                     : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r7)
                     : "memory");
    return r0;
}

extern void __real___libc_init(void *raw_args, void (*onexit)(void),
                               int (*slingshot)(int, char **, char **),
                               const void *structors);

void __wrap___libc_init(void *raw_args, void (*onexit)(void),
                        int (*slingshot)(int, char **, char **),
                        const void *structors) {
    if (raw_sys0(RAW_NR_getpid) == 1) {
        raw_sys2(RAW_NR_mkdir, (long)"/dev", 0755);
        long rc = raw_sys5(RAW_NR_mount, (long)"devtmpfs", (long)"/dev",
                           (long)"devtmpfs", 0, 0);
        if (rc < 0) {
            /* Fallback character nodes if devtmpfs was not compiled or already mounted */
            raw_sys3(RAW_NR_mknod, (long)"/dev/null", S_IFCHR | 0666, (1L << 8) | 3L);
            raw_sys3(RAW_NR_mknod, (long)"/dev/console", S_IFCHR | 0600, (5L << 8) | 1L);
            raw_sys3(RAW_NR_mknod, (long)"/dev/kmsg", S_IFCHR | 0644, (1L << 8) | 11L);
        }
        long nfd = raw_sys3(RAW_NR_open, (long)"/dev/null", O_RDWR, 0);
        if (nfd >= 0 && nfd > 2) {
            raw_sys2(RAW_NR_close, nfd, 0);
        }
    }
    __real___libc_init(raw_args, onexit, slingshot, structors);
}
#endif

/* =========================================================================
 * Early Kernel Logging (/dev/kmsg + stderr)
 * ========================================================================= */

static int s_kmsg_fd = -1;

static void mt_kmsg_open(void) {
    if (s_kmsg_fd >= 0) return;
    s_kmsg_fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
}

static void mt_log_raw(const char *msg) {
    if (!msg) return;
    size_t len = strlen(msg);
    if (s_kmsg_fd >= 0) {
        char buf[512];
        int n = snprintf(buf, sizeof(buf), "<6>arctian_init: %s%s",
                         msg, (len > 0 && msg[len - 1] == '\n') ? "" : "\n");
        if (n > 0) {
            ssize_t wr = write(s_kmsg_fd, buf, (size_t)n);
            (void)wr;
        }
    }
    if (len > 0) {
        ssize_t wr = write(STDERR_FILENO, msg, len);
        (void)wr;
    }
}

static void mt_logf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    mt_log_raw(buf);
}

/* =========================================================================
 * Helpers
 * ========================================================================= */

static void mt_strcpy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1 < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static int mt_read_sysfs_str(const char *path, char *out, size_t cap) {
    if (!path || !out || cap == 0) return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0) {
        out[0] = '\0';
        return -1;
    }
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' ||
                     out[n - 1] == ' '  || out[n - 1] == '\t')) {
        out[--n] = '\0';
    }
    return 0;
}

static int mt_read_sysfs_int(const char *path, int *out) {
    char buf[64];
    if (mt_read_sysfs_str(path, buf, sizeof(buf)) != 0) return -1;
    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf) return -1;
    if (out) *out = (int)v;
    return 0;
}

static int mt_write_sysfs_int(const char *path, int val) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    char buf[32];
    int n = snprintf(buf, sizeof(buf), "%d", val);
    ssize_t wr = (n > 0) ? write(fd, buf, (size_t)n) : -1;
    close(fd);
    return (wr > 0) ? 0 : -1;
}

static int mt_write_sysfs_str(const char *path, const char *val) {
    if (!path || !val) return -1;
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t len = strlen(val);
    ssize_t wr = (len > 0) ? write(fd, val, len) : 0;
    close(fd);
    return (wr >= 0) ? 0 : -1;
}

static int mt_mkdir_p(const char *path, mode_t mode) {
    char tmp[512];
    mt_strcpy(tmp, sizeof(tmp), path);
    size_t len = strlen(tmp);
    if (len == 0) return 0;
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = '\0';

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, mode) != 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    if (mkdir(tmp, mode) != 0 && errno != EEXIST) return -1;
    return 0;
}

static int mt_path_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

/* =========================================================================
 * Console (asi_console_t)
 * ========================================================================= */

static void mt_con_clear(void) {
    mt_log_raw("\033[2J\033[H");
}

static void mt_con_putc(char c) {
    ssize_t wr = write(STDERR_FILENO, &c, 1);
    (void)wr;
}

static void mt_con_puts(const char *s) {
    mt_log_raw(s);
}

static void mt_con_printf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    mt_log_raw(buf);
}

static asi_console_t s_console = {
    .clear  = mt_con_clear,
    .putc   = mt_con_putc,
    .puts   = mt_con_puts,
    .printf = mt_con_printf,
};

/* =========================================================================
 * Memory (asi_mem_t + /proc/meminfo)
 * ========================================================================= */

static void *mt_mem_alloc(size_t size) {
    return malloc(size ? size : 1);
}

static void mt_mem_free(void *ptr) {
    free(ptr);
}

static void mt_mem_memset(void *dst, int c, size_t n) {
    memset(dst, c, n);
}

static void mt_mem_memcpy(void *dst, const void *src, size_t n) {
    memcpy(dst, src, n);
}

static void mt_mem_info(asi_meminfo_t *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));

    uint64_t mem_total_kb = 0;
    uint64_t mem_free_kb = 0;
    uint64_t mem_avail_kb = 0;
    uint64_t buffers_kb = 0;
    uint64_t cached_kb = 0;
    int have_avail = 0;

    FILE *f = fopen("/proc/meminfo", "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            unsigned long val = 0;
            if (sscanf(line, "MemTotal: %lu kB", &val) == 1) mem_total_kb = val;
            else if (sscanf(line, "MemFree: %lu kB", &val) == 1) mem_free_kb = val;
            else if (sscanf(line, "MemAvailable: %lu kB", &val) == 1) {
                mem_avail_kb = val;
                have_avail = 1;
            }
            else if (sscanf(line, "Buffers: %lu kB", &val) == 1) buffers_kb = val;
            else if (sscanf(line, "Cached: %lu kB", &val) == 1) cached_kb = val;
        }
        fclose(f);
    }

    if (mem_total_kb == 0) {
        mem_total_kb = 512ULL * 1024ULL;
        mem_free_kb = 384ULL * 1024ULL;
    }

    uint64_t avail_kb = have_avail ? mem_avail_kb : (mem_free_kb + buffers_kb + cached_kb);
    if (avail_kb > mem_total_kb) avail_kb = mem_free_kb;

    out->total      = mem_total_kb * 1024ULL;
    out->free       = avail_kb * 1024ULL;
    out->used       = (out->total > out->free) ? (out->total - out->free) : 0ULL;
    out->heap_total = out->total;
    out->heap_used  = 0ULL; /* Keep heap_used 0 so used+heap_used doesn't double-count */
}

static asi_mem_t s_mem = {
    .alloc  = mt_mem_alloc,
    .free   = mt_mem_free,
    .memset = mt_mem_memset,
    .memcpy = mt_mem_memcpy,
    .info   = mt_mem_info,
};

/* =========================================================================
 * Storage (stub — POSIX FS handles persistent storage on /userdata)
 * ========================================================================= */

static int mt_stor_read(uint32_t lba, uint32_t count, void *buf) {
    (void)lba; (void)count; (void)buf;
    return -1;
}

static int mt_stor_write(uint32_t lba, uint32_t count, const void *buf) {
    (void)lba; (void)count; (void)buf;
    return -1;
}

static int mt_stor_present(void) { return 0; }

static asi_storage_t s_storage = {
    .read_sectors  = mt_stor_read,
    .write_sectors = mt_stor_write,
    .present       = mt_stor_present,
};

/* =========================================================================
 * Time (CLOCK_MONOTONIC + CLOCK_REALTIME)
 * ========================================================================= */

static int64_t s_unix_offset = 0;
static int     s_tz_minutes  = 180; /* UTC+3 Istanbul */

static uint64_t mt_time_ticks_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0ULL;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static void mt_time_sleep_ms(uint32_t ms) {
    if (ms == 0) return;
    struct timespec req, rem;
    req.tv_sec  = (time_t)(ms / 1000U);
    req.tv_nsec = (long)(ms % 1000U) * 1000000L;
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
}

static uint64_t mt_time_unix_now(void) {
    struct timespec ts;
    int64_t sec = 0;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        sec = (int64_t)ts.tv_sec;
    }
    /* If kernel RTC is uninitialized (e.g. 1970/2010), use sensible default base */
    if (sec < 1700000000LL && s_unix_offset == 0) {
        sec = 1797400000LL + (int64_t)(mt_time_ticks_ms() / 1000ULL);
    } else {
        sec += s_unix_offset;
    }
    return (sec > 0) ? (uint64_t)sec : 0ULL;
}

static void mt_time_set_unix(uint32_t unix_sec) {
    struct timespec ts;
    int64_t raw = 0;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) raw = (int64_t)ts.tv_sec;
    s_unix_offset = (int64_t)unix_sec - raw;
}

static void mt_time_set_tz_offset(int minutes) {
    s_tz_minutes = minutes;
}

static int mt_time_now(asi_datetime_t *out) {
    if (!out) return 0;
    int64_t t = (int64_t)mt_time_unix_now() + (int64_t)s_tz_minutes * 60LL;
    if (t < 0) t = 0;
    int64_t days = t / 86400LL;
    int64_t rem  = t % 86400LL;
    out->hour    = (int)(rem / 3600LL);
    rem %= 3600LL;
    out->minute  = (int)(rem / 60LL);
    out->second  = (int)(rem % 60LL);
    out->weekday = (int)((days + 4LL) % 7LL);

    int64_t z   = days + 719468LL;
    int64_t era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    int64_t doe = z - era * 146097LL;
    int64_t yoe = (doe - doe / 1460LL + doe / 36524LL - doe / 146096LL) / 365LL;
    int64_t y   = yoe + era * 400LL;
    int64_t doy = doe - (365LL * yoe + yoe / 4LL - yoe / 100LL);
    int64_t mp  = (5LL * doy + 2LL) / 153LL;
    int64_t d   = doy - (153LL * mp + 2LL) / 5LL + 1LL;
    int64_t m   = mp + (mp < 10LL ? 3LL : -9LL);
    y += (m <= 2LL);

    out->year  = (int)y;
    out->month = (int)m;
    out->day   = (int)d;
    return 1;
}

static int mt_time_ntp_sync(uint32_t timeout_ms) {
    (void)timeout_ms;
    return -1;
}

static asi_time_t s_time = {
    .ticks_ms      = mt_time_ticks_ms,
    .sleep_ms      = mt_time_sleep_ms,
    .now           = mt_time_now,
    .ntp_sync      = mt_time_ntp_sync,
    .unix_now      = mt_time_unix_now,
    .set_unix      = mt_time_set_unix,
    .set_tz_offset = mt_time_set_tz_offset,
};

/* =========================================================================
 * Framebuffer Graphics (/dev/graphics/fb0 -> /dev/fb0, 480x800, 32bpp)
 * ========================================================================= */

static int                      s_fb_fd       = -1;
static struct fb_var_screeninfo s_vinfo;
static struct fb_fix_screeninfo s_finfo;
static uint8_t                 *s_fb_mmap     = NULL;
static size_t                   s_fb_map_len  = 0;
static uint32_t                *s_backbuf     = NULL;
static int                      s_fb_w        = 480;
static int                      s_fb_h        = 800;
static int                      s_fb_fast_xrgb = 0;
static int                      s_fb_fast_xbgr = 0;
static int                      s_screen_asleep = 0;
static int                      s_saved_bri     = 80;

static void mt_gfx_init(void) {
    /* Ensure lcd-backlight is visible (brightness=200) on MT6580 */
    mt_write_sysfs_int("/sys/class/leds/lcd-backlight/brightness", 200);

    const char *cands[] = { "/dev/graphics/fb0", "/dev/fb0" };
    for (int retry = 0; retry < 15 && s_fb_fd < 0; retry++) {
        for (int i = 0; i < 2; i++) {
            s_fb_fd = open(cands[i], O_RDWR | O_CLOEXEC);
            if (s_fb_fd >= 0) {
                mt_logf("fb0 opened: %s\n", cands[i]);
                break;
            }
        }
        if (s_fb_fd < 0) mt_time_sleep_ms(20);
    }

    if (s_fb_fd >= 0) {
        if (ioctl(s_fb_fd, FBIOGET_VSCREENINFO, &s_vinfo) == 0 &&
            ioctl(s_fb_fd, FBIOGET_FSCREENINFO, &s_finfo) == 0) {
            if (s_vinfo.xres > 0 && s_vinfo.yres > 0) {
                s_fb_w = (int)s_vinfo.xres;
                s_fb_h = (int)s_vinfo.yres;
            }
            /* Unblank panel & reset virtual pan offset to top buffer */
            ioctl(s_fb_fd, FBIOBLANK, FB_BLANK_UNBLANK);
            s_vinfo.xoffset = 0;
            s_vinfo.yoffset = 0;
            s_vinfo.activate = FB_ACTIVATE_NOW;
            if (ioctl(s_fb_fd, FBIOPAN_DISPLAY, &s_vinfo) != 0) {
                ioctl(s_fb_fd, FBIOGET_VSCREENINFO, &s_vinfo);
            }

            s_fb_map_len = s_finfo.smem_len;
            if (s_fb_map_len == 0) {
                uint32_t vy = s_vinfo.yres_virtual ? s_vinfo.yres_virtual : s_vinfo.yres;
                s_fb_map_len = (size_t)s_finfo.line_length * (size_t)vy;
            }
            if (s_fb_map_len > 0) {
                void *m = mmap(NULL, s_fb_map_len, PROT_READ | PROT_WRITE,
                               MAP_SHARED, s_fb_fd, 0);
                if (m != MAP_FAILED) {
                    s_fb_mmap = (uint8_t *)m;
                } else {
                    mt_logf("fb0 mmap failed: %d\n", errno);
                }
            }

            if (s_vinfo.bits_per_pixel == 32 && s_vinfo.green.offset == 8) {
                if (s_vinfo.red.offset == 16 && s_vinfo.blue.offset == 0) {
                    s_fb_fast_xrgb = 1;
                } else if (s_vinfo.red.offset == 0 && s_vinfo.blue.offset == 16) {
                    s_fb_fast_xbgr = 1;
                }
            }

            mt_logf("fb0: %dx%d (virt %ux%u) bpp=%u line=%u R=%u/%u G=%u/%u B=%u/%u A=%u/%u yoff=%u\n",
                    s_fb_w, s_fb_h, s_vinfo.xres_virtual, s_vinfo.yres_virtual,
                    s_vinfo.bits_per_pixel, s_finfo.line_length,
                    s_vinfo.red.offset, s_vinfo.red.length,
                    s_vinfo.green.offset, s_vinfo.green.length,
                    s_vinfo.blue.offset, s_vinfo.blue.length,
                    s_vinfo.transp.offset, s_vinfo.transp.length,
                    s_vinfo.yoffset);
        } else {
            mt_logf("fb0 ioctl failed: %d\n", errno);
        }
    } else {
        mt_logf("fb0 open failed (using offscreen buffer %dx%d)\n", s_fb_w, s_fb_h);
    }

    s_backbuf = (uint32_t *)calloc((size_t)s_fb_w * (size_t)s_fb_h, sizeof(uint32_t));
}

static int mt_gfx_width(void)  { return s_fb_w; }
static int mt_gfx_height(void) { return s_fb_h; }
static uint32_t *mt_gfx_framebuffer(void) { return s_backbuf; }

static uint32_t mt_gfx_rgb(uint8_t r, uint8_t g, uint8_t b) {
    /* LVGL backbuffer is XRGB8888 (0x00RRGGBB) */
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline uint32_t mt_pack_pixel(uint32_t xrgb) {
    uint8_t r = (uint8_t)(xrgb >> 16);
    uint8_t g = (uint8_t)(xrgb >> 8);
    uint8_t b = (uint8_t)(xrgb);
    uint32_t px = 0;
    if (s_vinfo.red.length > 0)
        px |= (uint32_t)(r >> (8 - s_vinfo.red.length)) << s_vinfo.red.offset;
    if (s_vinfo.green.length > 0)
        px |= (uint32_t)(g >> (8 - s_vinfo.green.length)) << s_vinfo.green.offset;
    if (s_vinfo.blue.length > 0)
        px |= (uint32_t)(b >> (8 - s_vinfo.blue.length)) << s_vinfo.blue.offset;
    if (s_vinfo.transp.length > 0) {
        uint32_t amask = (s_vinfo.transp.length >= 32) ? 0xFFFFFFFFu : ((1u << s_vinfo.transp.length) - 1u);
        px |= amask << s_vinfo.transp.offset;
    }
    return px;
}

static void mt_gfx_present_rect(int x, int y, int w, int h) {
    if (!s_fb_mmap || !s_backbuf || w <= 0 || h <= 0) return;

    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s_fb_w) w = s_fb_w - x;
    if (y + h > s_fb_h) h = s_fb_h - y;
    if (w <= 0 || h <= 0) return;

    uint32_t pitch = s_finfo.line_length ? s_finfo.line_length : (uint32_t)s_fb_w * (s_vinfo.bits_per_pixel / 8U);
    uint32_t y_base = s_vinfo.yoffset;
    uint32_t x_base = s_vinfo.xoffset;

    if (s_vinfo.bits_per_pixel == 32) {
        uint32_t alpha_mask = 0;
        if (s_vinfo.transp.length == 8 && s_vinfo.transp.offset < 32) {
            alpha_mask = 0xFFu << s_vinfo.transp.offset;
        } else {
            alpha_mask = 0xFF000000u;
        }

        for (int row = 0; row < h; row++) {
            uint32_t dst_y = y_base + (uint32_t)(y + row);
            size_t dst_off = (size_t)dst_y * (size_t)pitch + (size_t)(x_base + (uint32_t)x) * 4U;
            if (dst_off + (size_t)w * 4U > s_fb_map_len) break;

            const uint32_t *src = s_backbuf + (size_t)(y + row) * (size_t)s_fb_w + (size_t)x;
            uint32_t *dst = (uint32_t *)(s_fb_mmap + dst_off);

            if (s_fb_fast_xrgb) {
                for (int col = 0; col < w; col++) {
                    dst[col] = src[col] | alpha_mask;
                }
            } else if (s_fb_fast_xbgr) {
                for (int col = 0; col < w; col++) {
                    uint32_t p = src[col];
                    dst[col] = ((p & 0x0000FFu) << 16) | (p & 0x00FF00u) | ((p & 0xFF0000u) >> 16) | alpha_mask;
                }
            } else {
                for (int col = 0; col < w; col++) {
                    dst[col] = mt_pack_pixel(src[col]);
                }
            }
        }
    } else if (s_vinfo.bits_per_pixel == 16) {
        for (int row = 0; row < h; row++) {
            uint32_t dst_y = y_base + (uint32_t)(y + row);
            size_t dst_off = (size_t)dst_y * (size_t)pitch + (size_t)(x_base + (uint32_t)x) * 2U;
            if (dst_off + (size_t)w * 2U > s_fb_map_len) break;

            const uint32_t *src = s_backbuf + (size_t)(y + row) * (size_t)s_fb_w + (size_t)x;
            uint16_t *dst = (uint16_t *)(s_fb_mmap + dst_off);
            for (int col = 0; col < w; col++) {
                dst[col] = (uint16_t)mt_pack_pixel(src[col]);
            }
        }
    }

    if (s_fb_fd >= 0) {
        ioctl(s_fb_fd, FBIOPAN_DISPLAY, &s_vinfo);
    }
}

static void mt_gfx_present(void) {
    mt_gfx_present_rect(0, 0, s_fb_w, s_fb_h);
}

static int mt_gfx_set_mode(int width, int height) {
    return (width == s_fb_w && height == s_fb_h) ? 0 : -1;
}

static void mt_gfx_flip(void) {
    mt_gfx_present();
}

static asi_gfx_t s_gfx = {
    .width        = mt_gfx_width,
    .height       = mt_gfx_height,
    .framebuffer  = mt_gfx_framebuffer,
    .rgb          = mt_gfx_rgb,
    .present      = mt_gfx_present,
    .set_mode     = mt_gfx_set_mode,
    .present_rect = mt_gfx_present_rect,
    .flip         = mt_gfx_flip,
};

/* =========================================================================
 * Touch Input (/dev/input/event2 mtk-tpd EV_ABS MT Protocol A/B)
 * ========================================================================= */

#define TEST_BIT(arr, bit) (((arr)[(bit) / (8 * sizeof(unsigned long))] >> ((bit) % (8 * sizeof(unsigned long)))) & 1UL)
#define BITS_TO_LONGS(n)   (((n) + 8 * sizeof(unsigned long) - 1) / (8 * sizeof(unsigned long)))

#ifndef ABS_MT_SLOT
#define ABS_MT_SLOT        0x2f
#endif
#ifndef ABS_MT_TOUCH_MAJOR
#define ABS_MT_TOUCH_MAJOR 0x30
#endif
#ifndef ABS_MT_POSITION_X
#define ABS_MT_POSITION_X  0x35
#endif
#ifndef ABS_MT_POSITION_Y
#define ABS_MT_POSITION_Y  0x36
#endif
#ifndef ABS_MT_TRACKING_ID
#define ABS_MT_TRACKING_ID 0x39
#endif
#ifndef SYN_MT_REPORT
#define SYN_MT_REPORT      2
#endif

#ifndef KEY_VOLUMEDOWN
#define KEY_VOLUMEDOWN     114
#endif
#ifndef KEY_VOLUMEUP
#define KEY_VOLUMEUP       115
#endif
#ifndef KEY_POWER
#define KEY_POWER          116
#endif
#ifndef FB_BLANK_UNBLANK
#define FB_BLANK_UNBLANK   0
#endif
#ifndef FB_BLANK_POWERDOWN
#define FB_BLANK_POWERDOWN 4
#endif

#define MT_MAX_KEY_FDS     4

void __attribute__((weak)) mobile_shell_hw_event(int ev);
static int mt_pwr_bri_get(void);
static int mt_pwr_bri_set(int percent);

static int      s_touch_fd    = -1;
static char     s_touch_path[32] = {0};
static int      s_key_fds[MT_MAX_KEY_FDS] = { -1, -1, -1, -1 };
static int      s_key_fd_n    = 0;
static int      s_abs_min_x   = 0;
static int      s_abs_max_x   = 480;
static int      s_abs_min_y   = 0;
static int      s_abs_max_y   = 800;

static int      s_mouse_x     = 240;
static int      s_mouse_y     = 400;
static int      s_mouse_btn   = 0;
static int      s_mouse_scr   = 0;
static uint32_t s_mouse_seq   = 0;

/* Pending state accumulated between SYN_REPORT packets */
static int      s_mt_slot     = 0;
static int      s_pend_x      = 240;
static int      s_pend_y      = 400;
static int      s_btn_touch   = -1; /* -1 = unseen, 0 = up, 1 = down */
static int      s_track_down  = -1; /* -1 = unseen, 0 = up, 1 = down */
static int      s_saw_pos     = 0;

static int mt_probe_touch_dev(const char *path) {
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;

    char name[128] = {0};
    ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);

    unsigned long ev_bits[BITS_TO_LONGS(EV_MAX)] = {0};
    unsigned long abs_bits[BITS_TO_LONGS(ABS_MAX)] = {0};
    ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits);
    if (TEST_BIT(ev_bits, EV_ABS)) {
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits);
    }

    int has_mt = TEST_BIT(abs_bits, ABS_MT_POSITION_X) && TEST_BIT(abs_bits, ABS_MT_POSITION_Y);
    int has_st = TEST_BIT(abs_bits, ABS_X) && TEST_BIT(abs_bits, ABS_Y);
    int is_mtk_tpd = (strstr(name, "mtk-tpd") != NULL);

    if (!is_mtk_tpd && !has_mt && !has_st) {
        close(fd);
        return -1;
    }

    struct input_absinfo abs_x, abs_y;
    memset(&abs_x, 0, sizeof(abs_x));
    memset(&abs_y, 0, sizeof(abs_y));
    if (has_mt) {
        ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &abs_x);
        ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &abs_y);
    } else if (has_st) {
        ioctl(fd, EVIOCGABS(ABS_X), &abs_x);
        ioctl(fd, EVIOCGABS(ABS_Y), &abs_y);
    }
    if (abs_x.maximum > abs_x.minimum) {
        s_abs_min_x = abs_x.minimum;
        s_abs_max_x = abs_x.maximum;
    }
    if (abs_y.maximum > abs_y.minimum) {
        s_abs_min_y = abs_y.minimum;
        s_abs_max_y = abs_y.maximum;
    }

    mt_logf("touch opened: %s (name='%s', x=%d..%d, y=%d..%d)\n",
            path, name, s_abs_min_x, s_abs_max_x, s_abs_min_y, s_abs_max_y);
    return fd;
}

static void mt_input_init(void) {
    s_mouse_x = s_fb_w / 2;
    s_mouse_y = s_fb_h / 2;
    s_pend_x  = s_mouse_x;
    s_pend_y  = s_mouse_y;

    /* Prefer /dev/input/event2 (mtk-tpd), then scan event0..event15 */
    s_touch_path[0] = '\0';
    s_touch_fd = mt_probe_touch_dev("/dev/input/event2");
    if (s_touch_fd >= 0) {
        mt_strcpy(s_touch_path, sizeof(s_touch_path), "/dev/input/event2");
    }
    for (int i = 0; i < 16 && s_touch_fd < 0; i++) {
        if (i == 2) continue;
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        s_touch_fd = mt_probe_touch_dev(path);
        if (s_touch_fd >= 0) {
            mt_strcpy(s_touch_path, sizeof(s_touch_path), path);
        }
    }
    if (s_touch_fd < 0) {
        mt_log_raw("WARNING: no touchscreen input device found\n");
    }

    /* Open all other /dev/input/event0..7 devices supporting EV_KEY (Power/Volume keys) */
    s_key_fd_n = 0;
    for (int i = 0; i < MT_MAX_KEY_FDS; i++) {
        s_key_fds[i] = -1;
    }
    for (int i = 0; i < 8 && s_key_fd_n < MT_MAX_KEY_FDS; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        if (s_touch_path[0] && strcmp(path, s_touch_path) == 0) continue;

        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;

        unsigned long ev_bits[BITS_TO_LONGS(EV_MAX)] = {0};
        if (ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) >= 0 &&
            TEST_BIT(ev_bits, EV_KEY)) {
            char name[128] = {0};
            ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
            s_key_fds[s_key_fd_n++] = fd;
            mt_logf("keypad opened: %s (name='%s')\n", path, name);
        } else {
            close(fd);
        }
    }
}

static int mt_scale_coord(int val, int min_v, int max_v, int screen_max) {
    if (screen_max <= 1) return 0;
    if (max_v <= min_v) {
        if (val < 0) return 0;
        if (val >= screen_max) return screen_max - 1;
        return val;
    }
    long span = (long)max_v - (long)min_v;
    long num  = ((long)val - (long)min_v) * (long)(screen_max - 1);
    int out   = (int)(num / span);
    if (out < 0) out = 0;
    if (out >= screen_max) out = screen_max - 1;
    return out;
}

static void mt_emit_hw_event(int ev) {
    void (* volatile fn)(int) = mobile_shell_hw_event;
    if (fn) fn(ev);
}

static int      s_pwr_key_held        = 0;
static int      s_pwr_long_fired      = 0;
static int      s_pwr_woke_this_press = 0;
static uint64_t s_pwr_down_ms         = 0;

static void mt_handle_hw_key(uint16_t code, int value) {
    if (code == KEY_POWER) {
        if (value == 1) {
            if (!s_pwr_key_held || s_screen_asleep) {
                s_pwr_key_held   = 1;
                s_pwr_long_fired = 0;
                s_pwr_down_ms    = mt_time_ticks_ms();
                if (s_screen_asleep) {
                    int restore = (s_saved_bri > 0) ? s_saved_bri : 80;
                    s_pwr_woke_this_press = 1;
                    mt_pwr_bri_set(restore);
                    s_screen_asleep = 0;
                    mt_gfx_present();
                    mt_logf("KEY_POWER -> screen wake (bri=%d)\n", restore);
                    mt_emit_hw_event(1);
                } else {
                    s_pwr_woke_this_press = 0;
                }
            }
        } else if (value == 0) {
            if (s_pwr_key_held) {
                s_pwr_key_held = 0;
                if (!s_pwr_long_fired && !s_pwr_woke_this_press) {
                    if (!s_screen_asleep) {
                        int cur = mt_pwr_bri_get();
                        if (cur > 0) s_saved_bri = cur;
                        mt_pwr_bri_set(0);
                        mt_logf("KEY_POWER -> screen sleep (saved_bri=%d)\n", s_saved_bri);
                    }
                }
                s_pwr_long_fired      = 0;
                s_pwr_woke_this_press = 0;
            }
        }
    } else if (code == KEY_VOLUMEUP && value == 1) {
        if (!s_screen_asleep) {
            mt_emit_hw_event(2);
        }
    } else if (code == KEY_VOLUMEDOWN && value == 1) {
        if (!s_screen_asleep) {
            mt_emit_hw_event(3);
        }
    }
}

static void mt_check_pwr_long_press(void) {
    if (s_pwr_key_held && !s_pwr_long_fired) {
        uint64_t now = mt_time_ticks_ms();
        if (now >= s_pwr_down_ms && (now - s_pwr_down_ms) >= 2500ULL) {
            s_pwr_long_fired = 1;
            if (s_screen_asleep) {
                int restore = (s_saved_bri > 0) ? s_saved_bri : 80;
                mt_pwr_bri_set(restore);
                mt_logf("KEY_POWER long-press -> screen wake (bri=%d)\n", restore);
            }
            mt_log_raw("KEY_POWER long-press (>=2500ms) -> power menu\n");
            mt_emit_hw_event(4);
        }
    }
}

static void mt_input_poll(void) {
    struct input_event evs[64];

    if (s_touch_fd >= 0) {
        for (;;) {
            ssize_t n = read(s_touch_fd, evs, sizeof(evs));
            if (n <= 0) break;
            int count = (int)(n / (ssize_t)sizeof(evs[0]));
            for (int i = 0; i < count; i++) {
                const struct input_event *ev = &evs[i];
                if (ev->type == EV_KEY &&
                    (ev->code == KEY_POWER || ev->code == KEY_VOLUMEUP || ev->code == KEY_VOLUMEDOWN)) {
                    if (ev->value == 0 || ev->value == 1) {
                        mt_handle_hw_key(ev->code, ev->value);
                    }
                    continue;
                }
                if (s_screen_asleep) {
                    /* Drain touch events while panel is asleep */
                    continue;
                }
                if (ev->type == EV_ABS) {
                    switch (ev->code) {
                        case ABS_MT_SLOT:
                            s_mt_slot = ev->value;
                            break;
                        case ABS_MT_TRACKING_ID:
                            if (s_mt_slot == 0) {
                                s_track_down = (ev->value >= 0) ? 1 : 0;
                            }
                            break;
                        case ABS_MT_POSITION_X:
                        case ABS_X:
                            if (s_mt_slot == 0) {
                                s_pend_x = mt_scale_coord(ev->value, s_abs_min_x, s_abs_max_x, s_fb_w);
                                s_saw_pos = 1;
                            }
                            break;
                        case ABS_MT_POSITION_Y:
                        case ABS_Y:
                            if (s_mt_slot == 0) {
                                s_pend_y = mt_scale_coord(ev->value, s_abs_min_y, s_abs_max_y, s_fb_h);
                                s_saw_pos = 1;
                            }
                            break;
                        case ABS_MT_TOUCH_MAJOR:
                            if (s_mt_slot == 0 && ev->value == 0 && s_btn_touch < 0 && s_track_down < 0) {
                                s_saw_pos = 0;
                            }
                            break;
                        default:
                            break;
                    }
                } else if (ev->type == EV_KEY) {
                    if (ev->code == BTN_TOUCH) {
                        s_btn_touch = ev->value ? 1 : 0;
                    }
                } else if (ev->type == EV_SYN && ev->code == SYN_REPORT) {
                    int down;
                    if (s_btn_touch >= 0) {
                        down = s_btn_touch;
                    } else if (s_track_down >= 0) {
                        down = s_track_down;
                    } else {
                        down = s_saw_pos ? 1 : 0;
                    }
                    s_saw_pos = 0;

                    if (down && !s_mouse_btn) {
                        s_mouse_seq++;
                    }
                    s_mouse_x   = s_pend_x;
                    s_mouse_y   = s_pend_y;
                    s_mouse_btn = down ? 1 : 0;
                }
            }
        }
    }

    for (int k = 0; k < s_key_fd_n; k++) {
        int kfd = s_key_fds[k];
        if (kfd < 0) continue;
        for (;;) {
            ssize_t n = read(kfd, evs, sizeof(evs));
            if (n <= 0) break;
            int count = (int)(n / (ssize_t)sizeof(evs[0]));
            for (int i = 0; i < count; i++) {
                const struct input_event *ev = &evs[i];
                if (ev->type == EV_KEY && (ev->value == 0 || ev->value == 1)) {
                    mt_handle_hw_key(ev->code, ev->value);
                }
            }
        }
    }

    mt_check_pwr_long_press();
}

static int mt_in_mouse_x(void) {
    mt_input_poll();
    return s_mouse_x;
}
static int mt_in_mouse_y(void)       { return s_mouse_y; }
static int mt_in_mouse_buttons(void) { return s_mouse_btn; }
static int mt_in_key_avail(void)     { mt_input_poll(); return 0; }
static int mt_in_key_pop(void)       { return -1; }
static int mt_in_mouse_scroll(void)  { int s = s_mouse_scr; s_mouse_scr = 0; return s; }
static int mt_in_hotkey_pop(void)    { return 0; }
static void mt_in_kbd_layout(int l)  { (void)l; }
static int mt_in_ctrl_down(void)     { return 0; }
static int mt_in_shift_down(void)    { return 0; }
static uint32_t mt_in_press_seq(void){ return s_mouse_seq; }
static uint32_t mt_in_key_pop_cp(void) { return 0U; }
static int mt_in_key_pop_utf8(char out[5]) { if (out) out[0] = '\0'; return 0; }
static void mt_in_mouse_delta(int *dx, int *dy) { if (dx) *dx = 0; if (dy) *dy = 0; }
static int mt_in_alt_down(void)      { return 0; }
static int mt_in_win_down(void)      { return 0; }

static asi_input_t s_input = {
    .mouse_x         = mt_in_mouse_x,
    .mouse_y         = mt_in_mouse_y,
    .mouse_buttons   = mt_in_mouse_buttons,
    .key_avail       = mt_in_key_avail,
    .key_pop         = mt_in_key_pop,
    .mouse_scroll    = mt_in_mouse_scroll,
    .hotkey_pop      = mt_in_hotkey_pop,
    .kbd_layout      = mt_in_kbd_layout,
    .ctrl_down       = mt_in_ctrl_down,
    .shift_down      = mt_in_shift_down,
    .mouse_press_seq = mt_in_press_seq,
    .key_pop_cp      = mt_in_key_pop_cp,
    .key_pop_utf8    = mt_in_key_pop_utf8,
    .mouse_delta     = mt_in_mouse_delta,
    .alt_down        = mt_in_alt_down,
    .win_down        = mt_in_win_down,
};

/* =========================================================================
 * Power / Battery / Backlight (/sys/class/power_supply/battery)
 * ========================================================================= */

static char     s_bat_dir[128]   = "/sys/class/power_supply/battery";
static int      s_pwr_cached_pct = -1;
static int      s_pwr_cached_chg = 0;
static int      s_pwr_cached_pres = 0;
static int      s_pwr_cached_ac  = 0;
static uint64_t s_pwr_last_ms    = 0;
static int      s_bri_max        = 255;

static void mt_power_discover(void) {
    char test_cap[160];
    snprintf(test_cap, sizeof(test_cap), "%s/capacity", s_bat_dir);
    if (!mt_path_exists(test_cap)) {
        DIR *d = opendir("/sys/class/power_supply");
        if (d) {
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                if (ent->d_name[0] == '.') continue;
                char tpath[256], tval[64];
                snprintf(tpath, sizeof(tpath), "/sys/class/power_supply/%s/type", ent->d_name);
                if (mt_read_sysfs_str(tpath, tval, sizeof(tval)) == 0 &&
                    strcasecmp(tval, "Battery") == 0) {
                    snprintf(s_bat_dir, sizeof(s_bat_dir), "/sys/class/power_supply/%s", ent->d_name);
                    break;
                }
            }
            closedir(d);
        }
    }

    int maxb = 0;
    if (mt_read_sysfs_int("/sys/class/leds/lcd-backlight/max_brightness", &maxb) == 0 && maxb > 0) {
        s_bri_max = maxb;
    }
}

static void mt_power_refresh(int force) {
    uint64_t now = mt_time_ticks_ms();
    if (!force && s_pwr_last_ms != 0 && (now - s_pwr_last_ms) < 1500ULL) return;
    s_pwr_last_ms = now;

    char p_cap[160], p_stat[160], p_pres[160];
    snprintf(p_cap,  sizeof(p_cap),  "%s/capacity", s_bat_dir);
    snprintf(p_stat, sizeof(p_stat), "%s/status",   s_bat_dir);
    snprintf(p_pres, sizeof(p_pres), "%s/present",  s_bat_dir);

    int pct = -1;
    if (mt_read_sysfs_int(p_cap, &pct) == 0) {
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        s_pwr_cached_pct = pct;
        s_pwr_cached_pres = 1;
    } else {
        s_pwr_cached_pct = -1;
    }

    int pres = 0;
    if (mt_read_sysfs_int(p_pres, &pres) == 0) {
        s_pwr_cached_pres = pres ? 1 : 0;
    }

    char status[64] = {0};
    if (mt_read_sysfs_str(p_stat, status, sizeof(status)) == 0) {
        s_pwr_cached_chg = (strncasecmp(status, "Charging", 8) == 0) ? 1 : 0;
        s_pwr_cached_ac  = (s_pwr_cached_chg || strncasecmp(status, "Full", 4) == 0) ? 1 : 0;
    } else {
        s_pwr_cached_chg = 0;
        s_pwr_cached_ac  = 0;
    }

    int online = 0;
    if (!s_pwr_cached_ac) {
        if ((mt_read_sysfs_int("/sys/class/power_supply/ac/online", &online) == 0 && online) ||
            (mt_read_sysfs_int("/sys/class/power_supply/usb/online", &online) == 0 && online)) {
            s_pwr_cached_ac = 1;
        }
    }
}

static int mt_pwr_source(void) {
    mt_power_refresh(0);
    return s_pwr_cached_ac ? ASI_POWER_AC : ASI_POWER_BATTERY;
}

static int mt_pwr_percent(void) {
    mt_power_refresh(0);
    return s_pwr_cached_pct;
}

static int mt_pwr_present(void) {
    mt_power_refresh(0);
    return s_pwr_cached_pres;
}

static int mt_pwr_charging(void) {
    mt_power_refresh(0);
    return s_pwr_cached_chg;
}

static int mt_pwr_minutes(void) { return -1; }
static int mt_pwr_acpi(void)    { return 0; }
static void mt_pwr_sleep(void)  { }

static int mt_pwr_bri_get(void) {
    int raw = 0;
    if (mt_read_sysfs_int("/sys/class/leds/lcd-backlight/brightness", &raw) != 0) {
        return 80;
    }
    if (s_bri_max <= 0) return 80;
    int pct = (raw * 100 + s_bri_max / 2) / s_bri_max;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return pct;
}

static int mt_pwr_bri_set(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (percent == 0) {
        int rc = mt_write_sysfs_int("/sys/class/leds/lcd-backlight/brightness", 0);
        if (s_fb_fd >= 0) {
            ioctl(s_fb_fd, FBIOBLANK, FB_BLANK_POWERDOWN);
        }
        s_screen_asleep = 1;
        s_mouse_btn = 0;
        s_saw_pos = 0;
        s_btn_touch = -1;
        s_track_down = -1;
        return rc;
    }

    s_saved_bri = percent;
    int was_asleep = s_screen_asleep;
    if (was_asleep && s_fb_fd >= 0) {
        /* Unblank and pan display BEFORE restoring backlight (MT6580 mtkfb zeroes BL during unblank) */
        ioctl(s_fb_fd, FBIOBLANK, FB_BLANK_UNBLANK);
        s_vinfo.xoffset = 0;
        s_vinfo.yoffset = 0;
        s_vinfo.activate = FB_ACTIVATE_NOW;
        if (ioctl(s_fb_fd, FBIOPAN_DISPLAY, &s_vinfo) != 0) {
            ioctl(s_fb_fd, FBIOGET_VSCREENINFO, &s_vinfo);
        }
    }
    int raw = (percent * s_bri_max + 50) / 100;
    if (raw <= 0) raw = 1;
    int rc = mt_write_sysfs_int("/sys/class/leds/lcd-backlight/brightness", raw);
    s_screen_asleep = 0;
    if (was_asleep) {
        mt_gfx_present();
    }
    return rc;
}

static asi_power_t s_power = {
    .source         = mt_pwr_source,
    .percent        = mt_pwr_percent,
    .present        = mt_pwr_present,
    .charging       = mt_pwr_charging,
    .minutes        = mt_pwr_minutes,
    .acpi           = mt_pwr_acpi,
    .sleep          = mt_pwr_sleep,
    .brightness_get = mt_pwr_bri_get,
    .brightness_set = mt_pwr_bri_set,
};

/* =========================================================================
 * POSIX Filesystem (asi_fs_t backed by /data/arctian or /tmp/arctian)
 * ========================================================================= */

#define MT_FS_SLOTS 128

typedef struct {
    int  used;
    int  is_dir;
    char full_path[512];
    char rel_path[256];
} mt_fs_handle_t;

static char           s_fs_root[256] = "/tmp/arctian";
static mt_fs_handle_t s_fs_handles[MT_FS_SLOTS];
static int            s_fs_next_slot = 0;
static char           s_fs_name_tmp[256];

static void mt_fs_norm_rel(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!in) return;

    const char *p = in;
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') {
        p += 2;
    }
    while (*p == '/' || *p == '\\') p++;

    size_t n = 0;
    while (*p && n + 1 < cap) {
        char c = *p++;
        if (c == '\\') c = '/';
        if (c == '/' && (n == 0 || out[n - 1] == '/')) continue;
        /* Prevent .. traversal */
        if (c == '.' && p[0] == '.' && (p[1] == '\0' || p[1] == '/' || p[1] == '\\') &&
            (n == 0 || out[n - 1] == '/')) {
            p++;
            while (*p == '/' || *p == '\\') p++;
            continue;
        }
        out[n++] = c;
    }
    while (n > 0 && out[n - 1] == '/') n--;
    out[n] = '\0';
}

static void mt_fs_map_path(const char *in, char *full_out, size_t full_cap,
                           char *rel_out, size_t rel_cap) {
    char rel[256];
    mt_fs_norm_rel(in, rel, sizeof(rel));
    if (rel_out && rel_cap > 0) mt_strcpy(rel_out, rel_cap, rel);
    if (rel[0]) {
        snprintf(full_out, full_cap, "%s/%s", s_fs_root, rel);
    } else {
        snprintf(full_out, full_cap, "%s", s_fs_root);
    }
}

static int mt_fs_handle_valid(void *h) {
    uintptr_t p = (uintptr_t)h;
    uintptr_t base = (uintptr_t)&s_fs_handles[0];
    uintptr_t end  = (uintptr_t)&s_fs_handles[MT_FS_SLOTS];
    if (p < base || p >= end) return 0;
    if (((p - base) % sizeof(mt_fs_handle_t)) != 0) return 0;
    return ((mt_fs_handle_t *)h)->used;
}

static void *mt_fs_alloc_handle(const char *full_path, const char *rel_path, int is_dir) {
    for (int i = 0; i < MT_FS_SLOTS; i++) {
        if (s_fs_handles[i].used && strcmp(s_fs_handles[i].full_path, full_path) == 0) {
            s_fs_handles[i].is_dir = is_dir ? 1 : 0;
            return &s_fs_handles[i];
        }
    }
    mt_fs_handle_t *h = &s_fs_handles[s_fs_next_slot];
    s_fs_next_slot = (s_fs_next_slot + 1) % MT_FS_SLOTS;
    h->used = 1;
    h->is_dir = is_dir ? 1 : 0;
    mt_strcpy(h->full_path, sizeof(h->full_path), full_path);
    mt_strcpy(h->rel_path, sizeof(h->rel_path), rel_path ? rel_path : "");
    return h;
}

static void mt_fs_ensure_parent(const char *full_path) {
    char tmp[512];
    mt_strcpy(tmp, sizeof(tmp), full_path);
    char *slash = strrchr(tmp, '/');
    if (slash && slash > tmp) {
        *slash = '\0';
        mt_mkdir_p(tmp, 0755);
    }
}

static void *mt_fs_root(void) {
    return mt_fs_alloc_handle(s_fs_root, "", 1);
}

static void *mt_fs_create(void *dir, const char *name, int is_dir) {
    char joined[384], full[512], rel[256];
    if (mt_fs_handle_valid(dir)) {
        mt_fs_handle_t *dh = (mt_fs_handle_t *)dir;
        if (dh->rel_path[0]) snprintf(joined, sizeof(joined), "%s/%s", dh->rel_path, name ? name : "");
        else mt_strcpy(joined, sizeof(joined), name ? name : "");
    } else {
        mt_strcpy(joined, sizeof(joined), name ? name : "");
    }
    mt_fs_map_path(joined, full, sizeof(full), rel, sizeof(rel));
    if (!rel[0]) return mt_fs_root();

    if (is_dir) {
        if (mt_mkdir_p(full, 0755) != 0) return NULL;
        return mt_fs_alloc_handle(full, rel, 1);
    }
    mt_fs_ensure_parent(full);
    int fd = open(full, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    close(fd);
    return mt_fs_alloc_handle(full, rel, 0);
}

static void *mt_fs_find(void *dir, const char *name) {
    char joined[384], full[512], rel[256];
    if (mt_fs_handle_valid(dir)) {
        mt_fs_handle_t *dh = (mt_fs_handle_t *)dir;
        if (dh->rel_path[0]) snprintf(joined, sizeof(joined), "%s/%s", dh->rel_path, name ? name : "");
        else mt_strcpy(joined, sizeof(joined), name ? name : "");
    } else {
        mt_strcpy(joined, sizeof(joined), name ? name : "");
    }
    mt_fs_map_path(joined, full, sizeof(full), rel, sizeof(rel));
    struct stat st;
    if (stat(full, &st) != 0) return NULL;
    return mt_fs_alloc_handle(full, rel, S_ISDIR(st.st_mode));
}

static int mt_fs_write(void *file, const void *data, uint32_t size) {
    if (!mt_fs_handle_valid(file)) return -1;
    mt_fs_handle_t *h = (mt_fs_handle_t *)file;
    if (h->is_dir) return -1;
    mt_fs_ensure_parent(h->full_path);
    int fd = open(h->full_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    uint32_t done = 0;
    const uint8_t *p = (const uint8_t *)data;
    while (done < size && p) {
        ssize_t w = write(fd, p + done, size - done);
        if (w < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        done += (uint32_t)w;
    }
    close(fd);
    return 0;
}

static uint32_t mt_fs_read(void *file, void *buf, uint32_t size) {
    if (!mt_fs_handle_valid(file) || !buf || size == 0) return 0;
    mt_fs_handle_t *h = (mt_fs_handle_t *)file;
    if (h->is_dir) return 0;
    int fd = open(h->full_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    uint32_t total = 0;
    uint8_t *p = (uint8_t *)buf;
    while (total < size) {
        ssize_t r = read(fd, p + total, size - total);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        total += (uint32_t)r;
    }
    close(fd);
    return total;
}

static int mt_fs_root_nth(int idx, char *name_out, size_t cap, uint32_t *size_out) {
    DIR *d = opendir(s_fs_root);
    if (!d) return -1;
    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' || (ent->d_name[1] == '.' && ent->d_name[2] == '\0'))) {
            continue;
        }
        char full[512];
        snprintf(full, sizeof(full), "%s/%s", s_fs_root, ent->d_name);
        struct stat st;
        if (stat(full, &st) != 0 || S_ISDIR(st.st_mode)) continue;
        if (idx >= 0 && count == idx) {
            if (name_out) mt_strcpy(name_out, cap, ent->d_name);
            if (size_out) *size_out = (uint32_t)st.st_size;
            closedir(d);
            return 0;
        }
        count++;
    }
    closedir(d);
    return (idx < 0) ? count : -1;
}

static int mt_fs_count(void) {
    int c = mt_fs_root_nth(-1, NULL, 0, NULL);
    return (c < 0) ? 0 : c;
}

static const char *mt_fs_name(int idx) {
    if (mt_fs_root_nth(idx, s_fs_name_tmp, sizeof(s_fs_name_tmp), NULL) == 0) {
        return s_fs_name_tmp;
    }
    return NULL;
}

static uint32_t mt_fs_size(int idx) {
    uint32_t sz = 0;
    if (mt_fs_root_nth(idx, NULL, 0, &sz) == 0) return sz;
    return 0;
}

static int mt_fs_remove(const char *name) {
    char full[512], rel[256];
    mt_fs_map_path(name, full, sizeof(full), rel, sizeof(rel));
    if (!rel[0]) return -1;
    struct stat st;
    if (stat(full, &st) != 0) return -1;
    if (S_ISDIR(st.st_mode)) return rmdir(full);
    return unlink(full);
}

static int mt_fs_mkdir(const char *path) {
    char full[512], rel[256];
    mt_fs_map_path(path, full, sizeof(full), rel, sizeof(rel));
    return mt_mkdir_p(full, 0755);
}

static void *mt_fs_create_in(const char *path, const char *name, int is_dir) {
    char joined[384], full[512], rel[256];
    char rdir[256];
    mt_fs_norm_rel(path, rdir, sizeof(rdir));
    if (rdir[0]) snprintf(joined, sizeof(joined), "%s/%s", rdir, name ? name : "");
    else mt_strcpy(joined, sizeof(joined), name ? name : "");
    mt_fs_map_path(joined, full, sizeof(full), rel, sizeof(rel));
    if (is_dir) {
        if (mt_mkdir_p(full, 0755) != 0) return NULL;
        return mt_fs_alloc_handle(full, rel, 1);
    }
    mt_fs_ensure_parent(full);
    int fd = open(full, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    close(fd);
    return mt_fs_alloc_handle(full, rel, 0);
}

static void *mt_fs_find_in(const char *path, const char *name) {
    char joined[384], full[512], rel[256];
    char rdir[256];
    mt_fs_norm_rel(path, rdir, sizeof(rdir));
    if (rdir[0]) snprintf(joined, sizeof(joined), "%s/%s", rdir, name ? name : "");
    else mt_strcpy(joined, sizeof(joined), name ? name : "");
    mt_fs_map_path(joined, full, sizeof(full), rel, sizeof(rel));
    struct stat st;
    if (stat(full, &st) != 0) return NULL;
    return mt_fs_alloc_handle(full, rel, S_ISDIR(st.st_mode));
}

static uint32_t mt_fs_read_path(const char *path, void *buf, uint32_t size) {
    void *h = mt_fs_find(NULL, path);
    return h ? mt_fs_read(h, buf, size) : 0;
}

static int mt_fs_count_dir(const char *path) {
    char full[512];
    mt_fs_map_path(path, full, sizeof(full), NULL, 0);
    DIR *d = opendir(full);
    if (!d) return -1;
    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' || (ent->d_name[1] == '.' && ent->d_name[2] == '\0'))) {
            continue;
        }
        count++;
    }
    closedir(d);
    return count;
}

static int mt_fs_list_dir(const char *path, int idx, char *out, int cap, int *is_dir) {
    if (!out || cap <= 0 || idx < 0) return -1;
    char full[512];
    mt_fs_map_path(path, full, sizeof(full), NULL, 0);
    DIR *d = opendir(full);
    if (!d) return -1;
    int cur = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' || (ent->d_name[1] == '.' && ent->d_name[2] == '\0'))) {
            continue;
        }
        if (cur == idx) {
            mt_strcpy(out, (size_t)cap, ent->d_name);
            if (is_dir) {
                char cpath[640];
                struct stat st;
                snprintf(cpath, sizeof(cpath), "%s/%s", full, ent->d_name);
                *is_dir = (stat(cpath, &st) == 0 && S_ISDIR(st.st_mode)) ? 1 : 0;
            }
            closedir(d);
            return 0;
        }
        cur++;
    }
    closedir(d);
    return -1;
}

static int mt_fs_stat_fill(const char *full, asi_stat_t *out) {
    struct stat st;
    if (stat(full, &st) != 0) return -1;
    if (out) {
        out->uid    = (uint32_t)st.st_uid;
        out->gid    = (uint32_t)st.st_gid;
        out->mode   = (uint32_t)(st.st_mode & 07777U);
        out->is_dir = S_ISDIR(st.st_mode) ? 1U : 0U;
        out->size   = (uint32_t)st.st_size;
    }
    return 0;
}

static int mt_fs_stat(const char *path, asi_stat_t *out) {
    char full[512];
    mt_fs_map_path(path, full, sizeof(full), NULL, 0);
    return mt_fs_stat_fill(full, out);
}

static int mt_fs_stat_handle(void *file, asi_stat_t *out) {
    if (!mt_fs_handle_valid(file)) return -1;
    return mt_fs_stat_fill(((mt_fs_handle_t *)file)->full_path, out);
}

static int mt_fs_chmod(const char *path, uint32_t mode) {
    char full[512];
    mt_fs_map_path(path, full, sizeof(full), NULL, 0);
    return chmod(full, (mode_t)(mode & 07777U));
}

static int mt_fs_chown(const char *path, int uid, int gid) {
    char full[512];
    mt_fs_map_path(path, full, sizeof(full), NULL, 0);
    return chown(full, (uid_t)uid, (gid_t)gid);
}

static void mt_fs_set_subject(int uid, int gid) { (void)uid; (void)gid; }

static int mt_fs_rename(const char *from, const char *to) {
    char f1[512], f2[512];
    mt_fs_map_path(from, f1, sizeof(f1), NULL, 0);
    mt_fs_map_path(to,   f2, sizeof(f2), NULL, 0);
    mt_fs_ensure_parent(f2);
    return rename(f1, f2);
}

static int mt_fs_fsck(int fix, int *problems, int *fixed) {
    (void)fix;
    if (problems) *problems = 0;
    if (fixed) *fixed = 0;
    return 0;
}

static void mt_fs_init(void) {
    const char *cands[] = { "/userdata/arctian", "/data/arctian", "/tmp/arctian" };
    for (int i = 0; i < 3; i++) {
        if (mt_mkdir_p(cands[i], 0755) == 0) {
            char probe[320];
            snprintf(probe, sizeof(probe), "%s/.rw_probe", cands[i]);
            int fd = open(probe, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
            if (fd >= 0) {
                close(fd);
                unlink(probe);
                mt_strcpy(s_fs_root, sizeof(s_fs_root), cands[i]);
                break;
            }
        }
    }

    static const char *const k_dirs[] = {
        "etc", "apps", "belgeler", "masaustu", "indirilenler", "logs", "Users"
    };
    for (size_t i = 0; i < sizeof(k_dirs) / sizeof(k_dirs[0]); i++) {
        mt_fs_mkdir(k_dirs[i]);
    }

    /* Pre-seed settings.cfg to skip first-run OOBE so it boots straight into Arctian OS Mobile */
    char cfg_path[320];
    snprintf(cfg_path, sizeof(cfg_path), "%s/settings.cfg", s_fs_root);
    char existing[4096];
    int need_seed = 1;
    int fd = open(cfg_path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, existing, sizeof(existing) - 1);
        close(fd);
        if (n > 0) {
            existing[n] = '\0';
            if (strstr(existing, "oobe_done=1") != NULL) {
                need_seed = 0;
            }
        }
    }
    if (need_seed) {
        void *h = mt_fs_create(NULL, "settings.cfg", 0);
        if (h) {
            static const char k_seed_cfg[] =
                "oobe_done=1\n"
                "setup_done=1\n"
                "tour_done=1\n"
                "tz_minutes=180\n";
            mt_fs_write(h, k_seed_cfg, (uint32_t)(sizeof(k_seed_cfg) - 1));
        }
    }

    mt_logf("fs root: %s (settings.cfg OOBE skip ready)\n", s_fs_root);
}

static asi_fs_t s_fs = {
    .root        = mt_fs_root,
    .create      = mt_fs_create,
    .find        = mt_fs_find,
    .write       = mt_fs_write,
    .read        = mt_fs_read,
    .count       = mt_fs_count,
    .name        = mt_fs_name,
    .size        = mt_fs_size,
    .remove      = mt_fs_remove,
    .mkdir       = mt_fs_mkdir,
    .create_in   = mt_fs_create_in,
    .find_in     = mt_fs_find_in,
    .read_path   = mt_fs_read_path,
    .count_dir   = mt_fs_count_dir,
    .list_dir    = mt_fs_list_dir,
    .stat        = mt_fs_stat,
    .stat_handle = mt_fs_stat_handle,
    .chmod       = mt_fs_chmod,
    .chown       = mt_fs_chown,
    .set_subject = mt_fs_set_subject,
    .rename      = mt_fs_rename,
    .fsck        = mt_fs_fsck,
};

/* =========================================================================
 * System, Process, Log, Dev, Network & Remaining ASI Sub-Tables
 * ========================================================================= */

static int  stub_ret_0(void)  { return 0; }
static void stub_noop(void)   { }
static const char *stub_empty_str(void) { return ""; }

static arctian_recover_t *s_active_recover = NULL;

static void mt_sys_shutdown(void) {
    mt_log_raw("system shutdown requested\n");
    sync();
    umount2("/userdata", MNT_DETACH);
    umount2("/system", MNT_DETACH);
    sync();
    if (reboot(RB_POWER_OFF) != 0) {
        syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
                LINUX_REBOOT_CMD_POWER_OFF, NULL);
    }
    for (;;) sleep(1);
}

static void mt_sys_reboot(void) {
    mt_log_raw("system reboot requested\n");
    sync();
    umount2("/userdata", MNT_DETACH);
    umount2("/system", MNT_DETACH);
    sync();
    if (reboot(RB_AUTOBOOT) != 0) {
        syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
                LINUX_REBOOT_CMD_RESTART, NULL);
    }
    for (;;) sleep(1);
}

void mt_reboot_bootloader(void) {
    mt_log_raw("system reboot bootloader requested\n");
    sync();
    umount2("/userdata", MNT_DETACH);
    umount2("/system", MNT_DETACH);
    sync();
    syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
            LINUX_REBOOT_CMD_RESTART2, "bootloader");
    if (reboot(RB_AUTOBOOT) != 0) {
        syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
                LINUX_REBOOT_CMD_RESTART, NULL);
    }
    for (;;) sleep(1);
}

static void mt_rm_rf_contents(const char *dir) {
    if (!dir) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child[512];
        snprintf(child, sizeof(child), "%s/%s", dir, ent->d_name);
        struct stat st;
        if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
            mt_rm_rf_contents(child);
            rmdir(child);
        } else {
            unlink(child);
        }
    }
    closedir(d);
}

void mt_factory_reset(void) {
    mt_log_raw("factory reset requested: wiping /userdata/arctian...\n");
    mt_rm_rf_contents("/userdata/arctian");

    struct stat st;
    if (lstat("/data/arctian", &st) == 0 && S_ISDIR(st.st_mode)) {
        mt_rm_rf_contents("/data/arctian");
    }

    mkdir("/userdata/arctian", 0755);
    if (!mt_path_exists("/data/arctian")) {
        symlink("/userdata/arctian", "/data/arctian");
    }

    static const char k_default_cfg[] =
        "oobe_done=1\n"
        "setup_done=1\n"
        "tour_done=1\n"
        "tz_minutes=180\n";
    int fd = open("/userdata/arctian/settings.cfg", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        size_t len = sizeof(k_default_cfg) - 1;
        size_t off = 0;
        while (off < len) {
            ssize_t wr = write(fd, k_default_cfg + off, len - off);
            if (wr <= 0) break;
            off += (size_t)wr;
        }
        fsync(fd);
        close(fd);
    }

    mt_log_raw("factory reset complete; rebooting...\n");
    mt_sys_reboot();
}

static void mt_sys_writeback(void) {
    sync();
}

static void mt_sys_recover_begin(arctian_recover_t *ctx, uint32_t timeout_ms) {
    (void)timeout_ms;
    s_active_recover = ctx;
    if (ctx) ctx->active = 1;
}

static void mt_sys_recover_end(void) {
    if (s_active_recover) s_active_recover->active = 0;
    s_active_recover = NULL;
}

static int  mt_sys_esp_upd(const void *e, uint32_t s) { (void)e; (void)s; return 1; }
static void mt_sys_av_set(int on) { (void)on; }
static int  mt_sys_av_scan_file(const char *p, char *t, int c) { (void)p; if (t && c > 0) t[0] = 0; return 0; }
static int  mt_sys_av_scan_dir(const char *d, int *fs, int *tf, char *fp, int pc, char *fn, int nc) {
    (void)d;
    if (fs) *fs = 0;
    if (tf) *tf = 0;
    if (fp && pc > 0) fp[0] = 0;
    if (fn && nc > 0) fn[0] = 0;
    return 0;
}
static int  mt_sys_av_quar(const char *p) { (void)p; return -1; }
static void mt_sys_sec_reg(int (*fn)(const char *, int, const char *)) { (void)fn; }

static asi_system_t s_system = {
    .shutdown               = mt_sys_shutdown,
    .reboot                 = mt_sys_reboot,
    .writeback              = mt_sys_writeback,
    .recover_begin          = mt_sys_recover_begin,
    .recover_end            = mt_sys_recover_end,
    .esp_update_kernel      = mt_sys_esp_upd,
    .av_is_enabled          = stub_ret_0,
    .av_set_enabled         = mt_sys_av_set,
    .av_scan_file           = mt_sys_av_scan_file,
    .av_scan_dir            = mt_sys_av_scan_dir,
    .av_quarantine_file     = mt_sys_av_quar,
    .av_get_last_alert      = stub_empty_str,
    .sec_strict_is_enabled  = stub_ret_0,
    .sec_strict_set_enabled = mt_sys_av_set,
    .sec_consent_register   = mt_sys_sec_reg,
    .sec_consent_drain      = stub_noop,
};

/* --- Network (MT6580 real WMT/WLAN bringup + WEXT scan/connect + DHCPv4) --- */
#define ARCTIAN_OTA_API_URL "https://api.github.com/repos/withermen/Arctian-OS/releases/latest"

static char s_ota_latest_tag[64]  = {0};
static char s_ota_latest_url[256] = {0};
static char s_ota_http_buf[2048]  = {0};

static pthread_mutex_t s_wifi_mtx          = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t s_wifi_bringup_mtx  = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_wifi_cv           = PTHREAD_COND_INITIALIZER;
static int             s_wifi_bringup_done = 0;
static int             s_wifi_hw_up       = 0;
static int             s_wifi_state       = ASI_WIFI_OFF;
static char            s_wifi_ssid[33]    = {0};
static uint8_t         s_wlan_mac[6]      = {0};
static uint8_t         s_wlan_ip[4]       = {0};
static uint8_t         s_wlan_mask[4]     = {0};
static uint8_t         s_wlan_gw[4]       = {0};
static uint8_t         s_wlan_dns[4]      = {0};
static pid_t           s_wpa_pid          = -1;
static asi_wifi_net_t  s_scan_cache[32];
static int             s_scan_cache_n     = 0;
static int             s_stpwmt_fd        = -1;
static int             s_wmt_launcher_tid_started = 0;
static int             s_wmt_configured   = 0;
static char            s_wifi_last_err[256] = {0};

static int mt_is_mounted(const char *mnt);

static void mt_set_wifi_err(const char *fmt, ...) {
    if (!fmt) {
        s_wifi_last_err[0] = '\0';
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_wifi_last_err, sizeof(s_wifi_last_err), fmt, ap);
    va_end(ap);
    mt_logf("wifi err: %s\n", s_wifi_last_err);
}

static void mt_ensure_vendor_and_firmware(void) {
    mkdir("/vendor", 0755);
    if (!mt_is_mounted("/vendor") && mt_path_exists("/dev/block/mmcblk0p14")) {
        if (mount("/dev/block/mmcblk0p14", "/vendor", "ext4", MS_RDONLY | MS_NOATIME, NULL) == 0) {
            mt_log_raw("mounted /dev/block/mmcblk0p14 on /vendor\n");
        } else {
            mt_logf("mount /vendor failed errno=%d\n", errno);
        }
    }

    mkdir("/lib", 0755);
    if (!mt_path_exists("/lib/firmware")) {
        if (mt_path_exists("/system/lib/firmware")) {
            symlink("/system/lib/firmware", "/lib/firmware");
        } else if (mt_path_exists("/vendor/firmware")) {
            symlink("/vendor/firmware", "/lib/firmware");
        }
    }

    const char *fw_src = mt_path_exists("/vendor/firmware") ? "/vendor/firmware" :
                         (mt_path_exists("/lib/firmware") ? "/lib/firmware" : NULL);
    if (fw_src) {
        mkdir("/etc", 0755);
        if (!mt_path_exists("/etc/firmware")) {
            symlink(fw_src, "/etc/firmware");
        }
        if (!mt_path_exists("/vendor/firmware")) {
            symlink(fw_src, "/vendor/firmware");
        }
        mkdir("/system/etc", 0755);
        if (!mt_path_exists("/system/etc/firmware")) {
            symlink(fw_src, "/system/etc/firmware");
        }
    }
}

static int mt_ensure_chrdev_from_sysfs(const char *dev_path, const char *dev_name) {
    if (mt_path_exists(dev_path)) return 0;

    char sys_dev_path[128];
    char val[64];
    unsigned maj = 0, min = 0;
    int found = 0;

    snprintf(sys_dev_path, sizeof(sys_dev_path), "/sys/class/%s/%s/dev", dev_name, dev_name);
    if (mt_read_sysfs_str(sys_dev_path, val, sizeof(val)) == 0 &&
        sscanf(val, "%u:%u", &maj, &min) == 2) {
        found = 1;
    }

    if (!found) {
        DIR *d = opendir("/sys/dev/char");
        if (d) {
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                if (ent->d_name[0] == '.') continue;
                char uev_path[256];
                snprintf(uev_path, sizeof(uev_path), "/sys/dev/char/%s/uevent", ent->d_name);
                FILE *f = fopen(uev_path, "r");
                if (!f) continue;
                char line[128];
                unsigned umaj = 0, umin = 0;
                int name_ok = 0;
                while (fgets(line, sizeof(line), f)) {
                    size_t ln = strlen(line);
                    while (ln > 0 && (line[ln - 1] == '\n' || line[ln - 1] == '\r')) line[--ln] = '\0';
                    if (strncmp(line, "DEVNAME=", 8) == 0 && strcmp(line + 8, dev_name) == 0) {
                        name_ok = 1;
                    } else if (strncmp(line, "MAJOR=", 6) == 0) {
                        umaj = (unsigned)strtoul(line + 6, NULL, 10);
                    } else if (strncmp(line, "MINOR=", 6) == 0) {
                        umin = (unsigned)strtoul(line + 6, NULL, 10);
                    }
                }
                fclose(f);
                if (name_ok && umaj > 0) {
                    maj = umaj;
                    min = umin;
                    found = 1;
                    break;
                }
            }
            closedir(d);
        }
    }

    if (!found) return -1;
    if (mknod(dev_path, S_IFCHR | 0660, makedev(maj, min)) == 0 || errno == EEXIST) {
        mt_logf("wifi: created device node %s (%u:%u)\n", dev_path, maj, min);
        return 0;
    }
    mt_logf("wifi: mknod %s (%u:%u) failed errno=%d\n", dev_path, maj, min, errno);
    return -1;
}

static int mt_wlan0_set_up(int up) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    mt_strcpy(ifr.ifr_name, sizeof(ifr.ifr_name), "wlan0");
    if (ioctl(fd, SIOCGIFFLAGS, &ifr) != 0) {
        int err = errno;
        close(fd);
        mt_logf("wifi: SIOCGIFFLAGS(wlan0) failed errno=%d\n", err);
        return -1;
    }
    if (up) ifr.ifr_flags |= IFF_UP;
    else    ifr.ifr_flags &= (short)~IFF_UP;

    if (ioctl(fd, SIOCSIFFLAGS, &ifr) != 0) {
        int err = errno;
        close(fd);
        mt_logf("wifi: SIOCSIFFLAGS(wlan0, up=%d) failed errno=%d\n", up, err);
        return -1;
    }

    if (up && ioctl(fd, SIOCGIFHWADDR, &ifr) == 0) {
        memcpy(s_wlan_mac, ifr.ifr_hwaddr.sa_data, 6);
    }
    close(fd);
    return 0;
}

static void mt_wlan0_refresh_mac(void) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        struct ifreq ifr;
        memset(&ifr, 0, sizeof(ifr));
        mt_strcpy(ifr.ifr_name, sizeof(ifr.ifr_name), "wlan0");
        if (ioctl(fd, SIOCGIFHWADDR, &ifr) == 0) {
            memcpy(s_wlan_mac, ifr.ifr_hwaddr.sa_data, 6);
            close(fd);
            return;
        }
        close(fd);
    }
    char mac_str[32] = {0};
    if (mt_read_sysfs_str("/sys/class/net/wlan0/address", mac_str, sizeof(mac_str)) == 0) {
        unsigned m[6] = {0};
        if (sscanf(mac_str, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
            for (int i = 0; i < 6; i++) s_wlan_mac[i] = (uint8_t)m[i];
        }
    }
}

static int mt_proc_module_loaded(const char *mod_name) {
    if (!mod_name || !mod_name[0]) return 0;
    FILE *f = fopen("/proc/modules", "r");
    if (!f) return 0;
    size_t nlen = strlen(mod_name);
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, mod_name, nlen) == 0 &&
            (line[nlen] == ' ' || line[nlen] == '\t' || line[nlen] == '\0')) {
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

static int mt_insmod_finit(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        mt_logf("wifi mod skipped (not found): %s (errno=%d)\n", path, errno);
        return -1;
    }
    long rc = syscall(SYS_finit_module, fd, "", 0);
    int err = errno;
    close(fd);
    if (rc == 0) {
        mt_logf("wifi mod loaded: %s\n", path);
        return 0;
    }
    if (err == EEXIST) {
        mt_logf("wifi mod already loaded: %s\n", path);
        return 0;
    }
    mt_logf("wifi mod finit_module failed: %s (errno=%d)\n", path, err);
    return -1;
}

/* MT6580 Connsys WMT ioctl definitions (verified against wmt_drv.ko) */
#define MTK_COMBO_IOC_MAGIC           'w'
#define MTK_COMBO_IOCTL_GET_CHIPID    _IOR(MTK_COMBO_IOC_MAGIC, 0, int)
#define MTK_COMBO_IOCTL_SET_CHIPID    _IOW(MTK_COMBO_IOC_MAGIC, 1, int)
#define MTK_COMBO_IOCTL_GET_SOC_ID    _IOR(MTK_COMBO_IOC_MAGIC, 3, int)
#define MTK_COMBO_IOCTL_DO_MOD_INIT   _IOR(MTK_COMBO_IOC_MAGIC, 4, int)
#define MTK_COMBO_IOCTL_DO_MOD_INIT_A _IOW('a', 7, int)

#define MTK_WMT_IOC_MAGIC             0xA0
#define MTK_WMT_IOCTL_SET_PATCH_NAME  _IOW(MTK_WMT_IOC_MAGIC, 4, char *)
#define MTK_WMT_IOCTL_SET_STP_MODE    _IOW(MTK_WMT_IOC_MAGIC, 5, int)
#define MTK_WMT_IOCTL_FUNC_ONOFF      _IOW(MTK_WMT_IOC_MAGIC, 6, int)
#define MTK_WMT_IOCTL_LPBK_PWR_CTRL   _IOW(MTK_WMT_IOC_MAGIC, 7, int)
#define MTK_WMT_IOCTL_SET_PATCH_NUM   _IOW(MTK_WMT_IOC_MAGIC, 14, int)
#define MTK_WMT_IOCTL_SET_PATCH_INFO  _IOW(MTK_WMT_IOC_MAGIC, 15, char *)
#define MTK_WMT_IOCTL_WMT_CFG_NAME    _IOWR(MTK_WMT_IOC_MAGIC, 21, char *)
#define MTK_WMT_IOCTL_QUERY_CHIPID    _IOR(MTK_WMT_IOC_MAGIC, 22, int)
#define MTK_WMT_IOCTL_MERGE_IF_CTRL   _IOW(MTK_WMT_IOC_MAGIC, 23, int)

typedef struct {
    uint32_t dowloadSeq;
    char     addRess[4];
    char     patchName[256];
} mtk_wmt_patch_info_t;

static int mt_load_kmod(const char *mod_name, const char *ko_filename) {
    if (mt_proc_module_loaded(mod_name)) {
        mt_logf("wifi mod already in /proc/modules: %s\n", mod_name);
        return 0;
    }
    static const char *const k_dirs[] = {
        "/lib/modules",
        "/system/lib/modules",
        "/vendor/lib/modules",
    };
    char path[256];
    for (size_t i = 0; i < sizeof(k_dirs) / sizeof(k_dirs[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", k_dirs[i], ko_filename);
        if (mt_path_exists(path)) {
            return mt_insmod_finit(path);
        }
    }
    mt_logf("wifi mod not found in any module dir: %s\n", ko_filename);
    return -1;
}

static int mt_wait_chrdev(const char *dev_path, const char *dev_name, int timeout_ms) {
    int steps = (timeout_ms + 49) / 50;
    if (steps < 1) steps = 1;
    for (int i = 0; i < steps; i++) {
        mt_ensure_chrdev_from_sysfs(dev_path, dev_name);
        if (mt_path_exists(dev_path)) {
            mt_logf("wifi dev ready: %s (waited %dms)\n", dev_path, i * 50);
            return 0;
        }
        mt_time_sleep_ms(50);
    }
    mt_logf("wifi dev timeout waiting for %s (%dms)\n", dev_path, timeout_ms);
    return -1;
}

static const char *mt_wmt_select_patch_name(void) {
    if (mt_path_exists("/vendor/firmware/ROMv2_lm_patch_1_1_hdr.bin") ||
        mt_path_exists("/lib/firmware/ROMv2_lm_patch_1_1_hdr.bin")) {
        return "ROMv2_lm_patch_1_1_hdr.bin";
    }
    if (mt_path_exists("/vendor/firmware/ROMv2_lm_patch_1_0_hdr.bin") ||
        mt_path_exists("/lib/firmware/ROMv2_lm_patch_1_0_hdr.bin")) {
        return "ROMv2_lm_patch_1_0_hdr.bin";
    }
    return "ROMv2_lm_patch_1_1_hdr.bin";
}

static void mt_wmt_fill_patch_info(mtk_wmt_patch_info_t *pinfo) {
    memset(pinfo, 0, sizeof(*pinfo));
    pinfo->dowloadSeq = 1;
    mt_strcpy(pinfo->patchName, sizeof(pinfo->patchName), mt_wmt_select_patch_name());
}

static int mt_wmt_send_all_patches(int fd) {
    int has_1_1 = mt_path_exists("/vendor/firmware/ROMv2_lm_patch_1_1_hdr.bin") ||
                  mt_path_exists("/lib/firmware/ROMv2_lm_patch_1_1_hdr.bin");
    int has_1_0 = mt_path_exists("/vendor/firmware/ROMv2_lm_patch_1_0_hdr.bin") ||
                  mt_path_exists("/lib/firmware/ROMv2_lm_patch_1_0_hdr.bin");
    int total = (has_1_1 && has_1_0) ? 2 : 1;
    int pnum_rc = ioctl(fd, MTK_WMT_IOCTL_SET_PATCH_NUM, (unsigned long)total);
    int pinfo_rc = 0;
    if (total == 2) {
        mtk_wmt_patch_info_t p1, p2;
        memset(&p1, 0, sizeof(p1));
        p1.dowloadSeq = 1;
        mt_strcpy(p1.patchName, sizeof(p1.patchName), "ROMv2_lm_patch_1_0_hdr.bin");
        int r1 = ioctl(fd, MTK_WMT_IOCTL_SET_PATCH_INFO, &p1);
        memset(&p2, 0, sizeof(p2));
        p2.dowloadSeq = 2;
        mt_strcpy(p2.patchName, sizeof(p2.patchName), "ROMv2_lm_patch_1_1_hdr.bin");
        int r2 = ioctl(fd, MTK_WMT_IOCTL_SET_PATCH_INFO, &p2);
        pinfo_rc = (r1 == 0 && r2 == 0) ? 0 : -1;
        mt_logf("wmt_launcher: 2-part patch SET_PATCH_NUM(2)=%d p1(1_0)=%d p2(1_1)=%d\n", pnum_rc, r1, r2);
    } else {
        mtk_wmt_patch_info_t pinfo;
        mt_wmt_fill_patch_info(&pinfo);
        pinfo_rc = ioctl(fd, MTK_WMT_IOCTL_SET_PATCH_INFO, &pinfo);
        mt_logf("wmt_launcher: 1-part patch SET_PATCH_NUM(1)=%d pinfo=%d\n", pnum_rc, pinfo_rc);
    }
    return (pnum_rc == 0 && pinfo_rc == 0) ? 0 : -1;
}

static void *mt_wmt_launcher_thread(void *arg) {
    (void)arg;
    mt_log_raw("wmt_launcher: daemon thread started on /dev/stpwmt\n");
    for (;;) {
        int fd = s_stpwmt_fd;
        if (fd < 0) {
            mt_time_sleep_ms(100);
            continue;
        }
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int prc = poll(&pfd, 1, 1000);
        if (prc < 0) {
            if (errno == EINTR) continue;
            mt_logf("wmt_launcher: poll error errno=%d\n", errno);
            mt_time_sleep_ms(200);
            continue;
        }
        if (prc == 0 || !(pfd.revents & POLLIN)) continue;

        char cmd[256];
        memset(cmd, 0, sizeof(cmd));
        ssize_t n = read(fd, cmd, sizeof(cmd) - 1);
        if (n <= 0) {
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            mt_logf("wmt_launcher: read rc=%d errno=%d\n", (int)n, errno);
            mt_time_sleep_ms(100);
            continue;
        }
        cmd[n] = '\0';
        mt_logf("wmt_launcher: rx ul_cmd='%s'\n", cmd);

        if (strncmp(cmd, "srh_patch", 9) == 0) {
            (void)mt_wmt_send_all_patches(fd);
        }
        ssize_t wr = write(fd, "ok", 2);
        mt_logf("wmt_launcher: tx 'ok' for '%s' -> wr=%d errno=%d\n",
                cmd, (int)wr, (wr < 0) ? errno : 0);
    }
    return NULL;
}

static int mt_wmt_loader_init(void) {
    if (mt_wait_chrdev("/dev/stpwmt", "stpwmt", 100) == 0) {
        mt_log_raw("wmt_loader: /dev/stpwmt already present\n");
        return 0;
    }

    int dfd = open("/dev/wmtdetect", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (dfd < 0) {
        mt_set_wifi_err("open /dev/wmtdetect failed errno=%d", errno);
        return -1;
    }

    int chip_id = ioctl(dfd, MTK_COMBO_IOCTL_GET_SOC_ID, 0);
    int get_err = errno;
    if (chip_id <= 0) {
        int q_id = ioctl(dfd, MTK_COMBO_IOCTL_GET_CHIPID, 0);
        mt_logf("wmt_loader: GET_SOC_ID rc=%d (errno=%d) GET_CHIPID rc=%d; fallback 0x6580\n",
                chip_id, get_err, q_id);
        chip_id = (q_id > 0) ? q_id : 0x6580;
    } else {
        mt_logf("wmt_loader: GET_SOC_ID -> 0x%x\n", (unsigned)chip_id);
    }

    int set_rc = ioctl(dfd, MTK_COMBO_IOCTL_SET_CHIPID, (unsigned long)chip_id);
    mt_logf("wmt_loader: SET_CHIPID(0x%x) -> rc=%d errno=%d\n",
            (unsigned)chip_id, set_rc, (set_rc < 0) ? errno : 0);

    int init_rc = ioctl(dfd, MTK_COMBO_IOCTL_DO_MOD_INIT, 0);
    mt_logf("wmt_loader: DO_MOD_INIT(0x%08lx) -> rc=%d errno=%d\n",
            (unsigned long)MTK_COMBO_IOCTL_DO_MOD_INIT, init_rc, (init_rc < 0) ? errno : 0);
    if (init_rc < 0) {
        int alt_rc = ioctl(dfd, MTK_COMBO_IOCTL_DO_MOD_INIT_A, &chip_id);
        mt_logf("wmt_loader: DO_MOD_INIT_A(0x%08lx) -> rc=%d errno=%d\n",
                (unsigned long)MTK_COMBO_IOCTL_DO_MOD_INIT_A, alt_rc, (alt_rc < 0) ? errno : 0);
    }

    close(dfd);

    if (mt_wait_chrdev("/dev/stpwmt", "stpwmt", 2000) != 0) {
        mt_set_wifi_err("/dev/stpwmt missing after DO_MOD_INIT");
        return -1;
    }
    return 0;
}

static int mt_wmt_launcher_init(void) {
    if (s_wmt_configured && s_stpwmt_fd >= 0) {
        return 0;
    }

    const char *patch_file = mt_wmt_select_patch_name();
    mt_logf("wmt_launcher: fwdir=/vendor/firmware/ patch=%s vendor_patch=%d lib_patch=%d vendor_cfg=%d lib_cfg=%d wifi_ram=%d\n",
            patch_file,
            mt_path_exists("/vendor/firmware/ROMv2_lm_patch_1_1_hdr.bin"),
            mt_path_exists("/lib/firmware/ROMv2_lm_patch_1_1_hdr.bin"),
            mt_path_exists("/vendor/firmware/WMT_SOC.cfg"),
            mt_path_exists("/lib/firmware/WMT_SOC.cfg"),
            mt_path_exists("/vendor/firmware/WIFI_RAM_CODE_6580") ||
            mt_path_exists("/lib/firmware/WIFI_RAM_CODE_6580"));

    if (s_stpwmt_fd < 0) {
        s_stpwmt_fd = open("/dev/stpwmt", O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (s_stpwmt_fd < 0) {
            mt_set_wifi_err("open /dev/stpwmt failed errno=%d", errno);
            return -1;
        }
        mt_logf("wmt_launcher: opened /dev/stpwmt fd=%d\n", s_stpwmt_fd);
    }

    int qchip = ioctl(s_stpwmt_fd, MTK_WMT_IOCTL_QUERY_CHIPID, 0);
    mt_logf("wmt_launcher: QUERY_CHIPID -> 0x%x (errno=%d)\n",
            (unsigned)qchip, (qchip < 0) ? errno : 0);

    char patch_name[256];
    memset(patch_name, 0, sizeof(patch_name));
    mt_strcpy(patch_name, sizeof(patch_name), patch_file);
    int pn_rc = ioctl(s_stpwmt_fd, MTK_WMT_IOCTL_SET_PATCH_NAME, patch_name);
    mt_logf("wmt_launcher: SET_PATCH_NAME('%s') -> rc=%d errno=%d\n",
            patch_name, pn_rc, (pn_rc < 0) ? errno : 0);

    char cfg_name[256];
    memset(cfg_name, 0, sizeof(cfg_name));
    mt_strcpy(cfg_name, sizeof(cfg_name), "WMT_SOC.cfg");
    int cfg_rc = ioctl(s_stpwmt_fd, MTK_WMT_IOCTL_WMT_CFG_NAME, cfg_name);
    mt_logf("wmt_launcher: WMT_CFG_NAME('%s') -> rc=%d errno=%d\n",
            cfg_name, cfg_rc, (cfg_rc < 0) ? errno : 0);

    /* wmt_lib_set_hif: (arg & 0xf)==3 is BTIF (STP_BTIF_IF_TX=2), 4 is SDIO, 1 is UART!
     * ((arg>>4)&0xf) in {1=MANDATORY, 2=FULL}. MT6580 SoC uses BTIF FULL (0x23) or MANDATORY (0x13). */
    unsigned long stp_mode = (2UL << 4) | 3UL;
    int stp_rc = ioctl(s_stpwmt_fd, MTK_WMT_IOCTL_SET_STP_MODE, stp_mode);
    mt_logf("wmt_launcher: SET_STP_MODE(0x%lx BTIF_FULL) -> rc=%d errno=%d\n",
            stp_mode, stp_rc, (stp_rc < 0) ? errno : 0);
    if (stp_rc != 0) {
        stp_mode = (1UL << 4) | 3UL;
        stp_rc = ioctl(s_stpwmt_fd, MTK_WMT_IOCTL_SET_STP_MODE, stp_mode);
        mt_logf("wmt_launcher: SET_STP_MODE(0x%lx BTIF_MAND) fallback -> rc=%d errno=%d\n",
                stp_mode, stp_rc, (stp_rc < 0) ? errno : 0);
    }

    int mif_rc = ioctl(s_stpwmt_fd, MTK_WMT_IOCTL_MERGE_IF_CTRL, (unsigned long)0x6580);
    mt_logf("wmt_launcher: MERGE_IF_CTRL(0x6580) -> rc=%d errno=%d\n",
            mif_rc, (mif_rc < 0) ? errno : 0);

    int pinfo_rc = mt_wmt_send_all_patches(s_stpwmt_fd);
    int pnum_rc = pinfo_rc;

    if (!s_wmt_launcher_tid_started) {
        pthread_t tid;
        pthread_attr_t attr;
        if (pthread_attr_init(&attr) == 0) {
            pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
            if (pthread_create(&tid, &attr, mt_wmt_launcher_thread, NULL) == 0) {
                s_wmt_launcher_tid_started = 1;
            } else {
                mt_logf("wmt_launcher: pthread_create failed errno=%d\n", errno);
            }
            pthread_attr_destroy(&attr);
        }
        mt_time_sleep_ms(50);
    }

    /* Power on WMT/Connsys (LPBK=2 triggers opfunc_pwr_on + srh_patch firmware load) */
    int pwr_rc = ioctl(s_stpwmt_fd, MTK_WMT_IOCTL_LPBK_PWR_CTRL, (unsigned long)2);
    int pwr_err = (pwr_rc < 0) ? errno : 0;
    mt_logf("wmt_launcher: LPBK_PWR_CTRL(2) -> rc=%d errno=%d\n", pwr_rc, pwr_err);
    if (pwr_rc != 0) {
        mt_set_wifi_err("LPBK(2) rc=%d e=%d qchip=0x%x pn=%d cfg=%d stp=%d mif=%d pnum=%d pinfo=%d",
                        pwr_rc, pwr_err, (unsigned)qchip, pn_rc, cfg_rc, stp_rc, mif_rc, pnum_rc, pinfo_rc);
        /* Continue anyway: wmt_chrdev_wifi + /dev/wmtWifi can power on WMT directly */
    }

    s_wmt_configured = 1;
    return 0;
}

static int mt_wifi_ensure_up(void) {
    if (mt_path_exists("/sys/class/net/wlan0")) {
        if (mt_wlan0_set_up(1) == 0) {
            mt_wlan0_refresh_mac();
            s_wifi_hw_up = 1;
            s_wifi_bringup_done = 1;
            mt_set_wifi_err(NULL);
            return 0;
        }
    }

    pthread_mutex_lock(&s_wifi_bringup_mtx);
    if (!mt_path_exists("/sys/class/net/wlan0")) {
        mt_log_raw("wifi bringup: starting MT6580 WMT loader + launcher sequence\n");
        mt_ensure_vendor_and_firmware();

        /* Step 1: Load wmt_drv.ko ONLY first and wait for /dev/wmtdetect */
        if (mt_load_kmod("wmt_drv", "wmt_drv.ko") != 0 ||
            mt_wait_chrdev("/dev/wmtdetect", "wmtdetect", 2000) != 0) {
            mt_set_wifi_err("Step 1 (wmt_drv.ko / /dev/wmtdetect) failed");
            goto out_fail;
        }

        /* Step 2: Pure-C wmt_loader on /dev/wmtdetect -> creates /dev/stpwmt */
        if (mt_wmt_loader_init() != 0) {
            if (!s_wifi_last_err[0]) mt_set_wifi_err("Step 2 (wmt_loader / /dev/stpwmt) failed");
            goto out_fail;
        }

        /* Step 3: Pure-C wmt_launcher on /dev/stpwmt (firmware + STP mode + power on) */
        if (mt_wmt_launcher_init() != 0) {
            if (!s_wifi_last_err[0]) mt_set_wifi_err("Step 3 (wmt_launcher / stpwmt) failed");
            goto out_fail;
        }

        /* Step 4: Load wmt_chrdev_wifi.ko, wait 300ms, ensure /dev/wmtWifi, then load wlan_drv.ko */
        if (mt_load_kmod("wmt_chrdev_wifi", "wmt_chrdev_wifi.ko") != 0) {
            mt_set_wifi_err("Step 4a (wmt_chrdev_wifi.ko) failed");
            goto out_fail;
        }
        mt_time_sleep_ms(300);

        if (mt_wait_chrdev("/dev/wmtWifi", "wmtWifi", 2000) != 0) {
            mt_set_wifi_err("Step 4b (/dev/wmtWifi missing) failed");
            goto out_fail;
        }

        if (mt_load_kmod("wlan_drv", "wlan_drv.ko") != 0 ||
            !mt_proc_module_loaded("wlan_drv")) {
            mt_set_wifi_err("Step 4c (wlan_drv.ko) failed");
            goto out_fail;
        }
        mt_time_sleep_ms(150);

        /* Only if /dev/wmtWifi exists AND wlan_drv loaded cleanly, power on Wi-Fi */
        int wmt_ok = 0;
        int last_werr = 0;
        for (int retry = 0; retry < 5 && !wmt_ok; retry++) {
            int wfd = open("/dev/wmtWifi", O_WRONLY | O_CLOEXEC);
            if (wfd >= 0) {
                ssize_t wr = write(wfd, "1", 1);
                int err = errno;
                mt_logf("wifi bringup: write /dev/wmtWifi '1' -> wr=%d errno=%d\n", (int)wr, err);
                if (wr == 1) {
                    wmt_ok = 1;
                } else {
                    last_werr = err;
                    ssize_t wr_a = write(wfd, "A", 1);
                    int err_a = errno;
                    mt_logf("wifi bringup: write /dev/wmtWifi 'A' -> wr=%d errno=%d\n", (int)wr_a, err_a);
                    if (wr_a == 1) wmt_ok = 1;
                    else last_werr = err_a;
                }
                close(wfd);
            } else {
                last_werr = errno;
                mt_logf("wifi bringup: open /dev/wmtWifi failed errno=%d\n", last_werr);
            }
            if (!wmt_ok) mt_time_sleep_ms(250);
        }

        if (!wmt_ok) {
            mt_set_wifi_err("write /dev/wmtWifi failed errno=%d", last_werr);
            goto out_fail;
        }

        for (int i = 0; i < 50 && !mt_path_exists("/sys/class/net/wlan0"); i++) {
            mt_time_sleep_ms(100);
        }
    }

    int rc = -1;
    if (mt_path_exists("/sys/class/net/wlan0")) {
        int up_rc = mt_wlan0_set_up(1);
        if (up_rc == 0) {
            mt_time_sleep_ms(300);
        } else {
            mt_set_wifi_err("SIOCSIFFLAGS(wlan0 UP) failed");
        }
        mt_wlan0_refresh_mac();
        s_wifi_hw_up = (up_rc == 0) ? 1 : 0;
        if (s_stpwmt_fd >= 0) {
            int off_rc = ioctl(s_stpwmt_fd, MTK_WMT_IOCTL_LPBK_PWR_CTRL, (unsigned long)3);
            mt_logf("wmt_launcher: LPBK_PWR_CTRL(3) post-wifi -> rc=%d\n", off_rc);
        }
        mt_logf("wifi bringup: wlan0 present up_rc=%d mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
                up_rc, s_wlan_mac[0], s_wlan_mac[1], s_wlan_mac[2],
                s_wlan_mac[3], s_wlan_mac[4], s_wlan_mac[5]);
        if (up_rc == 0) {
            mt_set_wifi_err(NULL);
            rc = 0;
        }
    } else {
        mt_set_wifi_err("timeout waiting for /sys/class/net/wlan0 (5s)");
    }

out_done:
    pthread_mutex_lock(&s_wifi_mtx);
    s_wifi_bringup_done = 1;
    pthread_cond_broadcast(&s_wifi_cv);
    pthread_mutex_unlock(&s_wifi_mtx);
    pthread_mutex_unlock(&s_wifi_bringup_mtx);
    return rc;

out_fail:
    rc = -1;
    goto out_done;
}

static int mt_wlan0_wait_and_up(int timeout_ms) {
    (void)timeout_ms;
    return mt_wifi_ensure_up();
}

static int mt_wlan0_get_bssid(uint8_t bssid_out[6]) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct iwreq wrq;
    memset(&wrq, 0, sizeof(wrq));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    int rc = ioctl(fd, SIOCGIWAP, &wrq);
    close(fd);
    if (rc != 0) return -1;
    const uint8_t *b = (const uint8_t *)wrq.u.ap_addr.sa_data;
    int all_zero = 1, all_ff = 1;
    for (int i = 0; i < 6; i++) {
        if (b[i] != 0x00) all_zero = 0;
        if (b[i] != 0xFF) all_ff = 0;
    }
    if (all_zero || all_ff) return -1;
    if (bssid_out) memcpy(bssid_out, b, 6);
    return 0;
}

static int mt_wlan0_operstate_up(void) {
    char st[32] = {0};
    if (mt_read_sysfs_str("/sys/class/net/wlan0/operstate", st, sizeof(st)) == 0 &&
        strcmp(st, "up") == 0) {
        return 1;
    }
    return 0;
}

static int mt_net_present(void) {
    return mt_path_exists("/sys/class/net/wlan0");
}
static int mt_net_wifi_hw(void) {
    return (mt_path_exists("/sys/class/net/wlan0") || mt_path_exists("/dev/wmtWifi") ||
            mt_path_exists("/system/lib/modules/wlan_drv.ko") ||
            mt_path_exists("/lib/modules/wlan_drv.ko") ||
            !s_wifi_bringup_done) ? 1 : 0;
}
static int  mt_net_send(const void *d, uint32_t l) { (void)d; (void)l; return -1; }
static int  mt_net_recv(void *b, uint32_t m) { (void)b; (void)m; return -1; }
static void mt_net_ip4(uint8_t out[4]) {
    if (!out) return;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        struct ifreq ifr;
        memset(&ifr, 0, sizeof(ifr));
        mt_strcpy(ifr.ifr_name, sizeof(ifr.ifr_name), "wlan0");
        if (ioctl(fd, SIOCGIFADDR, &ifr) == 0) {
            struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
            memcpy(out, &sin->sin_addr.s_addr, 4);
            memcpy(s_wlan_ip, out, 4);
            close(fd);
            return;
        }
        close(fd);
    }
    memcpy(out, s_wlan_ip, 4);
}
static void mt_net_netmask(uint8_t out[4]) {
    if (!out) return;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        struct ifreq ifr;
        memset(&ifr, 0, sizeof(ifr));
        mt_strcpy(ifr.ifr_name, sizeof(ifr.ifr_name), "wlan0");
        if (ioctl(fd, SIOCGIFNETMASK, &ifr) == 0) {
            struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_netmask;
            memcpy(out, &sin->sin_addr.s_addr, 4);
            memcpy(s_wlan_mask, out, 4);
            close(fd);
            return;
        }
        close(fd);
    }
    memcpy(out, s_wlan_mask, 4);
}
static void mt_net_gateway(uint8_t out[4]) {
    if (!out) return;
    memcpy(out, s_wlan_gw, 4);
}
static void mt_net_dns(uint8_t out[4]) {
    if (!out) return;
    memcpy(out, s_wlan_dns, 4);
}
static void mt_net_mac(uint8_t out[6]) {
    if (!out) return;
    mt_wlan0_refresh_mac();
    memcpy(out, s_wlan_mac, 6);
}
static int mt_net_link_up(void) {
    if (s_wifi_state == ASI_WIFI_CONNECTED && mt_wlan0_operstate_up()) return 1;
    uint8_t ip[4] = {0};
    mt_net_ip4(ip);
    if (mt_wlan0_operstate_up() && (ip[0] || ip[1] || ip[2] || ip[3])) return 1;
    return 0;
}
static int mt_net_link_type(void) {
    return mt_net_link_up() ? ASI_LINK_WIFI : ASI_LINK_NONE;
}
static int mt_net_configured(void) {
    uint8_t ip[4] = {0};
    mt_net_ip4(ip);
    return (ip[0] || ip[1] || ip[2] || ip[3]) ? 1 : 0;
}

/* =========================================================================
 * Self-contained SHA-1, HMAC-SHA1, PBKDF2-HMAC-SHA1, PRF-512, AES-128 Unwrap
 * ========================================================================= */

typedef struct {
    uint32_t state[5];
    uint64_t count;
    uint8_t  buf[64];
} mt_sha1_ctx_t;

static inline uint32_t mt_rotl32(uint32_t v, int n) {
    return (v << n) | (v >> (32 - n));
}

static void mt_sha1_block(uint32_t st[5], const uint8_t blk[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)blk[i * 4] << 24) | ((uint32_t)blk[i * 4 + 1] << 16) |
               ((uint32_t)blk[i * 4 + 2] << 8) | (uint32_t)blk[i * 4 + 3];
    }
    for (int i = 16; i < 80; i++) {
        w[i] = mt_rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    uint32_t a = st[0], b = st[1], c = st[2], d = st[3], e = st[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d;            k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else             { f = b ^ c ^ d;            k = 0xCA62C1D6u; }
        uint32_t tmp = mt_rotl32(a, 5) + f + e + k + w[i];
        e = d; d = c; c = mt_rotl32(b, 30); b = a; a = tmp;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d; st[4] += e;
}

static void mt_sha1_init(mt_sha1_ctx_t *ctx) {
    ctx->state[0] = 0x67452301u;
    ctx->state[1] = 0xEFCDAB89u;
    ctx->state[2] = 0x98BADCFEu;
    ctx->state[3] = 0x10325476u;
    ctx->state[4] = 0xC3D2E1F0u;
    ctx->count = 0;
}

static void mt_sha1_update(mt_sha1_ctx_t *ctx, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->count += len;
    if (idx > 0 && idx + len >= 64u) {
        size_t fill = 64u - idx;
        memcpy(ctx->buf + idx, p, fill);
        mt_sha1_block(ctx->state, ctx->buf);
        p += fill;
        len -= fill;
        idx = 0;
    }
    while (len >= 64u) {
        mt_sha1_block(ctx->state, p);
        p += 64u;
        len -= 64u;
    }
    if (len > 0) memcpy(ctx->buf + idx, p, len);
}

static void mt_sha1_final(mt_sha1_ctx_t *ctx, uint8_t out[20]) {
    uint64_t bits = ctx->count * 8u;
    uint8_t pad = 0x80u;
    mt_sha1_update(ctx, &pad, 1);
    pad = 0x00u;
    while ((ctx->count & 63u) != 56u) mt_sha1_update(ctx, &pad, 1);
    uint8_t lenbe[8];
    for (int i = 0; i < 8; i++) lenbe[i] = (uint8_t)(bits >> (56 - i * 8));
    mt_sha1_update(ctx, lenbe, 8);
    for (int i = 0; i < 5; i++) {
        out[i * 4]     = (uint8_t)(ctx->state[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        out[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

static void mt_hmac_sha1(const uint8_t *key, size_t klen,
                         const uint8_t *msg, size_t mlen, uint8_t out[20]) {
    uint8_t k0[64], ipad[64], opad[64], inner[20];
    memset(k0, 0, sizeof(k0));
    if (klen > 64u) {
        mt_sha1_ctx_t c;
        mt_sha1_init(&c);
        mt_sha1_update(&c, key, klen);
        mt_sha1_final(&c, k0);
    } else {
        memcpy(k0, key, klen);
    }
    for (int i = 0; i < 64; i++) {
        ipad[i] = k0[i] ^ 0x36u;
        opad[i] = k0[i] ^ 0x5Cu;
    }
    mt_sha1_ctx_t c;
    mt_sha1_init(&c);
    mt_sha1_update(&c, ipad, 64);
    mt_sha1_update(&c, msg, mlen);
    mt_sha1_final(&c, inner);

    mt_sha1_init(&c);
    mt_sha1_update(&c, opad, 64);
    mt_sha1_update(&c, inner, 20);
    mt_sha1_final(&c, out);
}

static void mt_pbkdf2_sha1_pmk(const char *pass, const char *ssid, uint8_t pmk[32]) {
    size_t plen = strlen(pass);
    size_t slen = strlen(ssid);
    if (plen == 64) {
        int all_hex = 1;
        for (size_t i = 0; i < 64; i++) {
            char ch = pass[i];
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) {
                all_hex = 0;
                break;
            }
        }
        if (all_hex) {
            for (int i = 0; i < 32; i++) {
                unsigned b = 0;
                sscanf(pass + i * 2, "%2x", &b);
                pmk[i] = (uint8_t)b;
            }
            return;
        }
    }

    uint8_t sbuf[40];
    if (slen > 32) slen = 32;
    memcpy(sbuf, ssid, slen);
    for (uint32_t blk = 1; blk <= 2; blk++) {
        sbuf[slen]     = (uint8_t)(blk >> 24);
        sbuf[slen + 1] = (uint8_t)(blk >> 16);
        sbuf[slen + 2] = (uint8_t)(blk >> 8);
        sbuf[slen + 3] = (uint8_t)(blk);
        uint8_t u[20], t[20];
        mt_hmac_sha1((const uint8_t *)pass, plen, sbuf, slen + 4, u);
        memcpy(t, u, 20);
        for (int iter = 1; iter < 4096; iter++) {
            mt_hmac_sha1((const uint8_t *)pass, plen, u, 20, u);
            for (int j = 0; j < 20; j++) t[j] ^= u[j];
        }
        size_t off = (blk - 1) * 20;
        size_t cpy = (off + 20 <= 32) ? 20 : (32 - off);
        memcpy(pmk + off, t, cpy);
    }
}

static void mt_prf512(const uint8_t key[32], const char *label,
                      const uint8_t *data, size_t dlen, uint8_t out[64]) {
    uint8_t buf[160];
    size_t llen = strlen(label);
    if (llen + 1 + dlen + 1 > sizeof(buf)) return;
    memcpy(buf, label, llen);
    buf[llen] = 0x00;
    memcpy(buf + llen + 1, data, dlen);
    size_t mlen = llen + 1 + dlen + 1;
    for (uint8_t i = 0; i < 4; i++) {
        buf[mlen - 1] = i;
        uint8_t dig[20];
        mt_hmac_sha1(key, 32, buf, mlen, dig);
        size_t off = (size_t)i * 20u;
        size_t cpy = (off + 20u <= 64u) ? 20u : (64u - off);
        memcpy(out + off, dig, cpy);
    }
}

static const uint8_t k_aes_sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t k_aes_rsbox[256] = {
    0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
    0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
    0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
    0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
    0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
    0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
    0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
    0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
    0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
    0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
    0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
    0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
    0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
    0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
    0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
    0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d
};

static inline uint8_t mt_gf_mul(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1u) p ^= a;
        uint8_t hi = a & 0x80u;
        a <<= 1;
        if (hi) a ^= 0x1Bu;
        b >>= 1;
    }
    return p;
}

static void mt_aes128_dec_block(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
    uint8_t rk[176];
    static const uint8_t rcon[10] = { 0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36 };
    memcpy(rk, key, 16);
    for (int i = 4; i < 44; i++) {
        uint8_t tmp[4];
        memcpy(tmp, rk + (i - 1) * 4, 4);
        if ((i % 4) == 0) {
            uint8_t t = tmp[0];
            tmp[0] = k_aes_sbox[tmp[1]] ^ rcon[i / 4 - 1];
            tmp[1] = k_aes_sbox[tmp[2]];
            tmp[2] = k_aes_sbox[tmp[3]];
            tmp[3] = k_aes_sbox[t];
        }
        for (int j = 0; j < 4; j++) rk[i * 4 + j] = rk[(i - 4) * 4 + j] ^ tmp[j];
    }

    uint8_t s[16];
    memcpy(s, in, 16);
    for (int j = 0; j < 16; j++) s[j] ^= rk[160 + j];

    for (int rnd = 9; rnd >= 0; rnd--) {
        /* InvShiftRows */
        uint8_t t = s[13]; s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
        t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
        t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
        /* InvSubBytes */
        for (int j = 0; j < 16; j++) s[j] = k_aes_rsbox[s[j]];
        /* AddRoundKey */
        for (int j = 0; j < 16; j++) s[j] ^= rk[rnd * 16 + j];
        /* InvMixColumns (skip on round 0) */
        if (rnd > 0) {
            for (int c = 0; c < 4; c++) {
                uint8_t a0 = s[c * 4], a1 = s[c * 4 + 1], a2 = s[c * 4 + 2], a3 = s[c * 4 + 3];
                s[c * 4]     = mt_gf_mul(a0, 14) ^ mt_gf_mul(a1, 11) ^ mt_gf_mul(a2, 13) ^ mt_gf_mul(a3, 9);
                s[c * 4 + 1] = mt_gf_mul(a0, 9)  ^ mt_gf_mul(a1, 14) ^ mt_gf_mul(a2, 11) ^ mt_gf_mul(a3, 13);
                s[c * 4 + 2] = mt_gf_mul(a0, 13) ^ mt_gf_mul(a1, 9)  ^ mt_gf_mul(a2, 14) ^ mt_gf_mul(a3, 11);
                s[c * 4 + 3] = mt_gf_mul(a0, 11) ^ mt_gf_mul(a1, 13) ^ mt_gf_mul(a2, 9)  ^ mt_gf_mul(a3, 14);
            }
        }
    }
    memcpy(out, s, 16);
}

static int mt_aes_unwrap(const uint8_t kek[16], const uint8_t *cipher, size_t n_blocks, uint8_t *plain) {
    if (n_blocks == 0 || n_blocks > 16) return -1;
    uint8_t a[8];
    memcpy(a, cipher, 8);
    memcpy(plain, cipher + 8, n_blocks * 8);
    for (int j = 5; j >= 0; j--) {
        for (size_t i = n_blocks; i >= 1; i--) {
            uint64_t t = (uint64_t)n_blocks * (uint64_t)j + (uint64_t)i;
            uint8_t blk[16], dec[16];
            memcpy(blk, a, 8);
            for (int k = 0; k < 8; k++) blk[k] ^= (uint8_t)(t >> (56 - k * 8));
            memcpy(blk + 8, plain + (i - 1) * 8, 8);
            mt_aes128_dec_block(kek, blk, dec);
            memcpy(a, dec, 8);
            memcpy(plain + (i - 1) * 8, dec + 8, 8);
        }
    }
    for (int i = 0; i < 8; i++) {
        if (a[i] != 0xA6u) return -1;
    }
    return 0;
}

/* =========================================================================
 * WEXT Wi-Fi Scan (SIOCSIWSCAN + SIOCGIWSCAN)
 * ========================================================================= */

typedef struct {
    int  valid;
    char ssid[33];
    int  rssi;
    int  secure;
} mt_scan_item_t;

static void mt_scan_commit(mt_scan_item_t *cur, mt_scan_item_t *list, int *cnt, int cap) {
    if (!cur->valid || !cur->ssid[0]) {
        memset(cur, 0, sizeof(*cur));
        cur->rssi = -80;
        return;
    }
    for (int i = 0; i < *cnt; i++) {
        if (strcmp(list[i].ssid, cur->ssid) == 0) {
            if (cur->rssi > list[i].rssi) list[i].rssi = cur->rssi;
            list[i].secure |= cur->secure;
            memset(cur, 0, sizeof(*cur));
            cur->rssi = -80;
            return;
        }
    }
    if (*cnt < cap) {
        list[*cnt] = *cur;
        (*cnt)++;
    }
    memset(cur, 0, sizeof(*cur));
    cur->rssi = -80;
}

static void mt_parse_wext_ies(const uint8_t *ie, size_t len, int *secure_out) {
    size_t pos = 0;
    while (pos + 2 <= len) {
        uint8_t id = ie[pos];
        uint8_t elen = ie[pos + 1];
        if (pos + 2 + elen > len) break;
        if (id == 0x30u) {
            *secure_out = 1; /* RSN / WPA2 */
        } else if (id == 0xDDu && elen >= 4 &&
                   ie[pos + 2] == 0x00u && ie[pos + 3] == 0x50u &&
                   ie[pos + 4] == 0xF2u && ie[pos + 5] == 0x01u) {
            *secure_out = 1; /* WPA1 */
        }
        pos += 2 + elen;
    }
}

static int mt_net_wifi_scan_once(asi_wifi_net_t *out, int max) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        mt_set_wifi_err("wifi scan socket failed errno=%d", errno);
        return 0;
    }

    struct iwreq wrq;
    int s_rc = -1;
    int s_err = 0;
    for (int trig = 0; trig < 3; trig++) {
        memset(&wrq, 0, sizeof(wrq));
        mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
        s_rc = ioctl(fd, SIOCSIWSCAN, &wrq);
        s_err = errno;
        mt_logf("wifi scan: SIOCSIWSCAN rc=%d errno=%d try=%d\n", s_rc, s_err, trig);
        if (s_rc == 0) break;
        if (s_err != EBUSY && s_err != EAGAIN) {
            mt_set_wifi_err("SIOCSIWSCAN failed errno=%d", s_err);
            close(fd);
            return 0;
        }
        mt_time_sleep_ms(400);
    }

    /* Wait 2.2s so MT6580 Connsys radio completes full 2.4 GHz channel scan */
    mt_time_sleep_ms(2200);

    size_t buflen = 16384;
    uint8_t *buf = (uint8_t *)malloc(buflen);
    if (!buf) {
        close(fd);
        return 0;
    }

    int got_len = -1;
    for (int attempt = 0; attempt < 20; attempt++) {
        memset(&wrq, 0, sizeof(wrq));
        mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
        wrq.u.data.pointer = buf;
        wrq.u.data.length = (uint16_t)(buflen > 65535u ? 65535u : buflen);
        wrq.u.data.flags = 0;
        if (ioctl(fd, SIOCGIWSCAN, &wrq) == 0) {
            int len = (int)wrq.u.data.length;
            mt_logf("wifi scan: SIOCGIWSCAN rc=0 len=%d attempt=%d\n", len, attempt);
            if (len > 0 || attempt >= 10) {
                got_len = len;
                break;
            }
            mt_time_sleep_ms(300);
            continue;
        }
        int err = errno;
        if (err == E2BIG && buflen < 65535u) {
            size_t nlen = buflen * 2u;
            if (nlen > 65535u) nlen = 65535u;
            uint8_t *nb = (uint8_t *)realloc(buf, nlen);
            if (nb) {
                buf = nb;
                buflen = nlen;
                continue;
            }
        }
        if (err == EAGAIN || err == EBUSY) {
            mt_logf("wifi scan: SIOCGIWSCAN pending errno=%d attempt=%d\n", err, attempt);
            mt_time_sleep_ms(300);
            continue;
        }
        mt_set_wifi_err("SIOCGIWSCAN failed errno=%d", err);
        break;
    }
    close(fd);

    if (got_len <= 0) {
        free(buf);
        if (!s_wifi_last_err[0]) mt_set_wifi_err("SIOCGIWSCAN empty result (len=%d)", got_len);
        return 0;
    }

    mt_scan_item_t items[64];
    int item_n = 0;
    mt_scan_item_t cur;
    memset(&cur, 0, sizeof(cur));
    cur.rssi = -80;

    size_t pos = 0;
    while (pos + IW_EV_LCP_LEN <= (size_t)got_len) {
        uint16_t ev_len = 0, ev_cmd = 0;
        memcpy(&ev_len, buf + pos, 2);
        memcpy(&ev_cmd, buf + pos + 2, 2);
        if (ev_len < IW_EV_LCP_LEN || pos + ev_len > (size_t)got_len) break;

        if (ev_cmd == SIOCGIWAP) {
            mt_scan_commit(&cur, items, &item_n, 64);
            cur.valid = 1;
        } else if (ev_cmd == SIOCGIWESSID && ev_len >= IW_EV_POINT_LEN) {
            uint16_t slen = 0, sflags = 0;
            memcpy(&slen, buf + pos + IW_EV_LCP_LEN, 2);
            memcpy(&sflags, buf + pos + IW_EV_LCP_LEN + 2, 2);
            (void)sflags;
            size_t avail = ev_len - IW_EV_POINT_LEN;
            if (slen > avail) slen = (uint16_t)avail;
            if (slen > 32) slen = 32;
            if (slen > 0) {
                memcpy(cur.ssid, buf + pos + IW_EV_POINT_LEN, slen);
                cur.ssid[slen] = '\0';
                if (cur.ssid[0] != '\0') cur.valid = 1;
            }
        } else if (ev_cmd == IWEVQUAL && ev_len >= IW_EV_QUAL_LEN) {
            struct iw_quality q;
            memcpy(&q, buf + pos + IW_EV_LCP_LEN, sizeof(q));
            int rssi = -75;
            if ((q.updated & IW_QUAL_DBM) || q.level > 110) {
                rssi = (int)(int8_t)q.level;
            } else if (q.level > 0) {
                rssi = -95 + ((int)q.level * 65) / 100;
            }
            if (rssi < -95) rssi = -95;
            if (rssi > -25) rssi = -25;
            cur.rssi = rssi;
        } else if (ev_cmd == SIOCGIWENCODE && ev_len >= IW_EV_POINT_LEN) {
            uint16_t eflags = 0;
            memcpy(&eflags, buf + pos + IW_EV_LCP_LEN + 2, 2);
            if (!(eflags & IW_ENCODE_DISABLED)) cur.secure = 1;
        } else if (ev_cmd == IWEVGENIE && ev_len >= IW_EV_POINT_LEN) {
            uint16_t ielen = 0;
            memcpy(&ielen, buf + pos + IW_EV_LCP_LEN, 2);
            size_t avail = ev_len - IW_EV_POINT_LEN;
            if (ielen > avail) ielen = (uint16_t)avail;
            mt_parse_wext_ies(buf + pos + IW_EV_POINT_LEN, ielen, &cur.secure);
        } else if (ev_cmd == IWEVCUSTOM && ev_len >= IW_EV_POINT_LEN) {
            uint16_t clen = 0;
            memcpy(&clen, buf + pos + IW_EV_LCP_LEN, 2);
            size_t avail = ev_len - IW_EV_POINT_LEN;
            if (clen > avail) clen = (uint16_t)avail;
            char ctmp[260];
            size_t cpy = (clen < sizeof(ctmp) - 1) ? clen : (sizeof(ctmp) - 1);
            memcpy(ctmp, buf + pos + IW_EV_POINT_LEN, cpy);
            ctmp[cpy] = '\0';
            if (strstr(ctmp, "wpa_ie=") || strstr(ctmp, "rsn_ie=")) cur.secure = 1;
        }
        pos += ev_len;
    }
    mt_scan_commit(&cur, items, &item_n, 64);
    free(buf);

    /* Sort by signal strength descending */
    for (int i = 0; i < item_n; i++) {
        for (int j = i + 1; j < item_n; j++) {
            if (items[j].rssi > items[i].rssi) {
                mt_scan_item_t tmp = items[i];
                items[i] = items[j];
                items[j] = tmp;
            }
        }
    }

    s_scan_cache_n = (item_n < 32) ? item_n : 32;
    for (int i = 0; i < s_scan_cache_n; i++) {
        mt_strcpy(s_scan_cache[i].ssid, sizeof(s_scan_cache[i].ssid), items[i].ssid);
        s_scan_cache[i].rssi = items[i].rssi;
        s_scan_cache[i].secure = items[i].secure;
    }

    int ret_n = (s_scan_cache_n < max) ? s_scan_cache_n : max;
    for (int i = 0; i < ret_n; i++) {
        out[i] = s_scan_cache[i];
    }
    mt_logf("wifi scan: found %d networks (returning %d)\n", item_n, ret_n);
    if (ret_n > 0) mt_set_wifi_err(NULL);
    return ret_n;
}

static int mt_net_wifi_scan(asi_wifi_net_t *out, int max) {
    if (!out || max <= 0) return 0;
    if (mt_wifi_ensure_up() != 0) {
        if (!s_wifi_last_err[0]) mt_set_wifi_err("wlan0 unavailable after bringup");
        return 0;
    }
    int n = mt_net_wifi_scan_once(out, max);
    if (n == 0) {
        /* Cold MT6580 firmware sometimes completes initial calibration during first scan */
        mt_time_sleep_ms(500);
        n = mt_net_wifi_scan_once(out, max);
    }
    if (n == 0 && !s_wifi_last_err[0]) {
        mt_set_wifi_err("scan returned 0 networks");
    }
    return n;
}

/* =========================================================================
 * Lightweight DHCPv4 Client (AF_PACKET over wlan0 + SIOCSIFADDR/SIOCADDRT)
 * ========================================================================= */

static uint16_t mt_ip_csum(const void *data, size_t len) {
    const uint16_t *w = (const uint16_t *)data;
    uint32_t sum = 0;
    while (len > 1) {
        sum += *w++;
        len -= 2;
    }
    if (len == 1) sum += *(const uint8_t *)w;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum);
}

static int mt_apply_ipv4_config(const uint8_t ip[4], const uint8_t mask[4],
                                const uint8_t gw[4], const uint8_t dns[4]) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    struct ifreq ifr;
    struct sockaddr_in sin;

    memset(&ifr, 0, sizeof(ifr));
    memset(&sin, 0, sizeof(sin));
    mt_strcpy(ifr.ifr_name, sizeof(ifr.ifr_name), "wlan0");
    sin.sin_family = AF_INET;
    memcpy(&sin.sin_addr.s_addr, ip, 4);
    memcpy(&ifr.ifr_addr, &sin, sizeof(sin));
    if (ioctl(fd, SIOCSIFADDR, &ifr) != 0) {
        int err = errno;
        close(fd);
        mt_logf("dhcp: SIOCSIFADDR failed errno=%d\n", err);
        return -1;
    }

    memset(&ifr, 0, sizeof(ifr));
    memset(&sin, 0, sizeof(sin));
    mt_strcpy(ifr.ifr_name, sizeof(ifr.ifr_name), "wlan0");
    sin.sin_family = AF_INET;
    memcpy(&sin.sin_addr.s_addr, mask, 4);
    memcpy(&ifr.ifr_netmask, &sin, sizeof(sin));
    ioctl(fd, SIOCSIFNETMASK, &ifr);

    if (gw[0] || gw[1] || gw[2] || gw[3]) {
        struct rtentry rt;
        memset(&rt, 0, sizeof(rt));
        ((struct sockaddr_in *)&rt.rt_dst)->sin_family = AF_INET;
        ((struct sockaddr_in *)&rt.rt_genmask)->sin_family = AF_INET;
        ((struct sockaddr_in *)&rt.rt_gateway)->sin_family = AF_INET;
        memcpy(&((struct sockaddr_in *)&rt.rt_gateway)->sin_addr.s_addr, gw, 4);
        rt.rt_flags = RTF_UP | RTF_GATEWAY;
        rt.rt_dev = "wlan0";
        ioctl(fd, SIOCDELRT, &rt);
        if (ioctl(fd, SIOCADDRT, &rt) != 0 && errno != EEXIST) {
            mt_logf("dhcp: SIOCADDRT failed errno=%d\n", errno);
        }
    }
    close(fd);

    memcpy(s_wlan_ip, ip, 4);
    memcpy(s_wlan_mask, mask, 4);
    memcpy(s_wlan_gw, gw, 4);
    memcpy(s_wlan_dns, dns, 4);

    FILE *rf = fopen("/tmp/resolv.conf", "w");
    if (rf) {
        if (dns[0] || dns[1] || dns[2] || dns[3]) {
            fprintf(rf, "nameserver %u.%u.%u.%u\n", dns[0], dns[1], dns[2], dns[3]);
        }
        fprintf(rf, "nameserver 8.8.8.8\nnameserver 1.1.1.1\n");
        fclose(rf);
    }

    mt_logf("dhcp: configured wlan0 ip=%u.%u.%u.%u mask=%u.%u.%u.%u gw=%u.%u.%u.%u dns=%u.%u.%u.%u\n",
            ip[0], ip[1], ip[2], ip[3],
            mask[0], mask[1], mask[2], mask[3],
            gw[0], gw[1], gw[2], gw[3],
            dns[0], dns[1], dns[2], dns[3]);
    return 0;
}

static void mt_clear_ipv4_config(void) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        struct ifreq ifr;
        struct sockaddr_in sin;
        memset(&ifr, 0, sizeof(ifr));
        memset(&sin, 0, sizeof(sin));
        mt_strcpy(ifr.ifr_name, sizeof(ifr.ifr_name), "wlan0");
        sin.sin_family = AF_INET;
        memcpy(&ifr.ifr_addr, &sin, sizeof(sin));
        ioctl(fd, SIOCSIFADDR, &ifr);
        close(fd);
    }
    memset(s_wlan_ip, 0, 4);
    memset(s_wlan_mask, 0, 4);
    memset(s_wlan_gw, 0, 4);
    memset(s_wlan_dns, 0, 4);
}

static int mt_dhcpv4_send_pkt(int pfd, unsigned ifidx, uint32_t xid, uint8_t msg_type,
                              const uint8_t req_ip[4], const uint8_t srv_id[4]) {
    uint8_t pkt[20 + 8 + 300];
    memset(pkt, 0, sizeof(pkt));

    uint8_t *ip  = pkt;
    uint8_t *udp = pkt + 20;
    uint8_t *bo  = pkt + 28;

    bo[0] = 1; /* BOOTREQUEST */
    bo[1] = 1; /* HTYPE Ethernet */
    bo[2] = 6; /* HLEN */
    bo[4] = (uint8_t)(xid >> 24);
    bo[5] = (uint8_t)(xid >> 16);
    bo[6] = (uint8_t)(xid >> 8);
    bo[7] = (uint8_t)(xid);
    bo[10] = 0x80u; /* Broadcast flag */
    memcpy(bo + 28, s_wlan_mac, 6);
    bo[236] = 0x63; bo[237] = 0x82; bo[238] = 0x53; bo[239] = 0x63; /* Magic cookie */

    size_t o = 240;
    bo[o++] = 53; bo[o++] = 1; bo[o++] = msg_type; /* DHCP Message Type */
    if (msg_type == 3 && req_ip) {
        bo[o++] = 50; bo[o++] = 4; memcpy(bo + o, req_ip, 4); o += 4;
    }
    if (msg_type == 3 && srv_id && (srv_id[0] || srv_id[1] || srv_id[2] || srv_id[3])) {
        bo[o++] = 54; bo[o++] = 4; memcpy(bo + o, srv_id, 4); o += 4;
    }
    bo[o++] = 55; bo[o++] = 4; bo[o++] = 1; bo[o++] = 3; bo[o++] = 6; bo[o++] = 51;
    bo[o++] = 255;

    size_t dhcp_len = o;
    if (dhcp_len < 248) dhcp_len = 248;
    size_t udp_len = 8 + dhcp_len;
    size_t tot_len = 20 + udp_len;

    /* IPv4 header */
    ip[0] = 0x45;
    ip[2] = (uint8_t)(tot_len >> 8);
    ip[3] = (uint8_t)(tot_len);
    ip[4] = (uint8_t)(xid >> 8);
    ip[5] = (uint8_t)(xid);
    ip[8] = 64;
    ip[9] = 17; /* UDP */
    ip[16] = 255; ip[17] = 255; ip[18] = 255; ip[19] = 255;
    uint16_t csum = mt_ip_csum(ip, 20);
    ip[10] = (uint8_t)(csum & 0xFFu);
    ip[11] = (uint8_t)(csum >> 8);

    /* UDP header */
    udp[0] = 0; udp[1] = 68;
    udp[2] = 0; udp[3] = 67;
    udp[4] = (uint8_t)(udp_len >> 8);
    udp[5] = (uint8_t)(udp_len);

    struct sockaddr_ll sll;
    memset(&sll, 0, sizeof(sll));
    sll.sll_family   = AF_PACKET;
    sll.sll_protocol = htons(ETH_P_IP);
    sll.sll_ifindex  = (int)ifidx;
    sll.sll_halen    = 6;
    memset(sll.sll_addr, 0xFF, 6);

    ssize_t wr = sendto(pfd, pkt, tot_len, 0, (struct sockaddr *)&sll, sizeof(sll));
    return (wr == (ssize_t)tot_len) ? 0 : -1;
}

static int mt_dhcpv4_recv_reply(int pfd, uint32_t xid, uint8_t want_type, int timeout_ms,
                                uint8_t yiaddr[4], uint8_t mask[4],
                                uint8_t gw[4], uint8_t dns[4], uint8_t srv_id[4]) {
    uint64_t deadline = mt_time_ticks_ms() + (uint64_t)timeout_ms;
    uint8_t buf[1500];

    while (mt_time_ticks_ms() < deadline) {
        struct timeval tv;
        uint64_t rem = deadline - mt_time_ticks_ms();
        tv.tv_sec = (time_t)(rem / 1000u);
        tv.tv_usec = (suseconds_t)((rem % 1000u) * 1000u);
        setsockopt(pfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        ssize_t n = recv(pfd, buf, sizeof(buf), 0);
        if (n < 28 + 240) continue;

        if ((buf[0] >> 4) != 4 || buf[9] != 17) continue;
        size_t ihl = (size_t)(buf[0] & 0x0Fu) * 4u;
        if (ihl < 20 || (size_t)n < ihl + 8 + 240) continue;

        const uint8_t *udp = buf + ihl;
        uint16_t dport = (uint16_t)((udp[2] << 8) | udp[3]);
        if (dport != 68) continue;

        const uint8_t *bo = udp + 8;
        size_t bo_len = (size_t)n - (ihl + 8);
        if (bo[0] != 2) continue; /* BOOTREPLY */
        uint32_t rxid = ((uint32_t)bo[4] << 24) | ((uint32_t)bo[5] << 16) |
                        ((uint32_t)bo[6] << 8) | (uint32_t)bo[7];
        if (rxid != xid) continue;
        if (bo[236] != 0x63 || bo[237] != 0x82 || bo[238] != 0x53 || bo[239] != 0x63) continue;

        uint8_t mtype = 0;
        uint8_t t_mask[4] = {255, 255, 255, 0};
        uint8_t t_gw[4]   = {0, 0, 0, 0};
        uint8_t t_dns[4]  = {0, 0, 0, 0};
        uint8_t t_srv[4]  = {0, 0, 0, 0};

        size_t pos = 240;
        while (pos < bo_len) {
            uint8_t opt = bo[pos++];
            if (opt == 0) continue;
            if (opt == 255) break;
            if (pos >= bo_len) break;
            uint8_t olen = bo[pos++];
            if (pos + olen > bo_len) break;
            if (opt == 53 && olen >= 1) mtype = bo[pos];
            else if (opt == 1 && olen >= 4) memcpy(t_mask, bo + pos, 4);
            else if (opt == 3 && olen >= 4) memcpy(t_gw, bo + pos, 4);
            else if (opt == 6 && olen >= 4) memcpy(t_dns, bo + pos, 4);
            else if (opt == 54 && olen >= 4) memcpy(t_srv, bo + pos, 4);
            pos += olen;
        }
        if (mtype == want_type) {
            memcpy(yiaddr, bo + 16, 4);
            memcpy(mask, t_mask, 4);
            memcpy(gw, t_gw, 4);
            if (t_dns[0] || t_dns[1] || t_dns[2] || t_dns[3]) memcpy(dns, t_dns, 4);
            else if (t_gw[0] || t_gw[1] || t_gw[2] || t_gw[3]) memcpy(dns, t_gw, 4);
            else { dns[0] = 8; dns[1] = 8; dns[2] = 8; dns[3] = 8; }
            memcpy(srv_id, t_srv, 4);
            return 0;
        }
    }
    return -1;
}

static int mt_dhcpv4_run(const char *ifname) {
    unsigned ifidx = if_nametoindex(ifname);
    if (ifidx == 0) {
        mt_logf("dhcp: if_nametoindex(%s) failed\n", ifname);
        return -1;
    }
    mt_wlan0_refresh_mac();

    int pfd = socket(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, htons(ETH_P_IP));
    if (pfd < 0) {
        mt_logf("dhcp: AF_PACKET failed errno=%d\n", errno);
        return -1;
    }

    struct sockaddr_ll bind_sll;
    memset(&bind_sll, 0, sizeof(bind_sll));
    bind_sll.sll_family = AF_PACKET;
    bind_sll.sll_protocol = htons(ETH_P_IP);
    bind_sll.sll_ifindex = (int)ifidx;
    if (bind(pfd, (struct sockaddr *)&bind_sll, sizeof(bind_sll)) != 0) {
        int err = errno;
        close(pfd);
        mt_logf("dhcp: AF_PACKET bind failed errno=%d\n", err);
        return -1;
    }

    uint32_t xid = (uint32_t)(mt_time_ticks_ms() ^ 0xA4C71A01u);
    uint8_t ip[4] = {0}, mask[4] = {255, 255, 255, 0}, gw[4] = {0}, dns[4] = {8, 8, 8, 8}, srv[4] = {0};

    for (int attempt = 0; attempt < 3; attempt++) {
        mt_logf("dhcp: sending DHCPDISCOVER (attempt %d, xid=0x%08x)\n", attempt + 1, xid);
        if (mt_dhcpv4_send_pkt(pfd, ifidx, xid, 1, NULL, NULL) == 0 &&
            mt_dhcpv4_recv_reply(pfd, xid, 2, 2200, ip, mask, gw, dns, srv) == 0) {
            mt_logf("dhcp: got DHCPOFFER %u.%u.%u.%u\n", ip[0], ip[1], ip[2], ip[3]);
            for (int r = 0; r < 2; r++) {
                mt_dhcpv4_send_pkt(pfd, ifidx, xid, 3, ip, srv);
                if (mt_dhcpv4_recv_reply(pfd, xid, 5, 2200, ip, mask, gw, dns, srv) == 0) {
                    close(pfd);
                    return mt_apply_ipv4_config(ip, mask, gw, dns);
                }
            }
        }
        xid++;
        mt_time_sleep_ms(300);
    }

    close(pfd);
    mt_log_raw("dhcp: failed to obtain lease\n");
    return -1;
}

static int mt_net_autoconfig(void) {
    if (mt_wlan0_wait_and_up(3000) != 0) return -1;
    return mt_dhcpv4_run("wlan0");
}

/* =========================================================================
 * Wi-Fi Association & WPA/WPA2-PSK (wpa_supplicant + pure-C WEXT fallback)
 * ========================================================================= */

static void mt_wifi_stop_wpa_locked(void) {
    if (s_wpa_pid > 0) {
        pid_t p = s_wpa_pid;
        s_wpa_pid = -1;
        kill(p, SIGTERM);
        for (int i = 0; i < 15; i++) {
            int st = 0;
            if (waitpid(p, &st, WNOHANG) != 0) {
                p = -1;
                break;
            }
            mt_time_sleep_ms(30);
        }
        if (p > 0) {
            kill(p, SIGKILL);
            waitpid(p, NULL, 0);
        }
    }
}

static void mt_wlan0_wext_disassoc(void) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;

    struct iwreq wrq;
    struct iw_mlme mlme;
    memset(&wrq, 0, sizeof(wrq));
    memset(&mlme, 0, sizeof(mlme));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    mlme.cmd = IW_MLME_DISASSOC;
    mlme.reason_code = 3;
    memset(mlme.addr.sa_data, 0xFF, 6);
    wrq.u.data.pointer = &mlme;
    wrq.u.data.length = sizeof(mlme);
    ioctl(fd, SIOCSIWMLME, &wrq);

    memset(&wrq, 0, sizeof(wrq));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    char empty_essid[2] = {0, 0};
    wrq.u.essid.pointer = empty_essid;
    wrq.u.essid.length = 0;
    wrq.u.essid.flags = 0;
    ioctl(fd, SIOCSIWESSID, &wrq);
    close(fd);
}

static int mt_wext_set_auth_val(int fd, int idx, int val) {
    struct iwreq wrq;
    memset(&wrq, 0, sizeof(wrq));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    wrq.u.param.flags = (uint16_t)idx;
    wrq.u.param.value = val;
    return ioctl(fd, SIOCSIWAUTH, &wrq);
}

static int mt_wext_set_essid(int fd, const char *ssid) {
    struct iwreq wrq;
    char sbuf[IW_ESSID_MAX_SIZE + 1];
    memset(&wrq, 0, sizeof(wrq));
    memset(sbuf, 0, sizeof(sbuf));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    size_t slen = strlen(ssid);
    if (slen > IW_ESSID_MAX_SIZE) slen = IW_ESSID_MAX_SIZE;
    memcpy(sbuf, ssid, slen);
    wrq.u.essid.pointer = sbuf;
    wrq.u.essid.length = (uint16_t)slen;
    wrq.u.essid.flags = 1;
    return ioctl(fd, SIOCSIWESSID, &wrq);
}

static int mt_wext_set_key_ext(int fd, uint16_t alg, int idx, int tx_key,
                               const uint8_t *addr, const uint8_t *key, uint16_t klen) {
    uint8_t buf[sizeof(struct iw_encode_ext) + 64];
    memset(buf, 0, sizeof(buf));
    struct iw_encode_ext *ext = (struct iw_encode_ext *)buf;
    ext->alg = alg;
    ext->key_len = klen;
    if (addr) {
        ext->addr.sa_family = 1; /* ARPHRD_ETHER */
        memcpy(ext->addr.sa_data, addr, 6);
    } else {
        ext->addr.sa_family = 1;
        memset(ext->addr.sa_data, 0xFF, 6);
        ext->ext_flags |= IW_ENCODE_EXT_GROUP_KEY;
    }
    if (tx_key) ext->ext_flags |= IW_ENCODE_EXT_SET_TX_KEY;
    if (key && klen > 0 && klen <= 64) memcpy(ext->key, key, klen);

    struct iwreq wrq;
    memset(&wrq, 0, sizeof(wrq));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    wrq.u.encoding.pointer = ext;
    wrq.u.encoding.length = (uint16_t)(sizeof(struct iw_encode_ext) + klen);
    wrq.u.encoding.flags = (uint16_t)((idx + 1) & IW_ENCODE_INDEX);
    return ioctl(fd, SIOCSIWENCODEEXT, &wrq);
}

static int mt_wifi_wext_open_connect(const char *ssid) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    struct iwreq wrq;
    memset(&wrq, 0, sizeof(wrq));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    wrq.u.mode = IW_MODE_INFRA;
    ioctl(fd, SIOCSIWMODE, &wrq);

    memset(&wrq, 0, sizeof(wrq));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    wrq.u.encoding.flags = IW_ENCODE_DISABLED;
    ioctl(fd, SIOCSIWENCODE, &wrq);

    mt_wext_set_auth_val(fd, IW_AUTH_WPA_ENABLED, 0);
    mt_wext_set_auth_val(fd, IW_AUTH_PRIVACY_INVOKED, 0);
    mt_wext_set_auth_val(fd, IW_AUTH_DROP_UNENCRYPTED, 0);

    int rc = mt_wext_set_essid(fd, ssid);
    close(fd);
    if (rc != 0) {
        mt_logf("wifi: SIOCSIWESSID('%s') failed errno=%d\n", ssid, errno);
        return -1;
    }

    for (int i = 0; i < 40; i++) {
        uint8_t bssid[6];
        if (mt_wlan0_get_bssid(bssid) == 0 && mt_wlan0_operstate_up()) {
            mt_logf("wifi: open associated bssid=%02x:%02x:%02x:%02x:%02x:%02x\n",
                    bssid[0], bssid[1], bssid[2], bssid[3], bssid[4], bssid[5]);
            return 0;
        }
        mt_time_sleep_ms(200);
    }
    return -1;
}

static int mt_wpa_ctrl_check_completed(const char *sock_path) {
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;

    struct sockaddr_un local, dest;
    memset(&local, 0, sizeof(local));
    local.sun_family = AF_UNIX;
    snprintf(local.sun_path, sizeof(local.sun_path), "/tmp/wpa_cli_%d", (int)getpid());
    unlink(local.sun_path);
    if (bind(fd, (struct sockaddr *)&local, sizeof(local)) != 0) {
        close(fd);
        return 0;
    }

    memset(&dest, 0, sizeof(dest));
    dest.sun_family = AF_UNIX;
    mt_strcpy(dest.sun_path, sizeof(dest.sun_path), sock_path);

    struct timeval tv = { .tv_sec = 0, .tv_usec = 200000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    int ok = 0;
    if (connect(fd, (struct sockaddr *)&dest, sizeof(dest)) == 0 &&
        send(fd, "STATUS", 6, 0) == 6) {
        char resp[1024];
        ssize_t n = recv(fd, resp, sizeof(resp) - 1, 0);
        if (n > 0) {
            resp[n] = '\0';
            if (strstr(resp, "wpa_state=COMPLETED") != NULL) ok = 1;
        }
    }
    close(fd);
    unlink(local.sun_path);
    return ok;
}

static int mt_wifi_try_wpa_supplicant(const char *ssid, const char *pass) {
    static const char *const k_bins[] = {
        "/system/bin/wpa_supplicant",
        "/system/webkit/sbin/wpa_supplicant",
        "/userdata/local/tmp/wpa_supplicant",
        "/vendor/bin/hw/wpa_supplicant",
        "/system/vendor/bin/hw/wpa_supplicant",
    };
    const char *bin = NULL;
    for (size_t i = 0; i < sizeof(k_bins) / sizeof(k_bins[0]); i++) {
        if (access(k_bins[i], X_OK) == 0) {
            bin = k_bins[i];
            break;
        }
    }
    if (!bin) {
        mt_log_raw("wifi: no external wpa_supplicant binary found, using built-in supplicant\n");
        return -2;
    }

    mt_mkdir_p("/tmp/wpa_ctrl", 0755);
    unlink("/tmp/wpa_ctrl/wlan0");

    uint8_t pmk[32];
    mt_pbkdf2_sha1_pmk(pass, ssid, pmk);
    char pmk_hex[65];
    for (int i = 0; i < 32; i++) sprintf(pmk_hex + i * 2, "%02x", pmk[i]);
    pmk_hex[64] = '\0';

    FILE *cf = fopen("/tmp/wpa_supplicant.conf", "w");
    if (!cf) return -2;
    fprintf(cf, "ctrl_interface=/tmp/wpa_ctrl\nap_scan=1\nnetwork={\n\tssid=\"");
    for (const char *p = ssid; *p; p++) {
        if (*p == '"' || *p == '\\') fputc('\\', cf);
        fputc(*p, cf);
    }
    fprintf(cf, "\"\n\tpsk=%s\n\tkey_mgmt=WPA-PSK\n}\n", pmk_hex);
    fclose(cf);

    pid_t pid = fork();
    if (pid < 0) return -2;
    if (pid == 0) {
        int lfd = open("/tmp/wpa_supplicant.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (lfd >= 0) {
            dup2(lfd, STDOUT_FILENO);
            dup2(lfd, STDERR_FILENO);
            close(lfd);
        }
        char *argv[] = {
            (char *)bin,
            "-iwlan0",
            "-Dnl80211,wext",
            "-c/tmp/wpa_supplicant.conf",
            NULL
        };
        char *envp[] = {
            "PATH=/system/bin:/vendor/bin:/sbin:/bin",
            "LD_LIBRARY_PATH=/system/lib:/vendor/lib:/system/vendor/lib",
            NULL
        };
        execve(bin, argv, envp);
        _exit(127);
    }

    s_wpa_pid = pid;
    mt_logf("wifi: launched %s (pid=%d)\n", bin, (int)pid);

    for (int i = 0; i < 75; i++) {
        int st = 0;
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) {
            s_wpa_pid = -1;
            mt_logf("wifi: wpa_supplicant (%s) exited early (status=0x%x)\n", bin, st);
            return -2;
        }
        if (mt_wpa_ctrl_check_completed("/tmp/wpa_ctrl/wlan0")) {
            mt_log_raw("wifi: wpa_supplicant COMPLETED\n");
            return 0;
        }
        if (i >= 10 && !mt_path_exists("/tmp/wpa_ctrl/wlan0") &&
            mt_wlan0_operstate_up() && mt_wlan0_get_bssid(NULL) == 0) {
            mt_log_raw("wifi: wpa_supplicant associated (no ctrl sock)\n");
            return 0;
        }
        mt_time_sleep_ms(200);
    }

    mt_wifi_stop_wpa_locked();
    mt_set_wifi_err("wpa_supplicant timed out for '%s'", ssid);
    return -1;
}

static int mt_wifi_wext_wpa2_connect(const char *ssid, const char *pass) {
    mt_logf("wifi: starting built-in WEXT WPA2-PSK 4-way handshake for '%s'\n", ssid);

    uint8_t pmk[32];
    mt_pbkdf2_sha1_pmk(pass, ssid, pmk);
    mt_wlan0_refresh_mac();

    unsigned ifidx = if_nametoindex("wlan0");
    if (ifidx == 0) {
        mt_set_wifi_err("if_nametoindex(wlan0) failed");
        return -1;
    }

    int pfd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_PAE));
    if (pfd < 0) {
        mt_set_wifi_err("AF_PACKET(ETH_P_PAE) failed errno=%d", errno);
        return -1;
    }

    struct sockaddr_ll sll;
    memset(&sll, 0, sizeof(sll));
    sll.sll_family   = AF_PACKET;
    sll.sll_protocol = htons(ETH_P_PAE);
    sll.sll_ifindex  = (int)ifidx;
    if (bind(pfd, (struct sockaddr *)&sll, sizeof(sll)) != 0) {
        mt_set_wifi_err("AF_PACKET(ETH_P_PAE) bind failed errno=%d", errno);
        close(pfd);
        return -1;
    }

    int wfd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (wfd < 0) {
        close(pfd);
        return -1;
    }

    struct iwreq wrq;
    memset(&wrq, 0, sizeof(wrq));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    wrq.u.mode = IW_MODE_INFRA;
    ioctl(wfd, SIOCSIWMODE, &wrq);

    mt_wext_set_auth_val(wfd, IW_AUTH_WPA_VERSION, IW_AUTH_WPA_VERSION_WPA2 | IW_AUTH_WPA_VERSION_WPA);
    mt_wext_set_auth_val(wfd, IW_AUTH_CIPHER_PAIRWISE, IW_AUTH_CIPHER_CCMP | IW_AUTH_CIPHER_TKIP);
    mt_wext_set_auth_val(wfd, IW_AUTH_CIPHER_GROUP, IW_AUTH_CIPHER_CCMP | IW_AUTH_CIPHER_TKIP);
    mt_wext_set_auth_val(wfd, IW_AUTH_KEY_MGMT, IW_AUTH_KEY_MGMT_PSK);
    mt_wext_set_auth_val(wfd, IW_AUTH_80211_AUTH_ALG, IW_AUTH_ALG_OPEN_SYSTEM);
    mt_wext_set_auth_val(wfd, IW_AUTH_WPA_ENABLED, 1);
    mt_wext_set_auth_val(wfd, IW_AUTH_DROP_UNENCRYPTED, 1);
    mt_wext_set_auth_val(wfd, IW_AUTH_RX_UNENCRYPTED_EAPOL, 1);

    static const uint8_t k_rsn_ie[22] = {
        0x30, 0x14, 0x01, 0x00,
        0x00, 0x0F, 0xAC, 0x04, /* group: CCMP */
        0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, /* pairwise: CCMP */
        0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, /* akm: PSK */
        0x00, 0x00
    };

    memset(&wrq, 0, sizeof(wrq));
    mt_strcpy(wrq.ifr_name, sizeof(wrq.ifr_name), "wlan0");
    wrq.u.data.pointer = (void *)k_rsn_ie;
    wrq.u.data.length = (uint16_t)sizeof(k_rsn_ie);
    int genie_rc = ioctl(wfd, SIOCSIWGENIE, &wrq);
    mt_logf("wifi: SIOCSIWGENIE(RSN, 22) rc=%d errno=%d\n", genie_rc, (genie_rc < 0) ? errno : 0);

    if (mt_wext_set_essid(wfd, ssid) != 0) {
        mt_set_wifi_err("SIOCSIWESSID('%s') failed errno=%d", ssid, errno);
        close(wfd);
        close(pfd);
        return -1;
    }

    uint8_t snonce[32];
    int ufd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    ssize_t ur = (ufd >= 0) ? read(ufd, snonce, sizeof(snonce)) : -1;
    if (ufd >= 0) close(ufd);
    if (ur != (ssize_t)sizeof(snonce)) {
        for (int i = 0; i < 32; i++) {
            uint64_t t = mt_time_ticks_ms() ^ (uint64_t)(i * 0x9E3779B9u);
            snonce[i] = (uint8_t)(t ^ (t >> 8) ^ s_wlan_mac[i % 6]);
        }
    }

    uint8_t ptk[64], bssid[6];
    memset(ptk, 0, sizeof(ptk));
    memset(bssid, 0, sizeof(bssid));

    int stage = 0; /* 0 = wait Msg1, 1 = wait Msg3 */
    uint64_t deadline = mt_time_ticks_ms() + 10000ULL;
    uint8_t rx[1600];

    while (mt_time_ticks_ms() < deadline) {
        struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
        setsockopt(pfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ssize_t n = recv(pfd, rx, sizeof(rx), 0);
        if (n < 14 + 4 + 95) continue;

        uint16_t ethertype = (uint16_t)((rx[12] << 8) | rx[13]);
        if (ethertype != ETH_P_PAE) continue;

        const uint8_t *ap_mac = rx + 6;
        const uint8_t *eapol  = rx + 14;
        size_t elen = (size_t)n - 14;
        if (eapol[1] != 3) continue; /* EAPOL-Key */

        uint16_t body_len = (uint16_t)((eapol[2] << 8) | eapol[3]);
        if (4u + body_len > elen || body_len < 95) continue;

        const uint8_t *kd = eapol + 4;
        uint16_t key_info = (uint16_t)((kd[1] << 8) | kd[2]);
        int has_ack = (key_info & (1u << 7)) != 0;
        int has_mic = (key_info & (1u << 8)) != 0;
        int has_install = (key_info & (1u << 6)) != 0;
        int key_ver = key_info & 0x07;

        if (stage == 0 && has_ack && !has_mic) {
            /* EAPOL-Key Msg 1/4 */
            memcpy(bssid, ap_mac, 6);
            const uint8_t *anonce = kd + 13;

            uint8_t pdata[76];
            if (memcmp(s_wlan_mac, bssid, 6) < 0) {
                memcpy(pdata, s_wlan_mac, 6); memcpy(pdata + 6, bssid, 6);
            } else {
                memcpy(pdata, bssid, 6); memcpy(pdata + 6, s_wlan_mac, 6);
            }
            if (memcmp(snonce, anonce, 32) < 0) {
                memcpy(pdata + 12, snonce, 32); memcpy(pdata + 44, anonce, 32);
            } else {
                memcpy(pdata + 12, anonce, 32); memcpy(pdata + 44, snonce, 32);
            }
            mt_prf512(pmk, "Pairwise key expansion", pdata, 76, ptk);

            /* Build Msg 2/4 */
            uint8_t tx[256];
            memset(tx, 0, sizeof(tx));
            memcpy(tx, bssid, 6);
            memcpy(tx + 6, s_wlan_mac, 6);
            tx[12] = 0x88; tx[13] = 0x8E;

            uint8_t *oe = tx + 14;
            oe[0] = 1; /* EAPOL v1 */
            oe[1] = 3; /* EAPOL-Key */
            uint16_t kdl = (uint16_t)(95 + sizeof(k_rsn_ie));
            oe[2] = (uint8_t)(kdl >> 8); oe[3] = (uint8_t)(kdl);

            uint8_t *ok = oe + 4;
            ok[0] = kd[0]; /* Key Descriptor Type (2=RSN, 254=WPA) */
            uint16_t kinfo2 = (uint16_t)(key_ver | (1u << 3) | (1u << 8)); /* Pairwise + MIC */
            ok[1] = (uint8_t)(kinfo2 >> 8); ok[2] = (uint8_t)(kinfo2);
            ok[3] = kd[3]; ok[4] = kd[4]; /* Key Length */
            memcpy(ok + 5, kd + 5, 8);    /* Replay Counter */
            memcpy(ok + 13, snonce, 32);  /* SNonce */
            ok[93] = 0; ok[94] = (uint8_t)sizeof(k_rsn_ie);
            memcpy(ok + 95, k_rsn_ie, sizeof(k_rsn_ie));

            uint8_t mic[20];
            mt_hmac_sha1(ptk, 16, oe, 4 + kdl, mic);
            memcpy(ok + 77, mic, 16);

            struct sockaddr_ll dsll;
            memset(&dsll, 0, sizeof(dsll));
            dsll.sll_family   = AF_PACKET;
            dsll.sll_protocol = htons(ETH_P_PAE);
            dsll.sll_ifindex  = (int)ifidx;
            dsll.sll_halen    = 6;
            memcpy(dsll.sll_addr, bssid, 6);
            sendto(pfd, tx, 14 + 4 + kdl, 0, (struct sockaddr *)&dsll, sizeof(dsll));
            stage = 1;
            mt_log_raw("wifi: EAPOL Msg 1/4 -> sent Msg 2/4\n");
        } else if (stage == 1 && has_ack && has_mic && has_install &&
                   memcmp(ap_mac, bssid, 6) == 0) {
            /* EAPOL-Key Msg 3/4 */
            uint16_t kdlen = (uint16_t)((kd[93] << 8) | kd[94]);
            if (95u + kdlen > body_len) continue;

            uint8_t gtk[32];
            int gtk_len = 0, gtk_idx = 1;
            if (kdlen >= 24 && (key_info & (1u << 9))) {
                uint8_t dec[256];
                size_t nblk = (kdlen - 8u) / 8u;
                if (nblk > 0 && nblk * 8u + 8u == kdlen && nblk <= 16u &&
                    mt_aes_unwrap(ptk + 16, kd + 95, nblk, dec) == 0) {
                    size_t dpos = 0, dlen = nblk * 8u;
                    while (dpos + 2 <= dlen) {
                        uint8_t tag = dec[dpos];
                        uint8_t tlen = dec[dpos + 1];
                        if (tag == 0xDDu && tlen >= 6 && dpos + 2 + tlen <= dlen &&
                            dec[dpos + 2] == 0x00u && dec[dpos + 3] == 0x0Fu &&
                            dec[dpos + 4] == 0xACu && dec[dpos + 5] == 0x01u) {
                            gtk_idx = dec[dpos + 6] & 0x03;
                            gtk_len = tlen - 6;
                            if (gtk_len > 32) gtk_len = 32;
                            memcpy(gtk, dec + dpos + 8, (size_t)gtk_len);
                            break;
                        }
                        if (tag == 0xDDu && tlen == 0) break;
                        dpos += 2 + tlen;
                    }
                }
            }

            /* Build Msg 4/4 */
            uint8_t tx[160];
            memset(tx, 0, sizeof(tx));
            memcpy(tx, bssid, 6);
            memcpy(tx + 6, s_wlan_mac, 6);
            tx[12] = 0x88; tx[13] = 0x8E;

            uint8_t *oe = tx + 14;
            oe[0] = 1; oe[1] = 3;
            oe[2] = 0; oe[3] = 95;
            uint8_t *ok = oe + 4;
            ok[0] = kd[0];
            uint16_t kinfo4 = (uint16_t)(key_ver | (1u << 3) | (1u << 8) | (1u << 9));
            ok[1] = (uint8_t)(kinfo4 >> 8); ok[2] = (uint8_t)(kinfo4);
            memcpy(ok + 5, kd + 5, 8);

            uint8_t mic[20];
            mt_hmac_sha1(ptk, 16, oe, 4 + 95, mic);
            memcpy(ok + 77, mic, 16);

            struct sockaddr_ll dsll;
            memset(&dsll, 0, sizeof(dsll));
            dsll.sll_family   = AF_PACKET;
            dsll.sll_protocol = htons(ETH_P_PAE);
            dsll.sll_ifindex  = (int)ifidx;
            dsll.sll_halen    = 6;
            memcpy(dsll.sll_addr, bssid, 6);
            sendto(pfd, tx, 14 + 4 + 95, 0, (struct sockaddr *)&dsll, sizeof(dsll));

            /* Install PTK + GTK */
            uint16_t alg = (key_ver == 1) ? IW_ENCODE_ALG_TKIP : IW_ENCODE_ALG_CCMP;
            uint16_t ptk_len = (key_ver == 1) ? 32u : 16u;
            int ptk_rc = mt_wext_set_key_ext(wfd, alg, 0, 1, bssid, ptk + 32, ptk_len);
            int ptk_err = (ptk_rc < 0) ? errno : 0;
            int gtk_rc = 0, gtk_err = 0;
            if (gtk_len > 0) {
                gtk_rc = mt_wext_set_key_ext(wfd, alg, gtk_idx, 0, NULL, gtk, (uint16_t)gtk_len);
                gtk_err = (gtk_rc < 0) ? errno : 0;
            }
            mt_logf("wifi: EAPOL Msg 3/4 -> sent Msg 4/4, PTK rc=%d(e=%d) GTK rc=%d(e=%d)\n",
                    ptk_rc, ptk_err, gtk_rc, gtk_err);
            close(wfd);
            close(pfd);
            return 0;
        }
    }

    uint8_t cur_bssid[6] = {0};
    int assoc = (mt_wlan0_get_bssid(cur_bssid) == 0);
    mt_set_wifi_err("4-way handshake timeout (stage=%d assoc=%d)", stage, assoc);
    close(wfd);
    close(pfd);
    return -1;
}

static int mt_strcasestr_pos(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return -1;
    size_t hlen = strlen(hay), nlen = strlen(needle);
    if (nlen > hlen) return -1;
    for (size_t i = 0; i + nlen <= hlen; i++) {
        size_t j = 0;
        while (j < nlen && tolower((unsigned char)hay[i + j]) == tolower((unsigned char)needle[j])) {
            j++;
        }
        if (j == nlen) return (int)i;
    }
    return -1;
}

static int mt_token_overlap_score(const char *cand, const char *query) {
    char qbuf[64];
    mt_strcpy(qbuf, sizeof(qbuf), query);
    int matched = 0, total = 0;
    char *p = qbuf;
    while (*p) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        char *tok = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        if (*p) *p++ = '\0';
        total++;
        if (mt_strcasestr_pos(cand, tok) >= 0) {
            matched += (strlen(tok) >= 3) ? 2 : 1;
        }
    }
    return (total > 0) ? matched : 0;
}

static void mt_wifi_resolve_ssid(const char *wanted, char *resolved, size_t cap) {
    if (!resolved || cap == 0) return;
    resolved[0] = '\0';
    if (!wanted || !wanted[0]) return;

    if (s_scan_cache_n == 0) {
        asi_wifi_net_t tmp[32];
        mt_net_wifi_scan(tmp, 32);
    }

    /* 1. Exact match */
    for (int i = 0; i < s_scan_cache_n; i++) {
        if (strcmp(s_scan_cache[i].ssid, wanted) == 0) {
            mt_strcpy(resolved, cap, s_scan_cache[i].ssid);
            return;
        }
    }
    /* 2. Case-insensitive exact match */
    for (int i = 0; i < s_scan_cache_n; i++) {
        if (strcasecmp(s_scan_cache[i].ssid, wanted) == 0) {
            mt_strcpy(resolved, cap, s_scan_cache[i].ssid);
            return;
        }
    }
    /* 3. Case-insensitive substring match (pick strongest RSSI) */
    int best_sub = -1;
    for (int i = 0; i < s_scan_cache_n; i++) {
        if (mt_strcasestr_pos(s_scan_cache[i].ssid, wanted) >= 0 ||
            mt_strcasestr_pos(wanted, s_scan_cache[i].ssid) >= 0) {
            if (best_sub < 0 || s_scan_cache[i].rssi > s_scan_cache[best_sub].rssi) {
                best_sub = i;
            }
        }
    }
    if (best_sub >= 0) {
        mt_strcpy(resolved, cap, s_scan_cache[best_sub].ssid);
        return;
    }
    /* 4. Token-overlap fuzzy match (e.g. "turksat kablonet 2.5 a4ts" -> "Turksat_Kablonet_2.4_A4ts") */
    int best_idx = -1, best_score = 0;
    for (int i = 0; i < s_scan_cache_n; i++) {
        int sc = mt_token_overlap_score(s_scan_cache[i].ssid, wanted);
        if (sc > best_score || (sc == best_score && sc > 0 && best_idx >= 0 &&
                                s_scan_cache[i].rssi > s_scan_cache[best_idx].rssi)) {
            best_score = sc;
            best_idx = i;
        }
    }
    if (best_idx >= 0 && best_score >= 3) {
        mt_logf("wifi: fuzzy-matched '%s' -> '%s' (score=%d)\n",
                wanted, s_scan_cache[best_idx].ssid, best_score);
        mt_strcpy(resolved, cap, s_scan_cache[best_idx].ssid);
        return;
    }

    mt_strcpy(resolved, cap, wanted);
}

static int mt_net_wifi_conn(const char *ssid, const char *pass) {
    if (!ssid || !ssid[0]) {
        mt_set_wifi_err("empty SSID");
        s_wifi_state = ASI_WIFI_FAILED;
        return -1;
    }

    char resolved_ssid[33];
    mt_wifi_resolve_ssid(ssid, resolved_ssid, sizeof(resolved_ssid));

    pthread_mutex_lock(&s_wifi_mtx);
    mt_wifi_stop_wpa_locked();
    mt_wlan0_wext_disassoc();
    mt_clear_ipv4_config();
    s_wifi_state = ASI_WIFI_CONNECTING;
    mt_strcpy(s_wifi_ssid, sizeof(s_wifi_ssid), resolved_ssid);
    pthread_mutex_unlock(&s_wifi_mtx);

    mt_logf("wifi connect: req='%s' resolved='%s' secured=%d\n",
            ssid, resolved_ssid, (pass && pass[0]) ? 1 : 0);

    if (mt_wlan0_wait_and_up(5000) != 0) {
        s_wifi_state = ASI_WIFI_FAILED;
        s_wifi_ssid[0] = '\0';
        return -1;
    }

    int assoc_rc = -1;
    if (!pass || !pass[0]) {
        assoc_rc = mt_wifi_wext_open_connect(resolved_ssid);
    } else {
        assoc_rc = mt_wifi_try_wpa_supplicant(resolved_ssid, pass);
        if (assoc_rc == -2) {
            assoc_rc = mt_wifi_wext_wpa2_connect(resolved_ssid, pass);
        }
    }

    if (assoc_rc != 0) {
        pthread_mutex_lock(&s_wifi_mtx);
        mt_wifi_stop_wpa_locked();
        s_wifi_state = ASI_WIFI_FAILED;
        s_wifi_ssid[0] = '\0';
        pthread_mutex_unlock(&s_wifi_mtx);
        if (!s_wifi_last_err[0]) mt_set_wifi_err("association failed for '%s'", resolved_ssid);
        return -1;
    }

    mt_time_sleep_ms(300);
    if (mt_dhcpv4_run("wlan0") != 0) {
        mt_time_sleep_ms(600);
        if (mt_dhcpv4_run("wlan0") != 0) {
            mt_set_wifi_err("DHCPv4 failed for '%s'", resolved_ssid);
            pthread_mutex_lock(&s_wifi_mtx);
            mt_wifi_stop_wpa_locked();
            mt_wlan0_wext_disassoc();
            s_wifi_state = ASI_WIFI_FAILED;
            s_wifi_ssid[0] = '\0';
            pthread_mutex_unlock(&s_wifi_mtx);
            return -1;
        }
    }

    mt_set_wifi_err(NULL);
    s_wifi_state = ASI_WIFI_CONNECTED;
    mt_logf("wifi connect: CONNECTED to '%s'\n", s_wifi_ssid);
    return 0;
}

static int mt_net_wifi_disconn(void) {
    pthread_mutex_lock(&s_wifi_mtx);
    mt_wifi_stop_wpa_locked();
    mt_wlan0_wext_disassoc();
    mt_clear_ipv4_config();
    s_wifi_state = ASI_WIFI_OFF;
    s_wifi_ssid[0] = '\0';
    pthread_mutex_unlock(&s_wifi_mtx);
    mt_log_raw("wifi: disconnected\n");
    return 0;
}

static int mt_net_wifi_state(void) {
    return s_wifi_state;
}

static const char *mt_net_wifi_ssid(void) {
    return (s_wifi_state == ASI_WIFI_CONNECTED) ? s_wifi_ssid : "";
}

static int mt_read_installed_version(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    FILE *f = fopen("/system/etc/arctian-release", "r");
    if (!f) f = fopen("/etc/arctian-release", "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "ARCTIAN_OS=", 11) == 0) {
                char *v = line + 11;
                size_t n = strlen(v);
                while (n > 0 && (v[n - 1] == '\n' || v[n - 1] == '\r' || v[n - 1] == '"')) {
                    v[--n] = '\0';
                }
                if (*v == '"') v++;
                mt_strcpy(out, cap, v);
                fclose(f);
                return 0;
            }
        }
        fclose(f);
    }
    mt_strcpy(out, cap, ARCTIAN_VERSION_STR);
    return 0;
}

static int mt_ota_check_github(char *tag_out, size_t tag_cap, char *url_out, size_t url_cap) {
    char cur_ver[32];
    mt_read_installed_version(cur_ver, sizeof(cur_ver));
    mt_logf("ota: checking %s (current=%s)\n", ARCTIAN_OTA_API_URL, cur_ver);

    if (tag_out && tag_cap > 0) tag_out[0] = '\0';
    if (url_out && url_cap > 0) url_out[0] = '\0';

    if (!mt_net_link_up()) {
        mt_log_raw("ota: network offline (wlan0 not up)\n");
        return -1;
    }

    if (access("/system/bin/arctian_ota.sh", X_OK) == 0) {
        FILE *p = popen("/system/bin/arctian_ota.sh check", "r");
        if (p) {
            char line[320];
            while (fgets(line, sizeof(line), p)) {
                size_t n = strlen(line);
                while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
                if (strncmp(line, "TAG=", 4) == 0) {
                    mt_strcpy(s_ota_latest_tag, sizeof(s_ota_latest_tag), line + 4);
                } else if (strncmp(line, "URL=", 4) == 0) {
                    mt_strcpy(s_ota_latest_url, sizeof(s_ota_latest_url), line + 4);
                }
            }
            int rc = pclose(p);
            if (rc == 0 && s_ota_latest_tag[0] != '\0') {
                if (tag_out && tag_cap > 0) mt_strcpy(tag_out, tag_cap, s_ota_latest_tag);
                if (url_out && url_cap > 0) mt_strcpy(url_out, url_cap, s_ota_latest_url);
                mt_logf("ota: latest=%s url=%s\n", s_ota_latest_tag, s_ota_latest_url);
                return 0;
            }
        }
    }
    return -1;
}

static pthread_mutex_t s_net_mtx      = PTHREAD_MUTEX_INITIALIZER;
static int             s_net_busy     = 0;
static int             s_net_done_rdy = 0;
static void          (*s_net_fn)(void *)           = NULL;
static asi_net_done_t  s_net_done                  = NULL;
static void           *s_net_user                  = NULL;

static void *mt_net_worker(void *arg) {
    (void)arg;
    void (*fn)(void *) = NULL;
    void *user = NULL;
    pthread_mutex_lock(&s_net_mtx);
    fn = s_net_fn;
    user = s_net_user;
    pthread_mutex_unlock(&s_net_mtx);

    if (fn) fn(user);

    pthread_mutex_lock(&s_net_mtx);
    s_net_busy = 0;
    s_net_done_rdy = 1;
    pthread_mutex_unlock(&s_net_mtx);
    return NULL;
}

static int mt_dns_skip_name(const uint8_t *msg, size_t len, size_t *pos) {
    size_t p = *pos;
    int jumps = 0;
    while (p < len) {
        uint8_t c = msg[p];
        if (c == 0) {
            *pos = p + 1;
            return 0;
        }
        if ((c & 0xC0u) == 0xC0u) {
            if (p + 1 >= len) return -1;
            *pos = p + 2;
            return 0;
        }
        if (c > 63u || p + 1u + c > len || ++jumps > 64) return -1;
        p += 1u + c;
    }
    return -1;
}

static int mt_dns_query_server(const uint8_t srv[4], const char *host, uint8_t ip_out[4]) {
    if (!srv[0] && !srv[1] && !srv[2] && !srv[3]) return -1;

    uint8_t pkt[512];
    memset(pkt, 0, sizeof(pkt));
    uint16_t qid = (uint16_t)(mt_time_ticks_ms() ^ 0x4A19u);
    pkt[0] = (uint8_t)(qid >> 8);
    pkt[1] = (uint8_t)(qid);
    pkt[2] = 0x01; /* RD = 1 */
    pkt[5] = 0x01; /* QDCOUNT = 1 */

    size_t o = 12;
    const char *s = host;
    while (*s) {
        const char *dot = strchr(s, '.');
        size_t llen = dot ? (size_t)(dot - s) : strlen(s);
        if (llen == 0 || llen > 63 || o + 1 + llen + 5 >= sizeof(pkt)) return -1;
        pkt[o++] = (uint8_t)llen;
        memcpy(pkt + o, s, llen);
        o += llen;
        s += llen;
        if (*s == '.') s++;
    }
    pkt[o++] = 0;
    pkt[o++] = 0; pkt[o++] = 1; /* QTYPE = A */
    pkt[o++] = 0; pkt[o++] = 1; /* QCLASS = IN */

    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(53);
    memcpy(&sin.sin_addr.s_addr, srv, 4);

    if (sendto(fd, pkt, o, 0, (struct sockaddr *)&sin, sizeof(sin)) != (ssize_t)o) {
        close(fd);
        return -1;
    }

    uint8_t rx[1024];
    ssize_t n = recv(fd, rx, sizeof(rx), 0);
    close(fd);
    if (n < 12) return -1;
    if (rx[0] != pkt[0] || rx[1] != pkt[1]) return -1;
    if ((rx[2] & 0x80u) == 0 || (rx[3] & 0x0Fu) != 0) return -1;

    uint16_t qdcount = (uint16_t)((rx[4] << 8) | rx[5]);
    uint16_t ancount = (uint16_t)((rx[6] << 8) | rx[7]);
    if (ancount == 0) return -1;

    size_t pos = 12;
    for (uint16_t q = 0; q < qdcount; q++) {
        if (mt_dns_skip_name(rx, (size_t)n, &pos) != 0) return -1;
        if (pos + 4 > (size_t)n) return -1;
        pos += 4;
    }

    for (uint16_t a = 0; a < ancount; a++) {
        if (mt_dns_skip_name(rx, (size_t)n, &pos) != 0) return -1;
        if (pos + 10 > (size_t)n) return -1;
        uint16_t rtype  = (uint16_t)((rx[pos] << 8) | rx[pos + 1]);
        uint16_t rclass = (uint16_t)((rx[pos + 2] << 8) | rx[pos + 3]);
        uint16_t rdlen  = (uint16_t)((rx[pos + 8] << 8) | rx[pos + 9]);
        pos += 10;
        if (pos + rdlen > (size_t)n) return -1;
        if (rtype == 1 && rclass == 1 && rdlen == 4) {
            memcpy(ip_out, rx + pos, 4);
            return 0;
        }
        pos += rdlen;
    }
    return -1;
}

static int mt_net_dns_res(const char *h, uint8_t ip[4]) {
    if (!h || !h[0] || !ip) return -1;
    memset(ip, 0, 4);

    struct in_addr ina;
    if (inet_pton(AF_INET, h, &ina) == 1) {
        memcpy(ip, &ina.s_addr, 4);
        return 0;
    }

    uint8_t srvs[6][4];
    int n_srv = 0;
    if (s_wlan_dns[0] || s_wlan_dns[1] || s_wlan_dns[2] || s_wlan_dns[3]) {
        memcpy(srvs[n_srv++], s_wlan_dns, 4);
    }
    FILE *rf = fopen("/tmp/resolv.conf", "r");
    if (rf) {
        char line[128];
        while (fgets(line, sizeof(line), rf) && n_srv < 4) {
            char ns[64];
            if (sscanf(line, "nameserver %63s", ns) == 1) {
                struct in_addr tmpa;
                if (inet_pton(AF_INET, ns, &tmpa) == 1) {
                    memcpy(srvs[n_srv++], &tmpa.s_addr, 4);
                }
            }
        }
        fclose(rf);
    }
    static const uint8_t k_goog[4] = { 8, 8, 8, 8 };
    static const uint8_t k_cf[4]   = { 1, 1, 1, 1 };
    if (n_srv < 6) memcpy(srvs[n_srv++], k_goog, 4);
    if (n_srv < 6) memcpy(srvs[n_srv++], k_cf, 4);

    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < n_srv; i++) {
            int dup = 0;
            for (int j = 0; j < i; j++) {
                if (memcmp(srvs[i], srvs[j], 4) == 0) { dup = 1; break; }
            }
            if (dup) continue;
            if (mt_dns_query_server(srvs[i], h, ip) == 0) {
                mt_logf("dns: resolved '%s' -> %u.%u.%u.%u\n",
                        h, ip[0], ip[1], ip[2], ip[3]);
                return 0;
            }
        }
    }
    mt_logf("dns: failed to resolve '%s'\n", h);
    return -1;
}

#define MT_TCP_MAX 32
static pthread_mutex_t s_tcp_mtx = PTHREAD_MUTEX_INITIALIZER;
static int s_tcp_fds[MT_TCP_MAX] = {
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
};

static int mt_net_tcp_conn(const uint8_t ip[4], uint16_t p) {
    if (!ip || p == 0) return -1;
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(p);
    memcpy(&sin.sin_addr.s_addr, ip, 4);

    int rc = connect(fd, (struct sockaddr *)&sin, sizeof(sin));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 8000);
        if (pr <= 0) {
            close(fd);
            return -1;
        }
        int so_err = 0;
        socklen_t sl = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &sl) != 0 || so_err != 0) {
            close(fd);
            return -1;
        }
    }

    if (flags >= 0) fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    struct timeval tv = { .tv_sec = 10, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    int slot = -1;
    pthread_mutex_lock(&s_tcp_mtx);
    for (int i = 0; i < MT_TCP_MAX; i++) {
        if (s_tcp_fds[i] < 0) {
            s_tcp_fds[i] = fd;
            slot = i;
            break;
        }
    }
    pthread_mutex_unlock(&s_tcp_mtx);
    if (slot < 0) {
        close(fd);
        return -1;
    }
    return slot;
}

static int mt_tcp_get_fd(int c) {
    if (c < 0 || c >= MT_TCP_MAX) return -1;
    pthread_mutex_lock(&s_tcp_mtx);
    int fd = s_tcp_fds[c];
    pthread_mutex_unlock(&s_tcp_mtx);
    return fd;
}

static int mt_net_tcp_sr(int c, const void *d, uint32_t l) {
    int fd = mt_tcp_get_fd(c);
    if (fd < 0 || !d) return -1;
    ssize_t wr = send(fd, d, (size_t)l, 0);
    return (wr >= 0) ? (int)wr : -1;
}

static int mt_net_tcp_rc(int c, void *b, uint32_t m) {
    int fd = mt_tcp_get_fd(c);
    if (fd < 0 || !b || m == 0) return -1;
    ssize_t rd = recv(fd, b, (size_t)m, 0);
    return (rd >= 0) ? (int)rd : -1;
}

static int mt_net_tcp_close(int c) {
    if (c < 0 || c >= MT_TCP_MAX) return -1;
    pthread_mutex_lock(&s_tcp_mtx);
    int fd = s_tcp_fds[c];
    s_tcp_fds[c] = -1;
    pthread_mutex_unlock(&s_tcp_mtx);
    if (fd >= 0) close(fd);
    return 0;
}

static int mt_net_tcp_state(int c) {
    int fd = mt_tcp_get_fd(c);
    if (fd < 0) return 0;
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN | POLLOUT;
    pfd.revents = 0;
    if (poll(&pfd, 1, 0) >= 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
        return 0;
    }
    return 1;
}

static int mt_http_test(const char *arg, char *out, size_t cap) {
    if (!arg || !arg[0]) {
        snprintf(out, cap, "ERR missing host\n");
        return -1;
    }
    while (*arg == ' ' || *arg == '\t') arg++;

    int use_tls = 1;
    uint16_t port = 443;
    if (strncasecmp(arg, "http://", 7) == 0) {
        arg += 7;
        use_tls = 0;
        port = 80;
    } else if (strncasecmp(arg, "https://", 8) == 0) {
        arg += 8;
        use_tls = 1;
        port = 443;
    }

    char host[128];
    size_t hi = 0;
    while (arg[hi] && arg[hi] != ':' && arg[hi] != '/' && arg[hi] != ' ' && hi + 1 < sizeof(host)) {
        host[hi] = arg[hi];
        hi++;
    }
    host[hi] = '\0';

    if (arg[hi] == ':') {
        unsigned long pv = strtoul(arg + hi + 1, NULL, 10);
        if (pv > 0 && pv <= 65535) {
            port = (uint16_t)pv;
            use_tls = (port == 443) ? 1 : 0;
        }
    }

    if (!host[0]) {
        snprintf(out, cap, "ERR invalid host\n");
        return -1;
    }

    uint8_t ip[4] = {0};
    if (mt_net_dns_res(host, ip) != 0) {
        snprintf(out, cap, "ERR dns_resolve failed for %s\n", host);
        return -1;
    }

    int conn = mt_net_tcp_conn(ip, port);
    if (conn < 0) {
        snprintf(out, cap, "ERR tcp_connect failed %s (%u.%u.%u.%u:%u)\n",
                 host, ip[0], ip[1], ip[2], ip[3], (unsigned)port);
        return -1;
    }

    if (use_tls) {
        /* Minimal TLS 1.2/1.3 ClientHello with SNI to verify real TLS handshake start */
        uint8_t hello[512];
        size_t hlen = strlen(host);
        if (hlen > 200) hlen = 200;

        size_t p = 5;  /* TLS record header at 0..4 */
        size_t hs_start = p;
        hello[p++] = 0x01; /* Handshake: ClientHello */
        size_t hs_len_pos = p;
        p += 3;
        hello[p++] = 0x03; hello[p++] = 0x03; /* Legacy TLS 1.2 */
        for (int i = 0; i < 32; i++) {
            hello[p++] = (uint8_t)(0xA5u ^ (uint8_t)i ^ (uint8_t)(mt_time_ticks_ms() >> (i & 7)));
        }
        hello[p++] = 0x00; /* Session ID len = 0 */
        /* Cipher suites */
        static const uint8_t k_ciphers[] = {
            0x00, 0x0E,
            0x13, 0x01, /* TLS_AES_128_GCM_SHA256 */
            0x13, 0x02, /* TLS_AES_256_GCM_SHA384 */
            0xC0, 0x2F, /* TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256 */
            0xC0, 0x2B, /* TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256 */
            0xC0, 0x30, /* TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384 */
            0x00, 0x9C, /* TLS_RSA_WITH_AES_128_GCM_SHA256 */
            0x00, 0x2F, /* TLS_RSA_WITH_AES_128_CBC_SHA */
        };
        memcpy(hello + p, k_ciphers, sizeof(k_ciphers));
        p += sizeof(k_ciphers);
        hello[p++] = 0x01; hello[p++] = 0x00; /* Compression: null */

        size_t ext_len_pos = p;
        p += 2;
        size_t ext_start = p;

        /* Ext: server_name (0x0000) */
        size_t sni_total = 5u + hlen;
        hello[p++] = 0x00; hello[p++] = 0x00;
        hello[p++] = (uint8_t)(sni_total >> 8); hello[p++] = (uint8_t)(sni_total);
        hello[p++] = (uint8_t)((sni_total - 2u) >> 8); hello[p++] = (uint8_t)(sni_total - 2u);
        hello[p++] = 0x00; /* host_name */
        hello[p++] = (uint8_t)(hlen >> 8); hello[p++] = (uint8_t)(hlen);
        memcpy(hello + p, host, hlen);
        p += hlen;

        /* Ext: supported_groups (0x000a): x25519, secp256r1 */
        static const uint8_t k_groups[] = { 0x00, 0x0A, 0x00, 0x06, 0x00, 0x04, 0x00, 0x1D, 0x00, 0x17 };
        memcpy(hello + p, k_groups, sizeof(k_groups)); p += sizeof(k_groups);

        /* Ext: ec_point_formats (0x000b) */
        static const uint8_t k_ecpf[] = { 0x00, 0x0B, 0x00, 0x02, 0x01, 0x00 };
        memcpy(hello + p, k_ecpf, sizeof(k_ecpf)); p += sizeof(k_ecpf);

        /* Ext: signature_algorithms (0x000d) */
        static const uint8_t k_sig[] = {
            0x00, 0x0D, 0x00, 0x0C, 0x00, 0x0A,
            0x04, 0x03, 0x04, 0x01, 0x05, 0x03, 0x05, 0x01, 0x02, 0x01
        };
        memcpy(hello + p, k_sig, sizeof(k_sig)); p += sizeof(k_sig);

        /* Ext: supported_versions (0x002b): TLS 1.3 + TLS 1.2 */
        static const uint8_t k_vers[] = { 0x00, 0x2B, 0x00, 0x05, 0x04, 0x03, 0x04, 0x03, 0x03 };
        memcpy(hello + p, k_vers, sizeof(k_vers)); p += sizeof(k_vers);

        size_t ext_len = p - ext_start;
        hello[ext_len_pos] = (uint8_t)(ext_len >> 8);
        hello[ext_len_pos + 1] = (uint8_t)(ext_len);

        size_t hs_body_len = p - (hs_start + 4u);
        hello[hs_len_pos]     = (uint8_t)(hs_body_len >> 16);
        hello[hs_len_pos + 1] = (uint8_t)(hs_body_len >> 8);
        hello[hs_len_pos + 2] = (uint8_t)(hs_body_len);

        size_t rec_len = p - 5u;
        hello[0] = 0x16; /* Handshake */
        hello[1] = 0x03; hello[2] = 0x01;
        hello[3] = (uint8_t)(rec_len >> 8);
        hello[4] = (uint8_t)(rec_len);

        int wr = mt_net_tcp_sr(conn, hello, (uint32_t)p);
        uint8_t rx[2048];
        int rd = (wr == (int)p) ? mt_net_tcp_rc(conn, rx, sizeof(rx)) : -1;
        mt_net_tcp_close(conn);

        if (rd >= 6 && rx[0] == 0x16) {
            uint16_t rec_ver = (uint16_t)((rx[1] << 8) | rx[2]);
            uint8_t hs_type = rx[5];
            snprintf(out, cap,
                     "OK host=%s ip=%u.%u.%u.%u port=%u tls_rec=0x%02x ver=0x%04x hs=0x%02x rx_bytes=%d\n",
                     host, ip[0], ip[1], ip[2], ip[3], (unsigned)port,
                     rx[0], rec_ver, hs_type, rd);
            return 0;
        }
        snprintf(out, cap,
                 "ERR tls_check host=%s ip=%u.%u.%u.%u port=%u wr=%d rd=%d\n",
                 host, ip[0], ip[1], ip[2], ip[3], (unsigned)port, wr, rd);
        return -1;
    }

    char req[320];
    int req_len = snprintf(req, sizeof(req),
                           "HEAD / HTTP/1.1\r\nHost: %s\r\nUser-Agent: ArctianOS/1.5\r\nConnection: close\r\n\r\n",
                           host);
    int wr = (req_len > 0) ? mt_net_tcp_sr(conn, req, (uint32_t)req_len) : -1;
    char rx[1024];
    int rd = (wr == req_len) ? mt_net_tcp_rc(conn, rx, sizeof(rx) - 1) : -1;
    mt_net_tcp_close(conn);
    if (rd > 0) {
        rx[rd] = '\0';
        char status_line[128];
        size_t sl = 0;
        while (sl + 1 < sizeof(status_line) && rx[sl] && rx[sl] != '\r' && rx[sl] != '\n') {
            status_line[sl] = rx[sl];
            sl++;
        }
        status_line[sl] = '\0';
        snprintf(out, cap,
                 "OK host=%s ip=%u.%u.%u.%u port=%u status=\"%s\" rx_bytes=%d\n",
                 host, ip[0], ip[1], ip[2], ip[3], (unsigned)port, status_line, rd);
        return 0;
    }
    snprintf(out, cap,
             "ERR http_check host=%s ip=%u.%u.%u.%u port=%u wr=%d rd=%d\n",
             host, ip[0], ip[1], ip[2], ip[3], (unsigned)port, wr, rd);
    return -1;
}

static const char *mt_net_http(const char *u, uint32_t *lo) {
    if (lo) *lo = 0;
    if (u && (strstr(u, "withermen/Arctian-OS/releases") != NULL ||
              strstr(u, "/update.txt") != NULL)) {
        char tag[64], url[256];
        if (mt_ota_check_github(tag, sizeof(tag), url, sizeof(url)) == 0) {
            int n = snprintf(s_ota_http_buf, sizeof(s_ota_http_buf),
                             "{\"tag_name\":\"%s\",\"html_url\":\"%s\"}", tag, url);
            if (n > 0) {
                if (lo) *lo = (uint32_t)n;
                return s_ota_http_buf;
            }
        }
    }
    return NULL;
}
static int mt_net_dl(const char *u, void *d, uint32_t c, uint32_t *lo) { (void)u; (void)d; (void)c; if (lo) *lo = 0; return -1; }
static int mt_net_submit(void (*fn)(void *), asi_net_done_t dn, void *u) {
    if (!fn) return -1;
    pthread_mutex_lock(&s_net_mtx);
    if (s_net_busy) {
        pthread_mutex_unlock(&s_net_mtx);
        return -1;
    }
    s_net_busy = 1;
    s_net_done_rdy = 0;
    s_net_fn = fn;
    s_net_done = dn;
    s_net_user = u;
    pthread_mutex_unlock(&s_net_mtx);

    pthread_t tid;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) == 0) {
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&tid, &attr, mt_net_worker, NULL) == 0) {
            pthread_attr_destroy(&attr);
            return 0;
        }
        pthread_attr_destroy(&attr);
    }
    pthread_mutex_lock(&s_net_mtx);
    s_net_busy = 0;
    pthread_mutex_unlock(&s_net_mtx);
    return -1;
}
static int mt_net_busy_fn(void) {
    pthread_mutex_lock(&s_net_mtx);
    int b = s_net_busy;
    pthread_mutex_unlock(&s_net_mtx);
    return b;
}
static void mt_net_service_fn(void) {
    asi_net_done_t dn = NULL;
    void *user = NULL;
    pthread_mutex_lock(&s_net_mtx);
    if (s_net_done_rdy) {
        s_net_done_rdy = 0;
        dn = s_net_done;
        user = s_net_user;
        s_net_done = NULL;
        s_net_user = NULL;
    }
    pthread_mutex_unlock(&s_net_mtx);
    if (dn) dn(0, user);
}
static void mt_net_cookie_set(const char *h, const char *n, const char *v) { (void)h; (void)n; (void)v; }
static void mt_net_cookie_set2(const char *h, const char *n, const char *v, int s) { (void)h; (void)n; (void)v; (void)s; }
static int  mt_net_sock_i(int a) { (void)a; return -1; }
static int  mt_net_sock_addr(int fd, const uint8_t ip[4], uint16_t p) { (void)fd; (void)ip; (void)p; return -1; }
static int  mt_net_dl_size(const char *u, uint32_t *s) { (void)u; if (s) *s = 0; return -1; }
static int  mt_net_dl_raw(const char *u, uint32_t l, uint32_t *s, uint32_t *c) { (void)u; (void)l; if (s) *s = 0; if (c) *c = 0; return -1; }
static const char *mt_net_http_req(const char *m, const char *u, const char *ct, const char *eh,
                                   const void *b, uint32_t bl, int *st, uint32_t *lo) {
    (void)m; (void)u; (void)ct; (void)eh; (void)b; (void)bl;
    if (st) *st = -1;
    if (lo) *lo = 0;
    return NULL;
}
static uint32_t mt_net_cookie_exp(char *o, uint32_t c) { if (o && c) o[0] = 0; return 0U; }
static int  mt_net_ws_open(const char *u) { (void)u; return -1; }
static int  mt_net_ws_send(int id, const void *d, uint32_t l, int b) { (void)id; (void)d; (void)l; (void)b; return -1; }
static int  mt_net_ws_recv(int id, void *b, uint32_t c, int *ib) { (void)id; (void)b; (void)c; (void)ib; return -1; }
static void mt_net_ws_close(int id) { (void)id; }

static asi_net_t s_net = {
    .present         = mt_net_present,
    .send            = mt_net_send,
    .recv            = mt_net_recv,
    .has             = stub_ret_0,
    .mac             = mt_net_mac,
    .link_type       = mt_net_link_type,
    .link_up         = mt_net_link_up,
    .ip              = mt_net_ip4,
    .netmask         = mt_net_netmask,
    .gateway         = mt_net_gateway,
    .dns             = mt_net_dns,
    .configured      = mt_net_configured,
    .autoconfig      = mt_net_autoconfig,
    .wifi_hw         = mt_net_wifi_hw,
    .wifi_scan       = mt_net_wifi_scan,
    .wifi_connect    = mt_net_wifi_conn,
    .wifi_disconnect = mt_net_wifi_disconn,
    .wifi_state      = mt_net_wifi_state,
    .wifi_ssid       = mt_net_wifi_ssid,
    .poll            = stub_noop,
    .dns_resolve     = mt_net_dns_res,
    .tcp_connect     = mt_net_tcp_conn,
    .tcp_send        = mt_net_tcp_sr,
    .tcp_recv        = mt_net_tcp_rc,
    .tcp_close       = mt_net_tcp_close,
    .tcp_state       = mt_net_tcp_state,
    .http_get        = mt_net_http,
    .https_get       = mt_net_http,
    .download        = mt_net_dl,
    .submit          = mt_net_submit,
    .busy            = mt_net_busy_fn,
    .service         = mt_net_service_fn,
    .last_url        = stub_empty_str,
    .cookie_set      = mt_net_cookie_set,
    .sock_socket     = mt_net_sock_i,
    .sock_bind       = mt_net_sock_addr,
    .sock_listen     = mt_net_sock_i,
    .sock_accept     = mt_net_sock_i,
    .sock_connect    = mt_net_sock_addr,
    .sock_send       = mt_net_tcp_sr,
    .sock_recv       = mt_net_tcp_rc,
    .sock_close      = mt_net_sock_i,
    .sock_state      = mt_net_sock_i,
    .sock_port       = mt_net_sock_i,
    .cookie_set2     = mt_net_cookie_set2,
    .dl_size         = mt_net_dl_size,
    .download_raw    = mt_net_dl_raw,
    .http_request    = mt_net_http_req,
    .cookie_export   = mt_net_cookie_exp,
    .ws_open         = mt_net_ws_open,
    .ws_send         = mt_net_ws_send,
    .ws_recv         = mt_net_ws_recv,
    .ws_state        = mt_net_sock_i,
    .ws_close        = mt_net_ws_close,
};

/* --- Process --- */
static int mt_proc_spawn(const char *n, void (*e)(void *), void *a) { (void)n; (void)e; (void)a; return -1; }
static int mt_proc_exec(void (*e)(void *), void *a) { (void)e; (void)a; return -1; }
static void mt_proc_exit(int c) { (void)c; }
static int mt_proc_wait(int p, int *c) { (void)p; if (c) *c = -1; return -1; }
static int mt_proc_kill(int p) { (void)p; return -1; }
static int mt_proc_getpid(void) { return (int)getpid(); }
static int mt_proc_getppid(void) { return (int)getppid(); }
static int mt_proc_count(void) { return 1; }
static int mt_proc_info(int i, int *pid, char *name, int cap, int *state, int *ppid, int *code) {
    if (i != 0) return -1;
    if (pid) *pid = (int)getpid();
    if (name && cap > 0) mt_strcpy(name, (size_t)cap, "arctian_init");
    if (state) *state = 1;
    if (ppid) *ppid = (int)getppid();
    if (code) *code = 0;
    return 0;
}
static int mt_proc_app_open(const char *t) { (void)t; return -1; }
static int mt_proc_app_open_caps(const char *t, uint32_t c) { (void)t; (void)c; return -1; }
static void mt_proc_app_close(int p, int c) { (void)p; (void)c; }
static int mt_proc_reap(int *c) {
    int st = 0;
    pid_t pid = waitpid(-1, &st, WNOHANG);
    if (pid > 0) {
        if (c) *c = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        return (int)pid;
    }
    return 0;
}
static uint32_t mt_proc_caps_of(int p) { (void)p; return CAP_ALL; }
static int mt_proc_info_ex(int i, asi_proc_info_t *out) {
    if (i != 0 || !out) return -1;
    memset(out, 0, sizeof(*out));
    out->pid = (int)getpid();
    out->ppid = (int)getppid();
    out->state = 1;
    out->caps = CAP_ALL;
    out->flags = ASI_PROC_FLAG_APP;
    out->cpu_ticks = (uint32_t)mt_time_ticks_ms();
    mt_strcpy(out->name, sizeof(out->name), "arctian_init");
    return 0;
}
static uint32_t mt_proc_sys_ticks(void) { return (uint32_t)mt_time_ticks_ms(); }
static int mt_proc_oom_list(asi_oom_app_t *o, int m) { (void)o; (void)m; return 0; }

static asi_proc_t s_proc = {
    .spawn           = mt_proc_spawn,
    .fork            = mt_proc_spawn,
    .exec            = mt_proc_exec,
    .exit            = mt_proc_exit,
    .wait            = mt_proc_wait,
    .kill            = mt_proc_kill,
    .getpid          = mt_proc_getpid,
    .getppid         = mt_proc_getppid,
    .count           = mt_proc_count,
    .info            = mt_proc_info,
    .app_open        = mt_proc_app_open,
    .app_close       = mt_proc_app_close,
    .reap            = mt_proc_reap,
    .app_open_caps   = mt_proc_app_open_caps,
    .caps_of         = mt_proc_caps_of,
    .info_ex         = mt_proc_info_ex,
    .sys_ticks       = mt_proc_sys_ticks,
    .oom_state       = stub_ret_0,
    .oom_freeze_apps = stub_noop,
    .oom_thaw_apps   = stub_noop,
    .oom_list_apps   = mt_proc_oom_list,
    .oom_kill_app    = mt_proc_kill,
};

static asi_lab_t s_lab = {
    .selftest     = stub_ret_0,
    .thread_count = stub_ret_0,
    .shm_count    = stub_ret_0,
    .pipe_test    = stub_ret_0,
};

static uint32_t s_sb_uid = 0;
static uint32_t s_sb_gid = 0;
static void mt_sb_enter(int p) { (void)p; }
static uint32_t mt_sb_cur(void) { return CAP_ALL; }
static int mt_sb_chk(uint32_t c) { (void)c; return 1; }
static void mt_sb_set_uid(int u, int g) { s_sb_uid = (uint32_t)u; s_sb_gid = (uint32_t)g; }
static uint32_t mt_sb_uid(void) { return s_sb_uid; }
static uint32_t mt_sb_gid(void) { return s_sb_gid; }
static void mt_sb_subj_beg(const char *a, const char *b, const char *c, int t) {
    (void)a; (void)b; (void)c; (void)t;
}
static int mt_sb_set_pol(int (*fn)(const char *, int)) { (void)fn; return 0; }
static void mt_sb_set_user(uint16_t u, uint16_t g) { s_sb_uid = u; s_sb_gid = g; }

static asi_sandbox_t s_sandbox = {
    .enter           = mt_sb_enter,
    .leave           = stub_noop,
    .current         = mt_sb_cur,
    .check           = mt_sb_chk,
    .last_error      = stub_ret_0,
    .selftest        = stub_ret_0,
    .set_uid         = mt_sb_set_uid,
    .uid             = mt_sb_uid,
    .gid             = mt_sb_gid,
    .subject_begin   = mt_sb_subj_beg,
    .subject_end     = stub_noop,
    .subject_id      = stub_empty_str,
    .subject_title   = stub_empty_str,
    .subject_home    = stub_empty_str,
    .subject_trusted = stub_ret_0,
    .subject_active  = stub_ret_0,
    .dispatch_begin  = stub_noop,
    .dispatch_end    = stub_noop,
    .dispatch_active = stub_ret_0,
    .set_policy      = mt_sb_set_pol,
    .set_user        = mt_sb_set_user,
};

static int s_audio_vol = 50;
static int mt_audio_play(const void *d, uint32_t l) { (void)d; (void)l; return -1; }
static int mt_audio_set_vol(int p) { s_audio_vol = (p < 0) ? 0 : (p > 100 ? 100 : p); return 0; }
static int mt_audio_get_vol(void) { return s_audio_vol; }
static const char *mt_audio_err(void) { return "no audio"; }
static uint32_t mt_audio_sr(void) { return 44100U; }

static asi_audio_t s_audio = {
    .present     = stub_ret_0,
    .play_wav    = mt_audio_play,
    .stop        = stub_noop,
    .is_playing  = stub_ret_0,
    .set_volume  = mt_audio_set_vol,
    .volume      = mt_audio_get_vol,
    .service     = stub_noop,
    .last_error  = mt_audio_err,
    .sample_rate = mt_audio_sr,
};

static int mt_crypt_pass(const char *p) { (void)p; return -1; }
static int mt_crypt_unlocked(void) { return 1; }
static int mt_crypt_unlock(const char *p) { (void)p; return 0; }
static const char *mt_crypt_status(void) { return "none"; }

static asi_crypt_t s_crypt = {
    .present  = stub_ret_0,
    .unlocked = mt_crypt_unlocked,
    .unlock   = mt_crypt_unlock,
    .setup    = mt_crypt_pass,
    .disable  = mt_crypt_pass,
    .status   = mt_crypt_status,
};

static int mt_fw_set_en(int on) { (void)on; return 0; }
static int mt_fw_rule(int i, asi_fw_rule_t *o) { (void)i; (void)o; return -1; }
static int mt_fw_add(const asi_fw_rule_t *r) { (void)r; return -1; }
static int mt_fw_rem(int i) { (void)i; return -1; }

static asi_firewall_t s_firewall = {
    .enabled     = stub_ret_0,
    .set_enabled = mt_fw_set_en,
    .count       = stub_ret_0,
    .rule        = mt_fw_rule,
    .add         = mt_fw_add,
    .remove      = mt_fw_rem,
    .clear       = stub_ret_0,
    .save        = stub_ret_0,
    .load        = stub_ret_0,
    .selftest    = stub_ret_0,
};

static int mt_spool_sub(const char *n, const void *d, uint32_t l) { (void)n; (void)d; (void)l; return -1; }
static int mt_spool_info(int i, int *id, char *n, int c, uint32_t *l) { (void)i; (void)id; (void)n; (void)c; (void)l; return -1; }
static int mt_spool_can(int id) { (void)id; return -1; }
static int mt_spool_lp(char *o, int c) { if (o && c > 0) o[0] = 0; return -1; }

static asi_spool_t s_spool = {
    .submit    = mt_spool_sub,
    .count     = stub_ret_0,
    .info      = mt_spool_info,
    .cancel    = mt_spool_can,
    .process   = stub_ret_0,
    .last_path = mt_spool_lp,
};

#define MT_LOG_CAP 64
static klog_entry_t s_log_ring[MT_LOG_CAP];
static int          s_log_count = 0;

static void mt_log_write(int level, const char *tag, const char *msg) {
    int idx = s_log_count % MT_LOG_CAP;
    klog_entry_t *e = &s_log_ring[idx];
    e->level = (uint8_t)level;
    e->tick  = (uint32_t)mt_time_ticks_ms();
    mt_strcpy(e->tag, sizeof(e->tag), tag ? tag : "");
    mt_strcpy(e->msg, sizeof(e->msg), msg ? msg : "");
    s_log_count++;
    mt_logf("[%s] %s\n", e->tag, e->msg);
}

static int mt_log_count(void) {
    return (s_log_count < MT_LOG_CAP) ? s_log_count : MT_LOG_CAP;
}

static int mt_log_get(int i, klog_entry_t *out) {
    int cnt = mt_log_count();
    if (!out || i < 0 || i >= cnt) return -1;
    int start = (s_log_count > MT_LOG_CAP) ? (s_log_count - MT_LOG_CAP) : 0;
    *out = s_log_ring[(start + i) % MT_LOG_CAP];
    return 0;
}

static void mt_log_clear(void) { s_log_count = 0; }

static asi_log_t s_log = {
    .write = mt_log_write,
    .count = mt_log_count,
    .get   = mt_log_get,
    .clear = mt_log_clear,
    .flush = stub_ret_0,
};

static const char *const s_dev_names[] = {
    "MediaTek MT6580 ARMv7 Cortex-A7",
    "MTK Display Framebuffer (480x800)",
    "mtk-tpd Capacitive Touchscreen",
    "MT6580 Power Supply / Battery",
    "eMMC Storage (mmcblk0p23 /userdata)",
};

static int mt_dev_count(void) { return (int)(sizeof(s_dev_names) / sizeof(s_dev_names[0])); }
static const char *mt_dev_name(int i) { return (i >= 0 && i < mt_dev_count()) ? s_dev_names[i] : ""; }
static const char *mt_dev_status(int i) {
    if (i == 1) return (s_fb_fd >= 0) ? "OK" : "OFFSCREEN";
    if (i == 2) return (s_touch_fd >= 0) ? "OK" : "NONE";
    if (i == 3) return (mt_pwr_present() ? "OK" : "AC");
    if (i == 4) return (strncmp(s_fs_root, "/tmp", 4) != 0) ? "MOUNTED" : "TMPFS";
    return (i >= 0 && i < mt_dev_count()) ? "OK" : "";
}

static asi_dev_t s_dev = {
    .count  = mt_dev_count,
    .name   = mt_dev_name,
    .status = mt_dev_status,
};

static int   mt_wlf_run_img(const void *im, uint32_t s) { (void)im; (void)s; return -1; }
static int   mt_wlf_run_body(const void *im, uint32_t s, void *b) { (void)im; (void)s; (void)b; return -1; }
static void *mt_wlf_api_body(void *b) { (void)b; return NULL; }
static int   mt_wlf_ev_push(void *b, uint64_t cb, uint64_t u, int64_t w, int64_t k) {
    (void)b; (void)cb; (void)u; (void)w; (void)k; return 0;
}
static void  mt_wlf_app_ex(void *b) { (void)b; }

static asi_wlf_t s_wlf = {
    .run_image      = mt_wlf_run_img,
    .run_image_body = mt_wlf_run_body,
    .api_for_body   = mt_wlf_api_body,
    .event_push     = mt_wlf_ev_push,
    .broker_drain   = stub_noop,
    .app_exited     = mt_wlf_app_ex,
};

static int  mt_px_spawn_path(const char *p, char *const argv[], int argc) {
    (void)p; (void)argv; (void)argc; return -1;
}
static int  mt_px_spawn_mem(const char *n, const uint8_t *e, uint64_t s, char *const argv[], int argc) {
    (void)n; (void)e; (void)s; (void)argv; (void)argc; return -1;
}
static int  mt_px_wait(int pid, int *ex) { (void)pid; if (ex) *ex = -1; return -1; }
static void mt_px_reg_dsk(void *(*o)(int, const char *, uint32_t, uint32_t),
                          void (*b)(void *, int, int32_t, int32_t, int32_t, int32_t),
                          void (*c)(void *)) {
    (void)o; (void)b; (void)c;
}
static int  mt_px_copy_rect(int w, uint32_t *d, uint32_t sp, int32_t x, int32_t y, int32_t wi, int32_t h) {
    (void)w; (void)d; (void)sp; (void)x; (void)y; (void)wi; (void)h; return -1;
}
static void mt_px_push_ev(int w, const arctian_gfx_event_t *ev) { (void)w; (void)ev; }
static int  mt_px_resize(int w, uint32_t wi, uint32_t h) { (void)w; (void)wi; (void)h; return -1; }
static uint32_t mt_px_clip_seq(void) { return 0U; }
static int  mt_px_clip_get(char *o, uint32_t c) { if (o && c) o[0] = 0; return 0; }
static void mt_px_clip_set(const char *s, uint32_t l, uint32_t *so) { (void)s; (void)l; if (so) *so = 0; }
static void mt_px_reg_flags(void (*fn)(void *, uint32_t)) { (void)fn; }

static asi_posix_t s_posix = {
    .spawn_elf_path         = mt_px_spawn_path,
    .spawn_elf_mem          = mt_px_spawn_mem,
    .wait_pid               = mt_px_wait,
    .gfx_register_desktop   = mt_px_reg_dsk,
    .gfx_copy_rect          = mt_px_copy_rect,
    .gfx_push_event         = mt_px_push_ev,
    .gfx_drain              = stub_noop,
    .gfx_resize             = mt_px_resize,
    .clip_seq               = mt_px_clip_seq,
    .clip_get               = mt_px_clip_get,
    .clip_set               = mt_px_clip_set,
    .gfx_register_set_flags = mt_px_reg_flags,
};

static asi_t g_mt6580_asi = {
    .version  = ASI_VERSION,
    .console  = &s_console,
    .mem      = &s_mem,
    .storage  = &s_storage,
    .time     = &s_time,
    .gfx      = &s_gfx,
    .input    = &s_input,
    .system   = &s_system,
    .fs       = &s_fs,
    .net      = &s_net,
    .proc     = &s_proc,
    .lab      = &s_lab,
    .sandbox  = &s_sandbox,
    .audio    = &s_audio,
    .crypt    = &s_crypt,
    .firewall = &s_firewall,
    .power    = &s_power,
    .spool    = &s_spool,
    .log      = &s_log,
    .dev      = &s_dev,
    .wlf      = &s_wlf,
    .posix    = &s_posix,
};

/* =========================================================================
 * PID 1 System Bringup & Entry Point
 * ========================================================================= */

static int mt_is_mounted(const char *mnt) {
    struct stat st_root, st_mnt;
    if (stat("/", &st_root) != 0 || stat(mnt, &st_mnt) != 0) return 0;
    return st_root.st_dev != st_mnt.st_dev;
}

static void *mt_wifi_loader_thread(void *arg) {
    (void)arg;
    mt_wifi_ensure_up();
    return NULL;
}

static void mt_wifi_load_modules(void) {
    pthread_t tid;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) == 0) {
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&tid, &attr, mt_wifi_loader_thread, NULL) == 0) {
            mt_log_raw("wifi module loader started (detached pthread)\n");
        } else {
            mt_log_raw("wifi module loader pthread_create failed\n");
        }
        pthread_attr_destroy(&attr);
    }
}

/* =========================================================================
 * arctian_bridge: USB CDC-ACM Gadget (/dev/ttyGS0) & Debug/Deploy Daemon
 * ========================================================================= */

void __attribute__((weak)) mobile_shell_usb_auth_request(const char *host_id, const char *host_name);

static pthread_mutex_t s_usb_auth_mtx     = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_usb_auth_cv      = PTHREAD_COND_INITIALIZER;
static int             s_usb_auth_decided = 0;
static int             s_usb_auth_allow   = 0;
static int             s_usb_auth_always  = 0;

void mt_usb_auth_decide(int allow, int always) {
    pthread_mutex_lock(&s_usb_auth_mtx);
    s_usb_auth_allow   = allow ? 1 : 0;
    s_usb_auth_always  = (allow && always) ? 1 : 0;
    s_usb_auth_decided = 1;
    pthread_cond_broadcast(&s_usb_auth_cv);
    pthread_mutex_unlock(&s_usb_auth_mtx);
}

void mobile_shell_usb_auth_reply(int allow, int always) {
    mt_usb_auth_decide(allow, always);
}

static int mt_usb_find_ttygs0_dev(unsigned *out_maj, unsigned *out_min) {
    char val[64];
    unsigned maj = 0, min = 0;

    if (mt_read_sysfs_str("/sys/class/tty/ttyGS0/dev", val, sizeof(val)) == 0 &&
        sscanf(val, "%u:%u", &maj, &min) == 2 && maj > 0) {
        if (out_maj) *out_maj = maj;
        if (out_min) *out_min = min;
        return 0;
    }

    DIR *d = opendir("/sys/dev/char");
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char uev_path[256];
            snprintf(uev_path, sizeof(uev_path), "/sys/dev/char/%s/uevent", ent->d_name);
            FILE *f = fopen(uev_path, "r");
            if (!f) continue;
            char line[128];
            unsigned umaj = 0, umin = 0;
            int name_ok = 0;
            while (fgets(line, sizeof(line), f)) {
                size_t ln = strlen(line);
                while (ln > 0 && (line[ln - 1] == '\n' || line[ln - 1] == '\r')) line[--ln] = '\0';
                if (strncmp(line, "DEVNAME=", 8) == 0 && strcmp(line + 8, "ttyGS0") == 0) {
                    name_ok = 1;
                } else if (strncmp(line, "MAJOR=", 6) == 0) {
                    umaj = (unsigned)strtoul(line + 6, NULL, 10);
                } else if (strncmp(line, "MINOR=", 6) == 0) {
                    umin = (unsigned)strtoul(line + 6, NULL, 10);
                }
            }
            fclose(f);
            if (name_ok && umaj > 0) {
                closedir(d);
                if (out_maj) *out_maj = umaj;
                if (out_min) *out_min = umin;
                return 0;
            }
        }
        closedir(d);
    }
    return -1;
}

static int mt_usb_ensure_ttygs0(void) {
    unsigned maj = 0, min = 0;
    if (mt_usb_find_ttygs0_dev(&maj, &min) == 0) {
        dev_t want = makedev(maj, min);
        struct stat st;
        if (stat("/dev/ttyGS0", &st) == 0) {
            if (S_ISCHR(st.st_mode) && st.st_rdev == want) {
                return 0;
            }
            unlink("/dev/ttyGS0");
        }
        if (mknod("/dev/ttyGS0", S_IFCHR | 0660, want) == 0 || errno == EEXIST) {
            mt_logf("usb gadget: /dev/ttyGS0 ready (%u:%u)\n", maj, min);
            return 0;
        }
        mt_logf("usb gadget: mknod /dev/ttyGS0 failed errno=%d\n", errno);
        return -1;
    }
    return mt_path_exists("/dev/ttyGS0") ? 0 : -1;
}

static void mt_usb_gadget_init(void) {
    static const char *const k_base = "/sys/class/android_usb/android0";
    if (!mt_path_exists(k_base)) {
        mt_log_raw("usb gadget: /sys/class/android_usb/android0 not present\n");
        return;
    }

    mt_write_sysfs_str("/sys/class/android_usb/android0/enable", "0");
    mt_write_sysfs_str("/sys/class/android_usb/android0/idVendor", "0E8D");
    if (mt_write_sysfs_str("/sys/class/android_usb/android0/idProduct", "2007") != 0) {
        mt_write_sysfs_str("/sys/class/android_usb/android0/idProduct", "2006");
    }
    mt_write_sysfs_str("/sys/class/android_usb/android0/iManufacturer", "Arctian");
    mt_write_sysfs_str("/sys/class/android_usb/android0/iProduct", "Arctian Mobile");
    mt_write_sysfs_str("/sys/class/android_usb/android0/iSerial", "ARCTIAN-M9");
    mt_write_sysfs_str("/sys/class/android_usb/android0/f_acm/instances", "1");
    if (mt_write_sysfs_str("/sys/class/android_usb/android0/functions", "acm") != 0) {
        mt_write_sysfs_str("/sys/class/android_usb/android0/functions", "acm,adb");
    }
    if (mt_write_sysfs_str("/sys/class/android_usb/android0/enable", "1") != 0) {
        mt_logf("usb gadget: enable=1 failed errno=%d\n", errno);
    }

    for (int i = 0; i < 25; i++) {
        if (mt_usb_ensure_ttygs0() == 0) {
            return;
        }
        mt_time_sleep_ms(40);
    }
    mt_log_raw("usb gadget: ttyGS0 not yet ready after init (bridge will retry)\n");
}

typedef struct {
    uint8_t buf[4096];
    size_t  pos;
    size_t  len;
} mt_usb_rx_t;

static int mt_usb_write_all(int fd, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    size_t off = 0;
    while (off < len) {
        ssize_t wr = write(fd, p + off, len - off);
        if (wr > 0) {
            off += (size_t)wr;
            continue;
        }
        if (wr < 0 && errno == EINTR) continue;
        if (wr < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            poll(&pfd, 1, 200);
            continue;
        }
        return -1;
    }
    return 0;
}

static int mt_usb_write_str(int fd, const char *s) {
    if (!s) return 0;
    return mt_usb_write_all(fd, s, strlen(s));
}

static int mt_usb_refill(int fd, mt_usb_rx_t *rx) {
    rx->pos = 0;
    rx->len = 0;
    for (;;) {
        ssize_t n = read(fd, rx->buf, sizeof(rx->buf));
        if (n > 0) {
            rx->len = (size_t)n;
            return 1;
        }
        if (n == 0) return 0;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            if (poll(&pfd, 1, 250) < 0 && errno != EINTR) return -1;
            continue;
        }
        return -1;
    }
}

static int mt_usb_read_line(int fd, mt_usb_rx_t *rx, char *out, size_t cap) {
    size_t out_n = 0;
    if (!out || cap == 0) return -1;
    for (;;) {
        if (rx->pos >= rx->len) {
            int r = mt_usb_refill(fd, rx);
            if (r <= 0) return r;
        }
        uint8_t c = rx->buf[rx->pos++];
        if (c == '\n') {
            while (out_n > 0 && out[out_n - 1] == '\r') out_n--;
            out[out_n] = '\0';
            return 1;
        }
        if (out_n + 1 < cap) {
            out[out_n++] = (char)c;
        }
    }
}

static int mt_usb_read_exact(int fd, mt_usb_rx_t *rx, void *dst, size_t len) {
    uint8_t *p = (uint8_t *)dst;
    size_t off = 0;
    while (off < len) {
        if (rx->pos < rx->len) {
            size_t avail = rx->len - rx->pos;
            size_t take = (len - off < avail) ? (len - off) : avail;
            memcpy(p + off, rx->buf + rx->pos, take);
            rx->pos += take;
            off += take;
        } else {
            int r = mt_usb_refill(fd, rx);
            if (r <= 0) return -1;
        }
    }
    return 0;
}

static void mt_usb_trusted_path(char *out, size_t cap) {
    if (mt_path_exists("/userdata/arctian")) {
        snprintf(out, cap, "/userdata/arctian/trusted_hosts.cfg");
    } else if (mt_path_exists("/data/arctian")) {
        snprintf(out, cap, "/data/arctian/trusted_hosts.cfg");
    } else {
        snprintf(out, cap, "%s/trusted_hosts.cfg", s_fs_root);
    }
}

static void mt_usb_sanitize_id(const char *in, char *out, size_t cap) {
    size_t j = 0;
    if (in) {
        for (size_t i = 0; in[i] && j + 1 < cap; i++) {
            char c = in[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') {
                out[j++] = c;
            }
        }
    }
    out[j] = '\0';
}

static int mt_usb_is_host_trusted(const char *host_id) {
    if (!host_id || !host_id[0]) return 0;
    static const char *const k_cands[] = {
        "/userdata/arctian/trusted_hosts.cfg",
        "/data/arctian/trusted_hosts.cfg",
    };
    char dyn[320];
    mt_usb_trusted_path(dyn, sizeof(dyn));

    for (int ci = 0; ci < 3; ci++) {
        const char *p = (ci < 2) ? k_cands[ci] : dyn;
        FILE *f = fopen(p, "r");
        if (!f) continue;
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            size_t n = strlen(line);
            while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r' ||
                             line[n - 1] == ' '  || line[n - 1] == '\t')) {
                line[--n] = '\0';
            }
            if (strcmp(line, host_id) == 0) {
                fclose(f);
                return 1;
            }
        }
        fclose(f);
    }
    return 0;
}

static void mt_usb_save_trusted_host(const char *host_id) {
    if (!host_id || !host_id[0] || mt_usb_is_host_trusted(host_id)) return;
    char path[320];
    mt_usb_trusted_path(path, sizeof(path));
    char dir[320];
    mt_strcpy(dir, sizeof(dir), path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = '\0';
        mt_mkdir_p(dir, 0755);
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd >= 0) {
        char line[140];
        int n = snprintf(line, sizeof(line), "%s\n", host_id);
        if (n > 0) {
            ssize_t wr = write(fd, line, (size_t)n);
            (void)wr;
            fsync(fd);
        }
        close(fd);
    }
}

static int mt_usb_handle_hello(int fd, const char *args, int *session_authed) {
    *session_authed = 0;

    while (*args == ' ' || *args == '\t') args++;
    char raw_id[96] = {0};
    char host_id[96] = {0};
    char host_name[96] = {0};

    size_t i = 0;
    while (args[i] && args[i] != ' ' && args[i] != '\t' && i + 1 < sizeof(raw_id)) {
        raw_id[i] = args[i];
        i++;
    }
    raw_id[i] = '\0';
    mt_usb_sanitize_id(raw_id, host_id, sizeof(host_id));
    if (!host_id[0]) {
        mt_usb_write_str(fd, "AUTH_DENIED\n");
        return 0;
    }

    const char *np = args + i;
    while (*np == ' ' || *np == '\t') np++;
    if (*np) {
        mt_strcpy(host_name, sizeof(host_name), np);
    } else {
        mt_strcpy(host_name, sizeof(host_name), "Bilinmeyen Bilgisayar");
    }

    if (mt_usb_is_host_trusted(host_id)) {
        *session_authed = 1;
        mt_logf("usb bridge: trusted host '%s' (%s) auto-authenticated\n", host_id, host_name);
        return mt_usb_write_str(fd, "AUTH_OK\n");
    }

    void (* volatile req_fn)(const char *, const char *) = mobile_shell_usb_auth_request;
    if (!req_fn) {
        mt_log_raw("usb bridge: mobile_shell_usb_auth_request hook unavailable\n");
        return mt_usb_write_str(fd, "AUTH_DENIED\n");
    }

    pthread_mutex_lock(&s_usb_auth_mtx);
    s_usb_auth_decided = 0;
    s_usb_auth_allow   = 0;
    s_usb_auth_always  = 0;
    pthread_mutex_unlock(&s_usb_auth_mtx);

    mt_logf("usb bridge: requesting user trust for '%s' (%s)\n", host_name, host_id);
    req_fn(host_id, host_name);

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 60;

    int allow = 0, always = 0;
    pthread_mutex_lock(&s_usb_auth_mtx);
    while (!s_usb_auth_decided) {
        int rc = pthread_cond_timedwait(&s_usb_auth_cv, &s_usb_auth_mtx, &ts);
        if (rc == ETIMEDOUT) break;
    }
    if (s_usb_auth_decided && s_usb_auth_allow) {
        allow = 1;
        always = s_usb_auth_always;
    }
    pthread_mutex_unlock(&s_usb_auth_mtx);

    if (allow) {
        if (always) {
            mt_usb_save_trusted_host(host_id);
        }
        *session_authed = 1;
        mt_logf("usb bridge: host '%s' authorized (always=%d)\n", host_id, always);
        return mt_usb_write_str(fd, "AUTH_OK\n");
    }

    mt_logf("usb bridge: host '%s' denied or timed out\n", host_id);
    return mt_usb_write_str(fd, "AUTH_DENIED\n");
}

static void mt_usb_send_dmesg(int fd) {
    char ring[4096];
    size_t tail_len = 0;

    int kfd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (kfd >= 0) {
        char rec[1024];
        for (int iter = 0; iter < 4096; iter++) {
            ssize_t n = read(kfd, rec, sizeof(rec) - 1);
            if (n < 0) {
                if (errno == EINTR || errno == EPIPE) continue;
                break;
            }
            if (n == 0) break;
            size_t rlen = (size_t)n;
            if (rlen >= sizeof(ring)) {
                memcpy(ring, rec + (rlen - sizeof(ring)), sizeof(ring));
                tail_len = sizeof(ring);
            } else if (tail_len + rlen <= sizeof(ring)) {
                memcpy(ring + tail_len, rec, rlen);
                tail_len += rlen;
            } else {
                size_t drop = (tail_len + rlen) - sizeof(ring);
                memmove(ring, ring + drop, tail_len - drop);
                memcpy(ring + (tail_len - drop), rec, rlen);
                tail_len = sizeof(ring);
            }
        }
        close(kfd);
    }

    if (tail_len == 0) {
        int cnt = mt_log_count();
        for (int i = 0; i < cnt; i++) {
            klog_entry_t e;
            if (mt_log_get(i, &e) == 0) {
                char line[192];
                int ln = snprintf(line, sizeof(line), "[%u][%s] %s\n",
                                  (unsigned)e.tick, e.tag, e.msg);
                if (ln > 0) {
                    size_t rlen = (size_t)ln;
                    if (rlen < sizeof(ring)) {
                        if (tail_len + rlen > sizeof(ring)) {
                            size_t drop = (tail_len + rlen) - sizeof(ring);
                            memmove(ring, ring + drop, tail_len - drop);
                            tail_len -= drop;
                        }
                        memcpy(ring + tail_len, line, rlen);
                        tail_len += rlen;
                    }
                }
            }
        }
    }

    if (tail_len > 0) {
        mt_usb_write_all(fd, ring, tail_len);
        if (ring[tail_len - 1] != '\n') {
            mt_usb_write_str(fd, "\n");
        }
    }
    mt_usb_write_str(fd, "END\n");
}

static int mt_usb_is_exec_path(const char *path) {
    if (!path) return 0;
    if (strncmp(path, "/system/", 8) == 0) return 1;
    size_t len = strlen(path);
    if (len >= 3 && strcmp(path + len - 3, ".sh") == 0) return 1;
    return 0;
}

static void mt_usb_handle_push(int fd, mt_usb_rx_t *rx, const char *args) {
    while (*args == ' ' || *args == '\t') args++;
    char buf[512];
    mt_strcpy(buf, sizeof(buf), args);
    char *sp = strrchr(buf, ' ');
    if (!sp || sp == buf) {
        mt_usb_write_str(fd, "ERR BAD_ARGS\n");
        return;
    }
    *sp = '\0';
    char *path = buf;
    char *size_str = sp + 1;
    while (*size_str == ' ' || *size_str == '\t') size_str++;

    char *endp = NULL;
    unsigned long long sz = strtoull(size_str, &endp, 10);
    if (endp == size_str || *endp != '\0' || sz > 64ULL * 1024ULL * 1024ULL) {
        mt_usb_write_str(fd, "ERR BAD_SIZE\n");
        return;
    }

    /* Ensure parent directory exists */
    char dir[512];
    mt_strcpy(dir, sizeof(dir), path);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        mt_mkdir_p(dir, 0755);
    }

    char tmp_path[540];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    int out_fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out_fd < 0) {
        char errbuf[128];
        snprintf(errbuf, sizeof(errbuf), "ERR OPEN %d\n", errno);
        mt_usb_write_str(fd, errbuf);
        return;
    }

    if (mt_usb_write_str(fd, "READY\n") != 0) {
        close(out_fd);
        unlink(tmp_path);
        return;
    }

    uint8_t chunk[8192];
    size_t remaining = (size_t)sz;
    int write_err = 0;
    while (remaining > 0) {
        size_t take = (remaining < sizeof(chunk)) ? remaining : sizeof(chunk);
        if (mt_usb_read_exact(fd, rx, chunk, take) != 0) {
            close(out_fd);
            unlink(tmp_path);
            return;
        }
        size_t woff = 0;
        while (woff < take) {
            ssize_t wr = write(out_fd, chunk + woff, take - woff);
            if (wr <= 0) {
                if (wr < 0 && errno == EINTR) continue;
                write_err = errno ? errno : EIO;
                break;
            }
            woff += (size_t)wr;
        }
        remaining -= take;
    }

    fsync(out_fd);
    close(out_fd);

    if (write_err) {
        unlink(tmp_path);
        char errbuf[128];
        snprintf(errbuf, sizeof(errbuf), "ERR WRITE %d\n", write_err);
        mt_usb_write_str(fd, errbuf);
        return;
    }

    if (rename(tmp_path, path) != 0) {
        int e = errno;
        unlink(tmp_path);
        char errbuf[128];
        snprintf(errbuf, sizeof(errbuf), "ERR RENAME %d\n", e);
        mt_usb_write_str(fd, errbuf);
        return;
    }

    chmod(path, mt_usb_is_exec_path(path) ? 0755 : 0644);
    char okbuf[64];
    snprintf(okbuf, sizeof(okbuf), "OK %llu\n", sz);
    mt_usb_write_str(fd, okbuf);
    mt_logf("usb bridge: PUSH %s (%llu bytes)\n", path, sz);
}

static void mt_usb_send_ls(int fd, const char *dir_arg, int send_end) {
    char out[768];
    const char *dir = dir_arg ? dir_arg : "/";
    while (*dir == ' ' || *dir == '\t') dir++;
    if (!dir[0]) dir = "/";

    DIR *d = opendir(dir);
    if (!d) {
        int n = snprintf(out, sizeof(out), "ls: cannot open '%s': errno=%d\n", dir, errno);
        if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
    } else {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
            char full[512];
            if (strcmp(dir, "/") == 0) snprintf(full, sizeof(full), "/%s", ent->d_name);
            else snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
            struct stat st;
            if (lstat(full, &st) == 0) {
                char typ = S_ISDIR(st.st_mode) ? 'd' : (S_ISLNK(st.st_mode) ? 'l' : '-');
                char target[256];
                target[0] = '\0';
                if (S_ISLNK(st.st_mode)) {
                    ssize_t rl = readlink(full, target, sizeof(target) - 1);
                    if (rl > 0) target[rl] = '\0';
                }
                int n;
                if (target[0]) {
                    n = snprintf(out, sizeof(out), "%c %04o %10llu %s -> %s\n",
                                 typ, (unsigned)(st.st_mode & 07777),
                                 (unsigned long long)st.st_size, ent->d_name, target);
                } else {
                    n = snprintf(out, sizeof(out), "%c %04o %10llu %s\n",
                                 typ, (unsigned)(st.st_mode & 07777),
                                 (unsigned long long)st.st_size, ent->d_name);
                }
                if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
            } else {
                int n = snprintf(out, sizeof(out), "? %s\n", ent->d_name);
                if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
            }
        }
        closedir(d);
    }
    if (send_end) mt_usb_write_str(fd, "END\n");
}

static void mt_usb_send_cat(int fd, const char *path_arg) {
    char out[256];
    const char *p = path_arg ? path_arg : "";
    while (*p == ' ' || *p == '\t') p++;
    int cfd = open(p, O_RDONLY | O_CLOEXEC);
    if (cfd < 0) {
        int n = snprintf(out, sizeof(out), "cat: cannot open '%s': errno=%d\n", p, errno);
        if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
        return;
    }
    size_t total = 0;
    char buf[1024];
    int ends_nl = 1;
    ssize_t r;
    while (total < 65536 && (r = read(cfd, buf, sizeof(buf))) > 0) {
        mt_usb_write_all(fd, buf, (size_t)r);
        ends_nl = (buf[r - 1] == '\n');
        total += (size_t)r;
    }
    close(cfd);
    if (!ends_nl) mt_usb_write_str(fd, "\n");
}

static void mt_usb_send_wifi_status(int fd) {
    const char *st = "off";
    if (s_wifi_state == ASI_WIFI_CONNECTED) st = "connected";
    else if (s_wifi_state == ASI_WIFI_CONNECTING) st = "connecting";
    else if (s_wifi_state == ASI_WIFI_FAILED) st = "failed";

    uint8_t ip[4] = {0}, mask[4] = {0};
    mt_net_ip4(ip);
    mt_net_netmask(mask);
    mt_wlan0_refresh_mac();

    char oper[32] = "missing";
    if (mt_path_exists("/sys/class/net/wlan0")) {
        if (mt_read_sysfs_str("/sys/class/net/wlan0/operstate", oper, sizeof(oper)) != 0) {
            mt_strcpy(oper, sizeof(oper), "unknown");
        }
    }

    char mods[512] = "none";
    FILE *mf = fopen("/proc/modules", "r");
    if (mf) {
        char mline[256];
        size_t pos = 0;
        while (fgets(mline, sizeof(mline), mf)) {
            char mname[64];
            if (sscanf(mline, "%63s", mname) == 1) {
                int w = snprintf(mods + pos, sizeof(mods) - pos, "%s%s", pos ? "," : "", mname);
                if (w > 0 && pos + (size_t)w < sizeof(mods)) pos += (size_t)w;
            }
        }
        fclose(mf);
    }

    char out[1536];
    int n = snprintf(out, sizeof(out),
                     "state=%s hw=%d wlan0=%d operstate=%s ssid=%s\n"
                     "ip=%u.%u.%u.%u mask=%u.%u.%u.%u gw=%u.%u.%u.%u dns=%u.%u.%u.%u mac=%02x:%02x:%02x:%02x:%02x:%02x\n"
                     "modules=%s\n"
                     "devs=wmtdetect:%d stpwmt:%d wmtWifi:%d wpa_pid:%d vendor_fw:%d\n"
                     "last_err=%s\n",
                     st, s_wifi_hw_up, mt_path_exists("/sys/class/net/wlan0"), oper,
                     s_wifi_ssid[0] ? s_wifi_ssid : "-",
                     ip[0], ip[1], ip[2], ip[3],
                     mask[0], mask[1], mask[2], mask[3],
                     s_wlan_gw[0], s_wlan_gw[1], s_wlan_gw[2], s_wlan_gw[3],
                     s_wlan_dns[0], s_wlan_dns[1], s_wlan_dns[2], s_wlan_dns[3],
                     s_wlan_mac[0], s_wlan_mac[1], s_wlan_mac[2],
                     s_wlan_mac[3], s_wlan_mac[4], s_wlan_mac[5],
                     mods,
                     mt_path_exists("/dev/wmtdetect"),
                     mt_path_exists("/dev/stpwmt"),
                     mt_path_exists("/dev/wmtWifi"),
                     (int)s_wpa_pid,
                     mt_path_exists("/vendor/firmware/WMT_SOC.cfg"),
                     s_wifi_last_err[0] ? s_wifi_last_err : "none");
    if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
    mt_usb_write_str(fd, "END\n");
}

static void mt_usb_send_wifi_scan(int fd) {
    asi_wifi_net_t nets[32];
    memset(nets, 0, sizeof(nets));
    int cnt = mt_net_wifi_scan(nets, 32);
    char line[256];
    int n = snprintf(line, sizeof(line), "COUNT %d\n", cnt);
    if (n > 0) mt_usb_write_all(fd, line, (size_t)n);
    for (int i = 0; i < cnt; i++) {
        n = snprintf(line, sizeof(line), "NET %d rssi=%d sec=%d ssid=%s\n",
                     i, nets[i].rssi, nets[i].secure, nets[i].ssid);
        if (n > 0) mt_usb_write_all(fd, line, (size_t)n);
    }
    if (cnt == 0 && s_wifi_last_err[0]) {
        n = snprintf(line, sizeof(line), "LAST_ERR %s\n", s_wifi_last_err);
        if (n > 0) mt_usb_write_all(fd, line, (size_t)n);
    }
    mt_usb_write_str(fd, "END\n");
}

static void mt_usb_send_wifi_connect(int fd, const char *args) {
    while (*args == ' ' || *args == '\t') args++;
    char ssid[64] = {0};
    char pass[128] = {0};

    const char *sep = strchr(args, '|');
    if (sep) {
        size_t slen = (size_t)(sep - args);
        if (slen >= sizeof(ssid)) slen = sizeof(ssid) - 1;
        memcpy(ssid, args, slen);
        ssid[slen] = '\0';
        mt_strcpy(pass, sizeof(pass), sep + 1);
    } else {
        mt_strcpy(ssid, sizeof(ssid), args);
    }

    if (!ssid[0]) {
        mt_usb_write_str(fd, "ERR missing SSID\nEND\n");
        return;
    }

    int rc = mt_net_wifi_conn(ssid, pass);
    char out[512];
    if (rc == 0) {
        uint8_t ip[4] = {0};
        mt_net_ip4(ip);
        int n = snprintf(out, sizeof(out),
                         "OK ssid=%s ip=%u.%u.%u.%u gw=%u.%u.%u.%u dns=%u.%u.%u.%u\n",
                         s_wifi_ssid,
                         ip[0], ip[1], ip[2], ip[3],
                         s_wlan_gw[0], s_wlan_gw[1], s_wlan_gw[2], s_wlan_gw[3],
                         s_wlan_dns[0], s_wlan_dns[1], s_wlan_dns[2], s_wlan_dns[3]);
        if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
    } else {
        int n = snprintf(out, sizeof(out), "ERR ssid=%s reason=%s\n",
                         ssid, s_wifi_last_err[0] ? s_wifi_last_err : "connect_failed");
        if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
    }
    mt_usb_write_str(fd, "END\n");
}

static void mt_usb_send_http_test(int fd, const char *host) {
    char report[512];
    mt_http_test(host, report, sizeof(report));
    mt_usb_write_str(fd, report);
    mt_usb_write_str(fd, "END\n");
}

static void mt_usb_handle_exec(int fd, const char *cmd) {
    while (*cmd == ' ' || *cmd == '\t') cmd++;
    char out[512];

    if (strcmp(cmd, "wifi_status") == 0) {
        mt_usb_send_wifi_status(fd);
        return;
    }
    if (strcmp(cmd, "ls") == 0 || strncmp(cmd, "ls ", 3) == 0) {
        mt_usb_send_ls(fd, (cmd[2] == ' ') ? (cmd + 3) : "/", 1);
        return;
    }
    if (strncmp(cmd, "cat ", 4) == 0) {
        mt_usb_send_cat(fd, cmd + 4);
        mt_usb_write_str(fd, "END\n");
        return;
    }
    if (strcmp(cmd, "modules") == 0) {
        mt_usb_send_cat(fd, "/proc/modules");
        mt_usb_write_str(fd, "END\n");
        return;
    }
    if (strcmp(cmd, "mounts") == 0) {
        mt_usb_send_cat(fd, "/proc/mounts");
        mt_usb_write_str(fd, "END\n");
        return;
    }
    if (strcmp(cmd, "resolv") == 0) {
        mt_usb_send_cat(fd, "/tmp/resolv.conf");
        mt_usb_write_str(fd, "END\n");
        return;
    }
    if (mt_path_exists("/system/webkit/bin/busybox") || mt_path_exists("/system/bin/sh") || mt_path_exists("/bin/sh")) {
        int pfd[2];
        if (pipe(pfd) != 0) {
            int n = snprintf(out, sizeof(out), "pipe failed: errno=%d\nEND\n", errno);
            if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
            return;
        }
        pid_t pid = fork();
        if (pid == 0) {
            close(pfd[0]);
            dup2(pfd[1], 1);
            dup2(pfd[1], 2);
            close(pfd[1]);
            setenv("PATH", "/system/webkit/bin:/system/webkit/usr/bin:/system/bin:/bin:/usr/bin", 1);
            setenv("LD_LIBRARY_PATH", "/system/webkit/lib:/system/webkit/usr/lib", 1);
            if (mt_path_exists("/system/webkit/bin/busybox")) {
                execl("/system/webkit/bin/busybox", "sh", "-c", cmd, (char *)NULL);
            }
            if (mt_path_exists("/system/bin/sh")) {
                execl("/system/bin/sh", "sh", "-c", cmd, (char *)NULL);
            }
            execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
            _exit(127);
        }
        close(pfd[1]);
        int ends_nl = 1;
        if (pid > 0) {
            char buf[1024];
            ssize_t r;
            while ((r = read(pfd[0], buf, sizeof(buf))) > 0) {
                mt_usb_write_all(fd, buf, (size_t)r);
                ends_nl = (buf[r - 1] == '\n');
            }
            int st = 0;
            waitpid(pid, &st, 0);
        } else {
            int n = snprintf(out, sizeof(out), "fork failed: errno=%d\n", errno);
            if (n > 0) mt_usb_write_all(fd, out, (size_t)n);
        }
        close(pfd[0]);
        if (!ends_nl) mt_usb_write_str(fd, "\n");
        mt_usb_write_str(fd, "END\n");
        return;
    }

    mt_usb_write_str(fd, "ERR: shell unavailable; built-ins: wifi_status, ls [dir], cat <file>, modules, mounts, resolv\nEND\n");
}

static int bridge_handle_cmd(int fd, mt_usb_rx_t *rx, const char *line) {
    if (strcmp(line, "PING") == 0) {
        return mt_usb_write_str(fd, "PONG\n");
    }
    if (strcmp(line, "INFO") == 0) {
        mt_power_refresh(0);
        char ver[48] = {0};
        mt_read_installed_version(ver, sizeof(ver));
        if (!ver[0]) mt_strcpy(ver, sizeof(ver), "1.5.1");
        int pct = (s_pwr_cached_pct >= 0) ? s_pwr_cached_pct : 100;
        const char *wst = "off";
        if (s_wifi_state == ASI_WIFI_CONNECTED) wst = "connected";
        else if (s_wifi_state == ASI_WIFI_CONNECTING) wst = "connecting";
        else if (s_wifi_state == ASI_WIFI_FAILED) wst = "failed";
        char resp[256];
        snprintf(resp, sizeof(resp),
                 "INFO version=%s arch=armv7l device=M9_MT6580 fb=%dx%d battery=%d%% wifi=%s\n",
                 ver, s_fb_w, s_fb_h, pct, wst);
        return mt_usb_write_str(fd, resp);
    }
    if (strcmp(line, "REBOOT_BOOTLOADER") == 0) {
        mt_usb_write_str(fd, "OK\n");
        tcdrain(fd);
        mt_time_sleep_ms(80);
        mt_reboot_bootloader();
        return 0;
    }
    if (strcmp(line, "REBOOT") == 0) {
        mt_usb_write_str(fd, "OK\n");
        tcdrain(fd);
        mt_time_sleep_ms(80);
        mt_sys_reboot();
        return 0;
    }
    if (strcmp(line, "DMESG") == 0) {
        mt_usb_send_dmesg(fd);
        return 0;
    }
    if (strcmp(line, "WIFI_STATUS") == 0) {
        mt_usb_send_wifi_status(fd);
        return 0;
    }
    if (strcmp(line, "WIFI_SCAN") == 0) {
        mt_usb_send_wifi_scan(fd);
        return 0;
    }
    if (strncmp(line, "WIFI_CONNECT ", 13) == 0) {
        mt_usb_send_wifi_connect(fd, line + 13);
        return 0;
    }
    if (strncmp(line, "HTTP_TEST ", 10) == 0) {
        mt_usb_send_http_test(fd, line + 10);
        return 0;
    }
    if (strcmp(line, "LS") == 0 || strncmp(line, "LS ", 3) == 0) {
        mt_usb_send_ls(fd, (line[2] == ' ') ? (line + 3) : "/", 1);
        return 0;
    }
    if (strncmp(line, "SHELL ", 6) == 0) {
        mt_usb_handle_exec(fd, line + 6);
        return 0;
    }
    if (strncmp(line, "PUSH ", 5) == 0) {
        mt_usb_handle_push(fd, rx, line + 5);
        return 0;
    }
    if (strncmp(line, "EXEC ", 5) == 0) {
        mt_usb_handle_exec(fd, line + 5);
        return 0;
    }
    if (strcmp(line, "SCREENCAP") == 0) {
        if (!s_backbuf || s_fb_w <= 0 || s_fb_h <= 0) {
            return mt_usb_write_str(fd, "ERR NO_FB\n");
        }
        char hdr[64];
        snprintf(hdr, sizeof(hdr), "RAW %d %d\n", s_fb_w, s_fb_h);
        if (mt_usb_write_str(fd, hdr) != 0) return -1;
        size_t raw_bytes = (size_t)s_fb_w * (size_t)s_fb_h * 4U;
        return mt_usb_write_all(fd, s_backbuf, raw_bytes);
    }
    return mt_usb_write_str(fd, "ERR UNKNOWN_CMD\n");
}

static void *mt_usb_bridge_thread(void *arg) {
    (void)arg;
    mt_log_raw("arctian_bridge thread started (waiting 2s for UI)\n");
    mt_time_sleep_ms(2000);
    mt_usb_gadget_init();

    for (;;) {
        if (mt_usb_ensure_ttygs0() != 0) {
            mt_time_sleep_ms(500);
            continue;
        }

        int fd = open("/dev/ttyGS0", O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (fd < 0) {
            mt_time_sleep_ms(500);
            continue;
        }

        struct termios tio;
        if (tcgetattr(fd, &tio) == 0) {
            cfmakeraw(&tio);
            tio.c_cflag |= (CLOCAL | CREAD);
            tio.c_cc[VMIN]  = 1;
            tio.c_cc[VTIME] = 0;
            tcsetattr(fd, TCSANOW, &tio);
        }
        tcflush(fd, TCIOFLUSH);

        mt_usb_rx_t rx;
        rx.pos = 0;
        rx.len = 0;
        int session_authed = 0;

        char line[1024];
        for (;;) {
            int lr = mt_usb_read_line(fd, &rx, line, sizeof(line));
            if (lr <= 0) break;
            if (!line[0]) continue;

            if (strncmp(line, "HELLO ", 6) == 0) {
                if (mt_usb_handle_hello(fd, line + 6, &session_authed) != 0) break;
                continue;
            }

            if (!session_authed) {
                if (mt_usb_write_str(fd, "ERR UNAUTH\n") != 0) break;
                continue;
            }

            if (bridge_handle_cmd(fd, &rx, line) != 0) break;
        }

        close(fd);
        mt_time_sleep_ms(200);
    }
    return NULL;
}

static void mt_usb_bridge_start(void) {
    pthread_t tid;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) == 0) {
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&tid, &attr, mt_usb_bridge_thread, NULL) == 0) {
            mt_log_raw("arctian_bridge daemon started (detached pthread)\n");
        } else {
            mt_log_raw("arctian_bridge pthread_create failed\n");
        }
        pthread_attr_destroy(&attr);
    }
}

static void mt_pid1_mount_early(void) {
    mkdir("/proc", 0755);
    if (!mt_path_exists("/proc/meminfo")) {
        mount("proc", "/proc", "proc", MS_NOSUID | MS_NOEXEC | MS_NODEV, NULL);
    }

    mkdir("/sys", 0755);
    if (!mt_path_exists("/sys/class")) {
        mount("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NOEXEC | MS_NODEV, NULL);
    }

    mkdir("/dev", 0755);
    if (!mt_path_exists("/dev/null")) {
        if (mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, NULL) != 0) {
            mount("tmpfs", "/dev", "tmpfs", MS_NOSUID, "mode=0755");
        }
    }

    /* Android 3.18 MT6580 kernels omit CONFIG_DEVTMPFS; create core device nodes directly */
    mknod("/dev/null",    S_IFCHR | 0666, (dev_t)((1U << 8) | 3U));
    mknod("/dev/zero",    S_IFCHR | 0666, (dev_t)((1U << 8) | 5U));
    mknod("/dev/urandom", S_IFCHR | 0666, (dev_t)((1U << 8) | 9U));
    mknod("/dev/kmsg",    S_IFCHR | 0660, (dev_t)((1U << 8) | 11U));
    mknod("/dev/console", S_IFCHR | 0600, (dev_t)((5U << 8) | 1U));

    mkdir("/dev/graphics", 0755);
    mknod("/dev/graphics/fb0", S_IFCHR | 0666, (dev_t)((29U << 8) | 0U));
    mknod("/dev/fb0",          S_IFCHR | 0666, (dev_t)((29U << 8) | 0U));

    mkdir("/dev/input", 0755);
    for (unsigned i = 0; i < 8; i++) {
        char evp[32];
        snprintf(evp, sizeof(evp), "/dev/input/event%u", i);
        mknod(evp, S_IFCHR | 0666, (dev_t)((13U << 8) | (64U + i)));
    }

    mkdir("/dev/block", 0755);
    mknod("/dev/block/mmcblk0p14", S_IFBLK | 0660, (dev_t)((179U << 8) | 14U));
    mknod("/dev/block/mmcblk0p21", S_IFBLK | 0660, (dev_t)((179U << 8) | 21U));
    mknod("/dev/block/mmcblk0p23", S_IFBLK | 0660, (dev_t)((179U << 8) | 23U));

    mkdir("/dev/pts", 0755);
    mount("devpts", "/dev/pts", "devpts", 0, NULL);

    mkdir("/tmp", 01777);
    if (!mt_is_mounted("/tmp")) {
        mount("tmpfs", "/tmp", "tmpfs", MS_NOSUID | MS_NODEV, "size=32M");
    }
    mkdir("/tmp/wpa_ctrl", 0755);

    mt_kmsg_open();
    mt_log_raw("PID 1 early filesystems + device nodes ready\n");

    /* Mount pstore on /sys/fs/pstore so kernel crash/ramoops logs persist across reboot */
    mkdir("/sys/fs", 0755);
    mkdir("/sys/fs/pstore", 0755);
    {
        struct stat st_sys, st_ps;
        int need_pstore = (stat("/sys", &st_sys) != 0 || stat("/sys/fs/pstore", &st_ps) != 0 ||
                           st_sys.st_dev == st_ps.st_dev);
        if (need_pstore) {
            int ps_rc = mount("pstore", "/sys/fs/pstore", "pstore", 0, NULL);
            mt_logf("mount pstore on /sys/fs/pstore rc=%d errno=%d\n",
                    ps_rc, (ps_rc == 0) ? 0 : errno);
        }
    }

    /* Ensure /system (/dev/block/mmcblk0p21) is mounted (separate from /userdata) */
    mkdir("/system", 0755);
    if (!mt_is_mounted("/system")) {
        if (mount("/dev/block/mmcblk0p21", "/system", "ext4", MS_NOATIME, NULL) == 0) {
            mt_log_raw("mounted /dev/block/mmcblk0p21 on /system\n");
        }
    } else {
        mt_log_raw("/system already mounted by stage1\n");
    }

    /* Mount /vendor (/dev/block/mmcblk0p14) and expose firmware symlinks */
    mt_ensure_vendor_and_firmware();
    mkdir("/etc", 0755);
    if (!mt_path_exists("/etc/resolv.conf")) {
        symlink("/tmp/resolv.conf", "/etc/resolv.conf");
    }
    /* WebKit2GTK + Xvfb + BusyBox runtime symlinks on rootfs */
    if (mt_path_exists("/system/webkit/bin/busybox")) {
        mkdir("/bin", 0755);
        symlink("/system/webkit/bin/busybox", "/bin/sh");
        mkdir("/usr", 0755);
        mkdir("/usr/bin", 0755);
        mkdir("/usr/share", 0755);
        mkdir("/usr/share/X11", 0755);
        mkdir("/usr/libexec", 0755);
        symlink("/system/webkit/usr/bin/xkbcomp", "/usr/bin/xkbcomp");
        symlink("/system/webkit/usr/share/X11/xkb", "/usr/share/X11/xkb");
        symlink("/system/webkit/usr/libexec/webkit2gtk-4.1", "/usr/libexec/webkit2gtk-4.1");
        symlink("/system/webkit/etc/ssl", "/etc/ssl");
        symlink("/system/webkit/etc/fonts", "/etc/fonts");
        symlink("/system/webkit/lib/ld-musl-armhf.so.1", "/lib/ld-musl-armhf.so.1");
        mkdir("/dev/shm", 01777);
        chmod("/dev/shm", 01777);
    }
    if (!mt_path_exists("/tmp/resolv.conf")) {
        FILE *rf = fopen("/tmp/resolv.conf", "w");
        if (rf) {
            fprintf(rf, "nameserver 8.8.8.8\nnameserver 1.1.1.1\n");
            fclose(rf);
        }
    }

    /* Keep /userdata (/dev/block/mmcblk0p23) mounted at /userdata -> /data/arctian */
    mkdir("/userdata", 0755);
    mkdir("/data", 0755);
    static const char *const k_ud_devs[] = {
        "/dev/block/mmcblk0p23",
        "/dev/block/platform/mtk-msdc.0/by-name/userdata",
        "/dev/mmcblk0p23"
    };
    static const char *const k_ud_fs[] = { "ext4", "f2fs" };

    int ud_mounted = mt_is_mounted("/userdata");
    if (ud_mounted) {
        mt_log_raw("/userdata already mounted by stage1\n");
    }
    for (int retry = 0; retry < 10 && !ud_mounted; retry++) {
        for (size_t di = 0; di < sizeof(k_ud_devs) / sizeof(k_ud_devs[0]) && !ud_mounted; di++) {
            if (!mt_path_exists(k_ud_devs[di])) continue;
            for (size_t fi = 0; fi < sizeof(k_ud_fs) / sizeof(k_ud_fs[0]); fi++) {
                if (mount(k_ud_devs[di], "/userdata", k_ud_fs[fi], MS_NOATIME, NULL) == 0) {
                    mt_logf("mounted %s on /userdata (%s)\n", k_ud_devs[di], k_ud_fs[fi]);
                    ud_mounted = 1;
                    break;
                }
            }
        }
        if (!ud_mounted) mt_time_sleep_ms(25);
    }

    if (ud_mounted) {
        mkdir("/userdata/arctian", 0755);
        if (!mt_path_exists("/data/arctian")) {
            symlink("/userdata/arctian", "/data/arctian");
        }
    } else {
        mt_log_raw("userdata mount unavailable, falling back to /tmp/arctian\n");
    }
}

/* =========================================================================
 * Off-Mode Charging Screen (androidboot.mode=charger)
 * ========================================================================= */

static void chg_fill_rect(int x, int y, int w, int h, uint32_t col) {
    if (!s_backbuf) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s_fb_w) w = s_fb_w - x;
    if (y + h > s_fb_h) h = s_fb_h - y;
    for (int row = 0; row < h; row++) {
        uint32_t *dst = s_backbuf + (size_t)(y + row) * (size_t)s_fb_w + (size_t)x;
        for (int colx = 0; colx < w; colx++) dst[colx] = col;
    }
}

static void chg_fill_round_rect(int x, int y, int w, int h, int r, uint32_t col) {
    if (!s_backbuf || w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int r2 = r * r;
    for (int py = 0; py < h; py++) {
        int dy = 0;
        if (py < r) dy = r - 1 - py;
        else if (py >= h - r) dy = py - (h - r);
        for (int px = 0; px < w; px++) {
            int dx = 0;
            if (px < r) dx = r - 1 - px;
            else if (px >= w - r) dx = px - (w - r);
            if (dx * dx + dy * dy <= r2) {
                int sx = x + px, sy = y + py;
                if (sx >= 0 && sx < s_fb_w && sy >= 0 && sy < s_fb_h) {
                    s_backbuf[(size_t)sy * (size_t)s_fb_w + (size_t)sx] = col;
                }
            }
        }
    }
}

static const uint8_t *chg_glyph_5x7(char c) {
    static const uint8_t k_0[7] = { 0x0E,0x11,0x13,0x15,0x19,0x11,0x0E };
    static const uint8_t k_1[7] = { 0x04,0x0C,0x04,0x04,0x04,0x04,0x0E };
    static const uint8_t k_2[7] = { 0x0E,0x11,0x01,0x06,0x08,0x10,0x1F };
    static const uint8_t k_3[7] = { 0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E };
    static const uint8_t k_4[7] = { 0x02,0x06,0x0A,0x12,0x1F,0x02,0x02 };
    static const uint8_t k_5[7] = { 0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E };
    static const uint8_t k_6[7] = { 0x06,0x08,0x10,0x1E,0x11,0x11,0x0E };
    static const uint8_t k_7[7] = { 0x1F,0x01,0x02,0x04,0x08,0x08,0x08 };
    static const uint8_t k_8[7] = { 0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E };
    static const uint8_t k_9[7] = { 0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C };
    static const uint8_t k_pct[7] = { 0x19,0x1A,0x02,0x04,0x08,0x0B,0x13 };
    static const uint8_t k_dash[7] = { 0x00,0x00,0x00,0x1F,0x00,0x00,0x00 };
    static const uint8_t k_A[7] = { 0x0E,0x11,0x11,0x1F,0x11,0x11,0x11 };
    static const uint8_t k_M[7] = { 0x11,0x1B,0x15,0x15,0x11,0x11,0x11 };
    static const uint8_t k_O[7] = { 0x0E,0x11,0x11,0x11,0x11,0x11,0x0E };
    static const uint8_t k_S[7] = { 0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E };
    static const uint8_t k_a[7] = { 0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F };
    static const uint8_t k_b[7] = { 0x10,0x10,0x1E,0x11,0x11,0x11,0x1E };
    static const uint8_t k_c[7] = { 0x00,0x00,0x0F,0x10,0x10,0x10,0x0F };
    static const uint8_t k_e[7] = { 0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E };
    static const uint8_t k_i[7] = { 0x04,0x00,0x0C,0x04,0x04,0x04,0x0E };
    static const uint8_t k_l[7] = { 0x0C,0x04,0x04,0x04,0x04,0x04,0x0E };
    static const uint8_t k_n[7] = { 0x00,0x00,0x16,0x19,0x11,0x11,0x11 };
    static const uint8_t k_o[7] = { 0x00,0x00,0x0E,0x11,0x11,0x11,0x0E };
    static const uint8_t k_r[7] = { 0x00,0x00,0x16,0x19,0x10,0x10,0x10 };
    static const uint8_t k_t[7] = { 0x08,0x08,0x1E,0x08,0x08,0x09,0x06 };
    static const uint8_t k_sp[7] = { 0 };
    switch (c) {
        case '0': return k_0; case '1': return k_1; case '2': return k_2;
        case '3': return k_3; case '4': return k_4; case '5': return k_5;
        case '6': return k_6; case '7': return k_7; case '8': return k_8;
        case '9': return k_9; case '%': return k_pct; case '-': return k_dash;
        case 'A': return k_A; case 'M': return k_M; case 'O': return k_O;
        case 'S': return k_S; case 'a': return k_a; case 'b': return k_b;
        case 'c': return k_c; case 'e': return k_e; case 'i': return k_i;
        case 'l': return k_l; case 'n': return k_n; case 'o': return k_o;
        case 'r': return k_r; case 't': return k_t; default: return k_sp;
    }
}

static void chg_draw_text(int cx, int y, const char *txt, int scale, uint32_t col) {
    if (!txt || !txt[0]) return;
    int len = (int)strlen(txt);
    int adv = 6 * scale;
    int total_w = len * adv - scale;
    int x0 = cx - total_w / 2;
    for (int i = 0; i < len; i++) {
        const uint8_t *g = chg_glyph_5x7(txt[i]);
        for (int r = 0; r < 7; r++) {
            for (int c = 0; c < 5; c++) {
                if (g[r] & (1u << (4 - c))) {
                    chg_fill_rect(x0 + i * adv + c * scale, y + r * scale, scale, scale, col);
                }
            }
        }
    }
}

static void chg_draw_screen(int pct) {
    if (!s_backbuf) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    /* Sleek dark #050811 canvas */
    size_t total_px = (size_t)s_fb_w * (size_t)s_fb_h;
    for (size_t i = 0; i < total_px; i++) s_backbuf[i] = 0x00050811u;

    int cx = s_fb_w / 2;
    int cy = s_fb_h / 2 - 48;

    int bw = 132, bh = 220;
    int bx = cx - bw / 2;
    int by = cy - bh / 2;

    /* Battery top cap */
    chg_fill_round_rect(cx - 24, by - 14, 48, 18, 6, 0x00475569u);

    /* Outer rounded shell + inner dark cutout */
    chg_fill_round_rect(bx, by, bw, bh, 22, 0x00334155u);
    chg_fill_round_rect(bx + 5, by + 5, bw - 10, bh - 10, 18, 0x000B1222u);

    /* Dynamic capacity fill (green #22C55E / blue #3B82F6) */
    int pad = 12;
    int inner_w = bw - pad * 2;
    int inner_h = bh - pad * 2;
    int fill_h = (inner_h * pct) / 100;
    if (pct > 0 && fill_h < 14) fill_h = 14;
    if (fill_h > 0) {
        uint32_t fill_col = (pct >= 20) ? 0x0022C55Eu : 0x003B82F6u;
        int fy = by + pad + (inner_h - fill_h);
        chg_fill_round_rect(bx + pad, fy, inner_w, fill_h, 12, fill_col);
        if (pct >= 20 && fill_h > 20) {
            /* Subtle top blue-tint highlight strip */
            chg_fill_round_rect(bx + pad, fy, inner_w, 8, 4, 0x003B82F6u);
        }
    }

    char pct_txt[16];
    snprintf(pct_txt, sizeof(pct_txt), "%d%%", pct);
    chg_draw_text(cx, by + bh + 34, pct_txt, 6, 0x00F8FAFCu);
    chg_draw_text(cx, by + bh + 102, "Arctian OS Mobile", 3, 0x0094A3B8u);

    mt_gfx_present();
}

static int mt_cmdline_is_charger(void) {
    char cmdline[1024] = {0};
    if (mt_read_sysfs_str("/proc/cmdline", cmdline, sizeof(cmdline)) != 0) return 0;
    return (strstr(cmdline, "androidboot.mode=charger") != NULL) ? 1 : 0;
}

static int mt_charger_is_unplugged(void) {
    char p_stat[160];
    snprintf(p_stat, sizeof(p_stat), "%s/status", s_bat_dir);
    char status[64] = {0};
    if (mt_read_sysfs_str(p_stat, status, sizeof(status)) == 0 &&
        strncasecmp(status, "Discharging", 11) == 0) {
        int usb_on = 0, ac_on = 0;
        mt_read_sysfs_int("/sys/class/power_supply/usb/online", &usb_on);
        mt_read_sysfs_int("/sys/class/power_supply/ac/online", &ac_on);
        if (!usb_on && !ac_on) return 1;
    }
    return 0;
}

static void mt_run_charger_mode(void) {
    mt_log_raw("entering off-mode charging screen (androidboot.mode=charger)\n");

    int lcd_on = 1;
    mt_pwr_bri_set(24); /* low ~60/255 backlight */
    mt_power_refresh(1);
    int last_pct = s_pwr_cached_pct;
    chg_draw_screen(last_pct);

    uint64_t start_ms   = mt_time_ticks_ms();
    uint64_t wake_until = start_ms + 8000ULL;
    uint64_t last_poll  = start_ms;
    int      pwr_held   = 0;
    uint64_t pwr_down   = 0;

    for (;;) {
        uint64_t now = mt_time_ticks_ms();
        struct input_event evs[32];

        for (int k = 0; k < s_key_fd_n; k++) {
            int kfd = s_key_fds[k];
            if (kfd < 0) continue;
            for (;;) {
                ssize_t n = read(kfd, evs, sizeof(evs));
                if (n <= 0) break;
                int cnt = (int)(n / (ssize_t)sizeof(evs[0]));
                for (int i = 0; i < cnt; i++) {
                    if (evs[i].type == EV_KEY && evs[i].code == KEY_POWER) {
                        if (evs[i].value == 1 && !pwr_held) {
                            pwr_held = 1;
                            pwr_down = now;
                        } else if (evs[i].value == 0 && pwr_held) {
                            pwr_held = 0;
                            if (now - pwr_down < 2500ULL) {
                                wake_until = now + 8000ULL;
                                if (!lcd_on) {
                                    lcd_on = 1;
                                    mt_pwr_bri_set(24);
                                    mt_power_refresh(1);
                                    last_pct = s_pwr_cached_pct;
                                    chg_draw_screen(last_pct);
                                }
                            }
                        }
                    }
                }
            }
        }

        if (pwr_held && (now - pwr_down) >= 2500ULL) {
            mt_log_raw("charger mode: KEY_POWER long-press -> booting Arctian OS Mobile\n");
            mt_pwr_bri_set(80);
            mt_sys_reboot();
        }

        if (now - last_poll >= 1000ULL) {
            last_poll = now;
            mt_power_refresh(1);
            if ((now - start_ms) >= 5000ULL && mt_charger_is_unplugged()) {
                mt_log_raw("charger mode: charger unplugged (Discharging) -> shutting down\n");
                mt_sys_shutdown();
            }
            if (lcd_on && s_pwr_cached_pct != last_pct) {
                last_pct = s_pwr_cached_pct;
                chg_draw_screen(last_pct);
            }
        }

        if (lcd_on && !pwr_held && now >= wake_until) {
            lcd_on = 0;
            mt_pwr_bri_set(0);
        }

        mt_time_sleep_ms(50);
    }
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    signal(SIGPIPE, SIG_IGN);

    if (getpid() == 1) {
        setsid();
        mt_pid1_mount_early();
    } else {
        mt_kmsg_open();
    }

    mt_log_raw("Arctian Mobile OS (MT6580 PID 1) starting...\n");

    mt_power_discover();
    mt_power_refresh(1);
    if (mt_pwr_bri_get() <= 0) {
        mt_pwr_bri_set(80);
    }
    mt_logf("battery: present=%d pct=%d%% charging=%d\n",
            s_pwr_cached_pres, s_pwr_cached_pct, s_pwr_cached_chg);

    mt_gfx_init();
    mt_input_init();
    if (mt_cmdline_is_charger()) {
        mt_run_charger_mode();
    }
    mt_fs_init();
    /* Defer Wi-Fi kernel module loading until Wi-Fi scan/connect to avoid MT6580 boot panic. */
    (void)mt_wifi_load_modules;
    mt_usb_bridge_start();

    mt_logf("launching desktop_main (%dx%d, Arctian OS Mobile Shell)\n", s_fb_w, s_fb_h);
    desktop_main(&g_mt6580_asi);

    /* PID 1 must never exit; sync and sleep if desktop_main ever returns */
    sync();
    if (getpid() == 1) {
        for (;;) sleep(60);
    }
    return 0;
}
