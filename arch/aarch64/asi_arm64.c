#include "arch.h"
#include "asi.h"
#include "el0_posix.h"
#include "wlf.h"
#include <stdarg.h>

extern uint8_t __heap_start[];
extern uint8_t __heap_end[];
extern const unsigned char g_rpi_diag_wlf[];
extern const unsigned int g_rpi_diag_wlf_len;
extern const unsigned char g_wlf_terminal[];
extern const unsigned int g_wlf_terminal_len;
extern const unsigned char g_wlf_dosya[];
extern const unsigned int g_wlf_dosya_len;
extern const unsigned char g_wlf_metin[];
extern const unsigned int g_wlf_metin_len;
extern const unsigned char g_wlf_sistem[];
extern const unsigned int g_wlf_sistem_len;
extern const unsigned char g_wlf_foto[];
extern const unsigned int g_wlf_foto_len;
extern const unsigned char g_wlf_takvim[];
extern const unsigned int g_wlf_takvim_len;
extern const unsigned char g_wlf_hesap[];
extern const unsigned int g_wlf_hesap_len;
extern const unsigned char g_wlf_medya[];
extern const unsigned int g_wlf_medya_len;
extern const unsigned char g_wlf_gl_cube[];
extern const unsigned int g_wlf_gl_cube_len;

/* =========================================================================
 * Console (PL011 UART0)
 * ========================================================================= */

static void arm64_con_clear(void) {
    uart_puts("\033[2J\033[H");
}

static void arm64_con_putc(char c) {
    uart_putc(c);
}

static void arm64_con_puts(const char *s) {
    uart_puts(s);
}

/* Forward printf via kvformat-style helper in uart_printf is variadic;
 * provide a small wrapper formatting into a stack buffer for asi_console_t. */
static void buf_emit_u64(char *out, size_t cap, size_t *pos, uint64_t val,
                         unsigned base, int upper, int width, char pad) {
    char tmp[32];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int idx = 0;
    if (val == 0) {
        tmp[idx++] = '0';
    } else {
        while (val > 0 && idx < (int)sizeof(tmp)) {
            tmp[idx++] = digits[val % base];
            val /= base;
        }
    }
    for (int i = idx; i < width; i++) {
        if (*pos + 1 < cap) out[(*pos)++] = pad;
    }
    while (idx > 0) {
        if (*pos + 1 < cap) out[(*pos)++] = tmp[--idx];
        else --idx;
    }
}

static void arm64_con_printf(const char *fmt, ...) {
    char buf[512];
    size_t pos = 0;
    va_list ap;
    va_start(ap, fmt);
    while (fmt && *fmt && pos + 1 < sizeof(buf)) {
        if (*fmt != '%') {
            buf[pos++] = *fmt++;
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') { pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        int is_long = 0;
        if (*fmt == 'l') {
            is_long = 1;
            fmt++;
            if (*fmt == 'l') fmt++;
        } else if (*fmt == 'z') {
            is_long = 1;
            fmt++;
        }
        switch (*fmt) {
            case '\0':
                goto done;
            case '%':
                buf[pos++] = '%';
                break;
            case 'c':
                buf[pos++] = (char)va_arg(ap, int);
                break;
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                while (*s && pos + 1 < sizeof(buf)) buf[pos++] = *s++;
                break;
            }
            case 'd':
            case 'i': {
                int64_t v = is_long ? va_arg(ap, int64_t) : (int64_t)va_arg(ap, int);
                if (v < 0) {
                    if (pos + 1 < sizeof(buf)) buf[pos++] = '-';
                    uint64_t uv = (uint64_t)(-(v + 1)) + 1ULL;
                    buf_emit_u64(buf, sizeof(buf), &pos, uv, 10, 0, width > 0 ? width - 1 : 0, pad);
                } else {
                    buf_emit_u64(buf, sizeof(buf), &pos, (uint64_t)v, 10, 0, width, pad);
                }
                break;
            }
            case 'u': {
                uint64_t v = is_long ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned int);
                buf_emit_u64(buf, sizeof(buf), &pos, v, 10, 0, width, pad);
                break;
            }
            case 'x':
            case 'X': {
                uint64_t v = is_long ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned int);
                buf_emit_u64(buf, sizeof(buf), &pos, v, 16, (*fmt == 'X'), width, pad);
                break;
            }
            case 'p': {
                uintptr_t v = (uintptr_t)va_arg(ap, void *);
                if (pos + 2 < sizeof(buf)) { buf[pos++] = '0'; buf[pos++] = 'x'; }
                buf_emit_u64(buf, sizeof(buf), &pos, (uint64_t)v, 16, 0, 16, '0');
                break;
            }
            default:
                if (pos + 2 < sizeof(buf)) { buf[pos++] = '%'; buf[pos++] = *fmt; }
                break;
        }
        fmt++;
    }
done:
    va_end(ap);
    buf[pos] = '\0';
    uart_puts(buf);
}

static asi_console_t s_console = {
    .clear  = arm64_con_clear,
    .putc   = arm64_con_putc,
    .puts   = arm64_con_puts,
    .printf = arm64_con_printf,
};

/* =========================================================================
 * Memory (16-byte aligned heap backed by physical RAM up to 0x30000000)
 * ========================================================================= */

static void *arm64_mem_alloc(size_t size) {
    return kmalloc(size);
}

static void arm64_mem_free(void *ptr) {
    kfree(ptr);
}

static void arm64_mem_memset(void *dst, int c, size_t n) {
    kmemset(dst, c, n);
}

static void arm64_mem_memcpy(void *dst, const void *src, size_t n) {
    kmemcpy(dst, src, n);
}

static void arm64_mem_info(asi_meminfo_t *out) {
    if (!out) return;
    size_t h_tot = 0, h_used = 0, h_free = 0;
    heap_get_stats(&h_tot, &h_used, &h_free);
    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    const fdt_info_t *fi = fdt_get_info();
    uint64_t ram_total = hi->arm_mem_size ? (uint64_t)hi->arm_mem_size :
                         ((fi && fi->has_mem && fi->mem_size > 0ULL) ? fi->mem_size : (768ULL * 1024ULL * 1024ULL));
    out->total      = ram_total;
    out->heap_total = (uint64_t)h_tot;
    out->heap_used  = (uint64_t)h_used;
    out->used       = (uint64_t)h_used;
    out->free       = (ram_total > (uint64_t)h_used) ? (ram_total - (uint64_t)h_used) : (uint64_t)h_free;
}

static asi_mem_t s_mem = {
    .alloc  = arm64_mem_alloc,
    .free   = arm64_mem_free,
    .memset = arm64_mem_memset,
    .memcpy = arm64_mem_memcpy,
    .info   = arm64_mem_info,
};

/* =========================================================================
 * Storage (stub until EMMC2 block driver is wired)
 * ========================================================================= */

static int arm64_stor_read(uint32_t lba, uint32_t count, void *buf) {
    (void)lba; (void)count; (void)buf;
    return -1;
}

static int arm64_stor_write(uint32_t lba, uint32_t count, const void *buf) {
    (void)lba; (void)count; (void)buf;
    return -1;
}

static int arm64_stor_present(void) {
    return 0;
}

static asi_storage_t s_storage = {
    .read_sectors  = arm64_stor_read,
    .write_sectors = arm64_stor_write,
    .present       = arm64_stor_present,
};

/* =========================================================================
 * Time (ARM Generic Timer CNTPCT_EL0 / CNTFRQ_EL0)
 * ========================================================================= */

/* Default epoch: 2026-12-11 14:00:00 UTC */
static uint64_t s_unix_base  = 1797000000ULL;
static int      s_tz_minutes = 180; /* UTC+3 Istanbul */

static uint64_t arm64_time_ticks_ms(void) {
    return timer_uptime_ms();
}

static void arm64_time_sleep_ms(uint32_t ms) {
    msleep(ms);
}

static uint64_t arm64_time_unix_now(void) {
    return s_unix_base + (timer_uptime_ms() / 1000ULL);
}

static void arm64_time_set_unix(uint32_t unix_sec) {
    uint64_t up = timer_uptime_ms() / 1000ULL;
    s_unix_base = ((uint64_t)unix_sec > up) ? ((uint64_t)unix_sec - up) : 0ULL;
}

static void arm64_time_set_tz_offset(int minutes) {
    s_tz_minutes = minutes;
}

static int arm64_time_now(asi_datetime_t *out) {
    if (!out) return 0;
    int64_t t = (int64_t)arm64_time_unix_now() + (int64_t)s_tz_minutes * 60LL;
    if (t < 0) t = 0;
    int64_t days = t / 86400LL;
    int64_t rem  = t % 86400LL;
    out->hour    = (int)(rem / 3600LL);
    rem %= 3600LL;
    out->minute  = (int)(rem / 60LL);
    out->second  = (int)(rem % 60LL);
    out->weekday = (int)((days + 4LL) % 7LL); /* 1970-01-01 = Thursday (4) */

    /* Howard Hinnant civil-from-days */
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

extern int ntp_sync(uint32_t timeout_ms);
extern uint32_t clock_unix(void);

static int arm64_time_ntp_sync(uint32_t timeout_ms) {
    int rc = ntp_sync(timeout_ms);
    if (rc == 0) {
        arm64_time_set_unix(clock_unix());
    }
    return rc;
}

static asi_time_t s_time = {
    .ticks_ms      = arm64_time_ticks_ms,
    .sleep_ms      = arm64_time_sleep_ms,
    .now           = arm64_time_now,
    .ntp_sync      = arm64_time_ntp_sync,
    .unix_now      = arm64_time_unix_now,
    .set_unix      = arm64_time_set_unix,
    .set_tz_offset = arm64_time_set_tz_offset,
};

/* =========================================================================
 * Graphics (VideoCore HDMI or Mobile simple-framebuffer Linear Framebuffer)
 * ========================================================================= */

static uint32_t *s_backbuf       = NULL;
static int       s_use_backbuf   = 0;

static int active_fb_params(uint32_t *w, uint32_t *h, uint32_t *pitch, uint64_t *fb_phys) {
    const mobile_fb_info_t *mf = mobile_fb_info();
    if (mf && mf->ready && mf->fb_phys != 0ULL) {
        if (w)       *w       = mf->width;
        if (h)       *h       = mf->height;
        if (pitch)   *pitch   = mf->stride;
        if (fb_phys) *fb_phys = mf->fb_phys;
        return 1;
    }
    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    if (hi && hi->ready && hi->fb_phys != 0ULL) {
        if (w)       *w       = hi->width;
        if (h)       *h       = hi->height;
        if (pitch)   *pitch   = hi->pitch;
        if (fb_phys) *fb_phys = hi->fb_phys;
        return 1;
    }
    return 0;
}

static int arm64_gfx_width(void) {
    uint32_t w = 0U;
    if (active_fb_params(&w, NULL, NULL, NULL) && w > 0U) {
        return (int)w;
    }
    return 1280;
}

static int arm64_gfx_height(void) {
    uint32_t h = 0U;
    if (active_fb_params(NULL, &h, NULL, NULL) && h > 0U) {
        return (int)h;
    }
    return 720;
}

static uint32_t *arm64_gfx_framebuffer(void) {
    uint32_t w = 0U, h = 0U, pitch = 0U;
    uint64_t fb_phys = 0ULL;
    if (!active_fb_params(&w, &h, &pitch, &fb_phys)) {
        return NULL;
    }
    if (pitch == w * 4U) {
        s_use_backbuf = 0;
        return (uint32_t *)(uintptr_t)fb_phys;
    }
    if (!s_backbuf) {
        s_backbuf = (uint32_t *)kmalloc((size_t)w * (size_t)h * 4ULL);
    }
    if (s_backbuf) {
        s_use_backbuf = 1;
        return s_backbuf;
    }
    s_use_backbuf = 0;
    return (uint32_t *)(uintptr_t)fb_phys;
}

static uint32_t arm64_gfx_rgb(uint8_t r, uint8_t g, uint8_t b) {
    const mobile_fb_info_t *mf = mobile_fb_info();
    if (mf && mf->ready && mf->is_bgrx) {
        return ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
    }
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void arm64_gfx_present_rect(int x, int y, int w, int h) {
    uint32_t fw = 0U, fh = 0U, pitch = 0U;
    uint64_t fb_phys = 0ULL;
    if (!active_fb_params(&fw, &fh, &pitch, &fb_phys) || w <= 0 || h <= 0) {
        return;
    }

    int sw = (int)fw;
    int sh = (int)fh;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > sw) w = sw - x;
    if (y + h > sh) h = sh - y;
    if (w <= 0 || h <= 0) return;

    uint8_t *fb_bytes = (uint8_t *)(uintptr_t)fb_phys;
    size_t row_bytes = (size_t)w * 4ULL;
    const mobile_fb_info_t *mf = mobile_fb_info();
    int use_mfb = (mf && mf->ready && mf->fb_phys != 0ULL);

    if (s_use_backbuf && s_backbuf) {
        for (int row = 0; row < h; row++) {
            uint8_t *dst = fb_bytes + (size_t)(y + row) * (size_t)pitch + (size_t)x * 4ULL;
            const uint32_t *src = s_backbuf + (size_t)(y + row) * (size_t)sw + (size_t)x;
            kmemcpy(dst, src, row_bytes);
            if (!use_mfb) {
                dcache_clean(dst, row_bytes);
            }
        }
        if (use_mfb) {
            mobile_fb_present_rect(x, y, w, h);
        }
    } else if (use_mfb) {
        mobile_fb_present_rect(x, y, w, h);
    } else if (x == 0 && w == sw && pitch == fw * 4U) {
        dcache_clean(fb_bytes + (size_t)y * (size_t)pitch, (size_t)h * (size_t)pitch);
    } else {
        for (int row = 0; row < h; row++) {
            uint8_t *line = fb_bytes + (size_t)(y + row) * (size_t)pitch + (size_t)x * 4ULL;
            dcache_clean(line, row_bytes);
        }
    }
}

static void arm64_gfx_present(void) {
    arm64_gfx_present_rect(0, 0, arm64_gfx_width(), arm64_gfx_height());
}

static int arm64_gfx_set_mode(int width, int height) {
    if (width == arm64_gfx_width() && height == arm64_gfx_height()) {
        return 0;
    }
    return -1;
}

static void arm64_gfx_flip(void) {
    arm64_gfx_present();
}

static asi_gfx_t s_gfx = {
    .width        = arm64_gfx_width,
    .height       = arm64_gfx_height,
    .framebuffer  = arm64_gfx_framebuffer,
    .rgb          = arm64_gfx_rgb,
    .present      = arm64_gfx_present,
    .set_mode     = arm64_gfx_set_mode,
    .present_rect = arm64_gfx_present_rect,
    .flip         = arm64_gfx_flip,
};

/* =========================================================================
 * Input (PL011 UART0 bridge + safe mouse/HID stub hooks)
 * ========================================================================= */

#define KEY_Q_CAP 64
static uint32_t s_key_q[KEY_Q_CAP];
static int      s_key_head = 0;
static int      s_key_tail = 0;
static int      s_key_cnt  = 0;

static int      s_mouse_x   = 640;
static int      s_mouse_y   = 360;
static int      s_mouse_btn = 0;
static int      s_mouse_scr = 0;
static uint32_t s_mouse_seq = 0;
static int      s_kbd_layout = 0;
static int      s_mod_ctrl  = 0;
static int      s_mod_shift = 0;
static int      s_mod_alt   = 0;
static int      s_mod_win   = 0;

static void key_push_raw(uint32_t cp) {
    if (cp == 0 || s_key_cnt >= KEY_Q_CAP) return;
    s_key_q[s_key_head] = cp;
    s_key_head = (s_key_head + 1) % KEY_Q_CAP;
    s_key_cnt++;
}

static void poll_uart_keys(void) {
    char c;
    while (s_key_cnt < KEY_Q_CAP && uart_try_getc(&c)) {
        uint8_t uc = (uint8_t)c;
        if (uc == '\r') uc = '\n';
        else if (uc == 0x7FU) uc = '\b';
        key_push_raw((uint32_t)uc);
    }
}

void arm64_input_poll(void) {
    poll_uart_keys();
    xhci_rpi4_poll();
    if (!arm64_gfx_is_pumping()) {
        mobile_touch_event_t tev;
        while (mobile_touch_poll(&tev)) {
            if (tev.finger_id == 0U) {
                arm64_input_inject_mouse((int)tev.x, (int)tev.y, tev.pressed ? 1 : 0, 0);
            }
        }
    }
}

void arm64_input_set_mods(int ctrl, int shift, int alt, int win) {
    s_mod_ctrl  = ctrl  ? 1 : 0;
    s_mod_shift = shift ? 1 : 0;
    s_mod_alt   = alt   ? 1 : 0;
    s_mod_win   = win   ? 1 : 0;
}

void arm64_input_inject_key(uint32_t cp) {
    key_push_raw(cp);
}

void arm64_input_inject_mouse(int x, int y, int buttons, int scroll) {
    int sw = arm64_gfx_width();
    int sh = arm64_gfx_height();
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= sw) x = sw - 1;
    if (y >= sh) y = sh - 1;
    if ((buttons & 1) && !(s_mouse_btn & 1)) {
        s_mouse_seq++;
    }
    s_mouse_x   = x;
    s_mouse_y   = y;
    s_mouse_btn = buttons;
    s_mouse_scr += scroll;
}

static int arm64_in_mouse_x(void) {
    arm64_input_poll();
    return s_mouse_x;
}
static int arm64_in_mouse_y(void) { return s_mouse_y; }
static int arm64_in_mouse_buttons(void) { return s_mouse_btn; }

static int arm64_in_key_avail(void) {
    arm64_input_poll();
    return (s_key_cnt > 0) ? 1 : 0;
}

static uint32_t arm64_in_key_pop_cp(void) {
    arm64_input_poll();
    if (s_key_cnt <= 0) return 0U;
    uint32_t cp = s_key_q[s_key_tail];
    s_key_tail = (s_key_tail + 1) % KEY_Q_CAP;
    s_key_cnt--;
    return cp;
}

static int arm64_in_key_pop(void) {
    uint32_t cp = arm64_in_key_pop_cp();
    return cp ? (int)(cp & 0x7FU) : -1;
}

static int arm64_in_key_pop_utf8(char out[5]) {
    if (!out) return 0;
    uint32_t cp = arm64_in_key_pop_cp();
    if (cp == 0) {
        out[0] = '\0';
        return 0;
    }
    if (cp < 0x80U) {
        out[0] = (char)cp;
        out[1] = '\0';
        return 1;
    }
    if (cp < 0x800U) {
        out[0] = (char)(0xC0U | (cp >> 6));
        out[1] = (char)(0x80U | (cp & 0x3FU));
        out[2] = '\0';
        return 2;
    }
    out[0] = (char)(0xE0U | (cp >> 12));
    out[1] = (char)(0x80U | ((cp >> 6) & 0x3FU));
    out[2] = (char)(0x80U | (cp & 0x3FU));
    out[3] = '\0';
    return 3;
}

static int arm64_in_mouse_scroll(void) {
    int s = s_mouse_scr;
    s_mouse_scr = 0;
    return s;
}

static int arm64_in_hotkey_pop(void) { return 0; }
static void arm64_in_kbd_layout(int l) { s_kbd_layout = l; (void)s_kbd_layout; }
static int arm64_in_ctrl_down(void) { return s_mod_ctrl; }
static int arm64_in_shift_down(void) { return s_mod_shift; }
static uint32_t arm64_in_mouse_press_seq(void) { return s_mouse_seq; }
static void arm64_in_mouse_delta(int *dx, int *dy) { if (dx) *dx = 0; if (dy) *dy = 0; }
static int arm64_in_alt_down(void) { return s_mod_alt; }
static int arm64_in_win_down(void) { return s_mod_win; }

static asi_input_t s_input = {
    .mouse_x         = arm64_in_mouse_x,
    .mouse_y         = arm64_in_mouse_y,
    .mouse_buttons   = arm64_in_mouse_buttons,
    .key_avail       = arm64_in_key_avail,
    .key_pop         = arm64_in_key_pop,
    .mouse_scroll    = arm64_in_mouse_scroll,
    .hotkey_pop      = arm64_in_hotkey_pop,
    .kbd_layout      = arm64_in_kbd_layout,
    .ctrl_down       = arm64_in_ctrl_down,
    .shift_down      = arm64_in_shift_down,
    .mouse_press_seq = arm64_in_mouse_press_seq,
    .key_pop_cp      = arm64_in_key_pop_cp,
    .key_pop_utf8    = arm64_in_key_pop_utf8,
    .mouse_delta     = arm64_in_mouse_delta,
    .alt_down        = arm64_in_alt_down,
    .win_down        = arm64_in_win_down,
};

/* =========================================================================
 * In-Memory VFS (read-write /etc/settings.cfg, settings.cfg, /home/user/, etc.)
 * ========================================================================= */

#define VFS_MAX_NODES 256
#define VFS_PATH_MAX  128

typedef struct {
    int      used;
    int      is_dir;
    char     path[VFS_PATH_MAX]; /* canonical path without leading slash, e.g. "etc/users" */
    uint8_t *data;
    uint32_t size;
    uint32_t cap;
    uint32_t uid;
    uint32_t gid;
    uint32_t mode;
} vfs_node_t;

static vfs_node_t s_vfs[VFS_MAX_NODES];
static uint32_t   s_subj_uid = 0;
static uint32_t   s_subj_gid = 0;

static void vfs_strcpy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    if (src) {
        for (; src[i] && i + 1 < cap; i++) dst[i] = src[i];
    }
    dst[i] = '\0';
}

static void vfs_norm_path(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!in) return;

    const char *p = in;
    if ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) {
        if (p[1] == ':') p += 2;
    }
    while (*p == '/') p++;

    size_t n = 0;
    while (*p && n + 1 < cap) {
        if (p[0] == '.' && (p[1] == '/' || p[1] == '\0') &&
            (n == 0 || out[n - 1] == '/')) {
            p++;
            while (*p == '/') p++;
            continue;
        }
        if (*p == '/' && (n == 0 || out[n - 1] == '/')) {
            p++;
            continue;
        }
        out[n++] = *p++;
    }
    while (n > 0 && out[n - 1] == '/') n--;
    out[n] = '\0';
}

static void vfs_join_path(const char *dir, const char *name, char *out, size_t cap) {
    char ndir[VFS_PATH_MAX];
    char nname[VFS_PATH_MAX];
    vfs_norm_path(dir, ndir, sizeof(ndir));
    vfs_norm_path(name, nname, sizeof(nname));
    if (!ndir[0]) {
        vfs_strcpy(out, cap, nname);
        return;
    }
    if (!nname[0]) {
        vfs_strcpy(out, cap, ndir);
        return;
    }
    size_t pos = 0;
    for (size_t i = 0; ndir[i] && pos + 1 < cap; i++) out[pos++] = ndir[i];
    if (pos + 1 < cap) out[pos++] = '/';
    for (size_t i = 0; nname[i] && pos + 1 < cap; i++) out[pos++] = nname[i];
    out[pos] = '\0';
}

static vfs_node_t *vfs_find_norm(const char *norm) {
    if (!norm || !norm[0]) return NULL;
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (s_vfs[i].used && kstrcmp(s_vfs[i].path, norm) == 0) {
            return &s_vfs[i];
        }
    }
    return NULL;
}

static vfs_node_t *vfs_alloc_node(const char *norm, int is_dir) {
    if (!norm || !norm[0]) return NULL;
    vfs_node_t *existing = vfs_find_norm(norm);
    if (existing) return existing;

    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (!s_vfs[i].used) {
            kmemset(&s_vfs[i], 0, sizeof(s_vfs[i]));
            s_vfs[i].used   = 1;
            s_vfs[i].is_dir = is_dir ? 1 : 0;
            vfs_strcpy(s_vfs[i].path, sizeof(s_vfs[i].path), norm);
            s_vfs[i].uid    = s_subj_uid;
            s_vfs[i].gid    = s_subj_gid;
            s_vfs[i].mode   = is_dir ? 0755U : 0644U;
            return &s_vfs[i];
        }
    }
    return NULL;
}

static void vfs_ensure_parents(const char *norm) {
    char tmp[VFS_PATH_MAX];
    vfs_strcpy(tmp, sizeof(tmp), norm);
    for (size_t i = 0; tmp[i]; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            if (tmp[0]) vfs_alloc_node(tmp, 1);
            tmp[i] = '/';
        }
    }
}

static int vfs_is_valid_handle(void *h) {
    uintptr_t p = (uintptr_t)h;
    uintptr_t base = (uintptr_t)&s_vfs[0];
    uintptr_t end  = (uintptr_t)&s_vfs[VFS_MAX_NODES];
    if (p < base || p >= end) return 0;
    if (((p - base) % sizeof(vfs_node_t)) != 0) return 0;
    return ((vfs_node_t *)h)->used;
}

static void vfs_init(void) {
    kmemset(s_vfs, 0, sizeof(s_vfs));
    static const char *const init_dirs[] = {
        "etc", "home", "home/user", "apps", "masaustu",
        "belgeler", "indirilenler", "uygulamalar", "logs"
    };
    for (size_t i = 0; i < sizeof(init_dirs) / sizeof(init_dirs[0]); i++) {
        vfs_ensure_parents(init_dirs[i]);
        vfs_alloc_node(init_dirs[i], 1);
    }
    vfs_alloc_node("etc/settings.cfg", 0);
}

static void *arm64_fs_root(void) { return NULL; }

static void *arm64_fs_create(void *dir, const char *name, int is_dir) {
    char norm[VFS_PATH_MAX];
    if (vfs_is_valid_handle(dir)) {
        vfs_node_t *d = (vfs_node_t *)dir;
        vfs_join_path(d->path, name, norm, sizeof(norm));
    } else {
        vfs_norm_path(name, norm, sizeof(norm));
    }
    if (!norm[0]) return NULL;
    vfs_ensure_parents(norm);
    return (void *)vfs_alloc_node(norm, is_dir);
}

static void *arm64_fs_find(void *dir, const char *name) {
    char norm[VFS_PATH_MAX];
    if (vfs_is_valid_handle(dir)) {
        vfs_node_t *d = (vfs_node_t *)dir;
        vfs_join_path(d->path, name, norm, sizeof(norm));
    } else {
        vfs_norm_path(name, norm, sizeof(norm));
    }
    return (void *)vfs_find_norm(norm);
}

static int arm64_fs_write(void *file, const void *data, uint32_t size) {
    if (!vfs_is_valid_handle(file)) return -1;
    vfs_node_t *n = (vfs_node_t *)file;
    if (n->is_dir) return -1;
    if (size == 0) {
        n->size = 0;
        return 0;
    }
    if (!data) return -1;
    if (size > n->cap) {
        uint32_t new_cap = (size + 255U) & ~255U;
        uint8_t *nb = (uint8_t *)krealloc(n->data, new_cap);
        if (!nb) return -1;
        n->data = nb;
        n->cap  = new_cap;
    }
    kmemcpy(n->data, data, size);
    n->size = size;
    return 0;
}

static uint32_t arm64_fs_read(void *file, void *buf, uint32_t size) {
    if (!vfs_is_valid_handle(file) || !buf || size == 0) return 0;
    vfs_node_t *n = (vfs_node_t *)file;
    if (n->is_dir || !n->data || n->size == 0) return 0;
    uint32_t copy = (n->size < size) ? n->size : size;
    kmemcpy(buf, n->data, copy);
    return copy;
}

static int arm64_fs_count(void) {
    int c = 0;
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (s_vfs[i].used && !s_vfs[i].is_dir) c++;
    }
    return c;
}

static vfs_node_t *vfs_file_at(int idx) {
    if (idx < 0) return NULL;
    int c = 0;
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (s_vfs[i].used && !s_vfs[i].is_dir) {
            if (c == idx) return &s_vfs[i];
            c++;
        }
    }
    return NULL;
}

static const char *arm64_fs_name(int idx) {
    vfs_node_t *n = vfs_file_at(idx);
    return n ? n->path : NULL;
}

static uint32_t arm64_fs_size(int idx) {
    vfs_node_t *n = vfs_file_at(idx);
    return n ? n->size : 0U;
}

static int arm64_fs_remove(const char *name) {
    char norm[VFS_PATH_MAX];
    vfs_norm_path(name, norm, sizeof(norm));
    vfs_node_t *n = vfs_find_norm(norm);
    if (!n) return -1;
    if (n->data) kfree(n->data);
    kmemset(n, 0, sizeof(*n));
    return 0;
}

static int arm64_fs_mkdir(const char *path) {
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    if (!norm[0]) return 0;
    vfs_ensure_parents(norm);
    return vfs_alloc_node(norm, 1) ? 0 : -1;
}

static void *arm64_fs_create_in(const char *path, const char *name, int is_dir) {
    char norm[VFS_PATH_MAX];
    vfs_join_path(path, name, norm, sizeof(norm));
    if (!norm[0]) return NULL;
    vfs_ensure_parents(norm);
    return (void *)vfs_alloc_node(norm, is_dir);
}

static void *arm64_fs_find_in(const char *path, const char *name) {
    char norm[VFS_PATH_MAX];
    vfs_join_path(path, name, norm, sizeof(norm));
    return (void *)vfs_find_norm(norm);
}

static uint32_t arm64_fs_read_path(const char *path, void *buf, uint32_t size) {
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    vfs_node_t *n = vfs_find_norm(norm);
    return arm64_fs_read((void *)n, buf, size);
}

int arm64_vfs_ensure_dir(const char *path) {
    return arm64_fs_mkdir(path);
}

int arm64_vfs_seed_file(const char *path, const void *data, uint32_t size) {
    if (!path || !path[0]) return -1;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    if (!norm[0]) return -1;
    vfs_ensure_parents(norm);
    vfs_node_t *n = vfs_alloc_node(norm, 0);
    if (!n || n->is_dir) return -1;
    return arm64_fs_write((void *)n, data, size);
}

int arm64_vfs_stat(const char *path, uint32_t *size_out, int *is_dir_out) {
    if (!path) return -EL0_EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    if (!norm[0]) {
        if (size_out) *size_out = 0;
        if (is_dir_out) *is_dir_out = 1;
        return 0;
    }
    vfs_node_t *n = vfs_find_norm(norm);
    if (!n) return -EL0_ENOENT;
    if (size_out) *size_out = n->size;
    if (is_dir_out) *is_dir_out = n->is_dir;
    return 0;
}

int arm64_vfs_open_file(const char *path, int flags, char *norm_out, size_t norm_cap) {
    if (!path || !norm_out || norm_cap == 0) return -EL0_EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    if (!norm[0]) return -EL0_EISDIR;

    vfs_node_t *n = vfs_find_norm(norm);
    if (n) {
        if (n->is_dir) return -EL0_EISDIR;
        if ((flags & EL0_O_CREAT) && (flags & EL0_O_EXCL)) return -EL0_EEXIST;
        if ((flags & EL0_O_TRUNC) && ((flags & EL0_O_ACCMODE) != EL0_O_RDONLY)) {
            n->size = 0;
        }
    } else {
        if (!(flags & EL0_O_CREAT)) return -EL0_ENOENT;
        /* POSIX openat requires parent directory to exist */
        int last_sl = -1;
        for (int i = 0; norm[i]; i++) {
            if (norm[i] == '/') last_sl = i;
        }
        if (last_sl > 0) {
            char parent[VFS_PATH_MAX];
            vfs_strcpy(parent, sizeof(parent), norm);
            parent[last_sl] = '\0';
            vfs_node_t *pnode = vfs_find_norm(parent);
            if (!pnode || !pnode->is_dir) return -EL0_ENOENT;
        }
        n = vfs_alloc_node(norm, 0);
        if (!n) return -EL0_ENOSPC;
    }

    vfs_strcpy(norm_out, norm_cap, norm);
    return 0;
}

int64_t arm64_vfs_pread(const char *path, uint64_t offset, void *buf, size_t len) {
    if (!path || !buf) return -EL0_EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    vfs_node_t *n = vfs_find_norm(norm);
    if (!n) return -EL0_ENOENT;
    if (n->is_dir) return -EL0_EISDIR;
    if (len == 0 || offset >= (uint64_t)n->size) return 0;

    size_t avail = (size_t)((uint64_t)n->size - offset);
    size_t copy = (len < avail) ? len : avail;
    if (copy > 0 && n->data) {
        kmemcpy(buf, n->data + (size_t)offset, copy);
    }
    return (int64_t)copy;
}

int64_t arm64_vfs_pwrite(const char *path, uint64_t offset, const void *buf, size_t len) {
    if (!path || (!buf && len > 0)) return -EL0_EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    vfs_node_t *n = vfs_find_norm(norm);
    if (!n) return -EL0_ENOENT;
    if (n->is_dir) return -EL0_EISDIR;
    if (len == 0) return 0;

    if (offset > 0x10000000ULL || len > 0x10000000ULL) return -EL0_ENOSPC;
    uint32_t end = (uint32_t)(offset + len);
    if (end > n->cap) {
        uint32_t new_cap = (end + 255U) & ~255U;
        uint8_t *nb = (uint8_t *)krealloc(n->data, new_cap);
        if (!nb) return -EL0_ENOSPC;
        n->data = nb;
        n->cap = new_cap;
    }
    if (offset > (uint64_t)n->size) {
        kmemset(n->data + n->size, 0, (size_t)(offset - (uint64_t)n->size));
    }
    kmemcpy(n->data + (size_t)offset, buf, len);
    if (end > n->size) {
        n->size = end;
    }
    return (int64_t)len;
}

int arm64_vfs_unlink(const char *path, int flags) {
    if (!path) return -EL0_EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    if (!norm[0]) return -EL0_EPERM;
    vfs_node_t *n = vfs_find_norm(norm);
    if (!n) return -EL0_ENOENT;
    if (n->is_dir && !(flags & EL0_AT_REMOVEDIR)) return -EL0_EISDIR;
    if (!n->is_dir && (flags & EL0_AT_REMOVEDIR)) return -EL0_EINVAL;
    if (n->data) kfree(n->data);
    kmemset(n, 0, sizeof(*n));
    return 0;
}

uint32_t arm64_vfs_read_path(const char *path, void *buf, uint32_t size) {
    return arm64_fs_read_path(path, buf, size);
}

int arm64_vfs_mkdir(const char *path) {
    if (!path) return -EL0_EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    if (!norm[0]) return -EL0_EEXIST;
    if (vfs_find_norm(norm)) return -EL0_EEXIST;

    int last_sl = -1;
    for (int i = 0; norm[i]; i++) {
        if (norm[i] == '/') last_sl = i;
    }
    if (last_sl > 0) {
        char parent[VFS_PATH_MAX];
        vfs_strcpy(parent, sizeof(parent), norm);
        parent[last_sl] = '\0';
        vfs_node_t *pnode = vfs_find_norm(parent);
        if (!pnode) return -EL0_ENOENT;
        if (!pnode->is_dir) return -EL0_ENOTDIR;
    }
    return vfs_alloc_node(norm, 1) ? 0 : -EL0_ENOSPC;
}

int arm64_vfs_truncate(const char *path, uint32_t new_size) {
    if (!path) return -EL0_EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    vfs_node_t *n = vfs_find_norm(norm);
    if (!n) return -EL0_ENOENT;
    if (n->is_dir) return -EL0_EISDIR;
    if (new_size > 0x10000000U) return -EL0_ENOSPC;
    if (new_size <= n->size) {
        n->size = new_size;
        return 0;
    }
    if (new_size > n->cap) {
        uint32_t new_cap = (new_size + 255U) & ~255U;
        uint8_t *nb = (uint8_t *)krealloc(n->data, new_cap);
        if (!nb) return -EL0_ENOSPC;
        n->data = nb;
        n->cap = new_cap;
    }
    kmemset(n->data + n->size, 0, (size_t)(new_size - n->size));
    n->size = new_size;
    return 0;
}

int arm64_vfs_rename(const char *from, const char *to) {
    if (!from || !to) return -EL0_EINVAL;
    char nfrom[VFS_PATH_MAX], nto[VFS_PATH_MAX];
    vfs_norm_path(from, nfrom, sizeof(nfrom));
    vfs_norm_path(to, nto, sizeof(nto));
    if (!nfrom[0] || !nto[0]) return -EL0_EINVAL;
    vfs_node_t *src = vfs_find_norm(nfrom);
    if (!src) return -EL0_ENOENT;

    int last_sl = -1;
    for (int i = 0; nto[i]; i++) {
        if (nto[i] == '/') last_sl = i;
    }
    if (last_sl > 0) {
        char parent[VFS_PATH_MAX];
        vfs_strcpy(parent, sizeof(parent), nto);
        parent[last_sl] = '\0';
        vfs_node_t *pnode = vfs_find_norm(parent);
        if (!pnode) return -EL0_ENOENT;
        if (!pnode->is_dir) return -EL0_ENOTDIR;
    }
    vfs_node_t *dst = vfs_find_norm(nto);
    if (dst && dst != src) {
        if (dst->data) kfree(dst->data);
        kmemset(dst, 0, sizeof(*dst));
    }
    vfs_strcpy(src->path, sizeof(src->path), nto);
    return 0;
}

static int vfs_is_direct_child(const char *dir_norm, const char *node_path, const char **child_out) {
    size_t dlen = kstrlen(dir_norm);
    const char *rest = node_path;
    if (dlen > 0) {
        if (kstrncmp(node_path, dir_norm, dlen) != 0 || node_path[dlen] != '/') {
            return 0;
        }
        rest = node_path + dlen + 1;
    }
    if (!rest[0]) return 0;
    for (size_t i = 0; rest[i]; i++) {
        if (rest[i] == '/') return 0;
    }
    if (child_out) *child_out = rest;
    return 1;
}

static int arm64_fs_count_dir(const char *path) {
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    int c = 0;
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (s_vfs[i].used && vfs_is_direct_child(norm, s_vfs[i].path, NULL)) {
            c++;
        }
    }
    return c;
}

static int arm64_fs_list_dir(const char *path, int idx, char *out, int cap, int *is_dir) {
    if (idx < 0) return -1;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    int c = 0;
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        const char *child = NULL;
        if (s_vfs[i].used && vfs_is_direct_child(norm, s_vfs[i].path, &child)) {
            if (c == idx) {
                if (out && cap > 0) vfs_strcpy(out, (size_t)cap, child);
                if (is_dir) *is_dir = s_vfs[i].is_dir;
                return 0;
            }
            c++;
        }
    }
    return -1;
}

int arm64_vfs_list_dir(const char *path, int idx, char *name_out, size_t name_cap, int *is_dir_out) {
    return arm64_fs_list_dir(path, idx, name_out, (int)name_cap, is_dir_out);
}

static int arm64_fs_stat_handle(void *file, asi_stat_t *out) {
    if (!vfs_is_valid_handle(file) || !out) return -1;
    vfs_node_t *n = (vfs_node_t *)file;
    out->uid    = n->uid;
    out->gid    = n->gid;
    out->mode   = n->mode;
    out->is_dir = (uint32_t)n->is_dir;
    out->size   = n->size;
    return 0;
}

static int arm64_fs_stat(const char *path, asi_stat_t *out) {
    if (!out) return -1;
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    if (!norm[0]) {
        out->uid = 0; out->gid = 0; out->mode = 0755U;
        out->is_dir = 1U; out->size = 0U;
        return 0;
    }
    vfs_node_t *n = vfs_find_norm(norm);
    return arm64_fs_stat_handle((void *)n, out);
}

static int arm64_fs_chmod(const char *path, uint32_t mode) {
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    vfs_node_t *n = vfs_find_norm(norm);
    if (!n) return -1;
    n->mode = mode;
    return 0;
}

static int arm64_fs_chown(const char *path, int uid, int gid) {
    char norm[VFS_PATH_MAX];
    vfs_norm_path(path, norm, sizeof(norm));
    vfs_node_t *n = vfs_find_norm(norm);
    if (!n) return -1;
    n->uid = (uint32_t)uid;
    n->gid = (uint32_t)gid;
    return 0;
}

static void arm64_fs_set_subject(int uid, int gid) {
    s_subj_uid = (uint32_t)uid;
    s_subj_gid = (uint32_t)gid;
}

static int arm64_fs_rename(const char *from, const char *to) {
    char nfrom[VFS_PATH_MAX], nto[VFS_PATH_MAX];
    vfs_norm_path(from, nfrom, sizeof(nfrom));
    vfs_norm_path(to, nto, sizeof(nto));
    vfs_node_t *src = vfs_find_norm(nfrom);
    if (!src || !nto[0]) return -1;
    vfs_node_t *dst = vfs_find_norm(nto);
    if (dst && dst != src) {
        if (dst->data) kfree(dst->data);
        kmemset(dst, 0, sizeof(*dst));
    }
    vfs_ensure_parents(nto);
    vfs_strcpy(src->path, sizeof(src->path), nto);
    return 0;
}

static int arm64_fs_fsck(int fix, int *problems, int *fixed) {
    (void)fix;
    if (problems) *problems = 0;
    if (fixed)    *fixed    = 0;
    return 0;
}

static asi_fs_t s_fs = {
    .root        = arm64_fs_root,
    .create      = arm64_fs_create,
    .find        = arm64_fs_find,
    .write       = arm64_fs_write,
    .read        = arm64_fs_read,
    .count       = arm64_fs_count,
    .name        = arm64_fs_name,
    .size        = arm64_fs_size,
    .remove      = arm64_fs_remove,
    .mkdir       = arm64_fs_mkdir,
    .create_in   = arm64_fs_create_in,
    .find_in     = arm64_fs_find_in,
    .read_path   = arm64_fs_read_path,
    .count_dir   = arm64_fs_count_dir,
    .list_dir    = arm64_fs_list_dir,
    .stat        = arm64_fs_stat,
    .stat_handle = arm64_fs_stat_handle,
    .chmod       = arm64_fs_chmod,
    .chown       = arm64_fs_chown,
    .set_subject = arm64_fs_set_subject,
    .rename      = arm64_fs_rename,
    .fsck        = arm64_fs_fsck,
};

/* =========================================================================
 * System & Power Control (BCM2711 PM Watchdog + WFI)
 * ========================================================================= */

static void arm64_sys_shutdown(void) {
    uart_printf("[rpi4] System shutdown -> halting CPU\n");
    __asm__ volatile("msr daifset, #0xf" ::: "memory");
    while (1) {
        wfi();
    }
}

static void arm64_sys_reboot(void) {
    uart_printf("[rpi4] Triggering BCM2711 PM watchdog reset...\n");
    msleep(50);
    mmio_write32(BCM2711_PM_WDOG, 0x5A00000AU);
    uint32_t rstc = mmio_read32(BCM2711_PM_RSTC);
    rstc = (rstc & ~0x00000030U) | 0x5A000020U;
    mmio_write32(BCM2711_PM_RSTC, rstc);
    while (1) {
        wfe();
    }
}

static void arm64_sys_writeback(void) {}
static void arm64_sys_recover_begin(arctian_recover_t *ctx, uint32_t timeout_ms) {
    if (ctx) {
        ctx->active = 1;
        ctx->deadline_ms = (uint32_t)timer_uptime_ms() + timeout_ms;
    }
}
static void arm64_sys_recover_end(void) {}
static int  arm64_sys_esp_update(const void *elf, uint32_t sz) { (void)elf; (void)sz; return -1; }
static int  arm64_sys_av_enabled(void) { return 0; }
static void arm64_sys_av_set(int on) { (void)on; }
static int  arm64_sys_av_scan_file(const char *p, char *t, int c) { (void)p; if (t && c > 0) t[0] = 0; return 0; }
static int  arm64_sys_av_scan_dir(const char *d, int *fs, int *th, char *fp, int pc, char *fn, int nc) {
    (void)d;
    if (fs) *fs = 0;
    if (th) *th = 0;
    if (fp && pc > 0) fp[0] = 0;
    if (fn && nc > 0) fn[0] = 0;
    return 0;
}
static int  arm64_sys_av_quarantine(const char *p) { (void)p; return -1; }
static const char *arm64_sys_av_alert(void) { return ""; }
static int  arm64_sys_sec_strict(void) { return 0; }
static void arm64_sys_sec_strict_set(int on) { (void)on; }
static void arm64_sys_sec_consent_reg(int (*h)(const char *, int, const char *)) { (void)h; }
static void arm64_sys_sec_consent_drain(void) {}

static asi_system_t s_system = {
    .shutdown               = arm64_sys_shutdown,
    .reboot                 = arm64_sys_reboot,
    .writeback              = arm64_sys_writeback,
    .recover_begin          = arm64_sys_recover_begin,
    .recover_end            = arm64_sys_recover_end,
    .esp_update_kernel      = arm64_sys_esp_update,
    .av_is_enabled          = arm64_sys_av_enabled,
    .av_set_enabled         = arm64_sys_av_set,
    .av_scan_file           = arm64_sys_av_scan_file,
    .av_scan_dir            = arm64_sys_av_scan_dir,
    .av_quarantine_file     = arm64_sys_av_quarantine,
    .av_get_last_alert      = arm64_sys_av_alert,
    .sec_strict_is_enabled  = arm64_sys_sec_strict,
    .sec_strict_set_enabled = arm64_sys_sec_strict_set,
    .sec_consent_register   = arm64_sys_sec_consent_reg,
    .sec_consent_drain      = arm64_sys_sec_consent_drain,
};

/* =========================================================================
 * Stub Subsystems (Net, Proc, Lab, Sandbox, Audio, Crypt, FW, Power, Spool, Log, Dev, WLF, POSIX)
 * ========================================================================= */

static int  stub_ret_0(void) { return 0; }
static int  stub_ret_m1(void) { return -1; }
static void stub_noop(void) {}
static const char *stub_empty_str(void) { return ""; }

static char s_wifi_ssid_cache[33];

static int  net_present(void) { return (genet_rpi4_present() || brcm_wifi_hw_present()) ? 1 : 0; }
static int  net_send(const void *d, uint32_t l) {
    if (genet_rpi4_link_up()) {
        return genet_rpi4_send(d, l);
    }
    brcm_wifi_status_t wst;
    if (brcm_wifi_status(&wst) == 0 && wst.state == BRCM_WIFI_STATE_CONNECTED) {
        return brcm_wifi_send(d, l);
    }
    return -1;
}
static int  net_recv(void *b, uint32_t m) {
    if (genet_rpi4_present()) {
        int r = genet_rpi4_recv(b, m);
        if (r > 0) return r;
    }
    if (brcm_wifi_hw_present()) {
        int r = brcm_wifi_recv(b, m);
        if (r > 0) return r;
    }
    return -1;
}
static void net_ip4(uint8_t out[4]) { if (out) kmemset(out, 0, 4); }
static void net_mac(uint8_t out[6]) {
    if (!out) return;
    if (genet_rpi4_present() && (genet_rpi4_link_up() || !brcm_wifi_hw_present())) {
        genet_rpi4_get_mac(out);
        return;
    }
    if (brcm_wifi_hw_present()) {
        brcm_wifi_get_mac(out);
        return;
    }
    kmemset(out, 0, 6);
}
static int  net_link_type(void) {
    brcm_wifi_status_t wst;
    if (brcm_wifi_status(&wst) == 0 && wst.state == BRCM_WIFI_STATE_CONNECTED) {
        return ASI_LINK_WIFI;
    }
    if (genet_rpi4_link_up()) {
        return ASI_LINK_ETHERNET;
    }
    return ASI_LINK_NONE;
}
static int  net_link_up(void) { return (net_link_type() != ASI_LINK_NONE) ? 1 : 0; }
static int  net_wifi_hw(void) { return brcm_wifi_hw_present() ? 1 : 0; }
static int  net_wifi_scan(asi_wifi_net_t *o, int m) {
    if (!o || m <= 0) return 0;
    brcm_wifi_scan_result_t res[16];
    int req = (m < 16) ? m : 16;
    int n = brcm_wifi_scan(res, req);
    for (int i = 0; i < n; i++) {
        kmemset(&o[i], 0, sizeof(o[i]));
        kmemcpy(o[i].ssid, res[i].ssid, sizeof(o[i].ssid));
        o[i].rssi   = (int)res[i].rssi;
        o[i].secure = (int)res[i].secure;
    }
    return n;
}
static int  net_wifi_conn(const char *s, const char *p) { return brcm_wifi_connect(s, p); }
static int  net_wifi_disconn(void) { return brcm_wifi_disconnect(); }
static int  net_wifi_state(void) {
    brcm_wifi_status_t wst;
    if (brcm_wifi_status(&wst) != 0) return ASI_WIFI_OFF;
    return wst.state;
}
static const char *net_wifi_ssid(void) {
    brcm_wifi_status_t wst;
    if (brcm_wifi_status(&wst) == 0 && wst.state == BRCM_WIFI_STATE_CONNECTED) {
        kmemcpy(s_wifi_ssid_cache, wst.ssid, sizeof(s_wifi_ssid_cache));
        s_wifi_ssid_cache[32] = '\0';
        return s_wifi_ssid_cache;
    }
    return "";
}
static int  net_dns_res(const char *h, uint8_t ip[4]) { (void)h; if (ip) kmemset(ip, 0, 4); return -1; }
static int  net_tcp_conn(const uint8_t ip[4], uint16_t p) { (void)ip; (void)p; return -1; }
static int  net_tcp_sr(int c, const void *d, uint32_t l) { (void)c; (void)d; (void)l; return -1; }
static int  net_tcp_rc(int c, void *b, uint32_t m) { (void)c; (void)b; (void)m; return -1; }
static int  net_tcp_i(int c) { (void)c; return -1; }
static const char *net_http(const char *u, uint32_t *lo) { (void)u; if (lo) *lo = 0; return NULL; }
static int  net_dl(const char *u, void *d, uint32_t c, uint32_t *lo) { (void)u; (void)d; (void)c; if (lo) *lo = 0; return -1; }
static int  net_submit(void (*fn)(void *), asi_net_done_t done, void *u) { (void)fn; (void)done; (void)u; return -1; }
static void net_cookie_set(const char *h, const char *n, const char *v) { (void)h; (void)n; (void)v; }
static void net_cookie_set2(const char *h, const char *n, const char *v, int s) { (void)h; (void)n; (void)v; (void)s; }
static int  net_sock_i(int a) { (void)a; return -1; }
static int  net_sock_addr(int fd, const uint8_t ip[4], uint16_t p) { (void)fd; (void)ip; (void)p; return -1; }
static int  net_dl_size(const char *u, uint32_t *s) { (void)u; if (s) *s = 0; return -1; }
static int  net_dl_raw(const char *u, uint32_t l, uint32_t *s, uint32_t *c) { (void)u; (void)l; if (s) *s = 0; if (c) *c = 0; return -1; }
static const char *net_http_req(const char *m, const char *u, const char *ct, const char *eh,
                                const void *b, uint32_t bl, int *st, uint32_t *lo) {
    (void)m; (void)u; (void)ct; (void)eh; (void)b; (void)bl;
    if (st) *st = -1;
    if (lo) *lo = 0;
    return NULL;
}
static uint32_t net_cookie_exp(char *o, uint32_t c) { if (o && c) o[0] = 0; return 0U; }
static int  net_ws_open(const char *u) { (void)u; return -1; }
static int  net_ws_send(int id, const void *d, uint32_t l, int b) { (void)id; (void)d; (void)l; (void)b; return -1; }
static int  net_ws_recv(int id, void *b, uint32_t c, int *ib) { (void)id; (void)b; (void)c; (void)ib; return -1; }
static void net_ws_close(int id) { (void)id; }

static asi_net_t s_net = {
    .present         = net_present,
    .send            = net_send,
    .recv            = net_recv,
    .has             = stub_ret_0,
    .mac             = net_mac,
    .link_type       = net_link_type,
    .link_up         = net_link_up,
    .ip              = net_ip4,
    .netmask         = net_ip4,
    .gateway         = net_ip4,
    .dns             = net_ip4,
    .configured      = stub_ret_0,
    .autoconfig      = stub_ret_m1,
    .wifi_hw         = net_wifi_hw,
    .wifi_scan       = net_wifi_scan,
    .wifi_connect    = net_wifi_conn,
    .wifi_disconnect = net_wifi_disconn,
    .wifi_state      = net_wifi_state,
    .wifi_ssid       = net_wifi_ssid,
    .poll            = stub_noop,
    .dns_resolve     = net_dns_res,
    .tcp_connect     = net_tcp_conn,
    .tcp_send        = net_tcp_sr,
    .tcp_recv        = net_tcp_rc,
    .tcp_close       = net_tcp_i,
    .tcp_state       = net_tcp_i,
    .http_get        = net_http,
    .https_get       = net_http,
    .download        = net_dl,
    .submit          = net_submit,
    .busy            = stub_ret_0,
    .service         = stub_noop,
    .last_url        = stub_empty_str,
    .cookie_set      = net_cookie_set,
    .sock_socket     = net_sock_i,
    .sock_bind       = net_sock_addr,
    .sock_listen     = net_sock_i,
    .sock_accept     = net_sock_i,
    .sock_connect    = net_sock_addr,
    .sock_send       = net_tcp_sr,
    .sock_recv       = net_tcp_rc,
    .sock_close      = net_sock_i,
    .sock_state      = net_sock_i,
    .sock_port       = net_sock_i,
    .cookie_set2     = net_cookie_set2,
    .dl_size         = net_dl_size,
    .download_raw    = net_dl_raw,
    .http_request    = net_http_req,
    .cookie_export   = net_cookie_exp,
    .ws_open         = net_ws_open,
    .ws_send         = net_ws_send,
    .ws_recv         = net_ws_recv,
    .ws_state        = net_sock_i,
    .ws_close        = net_ws_close,
};

static int proc_spawn(const char *n, void (*e)(void *), void *a) { (void)n; (void)e; (void)a; return -1; }
static int proc_exec(void (*e)(void *), void *a) { (void)e; (void)a; return -1; }
static void proc_exit(int c) { (void)c; }
static int proc_wait(int p, int *c) { (void)p; if (c) *c = -1; return -1; }
static int proc_kill(int p) { (void)p; return -1; }
static int proc_getpid(void) { return 1; }
static int proc_getppid(void) { return 0; }
static int proc_count(void) { return 1; }
static int proc_info(int i, int *pid, char *name, int cap, int *state, int *ppid, int *code) {
    if (i != 0) return -1;
    if (pid) *pid = 1;
    if (name && cap > 0) vfs_strcpy(name, (size_t)cap, "desktop");
    if (state) *state = 1;
    if (ppid) *ppid = 0;
    if (code) *code = 0;
    return 0;
}
static int proc_app_open(const char *t) { (void)t; return -1; }
static int proc_app_open_caps(const char *t, uint32_t c) { (void)t; (void)c; return -1; }
static void proc_app_close(int p, int c) { (void)p; (void)c; }
static int proc_reap(int *c) { (void)c; return 0; }
static uint32_t proc_caps_of(int p) { (void)p; return CAP_ALL; }
static int proc_info_ex(int i, asi_proc_info_t *out) {
    if (i != 0 || !out) return -1;
    kmemset(out, 0, sizeof(*out));
    out->pid = 1;
    out->state = 1;
    out->caps = CAP_ALL;
    out->flags = ASI_PROC_FLAG_APP;
    out->cpu_ticks = (uint32_t)timer_uptime_ms();
    vfs_strcpy(out->name, sizeof(out->name), "desktop");
    return 0;
}
static uint32_t proc_sys_ticks(void) { return (uint32_t)timer_uptime_ms(); }
static int proc_oom_list(asi_oom_app_t *o, int m) { (void)o; (void)m; return 0; }

static asi_proc_t s_proc = {
    .spawn           = proc_spawn,
    .fork            = proc_spawn,
    .exec            = proc_exec,
    .exit            = proc_exit,
    .wait            = proc_wait,
    .kill            = proc_kill,
    .getpid          = proc_getpid,
    .getppid         = proc_getppid,
    .count           = proc_count,
    .info            = proc_info,
    .app_open        = proc_app_open,
    .app_close       = proc_app_close,
    .reap            = proc_reap,
    .app_open_caps   = proc_app_open_caps,
    .caps_of         = proc_caps_of,
    .info_ex         = proc_info_ex,
    .sys_ticks       = proc_sys_ticks,
    .oom_state       = stub_ret_0,
    .oom_freeze_apps = stub_noop,
    .oom_thaw_apps   = stub_noop,
    .oom_list_apps   = proc_oom_list,
    .oom_kill_app    = proc_kill,
};

static asi_lab_t s_lab = {
    .selftest     = stub_ret_0,
    .thread_count = stub_ret_0,
    .shm_count    = stub_ret_0,
    .pipe_test    = stub_ret_0,
};

static uint32_t s_sb_uid = 0;
static uint32_t s_sb_gid = 0;
static void sb_enter(int p) { (void)p; }
static uint32_t sb_cur(void) { return CAP_ALL; }
static int sb_chk(uint32_t c) { (void)c; return 1; }
static void sb_set_uid(int u, int g) { s_sb_uid = (uint32_t)u; s_sb_gid = (uint32_t)g; }
static uint32_t sb_uid(void) { return s_sb_uid; }
static uint32_t sb_gid(void) { return s_sb_gid; }
static void sb_subj_beg(const char *a, const char *b, const char *c, int t) { (void)a; (void)b; (void)c; (void)t; }
static int sb_set_pol(int (*fn)(const char *, int)) { (void)fn; return 0; }
static void sb_set_user(uint16_t u, uint16_t g) { s_sb_uid = u; s_sb_gid = g; }

static asi_sandbox_t s_sandbox = {
    .enter           = sb_enter,
    .leave           = stub_noop,
    .current         = sb_cur,
    .check           = sb_chk,
    .last_error      = stub_ret_0,
    .selftest        = stub_ret_0,
    .set_uid         = sb_set_uid,
    .uid             = sb_uid,
    .gid             = sb_gid,
    .subject_begin   = sb_subj_beg,
    .subject_end     = stub_noop,
    .subject_id      = stub_empty_str,
    .subject_title   = stub_empty_str,
    .subject_home    = stub_empty_str,
    .subject_trusted = stub_ret_0,
    .subject_active  = stub_ret_0,
    .dispatch_begin  = stub_noop,
    .dispatch_end    = stub_noop,
    .dispatch_active = stub_ret_0,
    .set_policy      = sb_set_pol,
    .set_user        = sb_set_user,
};

static int s_audio_vol = 50;
static int audio_play(const void *d, uint32_t l) { (void)d; (void)l; return -1; }
static int audio_set_vol(int p) { s_audio_vol = (p < 0) ? 0 : (p > 100 ? 100 : p); return 0; }
static int audio_get_vol(void) { return s_audio_vol; }
static const char *audio_err(void) { return "no audio"; }
static uint32_t audio_sr(void) { return 44100U; }

static asi_audio_t s_audio = {
    .present     = stub_ret_0,
    .play_wav    = audio_play,
    .stop        = stub_noop,
    .is_playing  = stub_ret_0,
    .set_volume  = audio_set_vol,
    .volume      = audio_get_vol,
    .service     = stub_noop,
    .last_error  = audio_err,
    .sample_rate = audio_sr,
};

static int crypt_pass(const char *p) { (void)p; return -1; }
static int crypt_unlocked(void) { return 1; }
static int crypt_unlock(const char *p) { (void)p; return 0; }
static const char *crypt_status(void) { return "none"; }

static asi_crypt_t s_crypt = {
    .present  = stub_ret_0,
    .unlocked = crypt_unlocked,
    .unlock   = crypt_unlock,
    .setup    = crypt_pass,
    .disable  = crypt_pass,
    .status   = crypt_status,
};

static int fw_set_en(int on) { (void)on; return 0; }
static int fw_rule(int i, asi_fw_rule_t *o) { (void)i; (void)o; return -1; }
static int fw_add(const asi_fw_rule_t *r) { (void)r; return -1; }
static int fw_rem(int i) { (void)i; return -1; }

static asi_firewall_t s_firewall = {
    .enabled     = stub_ret_0,
    .set_enabled = fw_set_en,
    .count       = stub_ret_0,
    .rule        = fw_rule,
    .add         = fw_add,
    .remove      = fw_rem,
    .clear       = stub_ret_0,
    .save        = stub_ret_0,
    .load        = stub_ret_0,
    .selftest    = stub_ret_0,
};

static int s_brightness = 100;
static int pwr_pct(void) { return 100; }
static int pwr_bri_get(void) { return s_brightness; }
static int pwr_bri_set(int p) { s_brightness = (p < 0) ? 0 : (p > 100 ? 100 : p); return 0; }

static asi_power_t s_power = {
    .source         = stub_ret_0, /* ASI_POWER_AC */
    .percent        = pwr_pct,
    .present        = stub_ret_0,
    .charging       = stub_ret_0,
    .minutes        = stub_ret_m1,
    .acpi           = stub_ret_0,
    .sleep          = stub_noop,
    .brightness_get = pwr_bri_get,
    .brightness_set = pwr_bri_set,
};

static int spool_sub(const char *n, const void *d, uint32_t l) { (void)n; (void)d; (void)l; return -1; }
static int spool_info(int i, int *id, char *n, int c, uint32_t *l) { (void)i; (void)id; (void)n; (void)c; (void)l; return -1; }
static int spool_can(int id) { (void)id; return -1; }
static int spool_lp(char *o, int c) { if (o && c > 0) o[0] = 0; return -1; }

static asi_spool_t s_spool = {
    .submit    = spool_sub,
    .count     = stub_ret_0,
    .info      = spool_info,
    .cancel    = spool_can,
    .process   = stub_ret_0,
    .last_path = spool_lp,
};

#define ARM64_LOG_CAP 64
static klog_entry_t s_log_ring[ARM64_LOG_CAP];
static int          s_log_count = 0;

static void log_write(int level, const char *tag, const char *msg) {
    int idx = s_log_count % ARM64_LOG_CAP;
    klog_entry_t *e = &s_log_ring[idx];
    e->level = (uint8_t)level;
    e->tick  = (uint32_t)timer_uptime_ms();
    vfs_strcpy(e->tag, sizeof(e->tag), tag ? tag : "");
    vfs_strcpy(e->msg, sizeof(e->msg), msg ? msg : "");
    s_log_count++;
    uart_printf("[%s] %s\n", e->tag, e->msg);
}

static int log_count(void) {
    return (s_log_count < ARM64_LOG_CAP) ? s_log_count : ARM64_LOG_CAP;
}

static int log_get(int i, klog_entry_t *out) {
    int cnt = log_count();
    if (!out || i < 0 || i >= cnt) return -1;
    int start = (s_log_count > ARM64_LOG_CAP) ? (s_log_count - ARM64_LOG_CAP) : 0;
    *out = s_log_ring[(start + i) % ARM64_LOG_CAP];
    return 0;
}

static void log_clear(void) { s_log_count = 0; }

static asi_log_t s_log = {
    .write = log_write,
    .count = log_count,
    .get   = log_get,
    .clear = log_clear,
    .flush = stub_ret_0,
};

static const char *const s_dev_names[] = {
    "BCM2711 PL011 UART0",
    "VideoCore HDMI Framebuffer",
    "ARM Generic Timer (CNTPCT_EL0)",
    "ARM GIC-400 Interrupt Controller",
};

static int dev_count(void) { return (int)(sizeof(s_dev_names) / sizeof(s_dev_names[0])); }
static const char *dev_name(int i) { return (i >= 0 && i < dev_count()) ? s_dev_names[i] : ""; }
static const char *dev_status(int i) { return (i >= 0 && i < dev_count()) ? "OK" : ""; }

static asi_dev_t s_dev = {
    .count  = dev_count,
    .name   = dev_name,
    .status = dev_status,
};

static int   wlf_run_img(const void *im, uint32_t s) {
    return arm64_wlf_run_bytes((const uint8_t *)im, s, "wlf_app");
}
static int   wlf_run_body(const void *im, uint32_t s, void *b) {
    (void)b;
    return arm64_wlf_run_bytes((const uint8_t *)im, s, "wlf_app");
}
static void *wlf_api_body(void *b) { (void)b; return NULL; }
static int   wlf_ev_push(void *b, uint64_t cb, uint64_t u, int64_t w, int64_t k) {
    (void)b; (void)cb; (void)u; (void)w; (void)k; return 0;
}
static void  wlf_app_ex(void *b) { (void)b; }

static asi_wlf_t s_wlf = {
    .run_image      = wlf_run_img,
    .run_image_body = wlf_run_body,
    .api_for_body   = wlf_api_body,
    .event_push     = wlf_ev_push,
    .broker_drain   = stub_noop,
    .app_exited     = wlf_app_ex,
};

static int      s_last_pid = 0;
static int      s_last_exit = 0;

asi_gfx_t *arm64_get_gfx_api(void) { return &s_gfx; }
asi_input_t *arm64_get_input_api(void) { return &s_input; }

static int  px_spawn_path(const char *p, char *const argv[], int argc) {
    if (arm64_el0_is_active()) return -EL0_EBUSY;
    int rc = arm64_wlf_run_path_argv(p, (const char **)argv, argc);
    if (rc < 0) return rc;
    s_last_pid = (s_last_pid <= 0) ? 1 : (s_last_pid + 1);
    s_last_exit = rc;
    return (rc == 0) ? s_last_pid : -rc;
}
static int  px_spawn_mem(const char *n, const uint8_t *e, uint64_t s, char *const argv[], int argc) {
    if (arm64_el0_is_active()) return -EL0_EBUSY;
    if (!e || s < 4ULL) return -EL0_EINVAL;
    int rc;
    uint32_t magic = (uint32_t)e[0] | ((uint32_t)e[1] << 8) |
                     ((uint32_t)e[2] << 16) | ((uint32_t)e[3] << 24);
    const char *fallback[1] = { n ? n : "wlf_app" };
    const char **av = (argv && argc > 0) ? (const char **)argv : fallback;
    int ac = (argv && argc > 0) ? argc : 1;
    if (magic == WLF_MAGIC) {
        if (s > 0xFFFFFFFFULL) return -EL0_EINVAL;
        rc = arm64_wlf_run_bytes_argv(e, (uint32_t)s, av, ac);
    } else {
        rc = arm64_elf64_load_and_run(e, s, av, ac);
    }
    if (rc < 0) return rc;
    s_last_pid = (s_last_pid <= 0) ? 1 : (s_last_pid + 1);
    s_last_exit = rc;
    return (rc == 0) ? s_last_pid : -rc;
}
static int  px_wait(int pid, int *ex) {
    if (s_last_pid <= 0 || (pid != -1 && pid != s_last_pid)) return -1;
    if (ex) *ex = s_last_exit;
    int ret = s_last_pid;
    s_last_pid = 0;
    return ret;
}
static asi_posix_t s_posix = {
    .spawn_elf_path         = px_spawn_path,
    .spawn_elf_mem          = px_spawn_mem,
    .wait_pid               = px_wait,
    .gfx_register_desktop   = arm64_gfx_register_desktop,
    .gfx_copy_rect          = arm64_gfx_copy_rect,
    .gfx_push_event         = arm64_gfx_push_event,
    .gfx_drain              = arm64_gfx_drain,
    .gfx_resize             = arm64_gfx_resize_win,
    .clip_seq               = arm64_gfx_clip_seq,
    .clip_get               = arm64_gfx_clip_get,
    .clip_set               = arm64_gfx_clip_set,
    .gfx_register_set_flags = arm64_gfx_register_set_flags,
};

/* =========================================================================
 * Root ASI Table Initialization
 * ========================================================================= */

static asi_t s_asi = {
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

static int s_asi_inited = 0;

void *asi_arm64_init(void) {
    if (s_asi_inited) {
        return (void *)&s_asi;
    }
    s_asi_inited = 1;

    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    const mobile_fb_info_t *mf = mobile_fb_info();
    const fdt_info_t *fi = fdt_get_info();
    uintptr_t h_start = (uintptr_t)__heap_start;
    uintptr_t h_end   = (uintptr_t)__heap_end;

    /* Clamp heap ceiling below GPU/framebuffer and ARM memory end */
    if (hi->arm_mem_size > 0U) {
        uintptr_t mem_top = (uintptr_t)hi->arm_mem_base + (uintptr_t)hi->arm_mem_size;
        if (mem_top < h_end) h_end = mem_top;
    } else if (fi && fi->has_mem && fi->mem_size > 0ULL && fi->mem_base <= h_start) {
        uintptr_t mem_top = (uintptr_t)(fi->mem_base + fi->mem_size);
        if (mem_top > h_start && mem_top < h_end) h_end = mem_top;
    }
    if (hi->fb_phys > h_start && (uintptr_t)hi->fb_phys < h_end) {
        h_end = (uintptr_t)hi->fb_phys;
    }
    if (mf && mf->ready && mf->fb_phys > h_start && (uintptr_t)mf->fb_phys < h_end) {
        h_end = (uintptr_t)mf->fb_phys;
    }

    heap_init(h_start, h_end);
    arm64_gfx_bridge_init();
    vfs_init();
    arm64_vfs_ensure_dir("/tmp");

    static const struct {
        const char          *path;
        const unsigned char *data;
        const unsigned int  *len;
    } k_seed_apps[] = {
        { "/apps/rpi_diag.wlf", g_rpi_diag_wlf, &g_rpi_diag_wlf_len },
        { "/apps/terminal.wlf", g_wlf_terminal, &g_wlf_terminal_len },
        { "/apps/dosya.wlf",    g_wlf_dosya,    &g_wlf_dosya_len },
        { "/apps/metin.wlf",    g_wlf_metin,    &g_wlf_metin_len },
        { "/apps/sistem.wlf",   g_wlf_sistem,   &g_wlf_sistem_len },
        { "/apps/foto.wlf",     g_wlf_foto,     &g_wlf_foto_len },
        { "/apps/takvim.wlf",   g_wlf_takvim,   &g_wlf_takvim_len },
        { "/apps/hesap.wlf",    g_wlf_hesap,    &g_wlf_hesap_len },
        { "/apps/medya.wlf",    g_wlf_medya,    &g_wlf_medya_len },
        { "/apps/gl_cube.wlf",  g_wlf_gl_cube,  &g_wlf_gl_cube_len },
    };
    uart_printf("[vfs] Seeded /tmp\n");
    for (size_t i = 0; i < sizeof(k_seed_apps) / sizeof(k_seed_apps[0]); i++) {
        uint32_t sz = (uint32_t)(*k_seed_apps[i].len);
        if (sz > 0U && arm64_vfs_seed_file(k_seed_apps[i].path, k_seed_apps[i].data, sz) == 0) {
            uart_printf("[vfs] Seeded %s (%u bytes)\n", k_seed_apps[i].path, sz);
        }
    }

    s_mouse_x = arm64_gfx_width() / 2;
    s_mouse_y = arm64_gfx_height() / 2;

    size_t h_tot = 0;
    heap_get_stats(&h_tot, NULL, NULL);
    uart_printf("[heap] 0x%016lx .. 0x%016lx (%lu MB usable)\n",
                (uint64_t)h_start, (uint64_t)h_end, (uint64_t)(h_tot / (1024ULL * 1024ULL)));

    extern void arm64_net_stack_init(asi_net_t *net_api, asi_firewall_t *fw_api);
    arm64_net_stack_init(&s_net, &s_firewall);

    uart_printf("[asi] ARM64 ASI v%u initialized (VFS + HDMI %dx%d + Timer)\n",
                ASI_VERSION, arm64_gfx_width(), arm64_gfx_height());

    return (void *)&s_asi;
}
