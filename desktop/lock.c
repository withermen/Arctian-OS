/* Arctian giris ekranlari — macOS Liquid Glass estetiği (1280x720 referans).
 *
 * Ekranlar:
 *   1) Hesap olusturma : cam kart + kullanici adi hapi + "Sifre olusturulsun mu?"
 *   2) Sifre olusturma : cam kart + iki parola alani + "Hesabı Oluştur"
 *   3) Kullanici secme : ust saat/tarih, sag-ust durum hapi, ortada cam oturum
 *                        karti (avatar rozeti + parola hapi + "Oturum Aç") ve
 *                        altta kullanici secici kapsul seridi.
 *   4) Disk kilidi     : ayni cam kart diliyle disk parolasi istemi. */

#include "app.h"
#include "asi.h"
#include "lv_port.h"
#include "lock.h"
#include "svg.h"
#include <stdint.h>

extern void dsk_loading_show(const char *msg);
extern void dsk_loading_hide(void);
extern const char SVG_DK_WIFI[];
extern int dk_s(int v);
extern uint32_t adl_accent(void);
extern uint32_t adl_accent_2(void);

/* Manrope (SIL OFL 1.1) - design/font/Manrope-*.ttf, bin2c ile gomulu. */
extern const unsigned char font_manrope_thin[];
extern const unsigned int  font_manrope_thin_len;
extern const unsigned char font_manrope_sb[];
extern const unsigned int  font_manrope_sb_len;
extern const unsigned char font_manrope_bold[];
extern const unsigned int  font_manrope_bold_len;

/* ---- Liquid Glass renk paleti ---- */
#define C_GLASS_BG    0x111520   /* ana cam yuzey */
#define C_PILL_BG     0x1B2233   /* ic hap / giris alani */
#define C_PILL_HOV    0x252F46   /* uzerine gelince */
#define C_PILL_PRS    0x2D3852   /* basili */
#define C_TEXT        0xEEF0F6   /* birincil acik metin */
#define C_TEXT_DIM    0x94A3B8   /* ikincil / placeholder */
#define C_SHADE       0x090C14   /* duvar kagidi kenar karartmasi */
#define C_WHITE       0xFFFFFF
#define C_BLACK       0x000000
#define C_AV1_A       0x3B82F6
#define C_AV1_B       0x8B5CF6
#define C_AV2_A       0xEC4899
#define C_AV2_B       0x8B5CF6
#define C_ERROR       0xF87171
#define C_INFO        0x93C5FD

/* ---- Seffafliklar (0..255) ---- */
#define A_SHADE       72
#define A_CARD_BG     216
#define A_CARD_BDR    34
#define A_CAP_BG      204
#define A_PILL_BG     220
#define A_PILL_BDR    28

#define REF_W         1280
#define REF_H         720

enum { ST_CREATE = 0, ST_CREATE_PW, ST_SELECT, ST_PASSWORD };

static asi_t      *A;
static lv_font_t  *F_CLOCK, *F_DATE, *F_HEAD, *F_Q, *F_BTN, *F_NAME,
                  *F_NAME_B, *F_FIELD, *F_AV, *F_TR;
static lv_obj_t   *s_root, *s_clock, *s_clock_sh, *s_date, *s_date_sh,
                  *s_shade_img, *s_kbd_lbl, *s_pwr_btn, *s_pwr_pop;
static lv_group_t *s_group;
static int         s_step, s_done, s_rebuild, s_kbd_idx, s_in_disk_unlock;
static lv_obj_t   *s_ta_name, *s_ta_pw1, *s_ta_pw2, *s_ta_login;
static char        s_pending[32];
static char        s_target[32];
static const char *s_error;
static const char *s_status_txt;     /* ag durumu: notr metin, hata degil */
static int         s_sel_idx;        /* ekran 2: secili kullanici */
static int         s_want_pw;        /* ekran 1: "Evet" secildi mi */

const char *kv_get(const char *k, const char *def);
void kv_set(const char *k, const char *v);

/* Olcek yardimcilari (1280x720 referans) */
static int s_sc, s_ox, s_oy;
static int SX(int v) { return s_ox + (int)((long)v * s_sc / 1000); }
static int SY(int v) { return s_oy + (int)((long)v * s_sc / 1000); }
static int SS(int v) { return (int)((long)v * s_sc / 1000); }

static int streq(const char *a, const char *b) {
    int i = 0;
    if (!a || !b) return 0;
    for (; a[i] && b[i]; i++) if (a[i] != b[i]) return 0;
    return a[i] == b[i];
}

/* ---- Madde 26: kilit sirasinda arka plan zamanlayicilari ---- */
#define LOCK_FROZEN_MAX 256
static lv_timer_t *s_frozen[LOCK_FROZEN_MAX];
static int s_frozen_n;

static void lock_freeze_timers(void) {
    s_frozen_n = 0;
    lv_timer_t *keep_t[8];
    int nk = 0;
    lv_indev_t *d = lv_indev_get_next(0);
    while (d && nk < 8) {
        lv_timer_t *rt = lv_indev_get_read_timer(d);
        if (rt) keep_t[nk++] = rt;
        d = lv_indev_get_next(d);
    }
    lv_display_t *disp = lv_display_get_next(0);
    while (disp && nk < 8) {
        lv_timer_t *refr = lv_display_get_refr_timer(disp);
        if (refr) keep_t[nk++] = refr;
        disp = lv_display_get_next(disp);
    }
    for (lv_timer_t *t = lv_timer_get_next(0); t; t = lv_timer_get_next(t)) {
        if (s_frozen_n >= LOCK_FROZEN_MAX) break;
        if (lv_timer_get_paused(t)) continue;
        int keep = 0;
        for (int i = 0; i < nk; i++) if (keep_t[i] == t) { keep = 1; break; }
        if (keep) continue;
        lv_timer_pause(t);
        s_frozen[s_frozen_n++] = t;
    }
}

static void lock_thaw_timers(void) {
    for (int i = 0; i < s_frozen_n; i++) {
        int alive = 0;
        for (lv_timer_t *t = lv_timer_get_next(0); t; t = lv_timer_get_next(t))
            if (t == s_frozen[i]) { alive = 1; break; }
        if (alive) lv_timer_resume(s_frozen[i]);
    }
    s_frozen_n = 0;
}

static void read_ta(lv_obj_t *ta, char *buf, int cap) {
    buf[0] = 0;
    if (!ta) return;
    const char *t = lv_textarea_get_text(ta);
    if (!t) return;
    int i = 0;
    for (; t[i] && i < cap - 1; i++) buf[i] = t[i];
    buf[i] = 0;
}

static void buf_free_cb(lv_event_t *e) {
    void *p = lv_event_get_user_data(e);
    if (p && A && A->mem && A->mem->free) A->mem->free(p);
}

/* ---- Tarih / Saat ("07 Aralık 2026, Pazartesi") ---- */
static const char *MONTHS[] = { "Ocak", "Şubat", "Mart", "Nisan", "Mayıs",
                                "Haziran", "Temmuz", "Ağustos", "Eylül",
                                "Ekim", "Kasım", "Aralık" };
static const char *DAYS[] = { "Pazar", "Pazartesi", "Salı", "Çarşamba",
                              "Perşembe", "Cuma", "Cumartesi" };

static uint64_t s_clk_last_ms;
static char     s_clk_prev[8];
static char     s_date_prev[64];

static void cat_str(char *dst, int cap, int *n, const char *s) {
    if (!dst || !s || !n) return;
    for (int i = 0; s[i] && *n < cap - 1; i++) dst[(*n)++] = s[i];
    dst[*n] = 0;
}

static void cat_uint(char *dst, int cap, int *n, int val, int pad2) {
    if (!dst || !n || val < 0) return;
    if (pad2 && val < 10 && *n < cap - 1) dst[(*n)++] = '0';
    char tmp[12];
    int k = 0;
    if (val == 0) tmp[k++] = '0';
    while (val > 0 && k < (int)sizeof(tmp)) {
        tmp[k++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (k > 0 && *n < cap - 1) dst[(*n)++] = tmp[--k];
    dst[*n] = 0;
}

static void update_clock(void) {
    uint64_t now = (A && A->time && A->time->ticks_ms) ? A->time->ticks_ms() : 0;
    if (s_clk_last_ms && now - s_clk_last_ms < 500u) return;
    s_clk_last_ms = now;

    asi_datetime_t dt;
    if (!A || !A->time || !A->time->now || !A->time->now(&dt)) return;

    char b[8];
    b[0] = (char)('0' + (dt.hour / 10) % 10);
    b[1] = (char)('0' + dt.hour % 10);
    b[2] = ':';
    b[3] = (char)('0' + (dt.minute / 10) % 10);
    b[4] = (char)('0' + dt.minute % 10);
    b[5] = 0;
    if (s_clock) {
        int same = (s_clk_prev[0]==b[0] && s_clk_prev[1]==b[1] && s_clk_prev[2]==b[2] &&
                    s_clk_prev[3]==b[3] && s_clk_prev[4]==b[4]);
        if (!same) {
            for (int i = 0; i < 8; i++) s_clk_prev[i] = b[i];
            if (s_clock_sh) lv_label_set_text(s_clock_sh, b);
            lv_label_set_text(s_clock, b);
        }
    }

    if (s_date) {
        char d[64];
        int n = 0;
        d[0] = 0;
        cat_uint(d, (int)sizeof(d), &n, dt.day > 0 ? dt.day : 1, 1);
        cat_str(d, (int)sizeof(d), &n, " ");
        if (dt.month >= 1 && dt.month <= 12)
            cat_str(d, (int)sizeof(d), &n, MONTHS[dt.month - 1]);
        if (dt.year > 0) {
            cat_str(d, (int)sizeof(d), &n, " ");
            cat_uint(d, (int)sizeof(d), &n, dt.year, 0);
        }
        if (dt.weekday >= 0 && dt.weekday < 7) {
            cat_str(d, (int)sizeof(d), &n, ", ");
            cat_str(d, (int)sizeof(d), &n, DAYS[dt.weekday]);
        }
        if (!streq(s_date_prev, d)) {
            int i = 0;
            for (; d[i] && i < (int)sizeof(s_date_prev) - 1; i++) s_date_prev[i] = d[i];
            s_date_prev[i] = 0;
            if (s_date_sh) lv_label_set_text(s_date_sh, d);
            lv_label_set_text(s_date, d);
        }
    }
}

/* ---- SVG ikon -> canvas ---- */
#define IC_MAX 32
static uint32_t *s_ic_buf[IC_MAX];
static int s_ic_n;

static lv_obj_t *icon_canvas(lv_obj_t *parent, const char *svg, int px) {
    if (px < 1) px = 1;
    if (s_ic_n >= IC_MAX || !A || !A->mem || !A->mem->alloc) return 0;
    uint32_t *buf = (uint32_t *)A->mem->alloc((size_t)px * (size_t)px * 4u);
    if (!buf) return 0;
    if (svg_render(svg, px, px, buf) != 0) { A->mem->free(buf); return 0; }
    s_ic_buf[s_ic_n++] = buf;
    lv_obj_t *c = lv_canvas_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_canvas_set_buffer(c, buf, px, px, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_add_event_cb(c, buf_free_cb, LV_EVENT_DELETE, buf);
    return c;
}

/* Saf Q/primitif SVG ikonlari (lib/svg.c uyumlu) */
#define SVG_USER \
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\">" \
    "<circle cx=\"12\" cy=\"8\" r=\"3.8\"/>" \
    "<path d=\"M4.5 20.5Q4.5 14.5 12 14.5Q19.5 14.5 19.5 20.5\"/></svg>"

#define SVG_LOCK \
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\">" \
    "<rect x=\"5\" y=\"11\" width=\"14\" height=\"9\" rx=\"2.5\"/>" \
    "<path d=\"M8.2 11L8.2 8Q8.2 4 12 4Q15.8 4 15.8 8L15.8 11\"/></svg>"

#define SVG_RESTART \
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.9\" stroke-linecap=\"round\" stroke-linejoin=\"round\">" \
    "<path d=\"M20 11Q19.5 4.5 12 4.5Q4.5 4.5 4.5 12Q4.5 19.5 12 19.5Q16.2 19.5 18.6 16.5\"/>" \
    "<path d=\"M20 4.5L20 11L13.5 11\"/></svg>"

#define SVG_POWER \
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.9\" stroke-linecap=\"round\" stroke-linejoin=\"round\">" \
    "<path d=\"M12 3.5L12 11.5\"/>" \
    "<path d=\"M6.8 6.8Q4 9.5 4 13Q4 20 12 20Q20 20 20 13Q20 9.5 17.2 6.8\"/></svg>"

#define SVG_BAT_FULL \
    "<svg viewBox=\"0 0 24 24\">" \
    "<rect x=\"2\" y=\"7\" width=\"17\" height=\"10\" rx=\"2.2\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.6\"/>" \
    "<rect x=\"20\" y=\"10\" width=\"2.2\" height=\"4\" rx=\"0.7\" fill=\"#EEF0F6\"/>" \
    "<rect x=\"4.2\" y=\"9.2\" width=\"12.6\" height=\"5.6\" rx=\"1\" fill=\"#EEF0F6\"/></svg>"

#define SVG_BAT_MID \
    "<svg viewBox=\"0 0 24 24\">" \
    "<rect x=\"2\" y=\"7\" width=\"17\" height=\"10\" rx=\"2.2\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.6\"/>" \
    "<rect x=\"20\" y=\"10\" width=\"2.2\" height=\"4\" rx=\"0.7\" fill=\"#EEF0F6\"/>" \
    "<rect x=\"4.2\" y=\"9.2\" width=\"7.5\" height=\"5.6\" rx=\"1\" fill=\"#EEF0F6\"/></svg>"

#define SVG_BAT_LOW \
    "<svg viewBox=\"0 0 24 24\">" \
    "<rect x=\"2\" y=\"7\" width=\"17\" height=\"10\" rx=\"2.2\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.6\"/>" \
    "<rect x=\"20\" y=\"10\" width=\"2.2\" height=\"4\" rx=\"0.7\" fill=\"#EEF0F6\"/>" \
    "<rect x=\"4.2\" y=\"9.2\" width=\"3.5\" height=\"5.6\" rx=\"1\" fill=\"#F87171\"/></svg>"

static lv_obj_t *add_label(lv_obj_t *parent, const char *txt, lv_font_t *f,
                           uint32_t col, lv_opa_t opa) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    if (f) lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    if (opa < LV_OPA_COVER) lv_obj_set_style_text_opa(l, opa, 0);
    return l;
}

static lv_obj_t *box(lv_obj_t *parent, int w, int h, int radius,
                     uint32_t fill, int fill_opa,
                     uint32_t border, int border_opa, int border_w) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    if (fill_opa > 0) {
        lv_obj_set_style_bg_color(o, lv_color_hex(fill), 0);
        lv_obj_set_style_bg_opa(o, (lv_opa_t)fill_opa, 0);
    }
    if (border_w > 0 && border_opa > 0) {
        lv_obj_set_style_border_width(o, border_w, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
        lv_obj_set_style_border_opa(o, (lv_opa_t)border_opa, 0);
    }
    return o;
}

/* Duvar kagidi uzerinde saat ve cam kart okunurlugu icin yumusak vinyet (1/8 olcek) */
#define SH_W 160
#define SH_H 90
static lv_image_dsc_t s_shade_dsc;

static void build_shade(void) {
    if (s_shade_img) return;
    if (!A || !A->mem || !A->mem->alloc) return;
    uint32_t *buf = (uint32_t *)A->mem->alloc((size_t)SH_W * SH_H * 4u);
    if (!buf) return;

    for (int y = 0; y < SH_H; y++) {
        int ry = (y * REF_H / SH_H) - 340;
        for (int x = 0; x < SH_W; x++) {
            int rx = (x * REF_W / SH_W) - 640;
            long nx = (long)rx * 10000 / 760, ny = (long)ry * 10000 / 520;
            long d2 = nx * nx + ny * ny;
            int t1000;
            if (d2 >= 100000000L) t1000 = 1000;
            else {
                long q = d2, r = 0, b = 1L << 30;
                while (b > q) b >>= 2;
                while (b) {
                    if (q >= r + b) { q -= r + b; r = (r >> 1) + b; }
                    else r >>= 1;
                    b >>= 2;
                }
                t1000 = (int)(((long)r * 1000 + 9999) / 10000);
                if (t1000 > 1000) t1000 = 1000;
            }
            int a = (int)((long)A_SHADE * t1000 / 1000);
            int py = y * REF_H / SH_H;
            if (py < 180) {
                int top_a = (int)((long)(A_SHADE - 16) * (180 - py) / 180);
                if (top_a > a) a = top_a;
            }
            if (py >= 560) {
                int lin = (int)((long)A_SHADE * (py - 560) / 160);
                if (lin > a) a = lin;
            }
            buf[y * SH_W + x] = ((uint32_t)a << 24) | (C_SHADE & 0xFFFFFFu);
        }
    }

    s_shade_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_shade_dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    s_shade_dsc.header.w = SH_W;
    s_shade_dsc.header.h = SH_H;
    s_shade_dsc.header.stride = SH_W * 4;
    s_shade_dsc.data = (const uint8_t *)buf;
    s_shade_dsc.data_size = (uint32_t)SH_W * SH_H * 4u;

    s_shade_img = lv_image_create(s_root);
    lv_obj_remove_style_all(s_shade_img);
    lv_obj_remove_flag(s_shade_img, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(s_shade_img, &s_shade_dsc);
    lv_obj_set_pos(s_shade_img, 0, 0);
    lv_image_set_pivot(s_shade_img, 0, 0);
    lv_image_set_scale(s_shade_img, (uint32_t)(REF_W * 256 / SH_W));
    lv_obj_add_event_cb(s_shade_img, buf_free_cb, LV_EVENT_DELETE, buf);
}

/* ---- Odak halkasi (klavye gezinme) ---- */
static void make_focusable(lv_obj_t *o) {
    if (!o) return;
    lv_obj_set_style_outline_width(o, SS(2), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_pad(o, SS(2), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_color(o, lv_color_hex(adl_accent()), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_opa(o, 220, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(o, 0, 0);
    if (s_group) lv_group_add_obj(s_group, o);
}

/* ---- Sag-ust guc menusu acilir paneli ---- */
static void on_btn(lv_event_t *e);
static void on_field_ready(lv_event_t *e);
static void disk_submit(void);

static void close_power_pop(void) {
    if (s_pwr_pop) {
        lv_obj_delete(s_pwr_pop);
        s_pwr_pop = 0;
    }
}

static void root_click_cb(lv_event_t *e) {
    (void)e;
    close_power_pop();
}

static void toggle_power_pop(void) {
    if (s_pwr_pop) {
        close_power_pop();
        return;
    }
    int pw = SS(196), ph = SS(94);
    int px = SX(1280 - 24) - pw;
    int py = SY(68);

    s_pwr_pop = box(s_root, pw, ph, dk_s(14), C_GLASS_BG, 232, C_WHITE, A_CARD_BDR, 1);
    lv_obj_set_pos(s_pwr_pop, px, py);
    lv_obj_set_style_shadow_width(s_pwr_pop, dk_s(22), 0);
    lv_obj_set_style_shadow_color(s_pwr_pop, lv_color_hex(C_BLACK), 0);
    lv_obj_set_style_shadow_opa(s_pwr_pop, 120, 0);
    lv_obj_set_style_shadow_ofs_y(s_pwr_pop, dk_s(6), 0);
    lv_obj_move_foreground(s_pwr_pop);

    struct { int id; const char *svg; const char *txt; int y; } items[2] = {
        { 30, SVG_RESTART, "Yeniden Başlat",    SS(8)  },
        { 31, SVG_POWER,   "Bilgisayarı Kapat", SS(48) },
    };
    for (int i = 0; i < 2; i++) {
        lv_obj_t *row = box(s_pwr_pop, pw - SS(16), SS(36), dk_s(10),
                            C_PILL_BG, 0, C_WHITE, 0, 0);
        lv_obj_set_pos(row, SS(8), items[i].y);
        lv_obj_set_style_bg_color(row, lv_color_hex(C_PILL_HOV), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(row, 220, LV_STATE_HOVERED);
        lv_obj_set_style_bg_color(row, lv_color_hex(C_PILL_PRS), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, 240, LV_STATE_PRESSED);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)items[i].id);

        lv_obj_t *ic = icon_canvas(row, items[i].svg, SS(16));
        if (ic) lv_obj_align(ic, LV_ALIGN_LEFT_MID, SS(10), 0);
        lv_obj_t *lb = add_label(row, items[i].txt, F_TR, C_TEXT, LV_OPA_COVER);
        lv_obj_align(lb, LV_ALIGN_LEFT_MID, SS(34), 0);
    }
}

/* ---- Sag-ust durum kapsulu (Wi-Fi + Pil + Klavye + Guc) ---- */
static void bar_btn_cb(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 1) {
        close_power_pop();
        const char *s = "Ağ: bağlantı yok";
        if (A && A->net) {
            int up = (A->net->link_type && A->net->link_type() != 0);
            if (!up && A->net->configured) up = A->net->configured();
            if (up) s = "Ağ: bağlı";
        }
        s_error = 0;
        s_status_txt = s;
        s_rebuild = 1;
    } else if (id == 2) {
        close_power_pop();
        static const char *const kbd_codes[3] = { "trq", "trf", "enq" };
        static const char *const kbd_disp[3]  = { "TR-Q", "TR-F", "EN" };
        s_kbd_idx = (s_kbd_idx + 1) % 3;
        if (A && A->input && A->input->kbd_layout)
            A->input->kbd_layout(s_kbd_idx);
        if (s_kbd_lbl)
            lv_label_set_text(s_kbd_lbl, kbd_disp[s_kbd_idx]);
        if (!s_in_disk_unlock)
            kv_set("kbd", kbd_codes[s_kbd_idx]);
    } else if (id == 8) {
        toggle_power_pop();
    }
}

static void add_cap_sep(lv_obj_t *parent, int x) {
    lv_obj_t *sep = box(parent, 1, SS(16), 0, C_WHITE, 32, 0, 0, 0);
    lv_obj_set_pos(sep, x, SS(11));
    lv_obj_remove_flag(sep, LV_OBJ_FLAG_CLICKABLE);
}

static void build_top_status_pill(void) {
    static const char *const kbd_disp[3] = { "TR-Q", "TR-F", "EN" };

    int pct = -1, pres = 0;
    if (A && A->power) {
        if (A->power->present) pres = A->power->present();
        if (A->power->percent) pct = A->power->percent();
    }
    if (pct < 0 && !pres) pct = 100;

    char bat_txt[8];
    int bn = 0;
    bat_txt[bn++] = '%';
    if (pct >= 0) {
        if (pct >= 100) {
            bat_txt[bn++] = '1'; bat_txt[bn++] = '0'; bat_txt[bn++] = '0';
        } else {
            if (pct >= 10) bat_txt[bn++] = (char)('0' + (pct / 10) % 10);
            bat_txt[bn++] = (char)('0' + pct % 10);
        }
    } else {
        bat_txt[bn++] = '-'; bat_txt[bn++] = '-';
    }
    bat_txt[bn] = 0;

    int cap_w = SS(234);
    int cap_h = SS(38);
    lv_obj_t *cap = box(s_root, cap_w, cap_h, dk_s(20),
                        C_GLASS_BG, 204, C_WHITE, A_CARD_BDR, 1);
    lv_obj_set_pos(cap, SX(1280 - 24) - cap_w, SY(20));
    lv_obj_set_style_shadow_width(cap, dk_s(16), 0);
    lv_obj_set_style_shadow_color(cap, lv_color_hex(C_BLACK), 0);
    lv_obj_set_style_shadow_opa(cap, 68, 0);
    lv_obj_set_style_shadow_ofs_y(cap, dk_s(4), 0);

    /* 1) Wi-Fi butonu (SVG_DK_WIFI) */
    lv_obj_t *wifi = box(cap, SS(36), SS(30), dk_s(14), C_PILL_BG, 0, 0, 0, 0);
    lv_obj_set_pos(wifi, SS(6), SS(4));
    lv_obj_set_style_bg_color(wifi, lv_color_hex(C_WHITE), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(wifi, 24, LV_STATE_HOVERED);
    lv_obj_add_flag(wifi, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(wifi, bar_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    make_focusable(wifi);
    lv_obj_t *wic = icon_canvas(wifi, SVG_DK_WIFI, SS(18));
    if (wic) lv_obj_center(wic);

    add_cap_sep(cap, SS(46));

    /* 2) Pil gostergesi */
    const char *bat_svg = (pct >= 0 && pct <= 20) ? SVG_BAT_LOW :
                          ((pct >= 0 && pct <= 60) ? SVG_BAT_MID : SVG_BAT_FULL);
    lv_obj_t *bat_ic = icon_canvas(cap, bat_svg, SS(18));
    if (bat_ic) lv_obj_set_pos(bat_ic, SS(54), SS(10));
    lv_obj_t *bat_lb = add_label(cap, bat_txt, F_TR, C_TEXT, 224);
    lv_obj_align(bat_lb, LV_ALIGN_LEFT_MID, SS(76), 0);

    add_cap_sep(cap, SS(120));

    /* 3) Klavye duzeni butonu (TR-Q / TR-F / EN) */
    lv_obj_t *kbd = box(cap, SS(58), SS(30), dk_s(14), C_PILL_BG, 0, 0, 0, 0);
    lv_obj_set_pos(kbd, SS(126), SS(4));
    lv_obj_set_style_bg_color(kbd, lv_color_hex(C_WHITE), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(kbd, 24, LV_STATE_HOVERED);
    lv_obj_add_flag(kbd, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(kbd, bar_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)2);
    make_focusable(kbd);
    s_kbd_lbl = add_label(kbd, kbd_disp[s_kbd_idx % 3], F_TR, C_TEXT, LV_OPA_COVER);
    lv_obj_center(s_kbd_lbl);

    add_cap_sep(cap, SS(188));

    /* 4) Guc menusu butonu */
    s_pwr_btn = box(cap, SS(36), SS(30), dk_s(14), C_PILL_BG, 0, 0, 0, 0);
    lv_obj_set_pos(s_pwr_btn, SS(194), SS(4));
    lv_obj_set_style_bg_color(s_pwr_btn, lv_color_hex(C_WHITE), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(s_pwr_btn, 24, LV_STATE_HOVERED);
    lv_obj_add_flag(s_pwr_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_pwr_btn, bar_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)8);
    make_focusable(s_pwr_btn);
    lv_obj_t *pic = icon_canvas(s_pwr_btn, SVG_POWER, SS(16));
    if (pic) lv_obj_center(pic);
}

/* ---- Ortak sahne baslangici: karartma + ust-orta saat & tarih ---- */
static void screen_begin(void) {
    if (s_group) lv_group_remove_all_objs(s_group);
    lv_obj_clean(s_root);
    s_ta_name = s_ta_pw1 = s_ta_pw2 = s_ta_login = 0;
    s_clock = s_clock_sh = s_date = s_date_sh = 0;
    s_shade_img = s_kbd_lbl = s_pwr_btn = s_pwr_pop = 0;
    s_ic_n = 0;
    s_clk_last_ms = 0;
    s_clk_prev[0] = 0;
    s_date_prev[0] = 0;

    build_shade();

    /* Ust-orta: buyuk temiz HH:MM saati + golge */
    s_clock_sh = add_label(s_root, "", F_CLOCK, C_BLACK, 96);
    lv_obj_set_width(s_clock_sh, LV_PCT(100));
    lv_obj_set_style_text_align(s_clock_sh, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(s_clock_sh, -SS(3), 0);
    lv_obj_set_pos(s_clock_sh, 0, SY(48) + SS(2));

    s_clock = add_label(s_root, "", F_CLOCK, C_WHITE, LV_OPA_COVER);
    lv_obj_set_width(s_clock, LV_PCT(100));
    lv_obj_set_style_text_align(s_clock, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(s_clock, -SS(3), 0);
    lv_obj_set_pos(s_clock, 0, SY(48));

    /* Saat altinda Turkce tarih alt basligi ("07 Aralık 2026, Pazartesi") + golge */
    s_date_sh = add_label(s_root, "", F_DATE, C_BLACK, 96);
    lv_obj_set_width(s_date_sh, LV_PCT(100));
    lv_obj_set_style_text_align(s_date_sh, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_date_sh, 0, SY(166) + SS(2));

    s_date = add_label(s_root, "", F_DATE, C_TEXT, 236);
    lv_obj_set_width(s_date, LV_PCT(100));
    lv_obj_set_style_text_align(s_date, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_date, 0, SY(166));

    update_clock();
    build_top_status_pill();
}

/* ---- Liquid Glass oturum / giris karti ---- */
static lv_obj_t *make_glass_card(int w, int h, int y) {
    int cw = SS(w), ch = SS(h);
    lv_obj_t *card = box(s_root, cw, ch, dk_s(22),
                         C_GLASS_BG, A_CARD_BG, C_WHITE, A_CARD_BDR, 1);
    lv_obj_set_pos(card, SX((REF_W - w) / 2), SY(y));
    lv_obj_set_style_shadow_width(card, dk_s(30), 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(C_BLACK), 0);
    lv_obj_set_style_shadow_opa(card, 118, 0);
    lv_obj_set_style_shadow_ofs_y(card, dk_s(10), 0);

    /* Ince ust cam parlama cizgisi */
    lv_obj_t *hl = box(card, cw - SS(44), 1, 0, C_WHITE, 28, 0, 0, 0);
    lv_obj_set_pos(hl, SS(22), 1);
    lv_obj_remove_flag(hl, LV_OBJ_FLAG_CLICKABLE);
    return card;
}

/* ---- Giris hapi (kullanici adi / parola) ---- */
static void on_field_click(lv_event_t *e) {
    close_power_pop();
    lv_obj_t *ta = lv_event_get_user_data(e);
    if (!s_group || !ta) return;
    if (lv_obj_get_group(ta) != s_group) lv_group_add_obj(s_group, ta);
    lv_group_focus_obj(ta);
}

static void on_field_changed(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    lv_obj_scroll_to_x(ta, LV_COORD_MAX, LV_ANIM_OFF);
}

static void on_field_state(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    int foc = (lv_event_get_code(e) == LV_EVENT_FOCUSED);
    lv_obj_set_style_bg_opa(ta, foc ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_CURSOR);
    lv_obj_t *pill = lv_obj_get_parent(ta);
    if (pill) {
        lv_obj_set_style_border_color(pill, lv_color_hex(foc ? adl_accent() : C_WHITE), 0);
        lv_obj_set_style_border_opa(pill, (lv_opa_t)(foc ? 220 : A_PILL_BDR), 0);
    }
}

static lv_obj_t *make_input_pill(lv_obj_t *parent, int x, int y, int w, int h,
                                 const char *icon_svg, const char *ph,
                                 int password, lv_obj_t **ta_out) {
    lv_obj_t *cap = box(parent, SS(w), SS(h), dk_s(12),
                        C_PILL_BG, A_PILL_BG, C_WHITE, A_PILL_BDR, 1);
    lv_obj_set_pos(cap, SS(x), SS(y));
    lv_obj_add_flag(cap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(cap, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ic = icon_canvas(cap, icon_svg, SS(18));
    if (ic) lv_obj_align(ic, LV_ALIGN_LEFT_MID, SS(14), 0);

    lv_obj_t *ta = lv_textarea_create(cap);
    lv_obj_remove_style_all(ta);
    lv_obj_remove_flag(ta, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_width(ta, SS(w - 54));
    lv_obj_set_height(ta, LV_SIZE_CONTENT);
    lv_obj_align(ta, LV_ALIGN_LEFT_MID, SS(42), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_pad_all(ta, 0, 0);
    lv_obj_set_style_text_align(ta, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_font(ta, F_FIELD, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(C_TEXT_DIM), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_font(ta, F_FIELD, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_bg_color(ta, lv_color_hex(adl_accent()), LV_PART_CURSOR);
    lv_obj_set_style_bg_opa(ta, LV_OPA_TRANSP, LV_PART_CURSOR);
    lv_obj_set_style_border_width(ta, 0, LV_PART_CURSOR);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, 31);
    if (ph) lv_textarea_set_placeholder_text(ta, ph);
    if (password) lv_textarea_set_password_mode(ta, true);
    lv_obj_remove_flag(ta, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(ta, on_field_state, LV_EVENT_FOCUSED, 0);
    lv_obj_add_event_cb(ta, on_field_state, LV_EVENT_DEFOCUSED, 0);
    lv_obj_add_event_cb(ta, on_field_changed, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(cap, on_field_click, LV_EVENT_CLICKED, ta);

    if (ta_out) *ta_out = ta;
    return cap;
}

static lv_obj_t *make_pill_btn(lv_obj_t *parent, int x, int y, int w, int h,
                               const char *txt, int filled, int id) {
    uint32_t bg = filled ? adl_accent() : C_PILL_BG;
    uint32_t hov = filled ? adl_accent_2() : C_PILL_HOV;
    lv_obj_t *b = box(parent, SS(w), SS(h), SS(h / 2),
                      bg, filled ? 255 : A_PILL_BG,
                      C_WHITE, filled ? 48 : A_PILL_BDR, 1);
    lv_obj_set_pos(b, SS(x), SS(y));
    lv_obj_set_style_bg_color(b, lv_color_hex(hov), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(b, 255, LV_STATE_HOVERED);
    lv_obj_set_style_bg_color(b, lv_color_hex(filled ? adl_accent() : C_PILL_PRS), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    make_focusable(b);
    lv_obj_set_style_outline_width(b, 0, 0);
    lv_obj_set_style_outline_width(b, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(b, 0, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(b, 0, LV_STATE_FOCUS_KEY | LV_STATE_FOCUSED);
    lv_obj_t *l = add_label(b, txt, F_BTN, filled ? C_WHITE : C_TEXT, LV_OPA_COVER);
    lv_obj_center(l);
    return b;
}

static void focus_field(lv_obj_t *ta) {
    if (!ta) return;
    lv_group_add_obj(s_group, ta);
    lv_group_focus_obj(ta);
}

static void focus_pair(lv_obj_t *a, lv_obj_t *b) {
    if (a) lv_group_add_obj(s_group, a);
    if (b) lv_group_add_obj(s_group, b);
    if (a) lv_group_focus_obj(a);
}

/* ---- Avatar rozeti yardimcilari ---- */
static char ascii_upper(char c) {
    if (c >= 'a' && c <= 'z') return (char)(c - 'a' + 'A');
    return c;
}

static void make_initials(const char *nm, char out[3]) {
    out[0] = 'K'; out[1] = 0; out[2] = 0;
    if (!nm || !nm[0]) return;
    out[0] = ascii_upper(nm[0]);
    for (int i = 1; nm[i]; i++) {
        if ((nm[i - 1] == ' ' || nm[i - 1] == '_' || nm[i - 1] == '.' || nm[i - 1] == '-') &&
            nm[i] != ' ' && nm[i] != '_' && nm[i] != '.' && nm[i] != '-') {
            out[1] = ascii_upper(nm[i]);
            out[2] = 0;
            return;
        }
    }
}

static lv_obj_t *avatar_badge(lv_obj_t *parent, int x, int y, int size_ref,
                              uint32_t ca, uint32_t cb, const char *initials,
                              lv_font_t *font) {
    int d = SS(size_ref);
    if (d < 8) d = 8;
    lv_obj_t *wrap = box(parent, d + SS(4), d + SS(4), (d + SS(4)) / 2,
                         0, 0, C_WHITE, 72, 1);
    lv_obj_set_pos(wrap, SS(x) - SS(2), SS(y) - SS(2));
    lv_obj_remove_flag(wrap, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *c = box(wrap, d, d, d / 2, ca, LV_OPA_COVER, 0, 0, 0);
    lv_obj_set_style_bg_grad_color(c, lv_color_hex(cb), 0);
    lv_obj_set_style_bg_grad_dir(c, LV_GRAD_DIR_VER, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(c);
    if (initials && initials[0]) {
        lv_obj_t *l = add_label(c, initials, font, C_WHITE, LV_OPA_COVER);
        lv_obj_center(l);
    }
    return wrap;
}

/* ================= Ekran 1: Hesap olusturma ================= */
static void build_create(void) {
    screen_begin();
    int has_users = (arctian_auth_user_count() > 0);
    lv_obj_t *card = make_glass_card(400, has_users ? 328 : 292, 224);

    lv_obj_t *h = add_label(card, "Hesap Oluştur", F_HEAD, C_TEXT, LV_OPA_COVER);
    lv_obj_set_width(h, SS(340));
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(h, SS(30), SS(26));

    const char *sub_txt = s_error ? s_error : (s_status_txt ? s_status_txt : "Arctian OS yerel kullanıcı hesabı");
    uint32_t sub_col = s_error ? C_ERROR : (s_status_txt ? C_INFO : C_TEXT_DIM);
    lv_obj_t *sub = add_label(card, sub_txt, F_Q, sub_col, LV_OPA_COVER);
    lv_obj_set_width(sub, SS(340));
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(sub, SS(30), SS(60));

    make_input_pill(card, 36, 98, 328, 46, SVG_USER, "Kullanıcı adı", 0, &s_ta_name);
    if (s_ta_name)
        lv_obj_add_event_cb(s_ta_name, on_field_ready, LV_EVENT_READY, (void *)(intptr_t)1);

    lv_obj_t *q = add_label(card, "Şifre oluşturulsun mu?", F_Q, C_TEXT_DIM, LV_OPA_COVER);
    lv_obj_set_width(q, SS(340));
    lv_obj_set_style_text_align(q, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(q, SS(30), SS(164));

    make_pill_btn(card, 36,  198, 156, 44, "Evet",  1, 3);
    make_pill_btn(card, 208, 198, 156, 44, "Hayır", 0, 4);

    if (has_users)
        make_pill_btn(card, 120, 260, 160, 38, "Geri Dön", 0, 7);

    focus_field(s_ta_name);
}

/* ================= Ekran 1b: Sifre olusturma ================= */
static void build_create_pw(void) {
    screen_begin();
    lv_obj_t *card = make_glass_card(400, 336, 220);

    lv_obj_t *h = add_label(card, "Parola Oluştur", F_HEAD, C_TEXT, LV_OPA_COVER);
    lv_obj_set_width(h, SS(340));
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(h, SS(30), SS(24));

    const char *sub_txt = s_error ? s_error : (s_status_txt ? s_status_txt : s_pending);
    uint32_t sub_col = s_error ? C_ERROR : (s_status_txt ? C_INFO : C_TEXT_DIM);
    lv_obj_t *sub = add_label(card, sub_txt, F_Q, sub_col, LV_OPA_COVER);
    lv_obj_set_width(sub, SS(340));
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(sub, SS(30), SS(58));

    make_input_pill(card, 36, 94,  328, 46, SVG_LOCK, "Parola", 1, &s_ta_pw1);
    make_input_pill(card, 36, 154, 328, 46, SVG_LOCK, "Parola tekrar", 1, &s_ta_pw2);
    if (s_ta_pw2)
        lv_obj_add_event_cb(s_ta_pw2, on_field_ready, LV_EVENT_READY, (void *)(intptr_t)5);

    make_pill_btn(card, 36,  222, 210, 44, "Hesabı Oluştur", 1, 5);
    make_pill_btn(card, 258, 222, 106, 44, "Geri",           0, 6);

    focus_pair(s_ta_pw1, s_ta_pw2);
}

/* ================= Ekran 2: Kullanici secme & oturum acma ================= */
#define LOCK_AUTH_MAX 8

static void build_select(void) {
    screen_begin();
    int n = arctian_auth_user_count();
    if (s_sel_idx >= n) s_sel_idx = 0;

    static const uint32_t av_ca[4] = { C_AV1_A, C_AV2_A, 0x10B981, 0x06B6D4 };
    static const uint32_t av_cb[4] = { C_AV1_B, C_AV2_B, 0x0EA5E9, 0x3B82F6 };

    const char *nm = (n > 0) ? arctian_auth_user_name(s_sel_idx) : "Kullanıcı";
    if (!nm || !nm[0]) nm = "Kullanıcı";
    int has_pw = (n > 0) ? arctian_auth_user_has_password(s_sel_idx) : 0;

    char initials[3];
    make_initials(nm, initials);

    int card_h = has_pw ? 320 : 268;
    lv_obj_t *card = make_glass_card(396, card_h, 214);

    /* Dairesel kullanici avatar rozeti (bas harfler) */
    avatar_badge(card, 158, 26, 80,
                 av_ca[s_sel_idx & 3], av_cb[s_sel_idx & 3], initials, F_AV);

    lv_obj_t *ul = add_label(card, nm, F_NAME_B, C_TEXT, LV_OPA_COVER);
    lv_obj_set_width(ul, SS(340));
    lv_obj_set_style_text_align(ul, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(ul, SS(28), SS(118));

    const char *st_txt = s_error ? s_error :
                         (s_status_txt ? s_status_txt :
                         (has_pw ? "Devam etmek için parolanızı girin" : "Parola gerekmiyor"));
    uint32_t st_col = s_error ? C_ERROR : (s_status_txt ? C_INFO : C_TEXT_DIM);
    lv_obj_t *sl = add_label(card, st_txt, F_Q, st_col, LV_OPA_COVER);
    lv_obj_set_width(sl, SS(340));
    lv_obj_set_style_text_align(sl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(sl, SS(28), SS(148));

    lv_obj_t *login_btn = 0;
    if (has_pw) {
        make_input_pill(card, 34, 182, 328, 46, SVG_LOCK, "Parola", 1, &s_ta_login);
        if (s_ta_login)
            lv_obj_add_event_cb(s_ta_login, on_field_ready, LV_EVENT_READY, (void *)(intptr_t)5);
        login_btn = make_pill_btn(card, 34, 246, 328, 44, "Oturum Aç", 1, 5);
    } else {
        login_btn = make_pill_btn(card, 34, 192, 328, 44, "Oturum Aç", 1, 5);
    }

    /* Altta kullanici secici + hesap ekleme seridi */
    int shown = n > LOCK_AUTH_MAX ? LOCK_AUTH_MAX : n;
    int show_add = (shown < LOCK_AUTH_MAX) ? 1 : 0;
    int chips = (shown > 1 ? shown : 0) + show_add;
    if (chips > 0) {
        int chip_w = (chips <= 4) ? 132 : 112;
        int gap = 10;
        int total_w = chips * chip_w + (chips - 1) * gap;
        if (total_w > 1180) {
            chip_w = (1180 - (chips - 1) * gap) / chips;
            total_w = chips * chip_w + (chips - 1) * gap;
        }
        int x0 = (REF_W - total_w) / 2;
        int cy = 214 + card_h + 22;

        if (shown > 1) {
            for (int i = 0; i < shown; i++) {
                int sel = (i == s_sel_idx);
                const char *unm = arctian_auth_user_name(i);
                char uini[3];
                make_initials(unm, uini);

                lv_obj_t *ch = box(s_root, SS(chip_w), SS(36), SS(18),
                                   sel ? C_PILL_BG : C_GLASS_BG, sel ? 228 : 184,
                                   sel ? adl_accent() : C_WHITE, sel ? 220 : A_CARD_BDR,
                                   sel ? 2 : 1);
                lv_obj_set_pos(ch, SX(x0 + i * (chip_w + gap)), SY(cy));
                lv_obj_set_style_bg_color(ch, lv_color_hex(C_PILL_HOV), LV_STATE_HOVERED);
                lv_obj_add_flag(ch, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_event_cb(ch, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)(10 + i));
                make_focusable(ch);

                lv_obj_t *dot = box(ch, SS(22), SS(22), SS(11),
                                    av_ca[i & 3], 255, 0, 0, 0);
                lv_obj_align(dot, LV_ALIGN_LEFT_MID, SS(7), 0);
                lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_t *dl = add_label(dot, uini, F_TR, C_WHITE, LV_OPA_COVER);
                lv_obj_center(dl);

                lv_obj_t *nl = add_label(ch, unm ? unm : "", F_TR,
                                         sel ? C_WHITE : C_TEXT, LV_OPA_COVER);
                lv_obj_set_width(nl, SS(chip_w - 38));
                lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
                lv_obj_align(nl, LV_ALIGN_LEFT_MID, SS(34), 0);
            }
        }
        if (show_add) {
            int ax = x0 + (shown > 1 ? shown : 0) * (chip_w + gap);
            lv_obj_t *add = box(s_root, SS(chip_w), SS(36), SS(18),
                                C_GLASS_BG, 184, C_WHITE, A_CARD_BDR, 1);
            lv_obj_set_pos(add, SX(ax), SY(cy));
            lv_obj_set_style_bg_color(add, lv_color_hex(C_PILL_HOV), LV_STATE_HOVERED);
            lv_obj_add_flag(add, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(add, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)6);
            make_focusable(add);
            lv_obj_t *al = add_label(add, "+ Hesap ekle", F_TR, C_TEXT_DIM, LV_OPA_COVER);
            lv_obj_center(al);
        }
    }

    if (has_pw && s_ta_login) focus_field(s_ta_login);
    else if (login_btn) lv_group_focus_obj(login_btn);
}

/* ================= Eylemler ================= */
static void do_action(int id) {
    close_power_pop();
    if (id >= 10) {
        int i = id - 10;
        if (i < 0 || i >= arctian_auth_user_count()) return;
        const char *nm = arctian_auth_user_name(i);
        int k = 0; for (; nm[k] && k < 31; k++) s_target[k] = nm[k];
        s_target[k] = 0;
        if (s_sel_idx == i && !arctian_auth_user_has_password(i)) {
            dsk_loading_show("Masaüstü hazırlanıyor...");
            arctian_auth_set_current(s_target);
            s_done = 1;
            return;
        }
        s_sel_idx = i;
        s_step = ST_SELECT;
        s_error = 0;
        s_status_txt = 0;
        s_rebuild = 1;
        return;
    }
    switch (id) {
        case 1:
        case 3:
            read_ta(s_ta_name, s_pending, sizeof(s_pending));
            if (!s_pending[0]) { s_error = "Kullanıcı adı gerekli"; s_rebuild = 1; break; }
            s_error = 0;
            s_status_txt = 0;
            s_want_pw = 1;
            s_step = ST_CREATE_PW;
            s_rebuild = 1;
            break;
        case 4: {
            int first = (arctian_auth_user_count() == 0);
            read_ta(s_ta_name, s_pending, sizeof(s_pending));
            if (!s_pending[0]) { s_error = "Kullanıcı adı gerekli"; s_rebuild = 1; break; }
            dsk_loading_show("Masaüstü hazırlanıyor...");
            int r = arctian_auth_create_user(s_pending, 0);
            if (r == 0) {
                s_error = 0;
                if (first) { arctian_auth_set_current(s_pending); s_done = 1; }
                else { dsk_loading_hide(); s_sel_idx = arctian_auth_user_count() - 1; s_step = ST_SELECT; s_rebuild = 1; }
            } else if (r == -6) { dsk_loading_hide(); s_error = "Bu ad zaten var"; s_rebuild = 1; }
            else if (r == -2) { dsk_loading_hide(); s_error = "Geçersiz karakter"; s_rebuild = 1; }
            else { dsk_loading_hide(); s_error = "Hesap oluşturulamadı"; s_rebuild = 1; }
            break;
        }
        case 5: {
            if (s_step == ST_CREATE_PW) {
                char p1[40], p2[40];
                read_ta(s_ta_pw1, p1, sizeof(p1));
                read_ta(s_ta_pw2, p2, sizeof(p2));
                if (!p1[0]) { s_error = "Parola gerekli"; s_rebuild = 1; break; }
                if (!streq(p1, p2)) { s_error = "Parolalar eşleşmiyor"; s_rebuild = 1; break; }
                int first = (arctian_auth_user_count() == 0);
                dsk_loading_show("Masaüstü hazırlanıyor...");
                int r = arctian_auth_create_user(s_pending, p1);
                if (r == 0) {
                    s_error = 0;
                    if (first) { arctian_auth_set_current(s_pending); s_done = 1; }
                    else { dsk_loading_hide(); s_sel_idx = arctian_auth_user_count() - 1; s_step = ST_SELECT; s_rebuild = 1; }
                } else if (r == -6) { dsk_loading_hide(); s_error = "Bu ad zaten var"; s_rebuild = 1; }
                else { dsk_loading_hide(); s_error = "Hesap oluşturulamadı"; s_rebuild = 1; }
                break;
            }
            char p[40];
            if (!s_target[0] && arctian_auth_user_count() > 0) {
                const char *nm = arctian_auth_user_name(s_sel_idx);
                int k = 0;
                for (; nm && nm[k] && k < 31; k++) s_target[k] = nm[k];
                s_target[k] = 0;
            }
            read_ta(s_ta_login, p, sizeof(p));
            if (arctian_auth_verify_user(s_target, p)) {
                dsk_loading_show("Oturum açılıyor...");
                arctian_auth_set_current(s_target);
                s_done = 1;
            } else {
                s_error = "Parola hatalı";
                s_rebuild = 1;
            }
            break;
        }
        case 6:
            s_pending[0] = 0;
            s_target[0] = 0;
            s_error = 0;
            s_status_txt = 0;
            s_step = ST_CREATE;
            s_rebuild = 1;
            break;
        case 7:
            s_error = 0;
            s_status_txt = 0;
            s_step = ST_SELECT;
            s_rebuild = 1;
            break;
        case 777:
            disk_submit();
            break;
        default: break;
    }
}

static void on_btn(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 30) {
        close_power_pop();
        if (A && A->system && A->system->reboot) A->system->reboot();
        return;
    }
    if (id == 31) {
        close_power_pop();
        if (A && A->system && A->system->shutdown) A->system->shutdown();
        return;
    }
    do_action(id);
}

static void on_field_ready(lv_event_t *e) {
    do_action((int)(intptr_t)lv_event_get_user_data(e));
}

/* ================= Yazi tipleri ================= */
static void lock_fonts_init(void) {
    if (F_CLOCK) return;
    F_CLOCK  = lv_tiny_ttf_create_data(font_manrope_sb, font_manrope_sb_len, 108);
    if (!F_CLOCK) F_CLOCK = lv_tiny_ttf_create_data(font_manrope_thin, font_manrope_thin_len, 108);
    F_DATE   = lv_tiny_ttf_create_data(font_manrope_sb, font_manrope_sb_len, 17);
    F_HEAD   = lv_tiny_ttf_create_data(font_manrope_bold, font_manrope_bold_len, 24);
    F_Q      = lv_tiny_ttf_create_data(font_manrope_sb, font_manrope_sb_len, 14);
    F_BTN    = lv_tiny_ttf_create_data(font_manrope_bold, font_manrope_bold_len, 15);
    F_NAME   = lv_tiny_ttf_create_data(font_manrope_sb, font_manrope_sb_len, 15);
    F_NAME_B = lv_tiny_ttf_create_data(font_manrope_bold, font_manrope_bold_len, 19);
    F_FIELD  = lv_tiny_ttf_create_data(font_manrope_sb, font_manrope_sb_len, 16);
    F_AV     = lv_tiny_ttf_create_data(font_manrope_bold, font_manrope_bold_len, 30);
    F_TR     = lv_tiny_ttf_create_data(font_manrope_bold, font_manrope_bold_len, 12);
}

/* ================= Disk parolasi ================= */
static lv_obj_t *s_ta_disk, *s_disk_errlbl;
static int       s_disk_done;

static void disk_set_err(const char *s) {
    if (s_disk_errlbl) {
        lv_obj_set_style_text_color(s_disk_errlbl, lv_color_hex(C_ERROR), 0);
        lv_label_set_text(s_disk_errlbl, s ? s : "");
    }
}

static void disk_submit(void) {
    char p[64];
    read_ta(s_ta_disk, p, sizeof(p));
    if (!p[0]) { disk_set_err("Parola gerekli"); return; }
    if (!A->crypt || !A->crypt->unlock) { disk_set_err("Şifreleme servisi yok"); return; }
    if (A->crypt->unlock(p) == 0) {
        s_disk_done = 1;
    } else {
        disk_set_err("Parola hatalı, tekrar deneyin");
        if (s_ta_disk) lv_textarea_set_text(s_ta_disk, "");
    }
}

static void disk_ready_cb(lv_event_t *e) { (void)e; disk_submit(); }

static void build_disk(void) {
    screen_begin();
    s_ta_disk = 0;
    s_disk_errlbl = 0;

    lv_obj_t *card = make_glass_card(400, 260, 232);

    lv_obj_t *h = add_label(card, "Disk Kilidi", F_HEAD, C_TEXT, LV_OPA_COVER);
    lv_obj_set_width(h, SS(340));
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(h, SS(30), SS(26));

    s_disk_errlbl = add_label(card, "Şifreli disk parolanızı girin", F_Q, C_TEXT_DIM, LV_OPA_COVER);
    lv_obj_set_width(s_disk_errlbl, SS(340));
    lv_obj_set_style_text_align(s_disk_errlbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_disk_errlbl, SS(30), SS(62));

    make_input_pill(card, 36, 102, 328, 46, SVG_LOCK, "Disk parolası", 1, &s_ta_disk);
    if (s_ta_disk)
        lv_obj_add_event_cb(s_ta_disk, disk_ready_cb, LV_EVENT_READY, 0);

    make_pill_btn(card, 36, 174, 328, 44, "Kilidi Aç", 1, 777);

    focus_field(s_ta_disk);
}

void disk_unlock_run(asi_t *asi) {
    if (!asi || !asi->gfx || !asi->mem || !asi->crypt) return;
    if (!asi->crypt->present() || asi->crypt->unlocked()) return;
    A = asi;

    lock_fonts_init();
    if (!F_CLOCK) return;

    int W = asi->gfx->width(), H = asi->gfx->height();
    int sx = (int)((long)W * 1000 / REF_W);
    int sy = (int)((long)H * 1000 / REF_H);
    s_sc = sx < sy ? sx : sy;
    s_ox = (W - (int)((long)REF_W * s_sc / 1000)) / 2;
    s_oy = (H - (int)((long)REF_H * s_sc / 1000)) / 2;

    s_root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, W, H);
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_root, root_click_cb, LV_EVENT_CLICKED, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_TRANSP, 0);

    s_group = lv_group_create();
    lv_indev_t *kp = lv_port_get_keypad();
    lv_indev_t *ptr = lv_port_get_indev();
    if (kp) lv_indev_set_group(kp, s_group);
    if (ptr) {
        lv_indev_set_group(ptr, s_group);
        lv_obj_t *cur = lv_indev_get_cursor(ptr);
        if (cur) lv_obj_move_foreground(cur);
    }

    s_in_disk_unlock = 1;
    s_disk_done = 0;
    s_step = ST_SELECT;
    lock_freeze_timers();
    build_disk();

    while (!s_disk_done) {
        update_clock();
        lv_timer_handler();
        {
            int dx, dy, dw, dh;
            if (lv_port_take_dirty(&dx, &dy, &dw, &dh) && dw > 0 && dh > 0)
                asi->gfx->present_rect(dx, dy, dw, dh);
        }
#ifdef __x86_64__
        asm volatile("hlt");
#elif defined(__aarch64__) || defined(__arm__)
        if (A && A->time && A->time->sleep_ms) A->time->sleep_ms(1);
        else __asm__ volatile("yield");
#endif
    }

    if (kp && lv_indev_get_group(kp) == s_group) lv_indev_set_group(kp, 0);
    if (ptr && lv_indev_get_group(ptr) == s_group) lv_indev_set_group(ptr, 0);
    if (s_group) {
        lv_group_remove_all_objs(s_group);
        lv_group_delete(s_group);
        s_group = 0;
    }
    if (s_root) { lv_obj_delete(s_root); s_root = 0; }
    s_ic_n = 0;
    s_ta_disk = 0;
    s_disk_errlbl = 0;
    s_clock = s_clock_sh = s_date = s_date_sh = 0;
    s_shade_img = s_kbd_lbl = s_pwr_btn = s_pwr_pop = 0;
    s_in_disk_unlock = 0;
    lock_thaw_timers();
}

void lock_screen_run(asi_t *asi) {
    if (!asi || !asi->gfx || !asi->mem) return;
#ifdef ARCTIAN_AUTOUSER
    if (arctian_auth_has_user() && arctian_auth_current()[0]) return;
#endif
    A = asi;

    lock_fonts_init();
    if (!F_CLOCK) return;

    {
        const char *kbd = kv_get("kbd", "trq");
        s_kbd_idx = (kbd && kbd[0] == 'e') ? 2 : ((kbd && kbd[2] == 'f') ? 1 : 0);
        if (A->input && A->input->kbd_layout) A->input->kbd_layout(s_kbd_idx);
    }

    int W = asi->gfx->width(), H = asi->gfx->height();
    int sx = (int)((long)W * 1000 / REF_W);
    int sy = (int)((long)H * 1000 / REF_H);
    s_sc = sx < sy ? sx : sy;
    s_ox = (W - (int)((long)REF_W * s_sc / 1000)) / 2;
    s_oy = (H - (int)((long)REF_H * s_sc / 1000)) / 2;

    s_root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, W, H);
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_root, root_click_cb, LV_EVENT_CLICKED, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_TRANSP, 0);

    s_group = lv_group_create();
    lv_indev_t *kp = lv_port_get_keypad();
    lv_indev_t *ptr = lv_port_get_indev();
    if (kp) lv_indev_set_group(kp, s_group);
    if (ptr) {
        lv_indev_set_group(ptr, s_group);
        lv_obj_t *cur = lv_indev_get_cursor(ptr);
        if (cur) lv_obj_move_foreground(cur);
    }

    s_in_disk_unlock = 0;
    s_done = 0;
    s_error = 0;
    s_status_txt = 0;
    s_want_pw = 0;
    s_sel_idx = 0;
    s_target[0] = 0;
    s_step = arctian_auth_has_user() ? ST_SELECT : ST_CREATE;
    lock_freeze_timers();

    while (!s_done) {
        s_rebuild = 0;
        if (s_step == ST_CREATE)         build_create();
        else if (s_step == ST_CREATE_PW) build_create_pw();
        else                             build_select();

        while (!s_done && !s_rebuild) {
            update_clock();
            lv_timer_handler();
            {
                int dx, dy, dw, dh;
                if (lv_port_take_dirty(&dx, &dy, &dw, &dh) && dw > 0 && dh > 0)
                    asi->gfx->present_rect(dx, dy, dw, dh);
            }
#ifdef __x86_64__
            asm volatile("hlt");
#elif defined(__aarch64__) || defined(__arm__)
            if (A && A->time && A->time->sleep_ms) A->time->sleep_ms(1);
            else __asm__ volatile("yield");
#endif
        }
    }

    if (kp && lv_indev_get_group(kp) == s_group) lv_indev_set_group(kp, 0);
    if (ptr && lv_indev_get_group(ptr) == s_group) lv_indev_set_group(ptr, 0);
    if (s_group) {
        lv_group_remove_all_objs(s_group);
        lv_group_delete(s_group);
        s_group = 0;
    }
    if (s_root) { lv_obj_delete(s_root); s_root = 0; }
    s_ta_name = s_ta_pw1 = s_ta_pw2 = s_ta_login = 0;
    s_clock = s_clock_sh = s_date = s_date_sh = 0;
    s_shade_img = s_kbd_lbl = s_pwr_btn = s_pwr_pop = 0;
    s_ic_n = 0;
    lock_thaw_timers();
}
