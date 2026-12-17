/* AArch64 EL0 Ring-3 Graphics & Input Bridge (posix_gfx for RPi4 HDMI/LVGL).
 *
 * Implements Arctian Ring-3 graphics & clipboard syscalls (500..508) and
 * bridges shared ARGB8888/XRGB8888 framebuffers + USB HID mouse/keyboard
 * events to the LVGL desktop compositor (desktop/posix_win.c) or directly
 * to the VideoCore HDMI framebuffer when the desktop shell is not active.
 */

#include "arch.h"
#include "asi.h"
#include "el0_posix.h"
#include "posix_gfx.h"

#define PGFX_MAX_WINS     32
#define PGFX_EV_CAP       64
#define PGFX_CLIP_CAP     4096U
#define PGFX_MAX_W        2560U
#define PGFX_MAX_H        1440U
#define PGFX_PAGE_SIZE    4096ULL
#define PGFX_LV_MAX_DIRTY 16

#define EL0_POLLIN  0x001U
#define EL0_POLLOUT 0x004U
#define EL0_POLLERR 0x008U

typedef struct {
    int x;
    int y;
    int w;
    int h;
} arm64_lv_rect_t;

/* Desktop / LVGL hooks (linked from desktop/posix_win.c, lv_port.c, lvgl) */
extern asi_gfx_t   *arm64_get_gfx_api(void);
extern asi_input_t *arm64_get_input_api(void);
extern void  posix_win_poll_input(void);
extern void  posix_win_flush_dirty(void);
extern int   lv_port_take_dirty_list(arm64_lv_rect_t *out, int max_rects);
extern void *lv_port_get_indev(void);
extern void *lv_indev_active(void);
extern void  lv_indev_read(void *indev);
extern void *lv_indev_get_cursor(void *indev);
extern void  lv_obj_set_pos(void *obj, int32_t x, int32_t y);
extern void  lv_refr_now(void *disp);

typedef void *(*pgfx_open_cb_t)(int win_id, const char *title, uint32_t w, uint32_t h);
typedef void  (*pgfx_blit_cb_t)(void *handle, int win_id, int32_t x, int32_t y, int32_t w, int32_t h);
typedef void  (*pgfx_close_cb_t)(void *handle);
typedef void  (*pgfx_set_flags_cb_t)(void *handle, uint32_t flags);

typedef struct {
    int                 used;
    char                title[64];
    uint32_t            width;
    uint32_t            height;
    void               *fb_raw;
    uint32_t           *fb_buf;
    uint64_t            fb_bytes;
    uint64_t            fb_alloc_bytes;
    int                 want_open;
    int                 want_close;
    int                 dirty;
    int                 flags_dirty;
    uint32_t            flags;
    int32_t             dx;
    int32_t             dy;
    int32_t             dw;
    int32_t             dh;
    void               *desktop_handle;
    arctian_gfx_event_t ev[PGFX_EV_CAP];
    uint32_t            ev_head;
    uint32_t            ev_tail;
    uint32_t            ev_count;
    int                 direct_last_mx;
    int                 direct_last_my;
    int                 direct_last_btn;
} arm64_gfx_win_t;

static arm64_gfx_win_t     s_wins[PGFX_MAX_WINS];
static pgfx_open_cb_t      s_cb_open      = NULL;
static pgfx_blit_cb_t      s_cb_blit      = NULL;
static pgfx_close_cb_t     s_cb_close     = NULL;
static pgfx_set_flags_cb_t s_cb_set_flags = NULL;

static char     s_clip_buf[PGFX_CLIP_CAP];
static uint32_t s_clip_len = 0U;
static uint32_t s_clip_seq = 0U;

static uint64_t s_last_pump_ms = 0ULL;
static int      s_in_pump      = 0;

static inline uint64_t pgfx_align_4k(uint64_t v) {
    return (v + PGFX_PAGE_SIZE - 1ULL) & ~(PGFX_PAGE_SIZE - 1ULL);
}

static void pgfx_strcpy_safe(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0U) return;
    size_t i = 0U;
    if (src) {
        while (src[i] && i + 1U < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static arm64_gfx_win_t *pgfx_slot(int win_id) {
    if (win_id < 0 || win_id >= PGFX_MAX_WINS) return NULL;
    return &s_wins[win_id];
}

static int pgfx_alloc_fb(uint32_t w, uint32_t h, void **raw_out, uint32_t **buf_out,
                         uint64_t *bytes_out, uint64_t *alloc_out) {
    uint64_t fb_bytes = (uint64_t)w * (uint64_t)h * 4ULL;
    uint64_t aligned  = pgfx_align_4k(fb_bytes);
    void *raw = kmalloc((size_t)(aligned + PGFX_PAGE_SIZE));
    if (!raw) return -EL0_ENOMEM;

    uintptr_t addr = ((uintptr_t)raw + (uintptr_t)(PGFX_PAGE_SIZE - 1ULL)) &
                     ~(uintptr_t)(PGFX_PAGE_SIZE - 1ULL);
    kmemset((void *)addr, 0, (size_t)aligned);
    *raw_out   = raw;
    *buf_out   = (uint32_t *)addr;
    *bytes_out = fb_bytes;
    *alloc_out = aligned;
    return 0;
}

static int direct_fb_params(uint32_t *w, uint32_t *h, uint32_t *pitch, uint64_t *fb_phys) {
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

static void direct_hdmi_offset(uint32_t fb_w, uint32_t fb_h, const arm64_gfx_win_t *gw,
                               int32_t *ox_out, int32_t *oy_out) {
    int32_t ox = (fb_w > gw->width) ? (int32_t)((fb_w - gw->width) / 2U) : 0;
    int32_t oy = (fb_h > gw->height) ? (int32_t)((fb_h - gw->height) / 2U) : 0;
    *ox_out = ox;
    *oy_out = oy;
}

static void direct_hdmi_blit(const arm64_gfx_win_t *gw, int32_t x, int32_t y, int32_t w, int32_t h) {
    uint32_t fb_w = 0U, fb_h = 0U, pitch = 0U;
    uint64_t fb_phys = 0ULL;
    if (!direct_fb_params(&fb_w, &fb_h, &pitch, &fb_phys) || !gw || !gw->fb_buf) return;
    if (w <= 0 || h <= 0) {
        x = 0;
        y = 0;
        w = (int32_t)gw->width;
        h = (int32_t)gw->height;
    }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int32_t)gw->width)  w = (int32_t)gw->width - x;
    if (y + h > (int32_t)gw->height) h = (int32_t)gw->height - y;
    if (w <= 0 || h <= 0) return;

    int32_t ox = 0, oy = 0;
    direct_hdmi_offset(fb_w, fb_h, gw, &ox, &oy);

    int32_t sx0 = ox + x;
    int32_t sy0 = oy + y;
    int32_t src_x = x;
    int32_t src_y = y;
    if (sx0 < 0) { w += sx0; src_x -= sx0; sx0 = 0; }
    if (sy0 < 0) { h += sy0; src_y -= sy0; sy0 = 0; }
    if (sx0 + w > (int32_t)fb_w) w = (int32_t)fb_w - sx0;
    if (sy0 + h > (int32_t)fb_h) h = (int32_t)fb_h - sy0;
    if (w <= 0 || h <= 0) return;

    uint8_t *fb_bytes = (uint8_t *)(uintptr_t)fb_phys;
    size_t row_bytes  = (size_t)w * 4ULL;
    const mobile_fb_info_t *mf = mobile_fb_info();
    int use_mfb = (mf && mf->ready && mf->fb_phys != 0ULL);

    for (int32_t row = 0; row < h; row++) {
        uint8_t *dst = fb_bytes + (size_t)(sy0 + row) * (size_t)pitch + (size_t)sx0 * 4ULL;
        const uint32_t *src = gw->fb_buf + (size_t)(src_y + row) * (size_t)gw->width + (size_t)src_x;
        kmemcpy(dst, src, row_bytes);
        if (!use_mfb) {
            dcache_clean(dst, row_bytes);
        }
    }
    if (use_mfb) {
        mobile_fb_present_rect(sx0, sy0, w, h);
    }
}

static void pgfx_direct_dispatch_pointer(int win_id, arm64_gfx_win_t *gw,
                                         int mx, int my, int btn, uint32_t mods) {
    if (!gw || !gw->used || gw->want_close) return;

    uint32_t fb_w = 0U, fb_h = 0U;
    int32_t ox = 0, oy = 0;
    if (direct_fb_params(&fb_w, &fb_h, NULL, NULL)) {
        direct_hdmi_offset(fb_w, fb_h, gw, &ox, &oy);
    }

    int rx = mx - ox;
    int ry = my - oy;
    int inside = (rx >= 0 && ry >= 0 && rx < (int)gw->width && ry < (int)gw->height);

    if ((inside || (gw->direct_last_btn != 0)) &&
        (rx != gw->direct_last_mx || ry != gw->direct_last_my)) {
        arctian_gfx_event_t ev;
        kmemset(&ev, 0, sizeof(ev));
        ev.type  = ARCTIAN_EV_MOUSE_MOVE;
        ev.x     = rx;
        ev.y     = ry;
        ev.delta = btn;
        ev.mods  = mods;
        arm64_gfx_push_event(win_id, &ev);
        gw->direct_last_mx = rx;
        gw->direct_last_my = ry;
    }

    if (btn != gw->direct_last_btn) {
        int diff = btn ^ gw->direct_last_btn;
        for (int b = 0; b < 3; b++) {
            if (diff & (1 << b)) {
                int is_down = (btn & (1 << b)) != 0;
                if (is_down && !inside) continue;
                arctian_gfx_event_t ev;
                kmemset(&ev, 0, sizeof(ev));
                ev.type  = is_down ? ARCTIAN_EV_MOUSE_DOWN : ARCTIAN_EV_MOUSE_UP;
                ev.x     = rx;
                ev.y     = ry;
                ev.delta = b + 1;
                ev.mods  = mods;
                arm64_gfx_push_event(win_id, &ev);
            }
        }
        gw->direct_last_btn = btn;
    }
}

static void direct_poll_input(int win_id, arm64_gfx_win_t *gw) {
    arm64_input_poll();
    asi_input_t *in = arm64_get_input_api();
    if (!in || !gw || !gw->used) return;

    uint32_t fb_w = 0U, fb_h = 0U;
    int32_t ox = 0, oy = 0;
    if (direct_fb_params(&fb_w, &fb_h, NULL, NULL)) direct_hdmi_offset(fb_w, fb_h, gw, &ox, &oy);

    int mx  = in->mouse_x ? in->mouse_x() : 0;
    int my  = in->mouse_y ? in->mouse_y() : 0;
    int btn = in->mouse_buttons ? in->mouse_buttons() : 0;
    uint32_t mods =
        ((in->shift_down && in->shift_down()) ? ARCTIAN_MOD_SHIFT : 0U) |
        ((in->ctrl_down  && in->ctrl_down())  ? ARCTIAN_MOD_CTRL  : 0U) |
        ((in->alt_down   && in->alt_down())   ? ARCTIAN_MOD_ALT   : 0U);

    pgfx_direct_dispatch_pointer(win_id, gw, mx, my, btn, mods);

    int rx = mx - ox;
    int ry = my - oy;
    int inside = (rx >= 0 && ry >= 0 && rx < (int)gw->width && ry < (int)gw->height);

    if (inside && in->mouse_scroll) {
        int sc = in->mouse_scroll();
        if (sc != 0) {
            arctian_gfx_event_t ev;
            kmemset(&ev, 0, sizeof(ev));
            ev.type  = ARCTIAN_EV_MOUSE_WHEEL;
            ev.x     = rx;
            ev.y     = ry;
            ev.delta = sc;
            ev.mods  = mods;
            arm64_gfx_push_event(win_id, &ev);
        }
    }

    if (in->key_avail && (in->key_pop_cp || in->key_pop)) {
        while (in->key_avail()) {
            uint32_t cp = 0U;
            if (in->key_pop_cp) {
                cp = in->key_pop_cp();
                if (cp == 0U) break;
            } else {
                int ch = in->key_pop();
                if (ch < 0) break;
                cp = (uint32_t)ch;
            }
            arctian_gfx_event_t ev;
            kmemset(&ev, 0, sizeof(ev));
            ev.type = ARCTIAN_EV_KEY_DOWN;
            ev.key  = cp;
            ev.mods = mods;
            arm64_gfx_push_event(win_id, &ev);

            ev.type = ARCTIAN_EV_KEY_UP;
            arm64_gfx_push_event(win_id, &ev);
        }
    }
}

/* ---- ASI / Desktop Integration Hooks ---- */

void arm64_gfx_bridge_init(void) {
    for (int i = 0; i < PGFX_MAX_WINS; i++) {
        if (s_wins[i].fb_raw) kfree(s_wins[i].fb_raw);
        kmemset(&s_wins[i], 0, sizeof(s_wins[i]));
    }
    s_last_pump_ms = 0ULL;
    s_in_pump      = 0;
}

void arm64_gfx_register_desktop(pgfx_open_cb_t on_open, pgfx_blit_cb_t on_blit,
                                pgfx_close_cb_t on_close) {
    s_cb_open  = on_open;
    s_cb_blit  = on_blit;
    s_cb_close = on_close;
}

void arm64_gfx_register_set_flags(pgfx_set_flags_cb_t on_set_flags) {
    s_cb_set_flags = on_set_flags;
}

int arm64_gfx_copy_rect(int win_id, uint32_t *dst_argb, uint32_t dst_stride_px,
                        int32_t x, int32_t y, int32_t w, int32_t h) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || gw->want_close || !gw->fb_buf || !dst_argb) return -1;

    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int32_t)gw->width)  w = (int32_t)gw->width - x;
    if (y + h > (int32_t)gw->height) h = (int32_t)gw->height - y;
    if (w <= 0 || h <= 0) return 0;

    size_t row_bytes = (size_t)w * 4ULL;
    for (int32_t row = y; row < y + h; row++) {
        const uint32_t *src = gw->fb_buf + (size_t)row * (size_t)gw->width + (size_t)x;
        uint32_t *dst       = dst_argb + (size_t)row * (size_t)dst_stride_px + (size_t)x;
        kmemcpy(dst, src, row_bytes);
    }
    return 0;
}

void arm64_gfx_push_event(int win_id, const arctian_gfx_event_t *ev) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || !ev) return;

    if (gw->ev_count >= PGFX_EV_CAP) {
        gw->ev_head = (gw->ev_head + 1U) % PGFX_EV_CAP;
        gw->ev_count--;
    }
    gw->ev[gw->ev_tail] = *ev;
    gw->ev_tail = (gw->ev_tail + 1U) % PGFX_EV_CAP;
    gw->ev_count++;
}

void arm64_gfx_drain(void) {
    for (int i = 0; i < PGFX_MAX_WINS; i++) {
        arm64_gfx_win_t *gw = &s_wins[i];
        if (!gw->used) continue;

        if (gw->want_close) {
            void *h   = gw->desktop_handle;
            void *raw = gw->fb_raw;
            kmemset(gw, 0, sizeof(*gw));
            if (h && s_cb_close) s_cb_close(h);
            if (raw) kfree(raw);
            continue;
        }

        if (gw->want_open) {
            gw->want_open = 0;
            if (s_cb_open) {
                gw->desktop_handle = s_cb_open(i, gw->title, gw->width, gw->height);
            }
        }

        if (gw->flags_dirty && gw->desktop_handle && s_cb_set_flags) {
            uint32_t wf = gw->flags;
            gw->flags_dirty = 0;
            s_cb_set_flags(gw->desktop_handle, wf);
        }

        if (gw->dirty) {
            int32_t x = gw->dx, y = gw->dy, w = gw->dw, h = gw->dh;
            gw->dirty = 0;
            if (gw->desktop_handle && s_cb_blit) {
                s_cb_blit(gw->desktop_handle, i, x, y, w, h);
            } else if (!s_cb_open) {
                direct_hdmi_blit(gw, x, y, w, h);
            }
        }
    }
}

int arm64_gfx_resize_win(int win_id, uint32_t w, uint32_t h) {
    return arm64_gfx_win_resize(win_id, w, h);
}

uint32_t arm64_gfx_clip_seq(void) {
    return s_clip_seq;
}

int arm64_gfx_clip_get(char *out, uint32_t cap) {
    if (cap == 0U) return (int)s_clip_len;
    if (!out) return -EL0_EINVAL;
    uint32_t n = (s_clip_len < cap - 1U) ? s_clip_len : (cap - 1U);
    if (n > 0U) kmemcpy(out, s_clip_buf, n);
    out[n] = '\0';
    return (int)n;
}

void arm64_gfx_clip_set(const char *str, uint32_t len, uint32_t *seq_out) {
    uint32_t n = 0U;
    if (str) {
        uint32_t max_n = (len < PGFX_CLIP_CAP - 1U) ? len : (PGFX_CLIP_CAP - 1U);
        while (n < max_n && str[n] != '\0') n++;
    }
    if (n > 0U) kmemcpy(s_clip_buf, str, n);
    s_clip_buf[n] = '\0';
    s_clip_len = n;
    s_clip_seq++;
    if (s_clip_seq == 0U) s_clip_seq = 1U;
    if (seq_out) *seq_out = s_clip_seq;
}

/* ---- Desktop / HDMI Pump During Synchronous EL0 Execution ---- */

int arm64_gfx_has_active_windows(void) {
    for (int i = 0; i < PGFX_MAX_WINS; i++) {
        if (s_wins[i].used && !s_wins[i].want_close) return 1;
    }
    return 0;
}

int arm64_gfx_is_pumping(void) {
    return s_in_pump;
}

static int pgfx_is_mobile_active(void) {
#ifdef ARCTIAN_MOBILE_BUILD
    return 1;
#else
    const fdt_info_t *fi = fdt_get_info();
    return (fi && fi->board == BOARD_MOBILE_ARM64) ? 1 : 0;
#endif
}

static void pgfx_pump_mobile_touch(void) {
    if (!pgfx_is_mobile_active()) return;

    mobile_touch_event_t tev;
    while (mobile_touch_poll(&tev)) {
        if (tev.finger_id != 0U) continue;

        int btn = tev.pressed ? 1 : 0;
        arm64_input_inject_mouse((int)tev.x, (int)tev.y, btn, 0);

        if (s_cb_open) {
            posix_win_poll_input();
        } else {
            for (int i = PGFX_MAX_WINS - 1; i >= 0; i--) {
                if (s_wins[i].used && !s_wins[i].want_close) {
                    pgfx_direct_dispatch_pointer(i, &s_wins[i],
                                                 (int)tev.x, (int)tev.y, btn, 0U);
                    break;
                }
            }
        }
    }
}

void arm64_gfx_pump_compositor(int force_present) {
    if (s_in_pump) return;

    uint64_t now = timer_uptime_ms();
    if (!force_present && s_last_pump_ms != 0ULL && (now - s_last_pump_ms) < 4ULL) {
        return;
    }
    s_last_pump_ms = now;
    s_in_pump = 1;

    if (s_cb_open) {
        arm64_gfx_drain();
        pgfx_pump_mobile_touch();
        arm64_input_poll();

        void *ptr = lv_port_get_indev();
        if (ptr) {
            if (!lv_indev_active()) {
                lv_indev_read(ptr);
            } else {
                asi_input_t *in = arm64_get_input_api();
                void *cur = lv_indev_get_cursor(ptr);
                if (in && cur && in->mouse_x && in->mouse_y) {
                    lv_obj_set_pos(cur, (int32_t)in->mouse_x(), (int32_t)in->mouse_y());
                }
            }
        }

        posix_win_poll_input();
        posix_win_flush_dirty();
        lv_refr_now(NULL);

        asi_gfx_t *gfx = arm64_get_gfx_api();
        if (gfx) {
            arm64_lv_rect_t rects[PGFX_LV_MAX_DIRTY];
            int n = lv_port_take_dirty_list(rects, PGFX_LV_MAX_DIRTY);
            if (n > 0) {
                if (gfx->present_rect) {
                    for (int i = 0; i < n; i++) {
                        gfx->present_rect(rects[i].x, rects[i].y, rects[i].w, rects[i].h);
                    }
                } else if (gfx->present) {
                    gfx->present();
                }
            }
        }
    } else {
        arm64_gfx_drain();
        pgfx_pump_mobile_touch();
        for (int i = 0; i < PGFX_MAX_WINS; i++) {
            if (s_wins[i].used && !s_wins[i].want_close) {
                direct_poll_input(i, &s_wins[i]);
            }
        }
    }

    s_in_pump = 0;
}

/* ---- EL0 Window Operations (Syscall Backend) ---- */

int arm64_gfx_win_create(const char *title, uint32_t w, uint32_t h, uint32_t flags) {
    if (w == 0U || h == 0U || w > PGFX_MAX_W || h > PGFX_MAX_H) {
        return -EL0_EINVAL;
    }

    int wid = -1;
    for (int i = 0; i < PGFX_MAX_WINS; i++) {
        if (!s_wins[i].used) {
            wid = i;
            break;
        }
    }
    if (wid < 0) return -EL0_ENOMEM;

    void     *raw   = NULL;
    uint32_t *buf   = NULL;
    uint64_t  bytes = 0ULL;
    uint64_t  alloc = 0ULL;
    int rc = pgfx_alloc_fb(w, h, &raw, &buf, &bytes, &alloc);
    if (rc < 0) return rc;

    arm64_gfx_win_t *gw = &s_wins[wid];
    kmemset(gw, 0, sizeof(*gw));
    gw->used           = 1;
    pgfx_strcpy_safe(gw->title, sizeof(gw->title),
                     (title && title[0]) ? title : "Arctian Ring-3");
    gw->width          = w;
    gw->height         = h;
    gw->fb_raw         = raw;
    gw->fb_buf         = buf;
    gw->fb_bytes       = bytes;
    gw->fb_alloc_bytes = alloc;
    gw->want_open      = 1;
    gw->flags          = flags & (ARCTIAN_GFX_FLAG_MAXIMIZED | ARCTIAN_GFX_FLAG_MOUSE_GRAB);
    gw->flags_dirty    = (gw->flags != 0U) ? 1 : 0;
    gw->direct_last_mx = -1;
    gw->direct_last_my = -1;

    arm64_gfx_pump_compositor(1);
    return wid;
}

int arm64_gfx_win_mmap_info(int win_id, uint64_t *phys_base_out, uint64_t *byte_size_out) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || gw->want_close || !gw->fb_buf) return -EL0_EBADF;
    if (phys_base_out) *phys_base_out = (uint64_t)(uintptr_t)gw->fb_buf;
    if (byte_size_out) *byte_size_out = gw->fb_alloc_bytes;
    return 0;
}

int arm64_gfx_win_present(int win_id, int32_t x, int32_t y, int32_t w, int32_t h) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || gw->want_close) return -EL0_EBADF;
    if (w <= 0 || h <= 0) {
        x = 0;
        y = 0;
        w = (int32_t)gw->width;
        h = (int32_t)gw->height;
    }

    if (!gw->dirty) {
        gw->dx    = x;
        gw->dy    = y;
        gw->dw    = w;
        gw->dh    = h;
        gw->dirty = 1;
    } else {
        int32_t x0 = (x < gw->dx) ? x : gw->dx;
        int32_t y0 = (y < gw->dy) ? y : gw->dy;
        int32_t x1 = ((x + w) > (gw->dx + gw->dw)) ? (x + w) : (gw->dx + gw->dw);
        int32_t y1 = ((y + h) > (gw->dy + gw->dh)) ? (y + h) : (gw->dy + gw->dh);
        gw->dx = x0;
        gw->dy = y0;
        gw->dw = x1 - x0;
        gw->dh = y1 - y0;
    }

    arm64_gfx_pump_compositor(1);
    return 0;
}

int arm64_gfx_win_poll(int win_id, arctian_gfx_event_t *ev_out, int timeout_ms) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || !ev_out) return -EL0_EBADF;

    uint64_t deadline = (timeout_ms > 0) ? (timer_uptime_ms() + (uint64_t)timeout_ms) : 0ULL;

    for (;;) {
        if (!gw->used) return -EL0_EBADF;

        if (gw->ev_count == 0U) {
            arm64_gfx_pump_compositor(0);
        }

        if (gw->ev_count > 0U) {
            *ev_out = gw->ev[gw->ev_head];
            gw->ev_head = (gw->ev_head + 1U) % PGFX_EV_CAP;
            gw->ev_count--;
            return 1;
        }

        if (timeout_ms == 0) return 0;
        if (timeout_ms > 0 && timer_uptime_ms() >= deadline) return 0;
        msleep(1);
    }
}

int arm64_gfx_win_resize(int win_id, uint32_t w, uint32_t h) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || gw->want_close) return -EL0_EBADF;
    if (w == 0U || h == 0U || w > PGFX_MAX_W || h > PGFX_MAX_H) return -EL0_EINVAL;
    if (w == gw->width && h == gw->height) return 0;

    uint64_t new_fb_bytes = (uint64_t)w * (uint64_t)h * 4ULL;
    uint64_t new_alloc    = pgfx_align_4k(new_fb_bytes);
    if (new_alloc <= gw->fb_alloc_bytes && gw->fb_buf) {
        gw->width    = w;
        gw->height   = h;
        gw->fb_bytes = new_fb_bytes;
        return 0;
    }

    void     *new_raw   = NULL;
    uint32_t *new_buf   = NULL;
    uint64_t  dummy_b   = 0ULL;
    uint64_t  dummy_a   = 0ULL;
    int rc = pgfx_alloc_fb(w, h, &new_raw, &new_buf, &dummy_b, &dummy_a);
    if (rc < 0) return rc;

    if (gw->fb_buf) {
        uint32_t cw = (gw->width  < w) ? gw->width  : w;
        uint32_t ch = (gw->height < h) ? gw->height : h;
        for (uint32_t row = 0U; row < ch; row++) {
            kmemcpy(new_buf + (size_t)row * (size_t)w,
                    gw->fb_buf + (size_t)row * (size_t)gw->width,
                    (size_t)cw * 4ULL);
        }
    }

    void *old_raw      = gw->fb_raw;
    gw->fb_raw         = new_raw;
    gw->fb_buf         = new_buf;
    gw->width          = w;
    gw->height         = h;
    gw->fb_bytes       = new_fb_bytes;
    gw->fb_alloc_bytes = new_alloc;
    if (old_raw) kfree(old_raw);
    return 0;
}

int arm64_gfx_win_set_flags(int win_id, uint32_t flags) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || gw->want_close) return -EL0_EBADF;

    gw->flags       = flags & (ARCTIAN_GFX_FLAG_MAXIMIZED | ARCTIAN_GFX_FLAG_MOUSE_GRAB);
    gw->flags_dirty = 1;
    arm64_gfx_pump_compositor(1);
    return 0;
}

void arm64_gfx_win_close(int win_id) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used) return;

    gw->want_close = 1;
    gw->want_open  = 0;
    gw->dirty      = 0;
    arm64_gfx_pump_compositor(1);
}

uint32_t arm64_gfx_win_poll_mask(int win_id) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || gw->want_close) return EL0_POLLERR;
    uint32_t m = EL0_POLLOUT;
    if (gw->ev_count > 0U) m |= EL0_POLLIN;
    return m;
}

int64_t arm64_gfx_win_read_events(int win_id, arctian_gfx_event_t *dst,
                                  size_t max_events, int nonblock) {
    arm64_gfx_win_t *gw = pgfx_slot(win_id);
    if (!gw || !gw->used || !dst) return -EL0_EBADF;
    if (max_events == 0U) return -EL0_EINVAL;

    for (;;) {
        if (!gw->used) return -EL0_EBADF;
        if (gw->ev_count == 0U) {
            arm64_gfx_pump_compositor(0);
        }
        if (gw->ev_count > 0U) {
            size_t done = 0U;
            while (gw->ev_count > 0U && done < max_events) {
                dst[done++] = gw->ev[gw->ev_head];
                gw->ev_head = (gw->ev_head + 1U) % PGFX_EV_CAP;
                gw->ev_count--;
            }
            return (int64_t)done;
        }
        if (nonblock) return -EL0_EAGAIN;
        msleep(1);
    }
}
