#include "app.h"
#include "dsk.h"
#include "mobile_shell.h"
#include "adl_wolf.h"
#include "lv_port.h"
#include "svg.h"
#include <stdint.h>
#if defined(__ANDROID__) || defined(__linux__)
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define S_NAV_W   220
#define S_POOL    64
#define S_NPAGES  7

static asi_t    *s_asi;
static lv_obj_t *g_win;
static lv_obj_t *g_nav;
static lv_obj_t *g_content;
static lv_obj_t *g_nav_btns[S_NPAGES];
static lv_obj_t *g_nav_lbl[S_NPAGES];
static lv_obj_t *g_nav_rod[S_NPAGES];
static int       g_page = 0;

static int       s_mob_mode = 0;
static int       s_mob_view = 0;
static int       s_mob_last_w = 0;
static lv_obj_t *g_mob_list;
static lv_obj_t *g_mob_cat_card;
static lv_obj_t *g_mob_search_card;
static lv_obj_t *g_mob_detail_wrap;
static lv_obj_t *g_mob_topbar;
static lv_obj_t *g_mob_top_title;
static lv_obj_t *g_mob_back_btn;

static int         s_pin_editing = 0;
static char        s_pin_buf[8];
static int         s_pin_len = 0;
static char        s_pin_msg[96];

static lv_obj_t   *g_search_ta;
static lv_group_t *g_search_grp;
static char        s_search_q[48];

static lv_obj_t   *g_bright_lbl;
static lv_obj_t   *g_vol_lbl;
static lv_obj_t   *g_scale_lbl;

static lv_obj_t   *g_crypt_ta;
static lv_group_t *g_crypt_group;
static char        s_crypt_msg[96];

static lv_obj_t *g_fw_port;
static lv_obj_t *g_fw_name;
static lv_obj_t *g_fw_dir;
static lv_obj_t *g_fw_proto;
static lv_obj_t *g_fw_action;
static lv_obj_t *g_fw_ip;
static char      s_fw_msg[96];

static lv_obj_t   *g_acc_user;
static lv_obj_t   *g_acc_pw;
static lv_obj_t   *g_pw_new1;
static lv_obj_t   *g_pw_new2;
static lv_group_t *g_acc_grp;
static char        s_acc_msg[96];

static lv_obj_t   *g_reset_modal;

void __attribute__((weak)) mt_reboot_bootloader(void);
void __attribute__((weak)) mt_factory_reset(void);

static char s_pool[S_POOL][40];
static int  s_pool_n = 0;

static lv_obj_t   *g_upd_msg;
static lv_obj_t   *g_upd_bar;
static lv_timer_t *g_upd_timer;
static lv_obj_t   *g_upd_notes_lbl;

#define SHIELD_COOLDOWN_MS 600000ULL
enum {
    SHIELD_IDLE = 0,
    SHIELD_PASS_STEP = 1,
    SHIELD_COOLDOWN = 2
};
static int         s_shield_state = SHIELD_IDLE;
static uint64_t    s_shield_cd_start_ms = 0;
static lv_obj_t   *g_shield_pw_ta;
static lv_group_t *g_shield_grp;
static lv_obj_t   *g_shield_cd_lbl;
static lv_obj_t   *g_shield_confirm_btn;
static lv_timer_t *g_shield_timer;
static char        s_shield_msg[160];
static char        s_scan_msg[256];
static char        s_scan_threat_path[192];
static char        s_scan_threat_name[64];
static int         s_scan_has_threat = 0;

static const char *const g_nav_labels[S_NPAGES] = {
    "Görünüm", "Ağ ve internet", "Bildirimler", "Gizlilik ve güvenlik",
    "Güncelleme", "Sistem Bilgisi", "Hesaplar"
};

static const char *const g_nav_icons[S_NPAGES] = {
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"4\"/><path d=\"M12 2v2M12 20v2M2 12h2M20 12h2\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><path d=\"M2 9a15 15 0 0 1 20 0M5 13a10 10 0 0 1 14 0M8.5 16.5a5 5 0 0 1 7 0\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><path d=\"M6 8a6 6 0 0 1 12 0c0 7 3 8 3 8H3s3-1 3-8M10 20a2 2 0 0 0 4 0\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><rect x=\"5\" y=\"11\" width=\"14\" height=\"10\" rx=\"2\"/><path d=\"M8 11V7a4 4 0 0 1 8 0v4\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><path d=\"M4 12a8 8 0 0 1 14-5M20 12a8 8 0 0 1-14 5M18 3v4h-4M6 21v-4h4\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 11v5M12 8h.01\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"8\" r=\"4\"/><path d=\"M4 20a8 8 0 0 1 16 0\"/></svg>",
};

static const char *const g_hdr_icons[S_NPAGES + 1] = {
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.9\"><circle cx=\"12\" cy=\"12\" r=\"4\"/><path d=\"M12 2v2M12 20v2M2 12h2M20 12h2\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.9\"><path d=\"M2 9a15 15 0 0 1 20 0M5 13a10 10 0 0 1 14 0M8.5 16.5a5 5 0 0 1 7 0\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.9\"><path d=\"M6 8a6 6 0 0 1 12 0c0 7 3 8 3 8H3s3-1 3-8M10 20a2 2 0 0 0 4 0\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.9\"><rect x=\"5\" y=\"11\" width=\"14\" height=\"10\" rx=\"2\"/><path d=\"M8 11V7a4 4 0 0 1 8 0v4\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.9\"><path d=\"M4 12a8 8 0 0 1 14-5M20 12a8 8 0 0 1-14 5M18 3v4h-4M6 21v-4h4\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.9\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 11v5M12 8h.01\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.9\"><circle cx=\"12\" cy=\"8\" r=\"4\"/><path d=\"M4 20a8 8 0 0 1 16 0\"/></svg>",
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"2\"><circle cx=\"11\" cy=\"11\" r=\"7\"/><path d=\"M20 20l-4-4\"/></svg>",
};

static const char *const s_check_svg =
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"3\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"M5 13l4 4L19 7\"/></svg>";

static const char *const s_chev_r_svg =
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"2.2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"M9 6l6 6-6 6\"/></svg>";

static const char *const s_chev_l_svg =
    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"2.4\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"M15 6l-6 6 6 6\"/></svg>";

static const uint32_t s_mob_cat_cols[S_NPAGES] = {
    0x3B82F6u, 0x0EA5E9u, 0xF59E0Bu, 0x10B981u, 0x8B5CF6u, 0x6366F1u, 0xEC4899u
};

static int s_mob_dirty_theme = 0;
static lv_timer_t *g_rebuild_timer = 0;

/* Tema duyarli renk ve olcek yardimcilari (Arctian OS Mobile) */
static int s_dark_glass(void) { return !adl_light() && !adl_contrast(); }
static int s_nav_w(void) { int w = dk_s(236); return w < 210 ? 210 : w; }
static uint32_t s_col_card(void)     { return ADL_SURFACE_2; }
static uint32_t s_col_card_brd(void) { return ADL_BORDER; }
static lv_opa_t s_opa_card_brd(void) { return s_dark_glass() ? 140 : (adl_contrast() ? 200 : 210); }
static uint32_t s_col_hair(void)     { return ADL_BORDER; }
static lv_opa_t s_opa_hair(void)     { return s_dark_glass() ? 80 : 115; }
static uint32_t s_col_nav_bg(void)   { return s_dark_glass() ? ADL_BG : ADL_SURFACE; }
static uint32_t s_col_nav_on(void)   { return ADL_SURFACE_2; }
static uint32_t s_col_nav_hov(void)  { return s_dark_glass() ? 0xFFFFFFu : 0x000000u; }
static uint32_t s_col_inp(void)      { return ADL_SURFACE; }
static uint32_t s_col_btn_sec(void)  { return ADL_SURFACE; }
static uint32_t s_col_acc(void)      { return ADL_ACCENT; }

static lv_font_t *f26, *f16, *f13, *f12;

static int s_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int s_is_mobile(void) {
    if (mobile_shell_is_active()) return 1;
    int w = g_win ? lv_obj_get_width(g_win) : 0;
    if (w <= 0 && s_asi && s_asi->gfx && s_asi->gfx->width)
        w = s_asi->gfx->width();
    return (w > 0 && w < 820) ? 1 : 0;
}

static int s_mdp(int dp) {
    if (mobile_shell_is_active()) return ms_dp(dp);
    return dp;
}

static int s_u(int v) {
    return s_mob_mode ? s_mdp(v) : dk_s(v);
}

static void s_apply_fonts(void) {
    if (s_mob_mode && mobile_shell_is_active()) {
        f26 = adl_font_get(s_clamp(ms_dp(28), 24, 96));
        f16 = adl_font_get(s_clamp(ms_dp(17), 16, 60));
        f13 = adl_font_get(s_clamp(ms_dp(14), 13, 52));
        f12 = adl_font_get(s_clamp(ms_dp(12), 11, 46));
        if (!f13) f13 = adl_font();
    } else {
        f26 = adl_font_get(26);
        f16 = adl_font_get(16);
        f13 = adl_font() ? adl_font() : adl_font_get(14);
        f12 = adl_font_get(12);
    }
}

#define S_ICON_MAX 96
static uint32_t *s_icon_buf[S_ICON_MAX];
static int s_icon_n;
static int s_nav_icon_n;

static lv_obj_t *s_svg_icon(lv_obj_t *parent, const char *svg, int size) {
    if (!svg[0] || !s_asi || !s_asi->mem) return 0;
    if (s_icon_n >= S_ICON_MAX) return 0;
    uint32_t *buf = (uint32_t *)s_asi->mem->alloc((size_t)size * size * 4u);
    if (!buf) return 0;
    if (svg_render(svg, size, size, buf) != 0) { s_asi->mem->free(buf); return 0; }
    s_icon_buf[s_icon_n++] = buf;
    lv_obj_t *c = lv_canvas_create(parent);
    lv_obj_remove_style_all(c);
    lv_canvas_set_buffer(c, buf, size, size, LV_COLOR_FORMAT_ARGB8888);
    return c;
}

static int slen(const char *s) { int n = 0; if (s) while (s[n]) n++; return n; }

static int seq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == 0 && *b == 0;
}

static void snum(char *b, int cap, unsigned int v) {
    char t[12];
    int n = 0, k = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n && k < cap - 1) b[k++] = t[--n];
    b[k] = 0;
}

static void scat(char *d, int cap, const char *s) {
    int i = slen(d), j = 0;
    for (; s && s[j] && i < cap - 1; i++, j++) d[i] = s[j];
    d[i] = 0;
}

static char s_lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static int s_has_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] && s_lc(hay[i + j]) == s_lc(needle[j])) j++;
        if (!needle[j]) return 1;
    }
    return 0;
}

static const char *spool(const char *s) {
    if (s_pool_n >= S_POOL) return "";
    char *d = s_pool[s_pool_n++];
    scpy(d, 40, s);
    return d;
}

static void sip(char *out, int cap, const uint8_t ip[4]) {
    out[0] = 0;
    for (int i = 0; i < 4; i++) {
        char n[8];
        snum(n, sizeof(n), ip[i]);
        scat(out, cap, n);
        if (i < 3) scat(out, cap, ".");
    }
}

static lv_obj_t *scard(lv_obj_t *parent) {
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_width(c, LV_PCT(100));
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, s_u(22), 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(c, s_opa_card_brd(), 0);
    lv_obj_set_style_pad_all(c, s_u(s_mob_mode ? 16 : 20), 0);
    lv_obj_set_style_pad_row(c, s_u(12), 0);
    lv_obj_set_style_pad_column(c, s_u(12), 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static void stitle(lv_obj_t *parent, const char *txt) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT), 0);
    if (f16) lv_obj_set_style_text_font(l, f16, 0);
}

static void sdesc(lv_obj_t *parent, const char *txt) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT_DIM), 0);
    if (f12) lv_obj_set_style_text_font(l, f12, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, LV_PCT(100));
}

static lv_obj_t *srow(lv_obj_t *parent, int h) {
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, h);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_column(r, s_u(10), 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return r;
}

static lv_obj_t *srow_start(lv_obj_t *parent, int h) {
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, s_mob_mode ? LV_SIZE_CONTENT : h);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_column(r, s_u(10), 0);
    if (s_mob_mode) {
        lv_obj_set_style_pad_row(r, s_u(8), 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    } else {
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    }
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return r;
}

static lv_obj_t *sbutton(lv_obj_t *parent, const char *txt, uint32_t bg, uint32_t fg, int w, int h) {
    int bw = w;
    if (w < 0) bw = LV_PCT(-w);
    else if (w != LV_SIZE_CONTENT && s_mob_mode) bw = s_mdp(w);
    int bh = s_mob_mode ? s_mdp(h < 40 ? 38 : h) : h;
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, bw, bh);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, bg == s_col_btn_sec() ? 1 : 0, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(b, s_opa_card_brd(), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, s_u(12), 0);
    lv_obj_set_style_bg_opa(b, 220, LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(b, 190, LV_STATE_PRESSED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    if (f12) lv_obj_set_style_text_font(l, f12, 0);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *s_pill_badge(lv_obj_t *parent, const char *txt, uint32_t bg, uint32_t fg, uint32_t brd, lv_opa_t bg_opa) {
    lv_obj_t *pill = lv_obj_create(parent);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, LV_SIZE_CONTENT, s_u(26));
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(pill, bg_opa, 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(brd), 0);
    lv_obj_set_style_border_opa(pill, 110, 0);
    lv_obj_set_style_pad_hor(pill, s_u(12), 0);
    lv_obj_set_flex_flow(pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(pill, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *vl = lv_label_create(pill);
    lv_label_set_text(vl, txt);
    lv_obj_set_style_text_color(vl, lv_color_hex(fg), 0);
    if (f12) lv_obj_set_style_text_font(vl, f12, 0);
    return pill;
}

static void s_style_input(lv_obj_t *ta) {
    if (!ta) return;
    lv_obj_set_style_radius(ta, s_u(14), 0);
    lv_obj_set_style_bg_color(ta, lv_color_hex(s_col_inp()), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ta, 1, 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(ta, s_dark_glass() ? 140 : 190, 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(s_col_acc()), LV_STATE_FOCUSED);
    lv_obj_set_style_border_opa(ta, LV_OPA_COVER, LV_STATE_FOCUSED);
    lv_obj_set_style_text_color(ta, lv_color_hex(ADL_TEXT), 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(ADL_TEXT_DIM), LV_PART_TEXTAREA_PLACEHOLDER);
    if (f12) lv_obj_set_style_text_font(ta, f12, 0);
}

static void skv_ex(lv_obj_t *parent, const char *k, const char *v, int is_last) {
    int narrow = s_mob_mode || (s_asi && s_asi->gfx && s_asi->gfx->width && s_asi->gfx->width() < 900);
    lv_obj_t *r = srow(parent, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(r, s_u(s_mob_mode ? 10 : 9), 0);
    if (!is_last) {
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(s_col_hair()), 0);
        lv_obj_set_style_border_opa(r, s_opa_hair(), 0);
    }
    if (narrow) {
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_row(r, s_u(4), 0);
    }
    lv_obj_t *kl = lv_label_create(r);
    lv_label_set_text(kl, k);
    lv_obj_set_style_text_color(kl, lv_color_hex(ADL_TEXT_DIM), 0);
    if (f12) lv_obj_set_style_text_font(kl, f12, 0);
    lv_obj_t *vl = lv_label_create(r);
    lv_label_set_text(vl, v);
    lv_obj_set_style_text_color(vl, lv_color_hex(ADL_TEXT), 0);
    if (f13) lv_obj_set_style_text_font(vl, f13, 0);
    if (narrow) {
        lv_label_set_long_mode(vl, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(vl, LV_PCT(100));
    }
}

static void skv(lv_obj_t *parent, const char *k, const char *v) {
    skv_ex(parent, k, v, 0);
}

static void s_content_clear(void) {
    for (int i = s_nav_icon_n; i < s_icon_n; i++) {
        if (s_icon_buf[i] && s_asi && s_asi->mem) s_asi->mem->free(s_icon_buf[i]);
        s_icon_buf[i] = 0;
    }
    s_icon_n = s_nav_icon_n;
    if (g_content) lv_obj_clean(g_content);
}

static void s_nav_active(void) {
    for (int i = 0; i < S_NPAGES; i++) {
        if (!g_nav_btns[i]) continue;
        int on = (i == g_page);
        lv_obj_set_style_bg_color(g_nav_btns[i], lv_color_hex(on ? s_col_nav_on() : 0x000000), 0);
        lv_obj_set_style_bg_opa(g_nav_btns[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(g_nav_btns[i], on ? 1 : 0, 0);
        lv_obj_set_style_border_color(g_nav_btns[i], lv_color_hex(s_col_card_brd()), 0);
        lv_obj_set_style_border_opa(g_nav_btns[i], on ? s_opa_card_brd() : 0, 0);
        if (g_nav_lbl[i])
            lv_obj_set_style_text_color(g_nav_lbl[i],
                lv_color_hex(on ? ADL_TEXT : ADL_TEXT_DIM), 0);
        if (g_nav_rod[i]) {
            lv_obj_set_style_bg_color(g_nav_rod[i], lv_color_hex(s_col_acc()), 0);
            lv_obj_set_style_bg_opa(g_nav_rod[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
    }
}

static void s_page(int p);

static void s_nav_cb(lv_event_t *e) {
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    s_search_q[0] = 0;
    if (g_search_ta) lv_textarea_set_text(g_search_ta, "");
    s_page(p);
}

static void s_toggle_cb(lv_event_t *e);

static void s_phead(int icon_idx, const char *crumb, const char *title, const char *subtitle) {
    if (s_mob_mode) {
        if (subtitle && subtitle[0]) {
            lv_obj_t *s = lv_label_create(g_content);
            lv_label_set_text(s, subtitle);
            lv_obj_set_style_text_color(s, lv_color_hex(ADL_TEXT_DIM), 0);
            if (f12) lv_obj_set_style_text_font(s, f12, 0);
            lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(s, LV_PCT(100));
            lv_obj_set_style_pad_hor(s, s_mdp(4), 0);
        }
        return;
    }
    lv_obj_t *hdr = lv_obj_create(g_content);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_width(hdr, LV_PCT(100));
    lv_obj_set_height(hdr, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(hdr, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(hdr, dk_s(24), 0);
    lv_obj_set_style_border_width(hdr, 1, 0);
    lv_obj_set_style_border_color(hdr, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(hdr, s_opa_card_brd(), 0);
    lv_obj_set_style_pad_ver(hdr, dk_s(18), 0);
    lv_obj_set_style_pad_hor(hdr, dk_s(22), 0);
    lv_obj_set_style_pad_column(hdr, dk_s(16), 0);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    if (icon_idx >= 0 && icon_idx <= S_NPAGES) {
        lv_obj_t *badge = lv_obj_create(hdr);
        lv_obj_remove_style_all(badge);
        lv_obj_set_size(badge, dk_s(46), dk_s(46));
        lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(badge, lv_color_hex(s_col_acc()), 0);
        lv_obj_set_style_bg_opa(badge, s_dark_glass() ? 38 : 26, 0);
        lv_obj_set_style_border_width(badge, 1, 0);
        lv_obj_set_style_border_color(badge, lv_color_hex(s_col_acc()), 0);
        lv_obj_set_style_border_opa(badge, 84, 0);
        lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *ic = s_svg_icon(badge, g_hdr_icons[icon_idx], 22);
        if (ic) lv_obj_center(ic);
    }

    lv_obj_t *col = lv_obj_create(hdr);
    lv_obj_remove_style_all(col);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_style_pad_row(col, dk_s(3), 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    if (crumb && crumb[0]) {
        lv_obj_t *c = lv_label_create(col);
        lv_label_set_text(c, crumb);
        lv_obj_set_style_text_color(c, lv_color_hex(ADL_TEXT_DIM), 0);
        if (f12) lv_obj_set_style_text_font(c, f12, 0);
    }

    lv_obj_t *t = lv_label_create(col);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_color(t, lv_color_hex(ADL_TEXT), 0);
    if (f26) lv_obj_set_style_text_font(t, f26, 0);

    if (subtitle && subtitle[0]) {
        lv_obj_t *s = lv_label_create(col);
        lv_label_set_text(s, subtitle);
        lv_obj_set_style_text_color(s, lv_color_hex(ADL_TEXT_DIM), 0);
        if (f12) lv_obj_set_style_text_font(s, f12, 0);
        lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(s, LV_PCT(100));
    }
}

static lv_obj_t *s_gcard(void) {
    lv_obj_t *c = lv_obj_create(g_content);
    lv_obj_remove_style_all(c);
    lv_obj_set_width(c, LV_PCT(100));
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, s_u(22), 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(c, s_opa_card_brd(), 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_set_style_pad_row(c, 0, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static lv_obj_t *s_grow(lv_obj_t *card, int last) {
    lv_obj_t *r = lv_obj_create(card);
    lv_obj_remove_style_all(r);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_ver(r, s_u(15), 0);
    lv_obj_set_style_pad_hor(r, s_u(s_mob_mode ? 16 : 20), 0);
    lv_obj_set_style_pad_column(r, s_u(12), 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (!last) {
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(s_col_hair()), 0);
        lv_obj_set_style_border_opa(r, s_opa_hair(), 0);
    }
    return r;
}

static void s_mob_stack(lv_obj_t *r) {
    if (!s_mob_mode || !r) return;
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(r, s_mdp(10), 0);
}

static void s_gtexts(lv_obj_t *row, const char *label, const char *sub) {
    lv_obj_t *col = lv_obj_create(row);
    lv_obj_remove_style_all(col);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    if (lv_obj_get_style_flex_flow(row, 0) == LV_FLEX_FLOW_COLUMN) {
        lv_obj_set_width(col, LV_PCT(100));
    } else {
        lv_obj_set_flex_grow(col, 1);
    }
    lv_obj_set_style_pad_row(col, s_u(2), 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = lv_label_create(col);
    lv_label_set_text(l, label);
    lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT), 0);
    if (f13) lv_obj_set_style_text_font(l, f13, 0);
    if (sub && sub[0]) {
        lv_obj_t *d = lv_label_create(col);
        lv_label_set_text(d, sub);
        lv_obj_set_style_text_color(d, lv_color_hex(ADL_TEXT_DIM), 0);
        if (f12) lv_obj_set_style_text_font(d, f12, 0);
        lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(d, LV_PCT(100));
    }
}

static lv_obj_t *s_mk_switch(lv_obj_t *parent, int checked, lv_event_cb_t cb, void *ud) {
    int sw_w = s_mob_mode ? s_mdp(48) : 44;
    int sw_h = s_mob_mode ? s_mdp(26) : 24;
    int kn_s = s_mob_mode ? s_mdp(18) : 16;
    lv_obj_t *sw = lv_switch_create(parent);
    lv_obj_set_size(sw, sw_w, sw_h);
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(s_dark_glass() ? 0x2F374A : 0xCBD5E1), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(s_col_acc()), LV_PART_MAIN | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(s_col_acc()), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(sw, 0, LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_width(sw, kn_s, LV_PART_KNOB);
    lv_obj_set_style_height(sw, kn_s, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, 0, LV_PART_INDICATOR);
    if (checked) lv_obj_add_state(sw, LV_STATE_CHECKED);
    if (cb) lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, ud);
    return sw;
}

static lv_obj_t *s_gswitch(lv_obj_t *row, const char *key, int def, lv_event_cb_t cb) {
    int on = (arctian_settings && arctian_settings->get_int &&
              arctian_settings->get_int(key, def)) ? 1 : 0;
    return s_mk_switch(row, on, cb, (void *)key);
}

static void s_theme_refresh_mob_chrome(void) {
    if (!s_mob_mode) return;
    if (g_win) lv_obj_set_style_bg_color(g_win, lv_color_hex(ADL_BG), 0);
    if (g_mob_detail_wrap) lv_obj_set_style_bg_color(g_mob_detail_wrap, lv_color_hex(ADL_BG), 0);
    if (g_mob_list) lv_obj_set_style_bg_color(g_mob_list, lv_color_hex(ADL_BG), 0);
    if (g_content) lv_obj_set_style_bg_color(g_content, lv_color_hex(ADL_BG), 0);
    if (g_mob_topbar) {
        lv_obj_set_style_bg_color(g_mob_topbar, lv_color_hex(ADL_BG), 0);
        lv_obj_set_style_border_color(g_mob_topbar, lv_color_hex(s_col_hair()), 0);
        lv_obj_set_style_border_opa(g_mob_topbar, s_opa_hair(), 0);
    }
    if (g_mob_top_title) lv_obj_set_style_text_color(g_mob_top_title, lv_color_hex(ADL_TEXT), 0);
    if (g_mob_back_btn) {
        lv_obj_set_style_bg_color(g_mob_back_btn, lv_color_hex(s_col_card()), 0);
        lv_obj_set_style_border_color(g_mob_back_btn, lv_color_hex(s_col_card_brd()), 0);
        lv_obj_set_style_border_opa(g_mob_back_btn, s_opa_card_brd(), 0);
    }
}

static void s_theme_cb(lv_event_t *e) {
    int mode = (int)(intptr_t)lv_event_get_user_data(e); /* 0=Koyu Cam, 1=Acik, 2=Yuksek Kontrast */
    int want_light = (mode == 1) ? 1 : 0;
    int want_contrast = (mode == 2) ? 1 : 0;
    int tmode = (mode == 1) ? 0 : (mode == 2 ? 2 : 1);
    if (arctian_settings && arctian_settings->set_int) {
        int cur_contrast = arctian_settings->get_int ? arctian_settings->get_int("contrast", 0) : adl_contrast();
        int cur_light = arctian_settings->get_int ? arctian_settings->get_int("light", 0) : adl_light();
        arctian_settings->set_int("theme_mode", tmode);
        if (cur_contrast != want_contrast) arctian_settings->set_int("contrast", want_contrast);
        if (cur_light != want_light) arctian_settings->set_int("light", want_light);
    }
    s_theme_refresh_mob_chrome();
    s_page(g_page);
    if (s_mob_mode) s_mob_dirty_theme = 1;
}

static void s_roundwin_cb(lv_event_t *e) { s_toggle_cb(e); }

static int s_fontscale(void) {
    int v = (arctian_settings && arctian_settings->get_int)
            ? arctian_settings->get_int("fontscale", 100) : 100;
    return v;
}

static void s_scale_slider_cb(lv_event_t *e) {
    static const int opts[3] = { 100, 125, 150 };
    int i = lv_slider_get_value(lv_event_get_target(e));
    if (i < 0) i = 0;
    if (i > 2) i = 2;
    if (g_scale_lbl) {
        char b[12];
        scpy(b, sizeof(b), "%");
        char nb[8];
        snum(nb, sizeof(nb), (unsigned)opts[i]);
        scat(b, sizeof(b), nb);
        lv_label_set_text(g_scale_lbl, b);
    }
    if (opts[i] == s_fontscale()) return;
    if (arctian_settings && arctian_settings->set_int) {
        arctian_settings->set_int("fontscale", opts[i]);
        arctian_settings->set_int("uiscale", opts[i]);
    }
}

static void s_density_cb(lv_event_t *e) {
    (void)e;
    static const int opts[3] = { 100, 125, 150 };
    int cur = s_fontscale();
    int idx = (cur == 150) ? 2 : (cur == 125 ? 1 : 0);
    idx = (idx + 1) % 3;
    if (arctian_settings && arctian_settings->set_int) {
        arctian_settings->set_int("fontscale", opts[idx]);
        arctian_settings->set_int("uiscale", opts[idx]);
    }
}

static void s_bright_cb(lv_event_t *e) {
    int v = lv_slider_get_value(lv_event_get_target(e));
    if (v < 30) v = 30;
    if (v > 100) v = 100;
    if (g_bright_lbl) {
        char b[12], nb[8];
        snum(nb, sizeof(nb), (unsigned)v);
        scpy(b, sizeof(b), "%");
        scat(b, sizeof(b), nb);
        lv_label_set_text(g_bright_lbl, b);
    }
    if (arctian_settings && arctian_settings->set_int) arctian_settings->set_int("bright", v);
    else if (s_asi && s_asi->power && s_asi->power->brightness_set) s_asi->power->brightness_set(v);
    qc_apply_overlays();
}

static void s_vol_cb(lv_event_t *e) {
    int v = lv_slider_get_value(lv_event_get_target(e));
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (g_vol_lbl) {
        char b[12], nb[8];
        snum(nb, sizeof(nb), (unsigned)v);
        scpy(b, sizeof(b), "%");
        scat(b, sizeof(b), nb);
        lv_label_set_text(g_vol_lbl, b);
    }
    if (arctian_settings && arctian_settings->set_int) arctian_settings->set_int("volume", v);
    if (s_asi && s_asi->audio && s_asi->audio->set_volume) s_asi->audio->set_volume(v);
}

static void s_toggle_cb(lv_event_t *e) {
    lv_obj_t *sw = lv_event_get_target(e);
    const char *key = (const char *)lv_event_get_user_data(e);
    int on = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    if (arctian_settings && arctian_settings->set_int) arctian_settings->set_int(key, on);
}

static void s_add_toggle_desc(lv_obj_t *card, const char *label, const char *sub,
                              const char *key, int def) {
    lv_obj_t *r = srow(card, (sub && sub[0]) || s_mob_mode ? LV_SIZE_CONTENT : 40);
    if ((sub && sub[0]) || s_mob_mode) lv_obj_set_style_pad_ver(r, s_u(s_mob_mode ? 6 : 4), 0);
    s_gtexts(r, label, sub);
    s_gswitch(r, key, def, s_toggle_cb);
}

static void s_motion_cb(lv_event_t *e) {
    lv_obj_t *sw = lv_event_get_target(e);
    int on = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    if (arctian_settings && arctian_settings->set_int)
        arctian_settings->set_int("motion", on ? 0 : 1);
}

static void s_add_motion_toggle(lv_obj_t *card, const char *label, const char *sub) {
    lv_obj_t *r = srow(card, (sub && sub[0]) || s_mob_mode ? LV_SIZE_CONTENT : 40);
    if ((sub && sub[0]) || s_mob_mode) lv_obj_set_style_pad_ver(r, s_u(s_mob_mode ? 6 : 4), 0);
    s_gtexts(r, label, sub);
    int checked = (arctian_settings && arctian_settings->get_int &&
                   arctian_settings->get_int("motion", 1) == 0) ? 1 : 0;
    s_mk_switch(r, checked, s_motion_cb, 0);
}

static void s_choice_text(char *out, int cap, const char *unit, int v) {
    int n = 0;
    if (v <= 0) {
        scpy(out, cap, "Kapalı");
        return;
    }
    if (v >= 10) out[n++] = (char)('0' + (v / 10) % 10);
    out[n++] = (char)('0' + v % 10);
    out[n++] = ' ';
    for (int i = 0; unit[i] && n < cap - 1; i++) out[n++] = unit[i];
    out[n] = 0;
}

static void s_idle_cycle_cb(lv_event_t *e) {
    lv_obj_t *b = lv_event_get_target(e);
    int v = (arctian_settings && arctian_settings->get_int)
            ? arctian_settings->get_int("idle_lock_min", 0) : 0;
    static const int opts[4] = {0, 5, 10, 30};
    int idx = 0;
    for (int i = 0; i < 4; i++) if (opts[i] == v) idx = i;
    idx = (idx + 1) % 4;
    if (arctian_settings && arctian_settings->set_int)
        arctian_settings->set_int("idle_lock_min", opts[idx]);
    char t[24];
    s_choice_text(t, sizeof(t), "dk", opts[idx]);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (l) lv_label_set_text(l, t);
}

static void s_ws_cycle_cb(lv_event_t *e) {
    lv_obj_t *b = lv_event_get_target(e);
    int v = (arctian_settings && arctian_settings->get_int)
            ? arctian_settings->get_int("ws_count", 3) : 3;
    v++;
    if (v > 4) v = 1;
    if (arctian_settings && arctian_settings->set_int)
        arctian_settings->set_int("ws_count", v);
    char t[24];
    s_choice_text(t, sizeof(t), "alan", v);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (l) lv_label_set_text(l, t);
}

static void s_kbd_cycle_cb(lv_event_t *e) {
    lv_obj_t *b = lv_event_get_target(e);
    int idx = (arctian_settings && arctian_settings->get_int)
              ? arctian_settings->get_int("kbdlayout", 0) : 0;
    idx = (idx + 1) % 3;
    static const char *names[3] = { "Türkçe Q", "Türkçe F", "İngilizce Q" };
    if (arctian_settings && arctian_settings->set_int)
        arctian_settings->set_int("kbdlayout", idx);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (l) lv_label_set_text(l, names[idx]);
}

static void s_kbd_select_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) idx = 0;
    if (arctian_settings && arctian_settings->set_int)
        arctian_settings->set_int("kbdlayout", idx);
    s_page(g_page);
}

static const char *const s_timeout_labels[5] = {
    "30 sn", "1 dk", "2 dk", "5 dk", "Asla"
};
static const char *const s_timeout_vals[5] = {
    "30", "60", "120", "300", "0"
};

static void s_screen_timeout_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= 5) idx = 1;
    kv_set("screen_timeout", s_timeout_vals[idx]);

    lv_obj_t *btn = lv_event_get_target(e);
    lv_obj_t *seg = btn ? lv_obj_get_parent(btn) : 0;
    if (!seg) return;
    uint32_t cnt = lv_obj_get_child_count(seg);
    for (uint32_t i = 0; i < cnt; i++) {
        lv_obj_t *child = lv_obj_get_child(seg, (int32_t)i);
        int active = ((int)i == idx);
        lv_obj_set_style_bg_color(child, lv_color_hex(active ? s_col_acc() : 0x000000), 0);
        lv_obj_set_style_bg_opa(child, active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_t *lbl = lv_obj_get_child(child, 0);
        if (lbl) lv_obj_set_style_text_color(lbl, lv_color_hex(active ? 0xFFFFFF : ADL_TEXT_DIM), 0);
    }
}

static void s_lockscreen_toggle_cb(lv_event_t *e) {
    lv_obj_t *sw = lv_event_get_target(e);
    int on = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    kv_set("mobile_lockscreen", on ? "1" : "0");
}

typedef struct { int mins; const char *label; } tz_opt_t;
static const tz_opt_t s_tz_opts[6] = {
    {  180, "UTC+3 (İstanbul)" },
    {    0, "UTC+0 (UTC)" },
    {   60, "UTC+1 (CET)" },
    {  120, "UTC+2 (EET)" },
    { -300, "UTC-5 (EST)" },
    {  540, "UTC+9 (JST)" },
};

static const char *s_tz_label(int mins) {
    for (int i = 0; i < 6; i++) if (s_tz_opts[i].mins == mins) return s_tz_opts[i].label;
    return "UTC+3 (İstanbul)";
}

static void s_tz_cycle_cb(lv_event_t *e) {
    lv_obj_t *b = lv_event_get_target(e);
    int cur = (arctian_settings && arctian_settings->get_int)
              ? arctian_settings->get_int("tz_minutes", 180) : 180;
    int idx = 0;
    for (int i = 0; i < 6; i++) if (s_tz_opts[i].mins == cur) idx = i;
    idx = (idx + 1) % 6;
    int nm = s_tz_opts[idx].mins;
    if (arctian_settings && arctian_settings->set_int)
        arctian_settings->set_int("tz_minutes", nm);
    if (s_asi && s_asi->time && s_asi->time->set_tz_offset)
        s_asi->time->set_tz_offset(nm);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (l) lv_label_set_text(l, s_tz_opts[idx].label);
}

static void s_add_choice(lv_obj_t *card, const char *label, const char *sub,
                         const char *cur, lv_event_cb_t cb, int w) {
    lv_obj_t *r = srow(card, (sub && sub[0]) || s_mob_mode ? LV_SIZE_CONTENT : 40);
    if ((sub && sub[0]) || s_mob_mode) lv_obj_set_style_pad_ver(r, s_u(s_mob_mode ? 6 : 4), 0);
    s_mob_stack(r);
    s_gtexts(r, label, sub);
    lv_obj_t *b = lv_button_create(r);
    int bw = s_mob_mode ? LV_PCT(100) : (w > 0 ? w : 114);
    int bh = s_mob_mode ? s_mdp(38) : 34;
    lv_obj_set_size(b, bw, bh);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(s_col_btn_sec()), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(b, s_opa_card_brd(), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, s_u(12), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *bl = lv_label_create(b);
    lv_label_set_text(bl, cur);
    lv_obj_set_style_text_color(bl, lv_color_hex(ADL_TEXT), 0);
    if (f12) lv_obj_set_style_text_font(bl, f12, 0);
    lv_obj_center(bl);
}

static void s_accent_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (arctian_settings && arctian_settings->accent_set) arctian_settings->accent_set(i);
    s_theme_refresh_mob_chrome();
    s_nav_active();
    s_page(g_page);
    if (s_mob_mode) s_mob_dirty_theme = 1;
}

static void s_wall_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_asi || !s_asi->fs || !arctian_store || !arctian_store->set_wallpaper) return;
    const char *nm = s_asi->fs->name(idx);
    if (nm) arctian_store->set_wallpaper(nm);
    s_page(0);
}

static void s_wall_reset_cb(lv_event_t *e) {
    (void)e;
    if (arctian_store && arctian_store->set_wallpaper) arctian_store->set_wallpaper("");
    s_page(0);
}

static void s_res_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (arctian_settings && arctian_settings->resolution_set)
        arctian_settings->resolution_set(i);
}

static void s_open_cb(lv_event_t *e) {
    const char *q = (const char *)lv_event_get_user_data(e);
    arctian_shell_launch(q);
}

static void s_inst_open_cb(lv_event_t *e) {
    const char *id = (const char *)lv_event_get_user_data(e);
    if (arctian_store && arctian_store->launch) arctian_store->launch(id);
}

static void s_inst_del_cb(lv_event_t *e) {
    const char *id = (const char *)lv_event_get_user_data(e);
    if (arctian_store && arctian_store->uninstall) arctian_store->uninstall(id);
    s_page(g_page);
}

static void s_dhcp_work(void *u) {
    (void)u;
    if (s_asi && s_asi->net && s_asi->net->autoconfig) s_asi->net->autoconfig();
}

static void s_dhcp_done(int status, void *user) {
    (void)status; (void)user;
    if (!g_win || !g_content) return;
    if (g_page == 1 && !s_search_q[0]) s_page(1);
}

static void s_dhcp_cb(lv_event_t *e) {
    (void)e;
    if (s_asi && s_asi->net && s_asi->net->submit &&
        !(s_asi->net->busy && s_asi->net->busy()) &&
        s_asi->net->submit(s_dhcp_work, s_dhcp_done, 0) == 0)
        return;
    if (s_asi && s_asi->net && s_asi->net->autoconfig) s_asi->net->autoconfig();
    if (g_page == 1) s_page(1);
}

static void s_netpanel_cb(lv_event_t *e) { (void)e; arctian_shell_network_panel(); }

/* ---- Guncelleme ---- */
static void s_upd_refresh(void) {
    const update_status_t *st = update_status();
    if (g_upd_msg) lv_label_set_text(g_upd_msg, st->message);
    if (g_upd_bar) {
        if (st->state == UPDATE_DOWNLOADING) {
            lv_obj_remove_flag(g_upd_bar, LV_OBJ_FLAG_HIDDEN);
            lv_bar_set_value(g_upd_bar, st->progress, LV_ANIM_OFF);
        } else {
            lv_obj_add_flag(g_upd_bar, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void s_upd_plan_refresh(void);

static void s_upd_timer_cb(lv_timer_t *t) {
    (void)t;
    s_upd_refresh();
    const update_status_t *st = update_status();
    if (st->state != UPDATE_CHECKING && st->state != UPDATE_DOWNLOADING) {
        if (g_upd_timer) { lv_timer_delete(g_upd_timer); g_upd_timer = 0; }
        s_upd_plan_refresh();
    }
}

static void s_upd_work(void *u) {
    if ((intptr_t)u) update_apply();
    else update_check();
}

static void s_upd_done(int status, void *user) { (void)status; (void)user; }

static void s_upd_start(int apply) {
    if (!s_asi || !s_asi->net || !s_asi->net->submit) {
        if (apply) update_apply(); else update_check();
        s_upd_refresh();
        return;
    }
    if (s_asi->net->busy && s_asi->net->busy()) {
        if (g_upd_msg) lv_label_set_text(g_upd_msg, "Ağ meşgul, sonra deneyin");
        return;
    }
    if (apply && !update_has_update()) {
        if (g_upd_msg) lv_label_set_text(g_upd_msg, "Önce 'Kontrol Et'");
        return;
    }
    if (s_asi->net->submit(s_upd_work, s_upd_done, (void *)(intptr_t)apply) != 0) {
        if (g_upd_msg) lv_label_set_text(g_upd_msg, "İşlem başlatılamadı");
        return;
    }
    if (g_upd_msg) lv_label_set_text(g_upd_msg, apply ? "Güncelleme başladı..." : "Kontrol ediliyor...");
    if (g_upd_timer) { lv_timer_delete(g_upd_timer); g_upd_timer = 0; }
    g_upd_timer = lv_timer_create(s_upd_timer_cb, 250, 0);
}

static void s_upd_check_cb(lv_event_t *e) { (void)e; s_upd_start(0); }

/* ---- Guvenlik duvari ---- */
static void sfw_read(lv_obj_t *ta, char *out, int cap) {
    out[0] = 0;
    if (!ta) return;
    const char *t = lv_textarea_get_text(ta);
    if (!t) return;
    int i = 0;
    for (; t[i] && i < cap - 1; i++) out[i] = t[i];
    out[i] = 0;
}

static int sfw_num(const char *s, int *out) {
    if (!s || !*s) { *out = 0; return 0; }
    int v = 0, any = 0;
    while (*s >= '0' && *s <= '9') {
        if (v < 1000000) v = v * 10 + (*s - '0');
        if (v > 65535) v = 65536;
        s++; any = 1;
    }
    *out = v;
    return any;
}

static void s_fw_toggle_cb(lv_event_t *e) {
    lv_obj_t *sw = lv_event_get_target(e);
    int on = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    if (s_asi && s_asi->firewall && s_asi->firewall->set_enabled)
        s_asi->firewall->set_enabled(on);
    scpy(s_fw_msg, sizeof(s_fw_msg), on ? "Güvenlik duvarı açık." : "Güvenlik duvarı kapalı.");
    s_page(3);
}

static int sfw_parse_cidr(const char *s, uint8_t ip[4], uint8_t mask[4]) {
    for (int i = 0; i < 4; i++) { ip[i] = 0; mask[i] = 0; }
    if (!s || !*s) return 1; /* bos = hepsi */
    int p = 0;
    for (int oc = 0; oc < 4; oc++) {
        if (s[p] < '0' || s[p] > '9') return 0;
        int v = 0;
        while (s[p] >= '0' && s[p] <= '9') {
            v = v * 10 + (s[p] - '0');
            if (v > 255) return 0;
            p++;
        }
        ip[oc] = (uint8_t)v;
        if (oc < 3) {
            if (s[p] != '.') return 0;
            p++;
        }
    }
    int prefix = 32;
    if (s[p] == '/') {
        p++;
        if (s[p] < '0' || s[p] > '9') return 0;
        prefix = 0;
        while (s[p] >= '0' && s[p] <= '9') {
            prefix = prefix * 10 + (s[p] - '0');
            if (prefix > 32) return 0;
            p++;
        }
    }
    if (s[p] != 0) return 0;
    uint32_t m = (prefix == 0) ? 0u : (0xFFFFFFFFu << (32 - prefix));
    mask[0] = (uint8_t)((m >> 24) & 0xFFu);
    mask[1] = (uint8_t)((m >> 16) & 0xFFu);
    mask[2] = (uint8_t)((m >> 8) & 0xFFu);
    mask[3] = (uint8_t)(m & 0xFFu);
    return 1;
}

static int sfw_mask_prefix(const uint8_t mask[4]) {
    uint32_t m = ((uint32_t)mask[0] << 24) | ((uint32_t)mask[1] << 16) |
                 ((uint32_t)mask[2] << 8) | (uint32_t)mask[3];
    int p = 0;
    for (int b = 31; b >= 0; b--) {
        if (m & (1u << b)) p++;
        else break;
    }
    return p;
}

static void s_fw_add_cb(lv_event_t *e) {
    (void)e;
    s_fw_msg[0] = 0;
    asi_firewall_t *fw = s_asi ? s_asi->firewall : 0;
    if (!fw || !fw->add) { scpy(s_fw_msg, sizeof(s_fw_msg), "Güvenlik duvarı servisi yok"); s_page(3); return; }

    asi_fw_rule_t r;
    for (unsigned i = 0; i < sizeof(r); i++) ((uint8_t *)&r)[i] = 0;
    sfw_read(g_fw_name, r.name, ASI_FW_NAME_MAX);
    if (!r.name[0]) scpy(r.name, ASI_FW_NAME_MAX, "kural");
    r.enabled = 1;
    r.dir = (uint8_t)(lv_dropdown_get_selected(g_fw_dir) + 1);
    int pi = lv_dropdown_get_selected(g_fw_proto);
    r.proto = (pi == 0) ? ASI_FW_PROTO_ANY : (pi == 1 ? ASI_FW_PROTO_TCP : ASI_FW_PROTO_UDP);
    r.action = (lv_dropdown_get_selected(g_fw_action) == 0) ? ASI_FW_DENY : ASI_FW_ALLOW;

    char ipstr[24];
    sfw_read(g_fw_ip, ipstr, sizeof(ipstr));
    if (!sfw_parse_cidr(ipstr, r.ip, r.mask)) {
        scpy(s_fw_msg, sizeof(s_fw_msg), "Geçersiz IP/CIDR (ör. 10.0.2.0/24)");
        s_page(3);
        return;
    }

    char pt[24];
    sfw_read(g_fw_port, pt, sizeof(pt));
    int lo = 0, hi = 0, dash = -1;
    for (int i = 0; pt[i]; i++) if (pt[i] == '-') { dash = i; break; }
    if (dash >= 0) {
        pt[dash] = 0;
        sfw_num(pt, &lo);
        sfw_num(pt + dash + 1, &hi);
    } else {
        sfw_num(pt, &lo);
        hi = lo;
    }
    if (lo < 0) lo = 0;
    if (lo > 65535) lo = 65535;
    if (hi < 0) hi = 0;
    if (hi > 65535) hi = 65535;
    r.port_lo = (uint16_t)lo;
    r.port_hi = (uint16_t)hi;

    int rc = fw->add(&r);
    scpy(s_fw_msg, sizeof(s_fw_msg), rc < 0 ? "Kural eklenemedi (liste dolu?)" : "Kural eklendi.");
    s_page(3);
}

static void s_fw_rule_toggle_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    asi_firewall_t *fw = s_asi ? s_asi->firewall : 0;
    if (!fw || !fw->count || !fw->rule || !fw->clear || !fw->add) return;
    int n = fw->count();
    if (idx < 0 || idx >= n || n > ASI_FW_MAX_RULES) return;
    asi_fw_rule_t rules[ASI_FW_MAX_RULES];
    int got = 0;
    for (int i = 0; i < n; i++) {
        if (fw->rule(i, &rules[got]) == 0) got++;
    }
    if (idx >= got) return;
    rules[idx].enabled = rules[idx].enabled ? 0 : 1;
    fw->clear();
    for (int i = 0; i < got; i++) fw->add(&rules[i]);
    scpy(s_fw_msg, sizeof(s_fw_msg), rules[idx].enabled ? "Kural etkinleştirildi." : "Kural devre dışı bırakıldı.");
    s_page(3);
}

static void s_fw_del_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_asi && s_asi->firewall && s_asi->firewall->remove) s_asi->firewall->remove(idx);
    scpy(s_fw_msg, sizeof(s_fw_msg), "Kural kaldırıldı.");
    s_page(3);
}

static void s_page_firewall(lv_obj_t *c) {
    asi_firewall_t *fw = s_asi ? s_asi->firewall : 0;
    if (!fw) { sdesc(c, "Güvenlik duvarı servisi yok."); return; }

    lv_obj_t *tr = srow(c, s_mob_mode ? LV_SIZE_CONTENT : 40);
    s_gtexts(tr, "Güvenlik Duvarı Etkin", "Gelen ve giden ağ bağlantılarını kural tablosuyla denetle");
    int fw_on = (fw->enabled && fw->enabled()) ? 1 : 0;
    s_mk_switch(tr, fw_on, s_fw_toggle_cb, 0);

    int n = fw->count ? fw->count() : 0;
    if (n <= 0) {
        sdesc(c, "Henüz kural yok. Kural eşleşmezse trafik izinlidir.");
    } else {
        for (int i = 0; i < n; i++) {
            asi_fw_rule_t r;
            if (!fw->rule || fw->rule(i, &r) != 0) continue;
            lv_obj_t *row = srow_start(c, 36);
            if (s_mob_mode) lv_obj_set_style_pad_ver(row, s_mdp(4), 0);
            char txt[160];
            scpy(txt, sizeof(txt), r.name[0] ? r.name : "kural");
            scat(txt, sizeof(txt), "  ");
            scat(txt, sizeof(txt), r.dir == ASI_FW_DIR_IN ? "gelen" :
                                     r.dir == ASI_FW_DIR_OUT ? "giden" : "gelen/giden");
            scat(txt, sizeof(txt), " ");
            scat(txt, sizeof(txt), r.proto == ASI_FW_PROTO_TCP ? "TCP" :
                                     r.proto == ASI_FW_PROTO_UDP ? "UDP" : "hepsi");
            if (r.ip[0] || r.ip[1] || r.ip[2] || r.ip[3] ||
                r.mask[0] || r.mask[1] || r.mask[2] || r.mask[3]) {
                char ipb[20], nb[8];
                sip(ipb, sizeof(ipb), r.ip);
                scat(txt, sizeof(txt), " ");
                scat(txt, sizeof(txt), ipb);
                int pfx = sfw_mask_prefix(r.mask);
                if (pfx < 32) {
                    snum(nb, sizeof(nb), (unsigned)pfx);
                    scat(txt, sizeof(txt), "/");
                    scat(txt, sizeof(txt), nb);
                }
            }
            scat(txt, sizeof(txt), " ");
            if (r.port_lo || r.port_hi) {
                char a[8];
                snum(a, sizeof(a), r.port_lo);
                scat(txt, sizeof(txt), ":");
                scat(txt, sizeof(txt), a);
                if (r.port_hi && r.port_hi != r.port_lo) {
                    char b[8];
                    snum(b, sizeof(b), r.port_hi);
                    scat(txt, sizeof(txt), "-");
                    scat(txt, sizeof(txt), b);
                }
            } else {
                scat(txt, sizeof(txt), ":*");
            }
            scat(txt, sizeof(txt), r.action == ASI_FW_ALLOW ? "  izin" : "  engel");
            {
                char hb[16];
                snum(hb, sizeof(hb), r.hits);
                scat(txt, sizeof(txt), "  (");
                scat(txt, sizeof(txt), hb);
                scat(txt, sizeof(txt), " eşleşme)");
            }
            if (!r.enabled) scat(txt, sizeof(txt), "  [Pasif]");
            lv_obj_t *l = lv_label_create(row);
            lv_label_set_text(l, txt);
            if (s_mob_mode) {
                lv_obj_set_width(l, LV_PCT(100));
                lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
            } else {
                lv_obj_set_flex_grow(l, 1);
                lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
            }
            lv_obj_set_style_text_color(l, lv_color_hex(r.enabled ? ADL_TEXT : ADL_TEXT_DIM), 0);
            if (f12) lv_obj_set_style_text_font(l, f12, 0);
            lv_obj_t *bt = sbutton(row, r.enabled ? "Kapat" : "Aç",
                                   s_col_btn_sec(), r.enabled ? ADL_TEXT : s_col_acc(), 66, 30);
            lv_obj_add_event_cb(bt, s_fw_rule_toggle_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_obj_t *bd = sbutton(row, "Kaldır", s_col_btn_sec(), ADL_DANGER, 76, 30);
            lv_obj_add_event_cb(bd, s_fw_del_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }
    }

    stitle(c, "Yeni Kural");
    lv_obj_t *f1 = srow_start(c, 44);
    g_fw_name = lv_textarea_create(f1);
    lv_obj_set_size(g_fw_name, s_mob_mode ? LV_PCT(100) : 130, s_mob_mode ? s_mdp(40) : 38);
    lv_textarea_set_one_line(g_fw_name, true);
    lv_textarea_set_max_length(g_fw_name, ASI_FW_NAME_MAX - 1);
    lv_textarea_set_placeholder_text(g_fw_name, "Ad");
    s_style_input(g_fw_name);

    g_fw_dir = lv_dropdown_create(f1);
    lv_dropdown_set_options(g_fw_dir, "Gelen\nGiden\nHer ikisi");
    lv_obj_set_width(g_fw_dir, s_mob_mode ? s_mdp(105) : 115);

    g_fw_proto = lv_dropdown_create(f1);
    lv_dropdown_set_options(g_fw_proto, "Hepsi\nTCP\nUDP");
    lv_obj_set_width(g_fw_proto, s_mob_mode ? s_mdp(92) : 95);

    g_fw_action = lv_dropdown_create(f1);
    lv_dropdown_set_options(g_fw_action, "Engelle\nİzin ver");
    lv_obj_set_width(g_fw_action, s_mob_mode ? s_mdp(102) : 105);

    g_fw_port = lv_textarea_create(f1);
    lv_obj_set_size(g_fw_port, s_mob_mode ? LV_PCT(100) : 110, s_mob_mode ? s_mdp(40) : 38);
    lv_textarea_set_one_line(g_fw_port, true);
    lv_textarea_set_max_length(g_fw_port, 12);
    lv_textarea_set_placeholder_text(g_fw_port, "Port (80)");
    s_style_input(g_fw_port);

    lv_obj_t *f2 = srow_start(c, 44);
    g_fw_ip = lv_textarea_create(f2);
    lv_obj_set_size(g_fw_ip, s_mob_mode ? LV_PCT(100) : 220, s_mob_mode ? s_mdp(40) : 38);
    lv_textarea_set_one_line(g_fw_ip, true);
    lv_textarea_set_max_length(g_fw_ip, 20);
    lv_textarea_set_placeholder_text(g_fw_ip, "IP/CIDR (ör. 10.0.2.0/24)");
    s_style_input(g_fw_ip);

    lv_obj_t *addb = sbutton(f2, "Kural Ekle", s_col_acc(), 0xFFFFFF, s_mob_mode ? -100 : 140, 38);
    lv_obj_add_event_cb(addb, s_fw_add_cb, LV_EVENT_CLICKED, 0);
    if (s_fw_msg[0]) sdesc(c, s_fw_msg);
}

static void s_crypt_focus(void) {
    if (!g_crypt_ta) return;
    if (!g_crypt_group) g_crypt_group = lv_group_create();
    lv_group_remove_all_objs(g_crypt_group);
    lv_group_add_obj(g_crypt_group, g_crypt_ta);
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, g_crypt_group);
    lv_group_focus_obj(g_crypt_ta);
}

static void read_crypt_pw(char *out, int cap) {
    out[0] = 0;
    if (!g_crypt_ta) return;
    const char *t = lv_textarea_get_text(g_crypt_ta);
    if (!t) return;
    int i = 0;
    for (; t[i] && i < cap - 1; i++) out[i] = t[i];
    out[i] = 0;
}

static void s_crypt_setup_cb(lv_event_t *e) {
    (void)e;
    char p[40];
    read_crypt_pw(p, sizeof(p));
    s_crypt_msg[0] = 0;
    if (!s_asi || !s_asi->crypt || !s_asi->crypt->setup) { scpy(s_crypt_msg, sizeof(s_crypt_msg), "Şifreleme servisi yok"); s_page(3); return; }
    int r = s_asi->crypt->setup(p);
    if (r == 0) scpy(s_crypt_msg, sizeof(s_crypt_msg), "Disk şifrelendi. Yeniden başlatınca parola sorulur.");
    else if (r == -2) scpy(s_crypt_msg, sizeof(s_crypt_msg), "Parola en az 4 karakter olmalı.");
    else scpy(s_crypt_msg, sizeof(s_crypt_msg), "Şifreleme başlatılamadı.");
    s_page(3);
}

static void s_crypt_disable_cb(lv_event_t *e) {
    (void)e;
    char p[40];
    read_crypt_pw(p, sizeof(p));
    s_crypt_msg[0] = 0;
    if (!s_asi || !s_asi->crypt || !s_asi->crypt->disable) { scpy(s_crypt_msg, sizeof(s_crypt_msg), "Şifreleme servisi yok"); s_page(3); return; }
    int r = s_asi->crypt->disable(p);
    if (r == 0) scpy(s_crypt_msg, sizeof(s_crypt_msg), "Şifreleme kaldırıldı.");
    else if (r == -4) scpy(s_crypt_msg, sizeof(s_crypt_msg), "Parola hatalı.");
    else scpy(s_crypt_msg, sizeof(s_crypt_msg), "İşlem başarısız.");
    s_page(3);
}

static void s_reboot_cb(lv_event_t *e) { (void)e; if (s_asi && s_asi->system && s_asi->system->reboot) s_asi->system->reboot(); }
static void s_shutdown_cb(lv_event_t *e) { (void)e; if (s_asi && s_asi->system && s_asi->system->shutdown) s_asi->system->shutdown(); }
static void s_power_cb(lv_event_t *e) { (void)e; arctian_shell_power_dialog(); }

static void s_fastboot_cb(lv_event_t *e) {
    (void)e;
    void (* volatile fn)(void) = mt_reboot_bootloader;
    if (fn) fn();
}

static void s_reset_modal_del_cb(lv_event_t *e) {
    (void)e;
    g_reset_modal = 0;
}

static void s_reset_modal_close(void) {
    if (g_reset_modal && lv_obj_is_valid(g_reset_modal)) {
        lv_obj_t *m = g_reset_modal;
        g_reset_modal = 0;
        lv_obj_delete(m);
    } else {
        g_reset_modal = 0;
    }
}

static void s_reset_cancel_cb(lv_event_t *e) {
    (void)e;
    s_reset_modal_close();
}

static void s_reset_confirm_cb(lv_event_t *e) {
    (void)e;
    s_reset_modal_close();
    void (* volatile fn)(void) = mt_factory_reset;
    if (fn) fn();
}

static void s_factory_reset_open_cb(lv_event_t *e) {
    (void)e;
    s_reset_modal_close();

    lv_obj_t *top = lv_layer_top();
    if (!top) top = lv_screen_active();
    if (!top) return;

    int sw = 0, sh = 0;
    if (s_asi && s_asi->gfx) {
        if (s_asi->gfx->width)  sw = s_asi->gfx->width();
        if (s_asi->gfx->height) sh = s_asi->gfx->height();
    }
    if (sw <= 0) sw = (int)lv_obj_get_width(top);
    if (sh <= 0) sh = (int)lv_obj_get_height(top);
    if (sw <= 0) sw = 480;
    if (sh <= 0) sh = 800;

    g_reset_modal = lv_obj_create(top);
    lv_obj_remove_style_all(g_reset_modal);
    lv_obj_set_size(g_reset_modal, sw, sh);
    lv_obj_set_pos(g_reset_modal, 0, 0);
    lv_obj_set_style_bg_color(g_reset_modal, lv_color_hex(0x040710u), 0);
    lv_obj_set_style_bg_opa(g_reset_modal, 168, 0);
    lv_obj_set_scrollable(g_reset_modal, false);
    lv_obj_set_clickable(g_reset_modal, true);
    lv_obj_add_event_cb(g_reset_modal, s_reset_modal_del_cb, LV_EVENT_DELETE, 0);

    int cw = s_mob_mode ? s_clamp(sw - s_mdp(36), 268, 400) : 380;
    lv_obj_t *card = lv_obj_create(g_reset_modal);
    lv_obj_remove_style_all(card);
    lv_obj_set_width(card, cw);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(card, s_u(22), 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(card, adl_contrast() ? 255 : 240, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(card, s_opa_card_brd(), 0);
    lv_obj_set_style_shadow_width(card, s_u(22), 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(0x000000u), 0);
    lv_obj_set_style_shadow_opa(card, 90, 0);
    lv_obj_set_style_pad_all(card, s_u(20), 0);
    lv_obj_set_style_pad_row(card, s_u(12), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(card, false);
    lv_obj_center(card);

    lv_obj_t *ttl = lv_label_create(card);
    lv_label_set_text(ttl, "Fabrika Ayarlarına Döndür");
    lv_obj_set_style_text_color(ttl, lv_color_hex(ADL_TEXT), 0);
    if (f16) lv_obj_set_style_text_font(ttl, f16, 0);

    lv_obj_t *msg = lv_label_create(card);
    lv_label_set_text(msg,
        "Tüm kişisel veriler, ayarlar ve güvenilen bilgisayarlar silinip cihaz yeniden başlatılacak. Emin misiniz?");
    lv_obj_set_width(msg, LV_PCT(100));
    lv_label_set_long_mode(msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(msg, lv_color_hex(ADL_TEXT_DIM), 0);
    if (f13) lv_obj_set_style_text_font(msg, f13, 0);

    lv_obj_t *brow = lv_obj_create(card);
    lv_obj_remove_style_all(brow);
    lv_obj_set_width(brow, LV_PCT(100));
    lv_obj_set_height(brow, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(brow, s_u(4), 0);
    lv_obj_set_style_pad_column(brow, s_u(10), 0);
    lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(brow, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *b_cancel = sbutton(brow, "İptal", s_col_btn_sec(), ADL_TEXT, -48, 40);
    lv_obj_set_flex_grow(b_cancel, 1);
    lv_obj_add_event_cb(b_cancel, s_reset_cancel_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *b_ok = sbutton(brow, "Sıfırla", 0xFF5F57u, 0xFFFFFFu, -48, 40);
    lv_obj_set_flex_grow(b_ok, 1);
    lv_obj_add_event_cb(b_ok, s_reset_confirm_cb, LV_EVENT_CLICKED, 0);

    lv_obj_move_foreground(g_reset_modal);
}

static lv_obj_t *s_mk_slider(lv_obj_t *parent, int minv, int maxv, int val, lv_event_cb_t cb) {
    lv_obj_t *wrap = lv_obj_create(parent);
    lv_obj_remove_style_all(wrap);
    if (s_mob_mode) {
        lv_obj_set_flex_grow(wrap, 1);
        lv_obj_set_height(wrap, LV_SIZE_CONTENT);
    } else {
        lv_obj_set_size(wrap, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    }
    lv_obj_set_style_pad_hor(wrap, s_u(8), 0);
    lv_obj_set_style_pad_ver(wrap, s_u(6), 0);
    lv_obj_remove_flag(wrap, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(wrap, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    lv_obj_t *sl = lv_slider_create(wrap);
    lv_obj_set_size(sl, s_mob_mode ? LV_PCT(100) : dk_s(164), s_u(12));
    lv_slider_set_range(sl, minv, maxv);
    lv_slider_set_value(sl, val, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sl, lv_color_hex(s_dark_glass() ? 0x2C354A : 0xCBD5E1), LV_PART_MAIN);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(s_col_acc()), LV_PART_INDICATOR);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
    lv_obj_set_style_border_width(sl, s_dark_glass() ? 0 : 1, LV_PART_KNOB);
    lv_obj_set_style_border_color(sl, lv_color_hex(ADL_BORDER), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 3, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(sl, 0, LV_PART_KNOB);
    lv_obj_add_flag(sl, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_add_event_cb(sl, cb, LV_EVENT_VALUE_CHANGED, 0);
    return sl;
}

static lv_obj_t *s_mk_pill_lbl(lv_obj_t *parent, const char *txt) {
    lv_obj_t *pill = lv_obj_create(parent);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, s_u(54), s_u(28));
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(s_col_inp()), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(pill, s_opa_card_brd(), 0);
    lv_obj_remove_flag(pill, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = lv_label_create(pill);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT), 0);
    if (f12) lv_obj_set_style_text_font(l, f12, 0);
    lv_obj_center(l);
    return l;
}

static void s_wall_palette(const char *nm, uint32_t *c1, uint32_t *c2, uint32_t *acc) {
    static const uint32_t pal[6][3] = {
        { 0x0F2027u, 0x2C5364u, 0x38BDF8u },
        { 0x1E1B4Bu, 0x4C1D95u, 0xA78BFAu },
        { 0x1B1F3Bu, 0x6D28D9u, 0xF472B6u },
        { 0x0F2922u, 0x134E4Au, 0x34D399u },
        { 0x2A1810u, 0x7C2D12u, 0xFB923Cu },
        { 0x111827u, 0x1E3A8Au, 0x60A5FAu },
    };
    unsigned h = 0;
    for (int i = 0; nm && nm[i]; i++) h = h * 33u + (unsigned char)nm[i];
    unsigned idx = h % 6u;
    *c1 = pal[idx][0];
    *c2 = pal[idx][1];
    *acc = pal[idx][2];
}

static void s_wall_card(lv_obj_t *grid, const char *title, const char *sub,
                        uint32_t bg1, uint32_t bg2, uint32_t acc,
                        int active, lv_event_cb_t cb, void *ud) {
    lv_obj_t *card = lv_obj_create(grid);
    lv_obj_remove_style_all(card);
    lv_obj_set_width(card, s_mob_mode ? LV_PCT(47) : dk_s(156));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(card, s_u(20), 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(active ? s_col_nav_on() : s_col_inp()), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, active ? 2 : 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(active ? s_col_acc() : s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(card, active ? LV_OPA_COVER : s_opa_card_brd(), 0);
    lv_obj_set_style_pad_all(card, s_u(10), 0);
    lv_obj_set_style_pad_row(card, s_u(6), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(card, cb, LV_EVENT_CLICKED, ud);

    lv_obj_t *pv = lv_obj_create(card);
    lv_obj_remove_style_all(pv);
    lv_obj_set_size(pv, LV_PCT(100), s_u(66));
    lv_obj_set_style_radius(pv, s_u(12), 0);
    lv_obj_set_style_bg_color(pv, lv_color_hex(bg1), 0);
    lv_obj_set_style_bg_grad_color(pv, lv_color_hex(bg2), 0);
    lv_obj_set_style_bg_grad_dir(pv, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(pv, LV_OPA_COVER, 0);
    lv_obj_remove_flag(pv, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(pv, LV_OBJ_FLAG_CLICKABLE);

    if (s_mob_mode) {
        /* Mobil kilit / ana ekran silueti */
        lv_obj_t *clk = lv_obj_create(pv);
        lv_obj_remove_style_all(clk);
        lv_obj_set_size(clk, s_u(28), s_u(8));
        lv_obj_align(clk, LV_ALIGN_TOP_MID, 0, s_u(10));
        lv_obj_set_style_radius(clk, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(clk, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(clk, 165, 0);
        lv_obj_set_clickable(clk, false);

        lv_obj_t *orb = lv_obj_create(pv);
        lv_obj_remove_style_all(orb);
        lv_obj_set_size(orb, s_u(26), s_u(26));
        lv_obj_align(orb, LV_ALIGN_CENTER, 0, s_u(2));
        lv_obj_set_style_radius(orb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(orb, lv_color_hex(acc), 0);
        lv_obj_set_style_bg_opa(orb, 110, 0);
        lv_obj_set_clickable(orb, false);

        lv_obj_t *gest = lv_obj_create(pv);
        lv_obj_remove_style_all(gest);
        lv_obj_set_size(gest, s_u(34), s_u(4));
        lv_obj_align(gest, LV_ALIGN_BOTTOM_MID, 0, -s_u(6));
        lv_obj_set_style_radius(gest, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(gest, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(gest, 150, 0);
        lv_obj_set_clickable(gest, false);
    } else {
        /* Mini masaustu ufuk ve dock silueti */
        lv_obj_t *orb = lv_obj_create(pv);
        lv_obj_remove_style_all(orb);
        lv_obj_set_size(orb, dk_s(36), dk_s(36));
        lv_obj_align(orb, LV_ALIGN_TOP_LEFT, dk_s(10), dk_s(8));
        lv_obj_set_style_radius(orb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(orb, lv_color_hex(acc), 0);
        lv_obj_set_style_bg_opa(orb, 90, 0);
        lv_obj_remove_flag(orb, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *winm = lv_obj_create(pv);
        lv_obj_remove_style_all(winm);
        lv_obj_set_size(winm, dk_s(68), dk_s(34));
        lv_obj_align(winm, LV_ALIGN_CENTER, 0, -dk_s(2));
        lv_obj_set_style_radius(winm, dk_s(5), 0);
        lv_obj_set_style_bg_color(winm, lv_color_hex(0x0F172A), 0);
        lv_obj_set_style_bg_opa(winm, 165, 0);
        lv_obj_set_style_border_width(winm, 1, 0);
        lv_obj_set_style_border_color(winm, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_border_opa(winm, 45, 0);
        lv_obj_remove_flag(winm, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *dock = lv_obj_create(pv);
        lv_obj_remove_style_all(dock);
        lv_obj_set_size(dock, dk_s(48), dk_s(6));
        lv_obj_align(dock, LV_ALIGN_BOTTOM_MID, 0, -dk_s(5));
        lv_obj_set_style_radius(dock, dk_s(3), 0);
        lv_obj_set_style_bg_color(dock, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(dock, 140, 0);
        lv_obj_remove_flag(dock, LV_OBJ_FLAG_CLICKABLE);
    }

    if (active) {
        lv_obj_t *chk = lv_obj_create(pv);
        lv_obj_remove_style_all(chk);
        lv_obj_set_size(chk, dk_s(20), dk_s(20));
        lv_obj_align(chk, LV_ALIGN_TOP_RIGHT, -dk_s(6), dk_s(6));
        lv_obj_set_style_radius(chk, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(chk, lv_color_hex(s_col_acc()), 0);
        lv_obj_set_style_bg_opa(chk, LV_OPA_COVER, 0);
        lv_obj_remove_flag(chk, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(chk, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *ic = s_svg_icon(chk, s_check_svg, 12);
        if (ic) lv_obj_center(ic);
    }

    lv_obj_t *tl = lv_label_create(card);
    lv_label_set_text(tl, title);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(tl, LV_PCT(100));
    lv_obj_set_style_text_color(tl, lv_color_hex(active ? ADL_TEXT : ADL_TEXT), 0);
    if (f13) lv_obj_set_style_text_font(tl, f13, 0);

    lv_obj_t *sl = lv_label_create(card);
    lv_label_set_text(sl, active ? "Aktif duvar kağıdı" : sub);
    lv_obj_set_style_text_color(sl, lv_color_hex(active ? s_col_acc() : ADL_TEXT_DIM), 0);
    if (f12) lv_obj_set_style_text_font(sl, f12, 0);
}

static void s_jump_page_cb(lv_event_t *e);

/* ---------------- Ekran Sifresi (PIN) - /userdata/lock_pin.txt ---------------- */
static int s_pin_trim_validate(const char *raw, char *out, int cap) {
    if (!raw || !out || cap < 7) return 0;
    char tmp[16];
    int n = 0;
    for (int i = 0; raw[i] && n < (int)sizeof(tmp) - 1; i++) {
        char c = raw[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c < '0' || c > '9') return 0;
        tmp[n++] = c;
    }
    tmp[n] = 0;
    if (n < 4 || n > 6) return 0;
    scpy(out, cap, tmp);
    return 1;
}

static int s_pin_read(char *out, int cap) {
    if (out && cap > 0) out[0] = 0;
    char raw[32];
    if (s_asi && s_asi->fs && s_asi->fs->read_path) {
        uint32_t r = s_asi->fs->read_path("/userdata/lock_pin.txt", raw, sizeof(raw) - 1);
        if (r > 0) {
            raw[r] = 0;
            char clean[16];
            if (s_pin_trim_validate(raw, clean, sizeof(clean))) {
                if (out && cap > 0) scpy(out, cap, clean);
                return 1;
            }
        }
    }
#if defined(__ANDROID__) || defined(__linux__)
    FILE *fp = fopen("/userdata/lock_pin.txt", "rb");
    if (fp) {
        size_t n = fread(raw, 1, sizeof(raw) - 1, fp);
        fclose(fp);
        raw[n] = 0;
        char clean[16];
        if (s_pin_trim_validate(raw, clean, sizeof(clean))) {
            if (out && cap > 0) scpy(out, cap, clean);
            return 1;
        }
    }
#endif
    return 0;
}

static int s_pin_save(const char *pin) {
    char clean[16];
    if (!s_pin_trim_validate(pin, clean, sizeof(clean))) return -1;
    int saved = 0;
    int len = slen(clean);
    if (s_asi && s_asi->fs && s_asi->fs->create_in && s_asi->fs->write) {
        if (s_asi->fs->mkdir) s_asi->fs->mkdir("/userdata");
        void *h = s_asi->fs->create_in("/userdata", "lock_pin.txt", 0);
        if (h && s_asi->fs->write(h, clean, (uint32_t)len) == 0) saved = 1;
    }
#if defined(__ANDROID__) || defined(__linux__)
    mkdir("/userdata", 0755);
    FILE *fp = fopen("/userdata/lock_pin.txt", "wb");
    if (fp) {
        size_t w = fwrite(clean, 1, (size_t)len, fp);
        fclose(fp);
        if ((int)w == len) saved = 1;
    }
#endif
    if (saved) kv_set("mobile_lockscreen", "1");
    return saved ? 0 : -1;
}

static void s_pin_clear(void) {
    if (s_asi && s_asi->fs && s_asi->fs->remove) s_asi->fs->remove("/userdata/lock_pin.txt");
#if defined(__ANDROID__) || defined(__linux__)
    unlink("/userdata/lock_pin.txt");
#endif
}

static void s_pin_start_edit_cb(lv_event_t *e) {
    (void)e;
    s_pin_editing = 1;
    s_pin_len = 0;
    s_pin_buf[0] = 0;
    s_pin_msg[0] = 0;
    s_page(g_page);
}

static void s_pin_cancel_cb(lv_event_t *e) {
    (void)e;
    s_pin_editing = 0;
    s_pin_len = 0;
    s_pin_buf[0] = 0;
    s_pin_msg[0] = 0;
    s_page(g_page);
}

static void s_pin_remove_cb(lv_event_t *e) {
    (void)e;
    s_pin_clear();
    s_pin_editing = 0;
    s_pin_len = 0;
    s_pin_buf[0] = 0;
    scpy(s_pin_msg, sizeof(s_pin_msg), "Ekran PIN şifresi kaldırıldı.");
    s_page(g_page);
}

static void s_pin_key_cb(lv_event_t *e) {
    int code = (int)(intptr_t)lv_event_get_user_data(e);
    if (code >= 0 && code <= 9) {
        if (s_pin_len < 6) {
            s_pin_buf[s_pin_len++] = (char)('0' + code);
            s_pin_buf[s_pin_len] = 0;
            s_pin_msg[0] = 0;
        }
    } else if (code == -1) {
        if (s_pin_len > 0) {
            s_pin_buf[--s_pin_len] = 0;
            s_pin_msg[0] = 0;
        }
    } else if (code == -2) {
        if (s_pin_len < 4 || s_pin_len > 6) {
            scpy(s_pin_msg, sizeof(s_pin_msg), "PIN en az 4, en fazla 6 rakam olmalıdır.");
        } else if (s_pin_save(s_pin_buf) == 0) {
            s_pin_editing = 0;
            s_pin_len = 0;
            s_pin_buf[0] = 0;
            scpy(s_pin_msg, sizeof(s_pin_msg), "Ekran PIN şifresi kaydedildi.");
        } else {
            scpy(s_pin_msg, sizeof(s_pin_msg), "PIN dosyaya yazılamadı (/userdata/lock_pin.txt).");
        }
    }
    s_page(g_page);
}

static void s_add_lock_pin_card(lv_obj_t *parent) {
    char cur_pin[16];
    int has_pin = s_pin_read(cur_pin, sizeof(cur_pin));

    lv_obj_t *c = scard(parent);
    lv_obj_t *hdr = srow(c, LV_SIZE_CONTENT);
    stitle(hdr, "Ekran Şifresi (PIN)");
    s_pill_badge(hdr, has_pin ? "Aktif" : "Kapalı",
                 has_pin ? 0x22C55Eu : (s_dark_glass() ? 0x1E293Bu : ADL_SURFACE),
                 has_pin ? (s_dark_glass() ? 0x4ADE80u : 0x15803Du) : ADL_TEXT_DIM,
                 has_pin ? 0x22C55Eu : s_col_card_brd(),
                 has_pin ? (s_dark_glass() ? 56 : 36) : LV_OPA_COVER);

    sdesc(c, has_pin
          ? "Kilit ekranı 4–6 haneli PIN ile korunuyor (/userdata/lock_pin.txt)."
          : "Kilit ekranı koruması kapalı. 4–6 haneli sayısal PIN ayarlayabilirsiniz.");

    lv_obj_t *brow = srow_start(c, 44);
    lv_obj_t *bset = sbutton(brow, has_pin ? "Şifre Belirle / Değiştir" : "Şifre Belirle",
                             s_col_acc(), 0xFFFFFF, s_mob_mode ? -100 : 196, 38);
    lv_obj_add_event_cb(bset, s_pin_start_edit_cb, LV_EVENT_CLICKED, 0);

    if (has_pin) {
        lv_obj_t *brm = sbutton(brow, "Şifreyi Kaldır", ADL_DANGER, 0xFFFFFF,
                                s_mob_mode ? -100 : 148, 38);
        lv_obj_add_event_cb(brm, s_pin_remove_cb, LV_EVENT_CLICKED, 0);
    }

    if (s_pin_editing) {
        lv_obj_t *box = lv_obj_create(c);
        lv_obj_remove_style_all(box);
        lv_obj_set_width(box, LV_PCT(100));
        lv_obj_set_height(box, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(box, s_u(16), 0);
        lv_obj_set_style_bg_color(box, lv_color_hex(s_col_inp()), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, lv_color_hex(s_col_card_brd()), 0);
        lv_obj_set_style_border_opa(box, s_opa_card_brd(), 0);
        lv_obj_set_style_pad_all(box, s_u(14), 0);
        lv_obj_set_style_pad_row(box, s_u(10), 0);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_scrollable(box, false);

        lv_obj_t *plbl = lv_label_create(box);
        lv_label_set_text(plbl, "Yeni 4–6 haneli PIN kodunu girin");
        lv_obj_set_style_text_color(plbl, lv_color_hex(ADL_TEXT), 0);
        if (f13) lv_obj_set_style_text_font(plbl, f13, 0);

        lv_obj_t *dots = lv_obj_create(box);
        lv_obj_remove_style_all(dots);
        lv_obj_set_size(dots, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(dots, s_u(10), 0);
        lv_obj_set_scrollable(dots, false);

        for (int i = 0; i < 6; i++) {
            int filled = (i < s_pin_len);
            lv_obj_t *d = lv_obj_create(dots);
            lv_obj_remove_style_all(d);
            lv_obj_set_size(d, s_u(14), s_u(14));
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(filled ? s_col_acc() : s_col_card()), 0);
            lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(d, filled ? 0 : 1, 0);
            lv_obj_set_style_border_color(d, lv_color_hex(s_col_card_brd()), 0);
            lv_obj_set_style_border_opa(d, s_opa_card_brd(), 0);
            lv_obj_set_scrollable(d, false);
        }

        static const char *const k_lbls[4][3] = {
            { "1", "2", "3" },
            { "4", "5", "6" },
            { "7", "8", "9" },
            { "Sil", "0", "Kaydet" }
        };
        static const int k_codes[4][3] = {
            { 1, 2, 3 },
            { 4, 5, 6 },
            { 7, 8, 9 },
            { -1, 0, -2 }
        };

        for (int r = 0; r < 4; r++) {
            lv_obj_t *kr = lv_obj_create(box);
            lv_obj_remove_style_all(kr);
            lv_obj_set_width(kr, s_mob_mode ? LV_PCT(100) : 260);
            lv_obj_set_height(kr, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(kr, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_column(kr, s_u(8), 0);
            lv_obj_set_scrollable(kr, false);
            for (int col = 0; col < 3; col++) {
                int cd = k_codes[r][col];
                uint32_t bg = (cd == -2) ? s_col_acc() : s_col_btn_sec();
                uint32_t fg = (cd == -2) ? 0xFFFFFFu : ADL_TEXT;
                lv_obj_t *kb = sbutton(kr, k_lbls[r][col], bg, fg, 60, 40);
                lv_obj_set_flex_grow(kb, 1);
                lv_obj_add_event_cb(kb, s_pin_key_cb, LV_EVENT_CLICKED, (void *)(intptr_t)cd);
            }
        }

        lv_obj_t *bc = sbutton(box, "İptal", s_col_btn_sec(), ADL_TEXT, s_mob_mode ? -100 : 120, 36);
        lv_obj_add_event_cb(bc, s_pin_cancel_cb, LV_EVENT_CLICKED, 0);
    }

    if (s_pin_msg[0]) {
        lv_obj_t *ml = lv_label_create(c);
        lv_label_set_text(ml, s_pin_msg);
        lv_obj_set_width(ml, LV_PCT(100));
        lv_label_set_long_mode(ml, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_color(ml, lv_color_hex(s_col_acc()), 0);
        if (f12) lv_obj_set_style_text_font(ml, f12, 0);
    }
}

static void s_add_sysinfo_card(lv_obj_t *parent, int compact) {
    asi_t *asi = g_asi ? g_asi : s_asi;
    lv_obj_t *c = scard(parent);

    lv_obj_t *hdr = srow(c, LV_SIZE_CONTENT);
    stitle(hdr, "Sistem Bilgisi");
    s_pill_badge(hdr, "Optimum", 0x22C55Eu, s_dark_glass() ? 0x4ADE80u : 0x15803Du, 0x22C55Eu,
                 s_dark_glass() ? 56 : 36);

#if defined(ARCTIAN_MOBILE_BUILD)
    skv(c, "İşletim Sistemi & Çekirdek", "Arctian OS 1.5.1 (arctian-core-mobil)");
    skv(c, "Mimari", "ARM64 Mobile (aarch64 \xe2\x80\x94 No-SIM / No-Camera, .WLF + Firefox)");
#else
    skv(c, "İşletim Sistemi & Çekirdek", "Arctian OS 1.5.1 (Arctian-Core)");

#if defined(__aarch64__)
    skv(c, "Mimari", "ARM64 (aarch64 \xe2\x80\x94 Raspberry Pi 4)");
#elif defined(__x86_64__)
    skv(c, "Mimari", "AMD64 (x86_64)");
#else
    skv(c, "Mimari", ARCTIAN_ARCH_NAME);
#endif
#endif

#if defined(ARCTIAN_MOBILE_BUILD)
    skv(c, "Tema", "Arctian OS Mobile");
#else
    skv(c, "Tema", "Arctian OS");
#endif

    {
        lv_display_t *disp = lv_display_get_default();
        int32_t dw = disp ? lv_display_get_horizontal_resolution(disp) : 0;
        int32_t dh = disp ? lv_display_get_vertical_resolution(disp) : 0;
        if ((dw <= 0 || dh <= 0) && asi && asi->gfx) {
            dw = asi->gfx->width();
            dh = asi->gfx->height();
        }
        char res[36], hb[16];
        if (dw > 0 && dh > 0) {
            snum(res, sizeof(res), (unsigned int)dw);
            scat(res, sizeof(res), " x ");
            snum(hb, sizeof(hb), (unsigned int)dh);
            scat(res, sizeof(res), hb);
            scat(res, sizeof(res), " px");
        } else {
            scpy(res, sizeof(res), "Bilinmiyor");
        }
        skv(c, "Ekran Çözünürlüğü", res);
    }

    {
        char membuf[72];
        scpy(membuf, sizeof(membuf), "Bilgi yok");
        if (asi && asi->mem && asi->mem->info) {
            asi_meminfo_t mi;
            mi.total = 0; mi.used = 0; mi.free = 0;
            mi.heap_total = 0; mi.heap_used = 0;
            asi->mem->info(&mi);
            if (mi.total > 0) {
                char u_s[16], t_s[16], f_s[16];
                if (mi.total >= 1048576ULL) {
                    snum(u_s, sizeof(u_s), (unsigned int)(mi.used / 1048576ULL));
                    snum(t_s, sizeof(t_s), (unsigned int)(mi.total / 1048576ULL));
                    snum(f_s, sizeof(f_s), (unsigned int)(mi.free / 1048576ULL));
                    scpy(membuf, sizeof(membuf), u_s);
                    scat(membuf, sizeof(membuf), " / ");
                    scat(membuf, sizeof(membuf), t_s);
                    scat(membuf, sizeof(membuf), " MiB (");
                    scat(membuf, sizeof(membuf), f_s);
                    scat(membuf, sizeof(membuf), " MiB boş)");
                } else {
                    snum(u_s, sizeof(u_s), (unsigned int)(mi.used / 1024ULL));
                    snum(t_s, sizeof(t_s), (unsigned int)(mi.total / 1024ULL));
                    scpy(membuf, sizeof(membuf), u_s);
                    scat(membuf, sizeof(membuf), " / ");
                    scat(membuf, sizeof(membuf), t_s);
                    scat(membuf, sizeof(membuf), " KiB");
                }
            }
        }
        skv_ex(c, "Bellek (RAM)", membuf, compact);
    }

    if (compact) {
        lv_obj_t *br = srow_start(c, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_top(br, s_u(4), 0);
        lv_obj_t *bm = sbutton(br, "Tüm Sistem Bilgisi", s_col_btn_sec(), ADL_TEXT,
                               s_mob_mode ? -100 : dk_s(164), s_mob_mode ? 38 : dk_s(34));
        lv_obj_add_event_cb(bm, s_jump_page_cb, LV_EVENT_CLICKED, (void *)(intptr_t)5);
    } else {
        char v[48];
        skv(c, "Derleme Sürümü", update_current_version());
        snum(v, sizeof(v), (unsigned int)arctian_shell_app_count());
        skv(c, "Uygulama Sayısı", v);
        snum(v, sizeof(v), (unsigned int)arctian_shell_window_count());
        skv(c, "Açık Pencere", v);
        snum(v, sizeof(v), (unsigned int)((arctian_store && arctian_store->count_installed) ? arctian_store->count_installed() : 0));
        int has_dt = (asi && asi->time && asi->time->now);
        skv_ex(c, "Kurulu Paket", v, !has_dt);
        if (has_dt) {
            asi_datetime_t dt;
            if (asi->time->now(&dt)) {
                char d[32], t[8];
                snum(d, sizeof(d), (unsigned int)dt.year);
                scat(d, sizeof(d), "-");
                snum(t, sizeof(t), (unsigned int)dt.month); if (dt.month < 10) { t[1] = t[0]; t[0] = '0'; t[2] = 0; }
                scat(d, sizeof(d), t);
                scat(d, sizeof(d), "-");
                snum(t, sizeof(t), (unsigned int)dt.day); if (dt.day < 10) { t[1] = t[0]; t[0] = '0'; t[2] = 0; }
                scat(d, sizeof(d), t);
                skv_ex(c, "Tarih", d, 1);
            }
        }
    }
}

static void s_page_view(void) {
    s_phead(0, "Sistem \xe2\x80\xba Görünüm", "Görünüm",
#if defined(ARCTIAN_MOBILE_BUILD)
            "Arctian OS Mobile tema, duvar kağıdı, klavye düzeni ve ekran ölçeği");
#else
            "Arctian OS tema, duvar kağıdı, klavye düzeni ve ekran ölçeği");
#endif

    s_add_sysinfo_card(g_content, 1);

    int sel = adl_contrast() ? 2 : (adl_light() ? 1 : 0);

    /* 1. Mini Tema Onizleme Kartlari */
    lv_obj_t *tc = scard(g_content);
    stitle(tc, "Uygulama Teması");
    sdesc(tc, s_mob_mode
          ? "Arctian OS Mobile kart ve arayüz yüzeylerinin kontrast ve görünümünü seçin."
          : "Masaüstü ve pencere yüzeylerinin kontrast ve cam görünümünü seçin.");

    lv_obj_t *tr = lv_obj_create(tc);
    lv_obj_remove_style_all(tr);
    lv_obj_set_width(tr, LV_PCT(100));
    lv_obj_set_height(tr, LV_SIZE_CONTENT);
    lv_obj_remove_flag(tr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_column(tr, s_u(12), 0);
    if (s_mob_mode) {
        lv_obj_set_style_pad_row(tr, s_mdp(10), 0);
        lv_obj_set_flex_flow(tr, LV_FLEX_FLOW_COLUMN);
    } else {
        lv_obj_set_flex_flow(tr, LV_FLEX_FLOW_ROW);
    }
    lv_obj_set_flex_align(tr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    static const uint32_t th_bg1[3] = { 0x0E1525u, 0xDCE6F5u, 0x000000u };
    static const uint32_t th_bg2[3] = { 0x1C2742u, 0xF8FAFCu, 0x0B0B0Du };
    static const uint32_t th_win[3] = { 0x161F33u, 0xFFFFFFu, 0x0E0E12u };
    static const uint32_t th_side[3] = { 0x111828u, 0xEEF2F7u, 0x050507u };
    static const uint32_t th_brd[3] = { 0x3B4A6Bu, 0xCBD5E1u, 0xFFFFFFu };
    static const char *const th_nm[3] = { "Koyu Cam", "Açık", "Yüksek Kontrast" };
    static const char *const th_sub[3] = {
        "Derin cam koyu", "Aydınlık yüzey", "Maksimum okunabilirlik"
    };

    for (int i = 0; i < 3; i++) {
        int on = (i == sel);
        lv_obj_t *col = lv_obj_create(tr);
        lv_obj_remove_style_all(col);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        if (s_mob_mode) {
            lv_obj_set_width(col, LV_PCT(100));
            lv_obj_set_flex_flow(col, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(col, s_mdp(14), 0);
        } else {
            lv_obj_set_flex_grow(col, 1);
            lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(col, dk_s(8), 0);
        }
        lv_obj_set_style_radius(col, s_u(20), 0);
        lv_obj_set_style_bg_color(col, lv_color_hex(on ? s_col_nav_on() : s_col_inp()), 0);
        lv_obj_set_style_bg_opa(col, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(col, on ? 2 : 1, 0);
        lv_obj_set_style_border_color(col, lv_color_hex(on ? s_col_acc() : s_col_card_brd()), 0);
        lv_obj_set_style_border_opa(col, on ? LV_OPA_COVER : s_opa_card_brd(), 0);
        lv_obj_set_style_pad_all(col, s_u(10), 0);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(col, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(col, s_theme_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *pv = lv_obj_create(col);
        lv_obj_remove_style_all(pv);
        lv_obj_set_size(pv, s_mob_mode ? s_mdp(96) : LV_PCT(100), s_mob_mode ? s_mdp(62) : dk_s(78));
        lv_obj_set_style_radius(pv, s_u(14), 0);
        lv_obj_set_style_bg_color(pv, lv_color_hex(th_bg1[i]), 0);
        lv_obj_set_style_bg_grad_color(pv, lv_color_hex(th_bg2[i]), 0);
        lv_obj_set_style_bg_grad_dir(pv, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(pv, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(pv, 1, 0);
        lv_obj_set_style_border_color(pv, lv_color_hex(th_brd[i]), 0);
        lv_obj_set_style_border_opa(pv, i == 2 ? 160 : 70, 0);
        lv_obj_remove_flag(pv, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(pv, LV_OBJ_FLAG_CLICKABLE);

        if (s_mob_mode) {
            /* Mobil kart ve hareket cubugu onizlemesi (masaustu simge/dock yok) */
            lv_obj_t *sbar = lv_obj_create(pv);
            lv_obj_remove_style_all(sbar);
            lv_obj_set_size(sbar, LV_PCT(46), s_mdp(5));
            lv_obj_align(sbar, LV_ALIGN_TOP_MID, 0, s_mdp(6));
            lv_obj_set_style_radius(sbar, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(sbar, lv_color_hex(i == 1 ? 0x334155 : 0xE2E8F0), 0);
            lv_obj_set_style_bg_opa(sbar, 150, 0);
            lv_obj_set_clickable(sbar, false);

            lv_obj_t *mcard = lv_obj_create(pv);
            lv_obj_remove_style_all(mcard);
            lv_obj_set_size(mcard, LV_PCT(80), s_mdp(32));
            lv_obj_align(mcard, LV_ALIGN_CENTER, 0, s_mdp(2));
            lv_obj_set_style_radius(mcard, s_mdp(10), 0);
            lv_obj_set_style_bg_color(mcard, lv_color_hex(th_win[i]), 0);
            lv_obj_set_style_bg_opa(mcard, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(mcard, 1, 0);
            lv_obj_set_style_border_color(mcard, lv_color_hex(th_brd[i]), 0);
            lv_obj_set_style_border_opa(mcard, i == 2 ? 200 : 120, 0);
            lv_obj_set_style_pad_all(mcard, s_mdp(6), 0);
            lv_obj_set_flex_flow(mcard, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(mcard, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_scrollable(mcard, false);
            lv_obj_set_clickable(mcard, false);

            lv_obj_t *l1 = lv_obj_create(mcard);
            lv_obj_remove_style_all(l1);
            lv_obj_set_size(l1, LV_PCT(52), s_mdp(5));
            lv_obj_set_style_radius(l1, 3, 0);
            lv_obj_set_style_bg_color(l1, lv_color_hex(i == 1 ? 0x334155 : 0xE2E8F0), 0);
            lv_obj_set_style_bg_opa(l1, 180, 0);
            lv_obj_set_clickable(l1, false);

            lv_obj_t *pill = lv_obj_create(mcard);
            lv_obj_remove_style_all(pill);
            lv_obj_set_size(pill, s_mdp(16), s_mdp(9));
            lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(pill, lv_color_hex(s_col_acc()), 0);
            lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
            lv_obj_set_clickable(pill, false);

            lv_obj_t *gest = lv_obj_create(pv);
            lv_obj_remove_style_all(gest);
            lv_obj_set_size(gest, s_mdp(32), s_mdp(3));
            lv_obj_align(gest, LV_ALIGN_BOTTOM_MID, 0, -s_mdp(4));
            lv_obj_set_style_radius(gest, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(gest, lv_color_hex(i == 1 ? 0x0F172A : 0xFFFFFF), 0);
            lv_obj_set_style_bg_opa(gest, 140, 0);
            lv_obj_set_clickable(gest, false);
        } else {
            /* Mini pencere onizlemesi */
            lv_obj_t *mw = lv_obj_create(pv);
            lv_obj_remove_style_all(mw);
            lv_obj_set_size(mw, LV_PCT(76), dk_s(50));
            lv_obj_align(mw, LV_ALIGN_CENTER, 0, -dk_s(3));
            lv_obj_set_style_radius(mw, dk_s(6), 0);
            lv_obj_set_style_bg_color(mw, lv_color_hex(th_win[i]), 0);
            lv_obj_set_style_bg_opa(mw, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(mw, 1, 0);
            lv_obj_set_style_border_color(mw, lv_color_hex(th_brd[i]), 0);
            lv_obj_set_style_border_opa(mw, i == 2 ? 200 : 120, 0);
            lv_obj_set_flex_flow(mw, LV_FLEX_FLOW_ROW);
            lv_obj_remove_flag(mw, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(mw, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t *ms = lv_obj_create(mw);
            lv_obj_remove_style_all(ms);
            lv_obj_set_size(ms, LV_PCT(32), LV_PCT(100));
            lv_obj_set_style_bg_color(ms, lv_color_hex(th_side[i]), 0);
            lv_obj_set_style_bg_opa(ms, LV_OPA_COVER, 0);
            lv_obj_set_style_pad_all(ms, dk_s(5), 0);
            lv_obj_set_style_pad_row(ms, dk_s(4), 0);
            lv_obj_set_flex_flow(ms, LV_FLEX_FLOW_COLUMN);
            lv_obj_remove_flag(ms, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(ms, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t *pill = lv_obj_create(ms);
            lv_obj_remove_style_all(pill);
            lv_obj_set_size(pill, LV_PCT(100), dk_s(6));
            lv_obj_set_style_radius(pill, 3, 0);
            lv_obj_set_style_bg_color(pill, lv_color_hex(s_col_acc()), 0);
            lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
            lv_obj_remove_flag(pill, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t *mb = lv_obj_create(mw);
            lv_obj_remove_style_all(mb);
            lv_obj_set_flex_grow(mb, 1);
            lv_obj_set_height(mb, LV_PCT(100));
            lv_obj_set_style_pad_all(mb, dk_s(6), 0);
            lv_obj_set_style_pad_row(mb, dk_s(4), 0);
            lv_obj_set_flex_flow(mb, LV_FLEX_FLOW_COLUMN);
            lv_obj_remove_flag(mb, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(mb, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t *l1 = lv_obj_create(mb);
            lv_obj_remove_style_all(l1);
            lv_obj_set_size(l1, LV_PCT(65), dk_s(5));
            lv_obj_set_style_radius(l1, 2, 0);
            lv_obj_set_style_bg_color(l1, lv_color_hex(i == 1 ? 0x334155 : 0xE2E8F0), 0);
            lv_obj_set_style_bg_opa(l1, 180, 0);
            lv_obj_remove_flag(l1, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t *l2 = lv_obj_create(mb);
            lv_obj_remove_style_all(l2);
            lv_obj_set_size(l2, LV_PCT(90), dk_s(12));
            lv_obj_set_style_radius(l2, 4, 0);
            lv_obj_set_style_bg_color(l2, lv_color_hex(i == 1 ? 0xE2E8F0 : (i == 2 ? 0x1F1F24 : 0x24304A)), 0);
            lv_obj_set_style_bg_opa(l2, LV_OPA_COVER, 0);
            lv_obj_remove_flag(l2, LV_OBJ_FLAG_CLICKABLE);

            /* Mini alt dock */
            lv_obj_t *dkb = lv_obj_create(pv);
            lv_obj_remove_style_all(dkb);
            lv_obj_set_size(dkb, dk_s(44), dk_s(5));
            lv_obj_align(dkb, LV_ALIGN_BOTTOM_MID, 0, -dk_s(4));
            lv_obj_set_style_radius(dkb, 3, 0);
            lv_obj_set_style_bg_color(dkb, lv_color_hex(i == 1 ? 0x0F172A : 0xFFFFFF), 0);
            lv_obj_set_style_bg_opa(dkb, 140, 0);
            lv_obj_remove_flag(dkb, LV_OBJ_FLAG_CLICKABLE);
        }

        if (on) {
            lv_obj_t *chk = lv_obj_create(pv);
            lv_obj_remove_style_all(chk);
            lv_obj_set_size(chk, dk_s(18), dk_s(18));
            lv_obj_align(chk, LV_ALIGN_TOP_RIGHT, -dk_s(5), dk_s(5));
            lv_obj_set_style_radius(chk, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(chk, lv_color_hex(s_col_acc()), 0);
            lv_obj_set_style_bg_opa(chk, LV_OPA_COVER, 0);
            lv_obj_remove_flag(chk, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(chk, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_t *ic = s_svg_icon(chk, s_check_svg, 11);
            if (ic) lv_obj_center(ic);
        }

        lv_obj_t *meta = lv_obj_create(col);
        lv_obj_remove_style_all(meta);
        if (s_mob_mode) lv_obj_set_flex_grow(meta, 1);
        else lv_obj_set_width(meta, LV_PCT(100));
        lv_obj_set_height(meta, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_row(meta, 1, 0);
        lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(meta, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(meta, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *l = lv_label_create(meta);
        lv_label_set_text(l, th_nm[i]);
        lv_obj_set_style_text_color(l, lv_color_hex(on ? ADL_TEXT : ADL_TEXT_DIM), 0);
        if (f13) lv_obj_set_style_text_font(l, f13, 0);

        lv_obj_t *sl = lv_label_create(meta);
        lv_label_set_text(sl, on ? "Etkin tema" : th_sub[i]);
        lv_obj_set_style_text_color(sl, lv_color_hex(on ? s_col_acc() : ADL_TEXT_DIM), 0);
        if (f12) lv_obj_set_style_text_font(sl, f12, 0);
    }

    /* 2. Vurgu rengi, olcek ve pencere ayarlari */
    lv_obj_t *gc = s_gcard();

    {
        lv_obj_t *r = s_grow(gc, 0);
        s_mob_stack(r);
        s_gtexts(r, "Vurgu rengi", "Etkin seçimler, anahtarlar ve düğmeler için sistem rengi");
        lv_obj_t *wrap = lv_obj_create(r);
        lv_obj_remove_style_all(wrap);
        lv_obj_set_height(wrap, s_u(32));
        lv_obj_set_width(wrap, s_mob_mode ? LV_PCT(100) : LV_SIZE_CONTENT);
        lv_obj_remove_flag(wrap, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_column(wrap, s_u(8), 0);
        lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(wrap, s_mob_mode ? LV_FLEX_ALIGN_START : LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        int n = (arctian_settings && arctian_settings->accent_count) ? arctian_settings->accent_count() : 0;
        int cur = (arctian_settings && arctian_settings->accent_current) ? arctian_settings->accent_current() : 0;
        for (int i = 0; i < n; i++) {
            int on = (i == cur);
            uint32_t c1 = arctian_settings->accent_color(i);
            uint32_t c2 = (arctian_settings->accent_color_2) ? arctian_settings->accent_color_2(i) : c1;

            lv_obj_t *b = lv_button_create(wrap);
            lv_obj_set_size(b, s_u(28), s_u(28));
            lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(b, on ? 2 : 1, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(on ? (s_dark_glass() || adl_contrast() ? 0xFFFFFF : ADL_TEXT) : s_col_card_brd()), 0);
            lv_obj_set_style_border_opa(b, on ? LV_OPA_COVER : s_opa_card_brd(), 0);
            lv_obj_set_style_shadow_width(b, 0, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_add_event_cb(b, s_accent_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

            lv_obj_t *dot = lv_obj_create(b);
            lv_obj_remove_style_all(dot);
            lv_obj_set_size(dot, s_u(20), s_u(20));
            lv_obj_center(dot);
            lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(dot, lv_color_hex(c1), 0);
            lv_obj_set_style_bg_grad_color(dot, lv_color_hex(c2), 0);
            lv_obj_set_style_bg_grad_dir(dot, LV_GRAD_DIR_VER, 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
            lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
            if (on) {
                lv_obj_t *chk = s_svg_icon(dot, s_check_svg, 12);
                if (chk) lv_obj_center(chk);
            }
        }
    }

    if (!s_mob_mode) {
        lv_obj_t *r = s_grow(gc, 0);
        s_gtexts(r, "Yuvarlak pencere köşeleri", "Pencere ve panel kenarlarında yumuşak köşeler");
        s_gswitch(r, "roundwin", 1, s_roundwin_cb);
    }

    {
        lv_obj_t *r = s_grow(gc, 0);
        s_mob_stack(r);
        s_gtexts(r, "Yazı boyutu", "Sistem genelindeki metin ve arayüz ölçeği");
        int fs = s_fontscale();
        lv_obj_t *ctrl = lv_obj_create(r);
        lv_obj_remove_style_all(ctrl);
        lv_obj_set_size(ctrl, s_mob_mode ? LV_PCT(100) : LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_column(ctrl, s_u(10), 0);
        lv_obj_set_flex_flow(ctrl, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(ctrl, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(ctrl, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(ctrl, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        s_mk_slider(ctrl, 0, 2, fs >= 150 ? 2 : (fs >= 125 ? 1 : 0), s_scale_slider_cb);
        char sb[12], nb[8];
        snum(nb, sizeof(nb), (unsigned)fs);
        scpy(sb, sizeof(sb), "%");
        scat(sb, sizeof(sb), nb);
        g_scale_lbl = s_mk_pill_lbl(ctrl, sb);
    }

    {
        lv_obj_t *r = s_grow(gc, 0);
        s_gtexts(r, "Yoğunluk", "Liste satırları ve kart aralıklarının yüksekliği");
        int fs = s_fontscale();
        const char *dn = fs >= 150 ? "Sıkı" : (fs >= 125 ? "Orta" : "Rahat");
        lv_obj_t *b = lv_button_create(r);
        lv_obj_set_size(b, LV_SIZE_CONTENT, s_u(34));
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(s_col_btn_sec()), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(s_col_card_brd()), 0);
        lv_obj_set_style_border_opa(b, s_opa_card_brd(), 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_hor(b, s_u(14), 0);
        lv_obj_set_style_pad_column(b, s_u(12), 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *dl = lv_label_create(b);
        lv_label_set_text(dl, dn);
        lv_obj_set_style_text_color(dl, lv_color_hex(ADL_TEXT), 0);
        if (f12) lv_obj_set_style_text_font(dl, f12, 0);
        s_svg_icon(b, "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"2\"><path d=\"M6 9l6 6 6-6\"/></svg>", 14);
        lv_obj_add_event_cb(b, s_density_cb, LV_EVENT_CLICKED, 0);
    }

    {
        lv_obj_t *r = s_grow(gc, 1);
        s_mob_stack(r);
        s_gtexts(r, "Klavye düzeni", "Sistem genelinde kullanılan aktif tuş yerleşimi");
        int ki = (arctian_settings && arctian_settings->get_int)
                 ? arctian_settings->get_int("kbdlayout", 0) : 0;
        lv_obj_t *seg = lv_obj_create(r);
        lv_obj_remove_style_all(seg);
        lv_obj_set_size(seg, s_mob_mode ? LV_PCT(100) : LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(seg, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(seg, lv_color_hex(s_col_inp()), 0);
        lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(seg, 1, 0);
        lv_obj_set_style_border_color(seg, lv_color_hex(s_col_card_brd()), 0);
        lv_obj_set_style_border_opa(seg, s_opa_card_brd(), 0);
        lv_obj_set_style_pad_all(seg, 4, 0);
        lv_obj_set_style_pad_column(seg, 4, 0);
        lv_obj_set_flex_flow(seg, LV_FLEX_FLOW_ROW);
        lv_obj_remove_flag(seg, LV_OBJ_FLAG_SCROLLABLE);

        static const char *const kn[3] = { "TR Q", "TR F", "EN Q" };
        for (int i = 0; i < 3; i++) {
            int on = (i == ki);
            lv_obj_t *kb = lv_button_create(seg);
            if (s_mob_mode) {
                lv_obj_set_flex_grow(kb, 1);
                lv_obj_set_height(kb, s_mdp(32));
            } else {
                lv_obj_set_size(kb, dk_s(54), dk_s(28));
            }
            lv_obj_set_style_radius(kb, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(kb, lv_color_hex(on ? s_col_acc() : 0x000000), 0);
            lv_obj_set_style_bg_opa(kb, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(kb, 0, 0);
            lv_obj_set_style_shadow_width(kb, 0, 0);
            lv_obj_add_event_cb(kb, s_kbd_select_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_obj_t *kl = lv_label_create(kb);
            lv_label_set_text(kl, kn[i]);
            lv_obj_set_style_text_color(kl, lv_color_hex(on ? 0xFFFFFF : ADL_TEXT_DIM), 0);
            if (f12) lv_obj_set_style_text_font(kl, f12, 0);
            lv_obj_center(kl);
        }
    }

    /* 3. Ses ve Ekran Parlakligi */
    lv_obj_t *c_av = s_gcard();
    {
        lv_obj_t *r = s_grow(c_av, 0);
        s_mob_stack(r);
        s_gtexts(r, "Ekran Parlaklığı", "Arka ışık ve karartma düzeyi (%30–%100)");
        int br = (arctian_settings && arctian_settings->get_int)
                 ? arctian_settings->get_int("bright", 100) : 100;
        if (s_asi && s_asi->power && s_asi->power->brightness_get) {
            int hb = s_asi->power->brightness_get();
            if (hb >= 30 && hb <= 100) br = hb;
        }
        lv_obj_t *ctrl = lv_obj_create(r);
        lv_obj_remove_style_all(ctrl);
        lv_obj_set_size(ctrl, s_mob_mode ? LV_PCT(100) : LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_column(ctrl, s_u(10), 0);
        lv_obj_set_flex_flow(ctrl, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(ctrl, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(ctrl, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(ctrl, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        s_mk_slider(ctrl, 30, 100, br, s_bright_cb);
        char bb[12], nb[8];
        snum(nb, sizeof(nb), (unsigned)br);
        scpy(bb, sizeof(bb), "%");
        scat(bb, sizeof(bb), nb);
        g_bright_lbl = s_mk_pill_lbl(ctrl, bb);
    }
    {
        lv_obj_t *r = s_grow(c_av, 1);
        s_mob_stack(r);
        s_gtexts(r, "Ses Seviyesi", "Sistem ses çıkışı (%0–%100)");
        int vol = (arctian_settings && arctian_settings->get_int)
                  ? arctian_settings->get_int("volume", 80) : 80;
        if (s_asi && s_asi->audio && s_asi->audio->volume) {
            int av = s_asi->audio->volume();
            if (av >= 0 && av <= 100) vol = av;
        }
        lv_obj_t *ctrl = lv_obj_create(r);
        lv_obj_remove_style_all(ctrl);
        lv_obj_set_size(ctrl, s_mob_mode ? LV_PCT(100) : LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_column(ctrl, s_u(10), 0);
        lv_obj_set_flex_flow(ctrl, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(ctrl, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(ctrl, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(ctrl, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        s_mk_slider(ctrl, 0, 100, vol, s_vol_cb);
        char vb[12], nb[8];
        snum(nb, sizeof(nb), (unsigned)vol);
        scpy(vb, sizeof(vb), "%");
        scat(vb, sizeof(vb), nb);
        g_vol_lbl = s_mk_pill_lbl(ctrl, vb);
    }

    /* 3b. Ekran ve Kilit */
    {
        lv_obj_t *c_lock = scard(g_content);
        stitle(c_lock, "Ekran ve Kilit");
        sdesc(c_lock, s_mob_mode
              ? "Arctian OS Mobile ekran zaman aşımı ve kilit ekranı tercihleri."
              : "Arctian OS ekran zaman aşımı ve kilit ekranı tercihleri.");

        lv_obj_t *r_to = srow(c_lock, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_ver(r_to, s_u(s_mob_mode ? 6 : 4), 0);
        lv_obj_set_style_border_width(r_to, 1, 0);
        lv_obj_set_style_border_side(r_to, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(r_to, lv_color_hex(s_col_hair()), 0);
        lv_obj_set_style_border_opa(r_to, s_opa_hair(), 0);
        lv_obj_set_style_pad_bottom(r_to, s_u(12), 0);
        s_mob_stack(r_to);
        s_gtexts(r_to, "Ekran Zaman Aşımı",
                 "Etkileşim olmadığında ekranın karartılıp kapanacağı süre");

        const char *cur_to = kv_get("screen_timeout", "60");
        int sel_to = 1;
        if (cur_to && cur_to[0]) {
            for (int i = 0; i < 5; i++) {
                if (seq(cur_to, s_timeout_vals[i])) {
                    sel_to = i;
                    break;
                }
            }
        }

        lv_obj_t *seg = lv_obj_create(r_to);
        lv_obj_remove_style_all(seg);
        lv_obj_set_size(seg, s_mob_mode ? LV_PCT(100) : LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(seg, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(seg, lv_color_hex(s_col_inp()), 0);
        lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(seg, 1, 0);
        lv_obj_set_style_border_color(seg, lv_color_hex(s_col_card_brd()), 0);
        lv_obj_set_style_border_opa(seg, s_opa_card_brd(), 0);
        lv_obj_set_style_pad_all(seg, s_u(4), 0);
        lv_obj_set_style_pad_column(seg, s_u(4), 0);
        lv_obj_set_flex_flow(seg, LV_FLEX_FLOW_ROW);
        lv_obj_set_scrollable(seg, false);

        for (int i = 0; i < 5; i++) {
            int on = (i == sel_to);
            lv_obj_t *pb = lv_button_create(seg);
            if (s_mob_mode) {
                lv_obj_set_flex_grow(pb, 1);
                lv_obj_set_height(pb, s_mdp(32));
                lv_obj_set_style_pad_hor(pb, s_mdp(4), 0);
            } else {
                lv_obj_set_size(pb, LV_SIZE_CONTENT, dk_s(28));
                lv_obj_set_style_pad_hor(pb, dk_s(10), 0);
            }
            lv_obj_set_style_radius(pb, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(pb, lv_color_hex(on ? s_col_acc() : 0x000000), 0);
            lv_obj_set_style_bg_opa(pb, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(pb, 0, 0);
            lv_obj_set_style_shadow_width(pb, 0, 0);
            lv_obj_add_event_cb(pb, s_screen_timeout_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

            lv_obj_t *pl = lv_label_create(pb);
            lv_label_set_text(pl, s_timeout_labels[i]);
            lv_obj_set_style_text_color(pl, lv_color_hex(on ? 0xFFFFFF : ADL_TEXT_DIM), 0);
            if (f12) lv_obj_set_style_text_font(pl, f12, 0);
            lv_obj_center(pl);
        }

        lv_obj_t *r_ls = srow(c_lock, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_ver(r_ls, s_u(s_mob_mode ? 6 : 4), 0);
        s_gtexts(r_ls, "Uyandırmada Kilit Ekranı",
                 "Ekran uyandırıldığında kilit ekranını göster");
        const char *ls_val = kv_get("mobile_lockscreen", "1");
        int ls_on = (!ls_val || !ls_val[0] || !seq(ls_val, "0")) ? 1 : 0;
        s_mk_switch(r_ls, ls_on, s_lockscreen_toggle_cb, 0);
    }

    s_add_lock_pin_card(g_content);

    /* 4. Erisilebilirlik */
    lv_obj_t *c2 = scard(g_content);
    stitle(c2, "Erişilebilirlik");
    sdesc(c2, "Kontrast, klavye odak halkası ve animasyon tercihleri.");
    s_add_toggle_desc(c2, "Yüksek kontrast",
                      "Metin ve kenarlıklar için yüksek kontrastlı renk paleti", "contrast", 0);
    if (!s_mob_mode) {
        s_add_toggle_desc(c2, "Klavye odak halkası",
                          "Tab ve ok tuşlarıyla gezinirken belirgin odak çerçevesi göster", "focusring", 0);
        s_add_toggle_desc(c2, "Büyük simgeler",
                          "Masaüstü ve başlat menüsü simgelerini büyüt", "bigicons", 0);
    }
    s_add_motion_toggle(c2, "Hareketi azalt",
                        "Pencere açılış ve geçiş animasyonlarını devre dışı bırak");

    /* 5. Gorsel Duvar Kagidi Kartlari */
    lv_obj_t *c3 = scard(g_content);
    stitle(c3, "Arka plan");
    sdesc(c3, s_mob_mode
          ? "Kilit ve ana ekran duvar kağıdını seçin. AFS'teki .wp görsellerini veya varsayılan temayı uygulayın."
          : "Masaüstü duvar kağıdını seçin. AFS'teki .wp görsellerini veya varsayılan temayı uygulayın.");
    {
        const char *active = (arctian_store && arctian_store->wallpaper_active && arctian_store->wallpaper_active())
                             ? arctian_store->wallpaper_name() : "";
        lv_obj_t *grid = lv_obj_create(c3);
        lv_obj_remove_style_all(grid);
        lv_obj_set_width(grid, LV_PCT(100));
        lv_obj_set_height(grid, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_column(grid, dk_s(10), 0);
        lv_obj_set_style_pad_row(grid, dk_s(10), 0);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

        s_wall_card(grid, "Varsayılan", "Beyaz Kurt teması",
                    0x0B1324u, 0x1D3557u, 0x60A5FAu,
                    !active[0], s_wall_reset_cb, 0);

        int found = 0;
        if (s_asi && s_asi->fs && s_asi->fs->count) {
            int fc = s_asi->fs->count();
            for (int i = 0; i < fc; i++) {
                const char *nm = s_asi->fs->name(i);
                int L = slen(nm);
                if (L <= 3 || nm[L - 3] != '.' || nm[L - 2] != 'w' || nm[L - 1] != 'p') continue;
                found = 1;
                uint32_t w1, w2, wa;
                s_wall_palette(nm, &w1, &w2, &wa);
                int is_on = (active[0] && seq(active, nm)) ? 1 : 0;
                s_wall_card(grid, nm, "AFS duvar kağıdı",
                            w1, w2, wa, is_on, s_wall_cb, (void *)(intptr_t)i);
            }
        }
        if (!found) {
            sdesc(c3, "Henüz özel .wp görseli bulunamadı; yenilerini DuckStore'dan indirebilirsiniz.");
        }
    }

    /* 6. Cozunurluk (yalnizca masaustu) */
    if (!s_mob_mode) {
        lv_obj_t *c4 = scard(g_content);
        stitle(c4, "Çözünürlük");
        sdesc(c4, "Değişiklik anında uygulanır; açık pencereler kapanır.");
        {
            int n   = (arctian_settings && arctian_settings->resolution_count) ? arctian_settings->resolution_count() : 0;
            int cur = (arctian_settings && arctian_settings->resolution_current) ? arctian_settings->resolution_current() : -1;
            if (n <= 0) sdesc(c4, "Çözünürlük servisi bulunamadı.");
            for (int i = 0; i < n; i++) {
                lv_obj_t *r = srow(c4, 42);
                lv_obj_t *l = lv_label_create(r);
                lv_label_set_text(l, arctian_settings->resolution_name(i));
                lv_obj_set_style_text_color(l, lv_color_hex(i == cur ? s_col_acc() : ADL_TEXT), 0);
                if (f13) lv_obj_set_style_text_font(l, f13, 0);
                if (i == cur) {
                    lv_obj_t *b = sbutton(r, "Aktif", s_col_btn_sec(), s_col_acc(), 96, 32);
                    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
                } else {
                    lv_obj_t *b = sbutton(r, "Uygula", s_col_acc(), 0xFFFFFF, 96, 32);
                    lv_obj_add_event_cb(b, s_res_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
                }
            }
        }
    }
}

static void s_page_notify(void) {
    s_phead(2, "Sistem \xe2\x80\xba Bildirimler", "Bildirimler",
            s_mob_mode
            ? "Saat biçimi, saat dilimi ve otomatik ekran kilidi tercihleri"
            : "Görev çubuğu, saat dilimi, çalışma alanları ve klavye düzeni");
    lv_obj_t *c = scard(g_content);
    stitle(c, s_mob_mode ? "Saat ve Bölge" : "Görev Çubuğu ve Saat");
    sdesc(c, s_mob_mode
          ? "Saat biçimi, otomatik kilitleme ve bölge tercihleri."
          : "Masaüstü görünürlüğü, saat biçimi, otomatik kilitleme ve bölge tercihleri.");
    if (!s_mob_mode) {
        s_add_toggle_desc(c, "Masaüstü kısayollarını göster",
                          "Masaüstünde uygulama ve dosya simgelerini listele", "dicons", 1);
        s_add_toggle_desc(c, "Görev çubuğunda saati göster",
                          "Sağ alt köşede saat ve tarih göstergesini görüntüle", "clockshow", 1);
    }
    s_add_toggle_desc(c, "24 saat biçimi",
                      "12 saat (ÖÖ/ÖS) yerine 24 saatlik zaman biçimi kullan", "clock24", 1);
    s_add_toggle_desc(c, "Boştayken kilitle",
                      "Belirlenen süre boyunca etkinlik olmazsa oturumu kilitle", "idle_lock", 0);

    {
        int tz = (arctian_settings && arctian_settings->get_int)
                 ? arctian_settings->get_int("tz_minutes", 180) : 180;
        s_add_choice(c, "Saat Dilimi", "Sistem saatinin kullanacağı UTC zaman dilimi",
                     s_tz_label(tz), s_tz_cycle_cb, 158);

        int mi = (arctian_settings && arctian_settings->get_int)
                 ? arctian_settings->get_int("idle_lock_min", 0) : 0;
        char t[24];
        s_choice_text(t, sizeof(t), "dk", mi);
        s_add_choice(c, "Boşta kilit süresi", "Otomatik ekran kilidi için bekleme süresi",
                     t, s_idle_cycle_cb, 114);

        if (!s_mob_mode) {
            int ws = (arctian_settings && arctian_settings->get_int)
                     ? arctian_settings->get_int("ws_count", 3) : 3;
            s_choice_text(t, sizeof(t), "alan", ws);
            s_add_choice(c, "Çalışma alanı sayısı", "Sanal masaüstü çalışma alanı adedi (1–4)",
                         t, s_ws_cycle_cb, 114);

            const char *kname = "Türkçe Q";
            if (arctian_settings && arctian_settings->get_int) {
                int ki = arctian_settings->get_int("kbdlayout", 0);
                kname = (ki == 2) ? "İngilizce Q" : (ki == 1 ? "Türkçe F" : "Türkçe Q");
            }
            s_add_choice(c, "Klavye düzeni", "Etkin donanım klavye tuş haritası",
                         kname, s_kbd_cycle_cb, 120);
        }
    }
}

static void s_page_network(void) {
    char v[48];
    s_phead(1, "Sistem \xe2\x80\xba Ağ ve internet", "Ağ ve internet",
            "Bağlantı durumu, IP yapılandırması ve Wi-Fi yönetimi");
    lv_obj_t *c = scard(g_content);
    stitle(c, "Bağlantı Durumu");
    sdesc(c, "Etkin ağ arayüzü, IPv4 adresi, ağ geçidi ve DNS sunucusu bilgileri.");
    asi_net_t *n = (s_asi ? s_asi->net : 0);
    int lt = (n && n->link_type) ? n->link_type() : 0;
    skv(c, "Bağlantı", lt == ASI_LINK_ETHERNET ? "Ethernet" : lt == ASI_LINK_WIFI ? "Wi-Fi" : "yok");
    uint8_t ip[4];
    if (n && n->ip) { n->ip(ip); sip(v, sizeof(v), ip); skv(c, "IP Adresi", v); }
    if (n && n->netmask) { n->netmask(ip); sip(v, sizeof(v), ip); skv(c, "Alt Ağ Maskesi", v); }
    if (n && n->gateway) { n->gateway(ip); sip(v, sizeof(v), ip); skv(c, "Geçit", v); }
    if (n && n->dns) { n->dns(ip); sip(v, sizeof(v), ip); skv(c, "DNS", v); }
    if (n && n->wifi_state) {
        int ws = n->wifi_state();
        const char *st = ws == ASI_WIFI_CONNECTED ? "bağlı" :
                         ws == ASI_WIFI_CONNECTING ? "bağlanıyor" :
                         ws == ASI_WIFI_FAILED ? "başarısız" : "kapalı";
        skv(c, "Wi-Fi", st);
    }

    lv_obj_t *c2 = scard(g_content);
    stitle(c2, "İşlemler");
    sdesc(c2, "IP adresini DHCP ile yenile veya kablosuz ağları yönet.");
    lv_obj_t *r = srow_start(c2, 44);
    lv_obj_t *b1 = sbutton(r, "IP Yenile (DHCP)", s_col_acc(), 0xFFFFFF, s_mob_mode ? -100 : 180, 38);
    lv_obj_add_event_cb(b1, s_dhcp_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *b2 = sbutton(r, "Ağ Paneli", s_col_btn_sec(), ADL_TEXT, s_mob_mode ? -100 : 150, 38);
    lv_obj_add_event_cb(b2, s_netpanel_cb, LV_EVENT_CLICKED, 0);
}

static void s_apps_card(void) {
    lv_obj_t *c = scard(g_content);
    stitle(c, "Uygulamalar");
    sdesc(c, "Sistemle gelen uygulamalar. Açmak için dokun.");
    int n = arctian_shell_app_count();
    for (int i = 0; i < n; i++) {
        char title[48], name[32], cat[32];
        if (arctian_shell_app_info(i, title, sizeof(title), name, sizeof(name), cat, sizeof(cat)) != 0) continue;
        lv_obj_t *r = srow(c, LV_SIZE_CONTENT);
        if (s_mob_mode) lv_obj_set_style_pad_ver(r, s_mdp(4), 0);
        lv_obj_t *l = lv_label_create(r);
        char txt[80];
        scpy(txt, sizeof(txt), title);
        scat(txt, sizeof(txt), "   [");
        scat(txt, sizeof(txt), cat);
        scat(txt, sizeof(txt), "]");
        lv_label_set_text(l, txt);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_flex_grow(l, 1);
        lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT), 0);
        if (f13) lv_obj_set_style_text_font(l, f13, 0);
        lv_obj_t *b = sbutton(r, "Aç", s_col_acc(), 0xFFFFFF, 70, 32);
        lv_obj_add_event_cb(b, s_open_cb, LV_EVENT_CLICKED, (void *)spool(name));
    }

    lv_obj_t *c2 = scard(g_content);
    stitle(c2, "Kurulu Paketler");
    sdesc(c2, "DuckStore üzerinden yüklenen .wlf uygulamaları.");
    int ic = (arctian_store && arctian_store->count_installed) ? arctian_store->count_installed() : 0;
    if (ic <= 0) {
        sdesc(c2, "Henüz ek paket kurulmadı. DuckStore'dan uygulama kurabilirsiniz.");
    } else {
        for (int i = 0; i < ic; i++) {
            const char *id = arctian_store->installed_id(i);
            const char *title = arctian_store->installed_title(i);
            const char *ver = arctian_store->installed_version_at(i);
            lv_obj_t *r = srow(c2, LV_SIZE_CONTENT);
            if (s_mob_mode) lv_obj_set_style_pad_ver(r, s_mdp(4), 0);
            lv_obj_t *l = lv_label_create(r);
            char txt[80];
            scpy(txt, sizeof(txt), title && title[0] ? title : id);
            scat(txt, sizeof(txt), "  ");
            scat(txt, sizeof(txt), ver ? ver : "");
            lv_label_set_text(l, txt);
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
            lv_obj_set_flex_grow(l, 1);
            lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT), 0);
            if (f13) lv_obj_set_style_text_font(l, f13, 0);
            lv_obj_t *bo = sbutton(r, "Aç", s_col_acc(), 0xFFFFFF, 60, 32);
            lv_obj_add_event_cb(bo, s_inst_open_cb, LV_EVENT_CLICKED, (void *)spool(id));
            if (arctian_store->is_system && arctian_store->is_system(id)) {
                lv_obj_t *bs = sbutton(r, "Sistem", s_col_btn_sec(), ADL_TEXT_DIM, 76, 32);
                lv_obj_add_state(bs, LV_STATE_DISABLED);
                lv_obj_set_style_opa(bs, LV_OPA_50, 0);
            } else {
                lv_obj_t *bd = sbutton(r, "Kaldır", s_col_btn_sec(), ADL_DANGER, 76, 32);
                lv_obj_add_event_cb(bd, s_inst_del_cb, LV_EVENT_CLICKED, (void *)spool(id));
            }
        }
    }
}

static void s_shield_pw_focus_cb(lv_event_t *e) {
    (void)e;
    if (!g_shield_pw_ta) return;
    if (!g_shield_grp) g_shield_grp = lv_group_create();
    lv_group_remove_all_objs(g_shield_grp);
    lv_group_add_obj(g_shield_grp, g_shield_pw_ta);
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, g_shield_grp);
    lv_group_focus_obj(g_shield_pw_ta);
}

static void s_shield_scan_cb(lv_event_t *e) {
    (void)e;
    s_scan_msg[0] = 0;
    s_scan_threat_path[0] = 0;
    s_scan_threat_name[0] = 0;
    s_scan_has_threat = 0;

    asi_system_t *sys = s_asi ? s_asi->system : 0;
    if (!sys || !sys->av_scan_dir) {
        scpy(s_scan_msg, sizeof(s_scan_msg), "Antivirüs tarama servisi kullanılamıyor.");
        s_page(3);
        return;
    }

    static const char *const dirs[4] = {
        "C:/indirilenler", "C:/belgeler", "C:/masaustu", "C:/apps"
    };
    int total_files = 0, total_threats = 0;
    for (int i = 0; i < 4; i++) {
        int fc = 0, tc = 0;
        char tp[192], tn[64];
        tp[0] = 0; tn[0] = 0;
        sys->av_scan_dir(dirs[i], &fc, &tc, tp, sizeof(tp), tn, sizeof(tn));
        total_files += fc;
        total_threats += tc;
        if (tc > 0 && !s_scan_threat_path[0]) {
            scpy(s_scan_threat_path, sizeof(s_scan_threat_path), tp);
            scpy(s_scan_threat_name, sizeof(s_scan_threat_name), tn[0] ? tn : "Tehdit");
        }
    }

    if (total_threats > 0) {
        s_scan_has_threat = 1;
        scpy(s_scan_msg, sizeof(s_scan_msg), "TEHDİT BULUNDU: ");
        scat(s_scan_msg, sizeof(s_scan_msg), s_scan_threat_path);
        scat(s_scan_msg, sizeof(s_scan_msg), " (");
        scat(s_scan_msg, sizeof(s_scan_msg), s_scan_threat_name);
        scat(s_scan_msg, sizeof(s_scan_msg), ")");
    } else {
        char nb[16];
        snum(nb, sizeof(nb), (unsigned)total_files);
        scpy(s_scan_msg, sizeof(s_scan_msg), nb);
        scat(s_scan_msg, sizeof(s_scan_msg), " dosya tarandı — tehdit bulunmadı");
    }
    s_page(3);
}

static void s_shield_quarantine_cb(lv_event_t *e) {
    (void)e;
    asi_system_t *sys = s_asi ? s_asi->system : 0;
    if (!sys || !sys->av_quarantine_file || !s_scan_threat_path[0]) return;
    if (sys->av_quarantine_file(s_scan_threat_path) == 0) {
        s_scan_has_threat = 0;
        scpy(s_scan_msg, sizeof(s_scan_msg), "Karantinaya alındı (C:/karantina/).");
        s_scan_threat_path[0] = 0;
        s_scan_threat_name[0] = 0;
    } else {
        scpy(s_scan_msg, sizeof(s_scan_msg), "Dosya karantinaya alınamadı.");
    }
    s_page(3);
}

static void s_shield_cd_refresh(void) {
    if (s_shield_state != SHIELD_COOLDOWN) return;
    uint64_t now_ms = (s_asi && s_asi->time && s_asi->time->ticks_ms)
                      ? s_asi->time->ticks_ms() : 0;
    uint64_t elapsed = (now_ms >= s_shield_cd_start_ms) ? (now_ms - s_shield_cd_start_ms) : 0;

    if (elapsed >= SHIELD_COOLDOWN_MS) {
        if (g_shield_cd_lbl) {
            lv_label_set_text(g_shield_cd_lbl,
                "Bekleme süresi doldu (00:00) — Kalkanı kapatabilirsiniz.");
            lv_obj_set_style_text_color(g_shield_cd_lbl, lv_color_hex(0x34D399), 0);
        }
        if (g_shield_confirm_btn) {
            lv_obj_remove_state(g_shield_confirm_btn, LV_STATE_DISABLED);
            lv_obj_set_style_opa(g_shield_confirm_btn, LV_OPA_COVER, 0);
        }
        if (g_shield_timer) {
            lv_timer_delete(g_shield_timer);
            g_shield_timer = 0;
        }
        return;
    }

    uint64_t rem_ms = SHIELD_COOLDOWN_MS - elapsed;
    uint32_t rem_s = (uint32_t)((rem_ms + 999ULL) / 1000ULL);
    if (rem_s > 600u) rem_s = 600u;
    uint32_t mm = rem_s / 60u;
    uint32_t ss = rem_s % 60u;

    if (g_shield_cd_lbl) {
        char buf[96];
        scpy(buf, sizeof(buf), "Ciddi güvenlik değişikliği — ");
        char ts[8];
        ts[0] = (char)('0' + (mm / 10u) % 10u);
        ts[1] = (char)('0' + (mm % 10u));
        ts[2] = ':';
        ts[3] = (char)('0' + (ss / 10u) % 10u);
        ts[4] = (char)('0' + (ss % 10u));
        ts[5] = 0;
        scat(buf, sizeof(buf), ts);
        scat(buf, sizeof(buf), " bekleniyor...");
        lv_label_set_text(g_shield_cd_lbl, buf);
    }
    if (g_shield_confirm_btn) {
        lv_obj_add_state(g_shield_confirm_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(g_shield_confirm_btn, LV_OPA_50, 0);
    }
}

static void s_shield_timer_cb(lv_timer_t *t) {
    (void)t;
    if (g_page != 3 || s_shield_state != SHIELD_COOLDOWN) {
        if (g_shield_timer) { lv_timer_delete(g_shield_timer); g_shield_timer = 0; }
        return;
    }
    s_shield_cd_refresh();
}

static void s_shield_start_off_cb(lv_event_t *e) {
    (void)e;
    s_shield_state = SHIELD_PASS_STEP;
    s_shield_msg[0] = 0;
    s_page(3);
}

static void s_shield_pw_verify_cb(lv_event_t *e) {
    (void)e;
    char pw[48];
    sfw_read(g_shield_pw_ta, pw, sizeof(pw));
    if (!arctian_auth_verify(pw)) {
        scpy(s_shield_msg, sizeof(s_shield_msg), "Hatalı şifre");
        s_page(3);
        return;
    }
    s_shield_msg[0] = 0;
    s_shield_cd_start_ms = (s_asi && s_asi->time && s_asi->time->ticks_ms)
                           ? s_asi->time->ticks_ms() : 0;
    s_shield_state = SHIELD_COOLDOWN;
    s_page(3);
}

static void s_shield_cancel_cb(lv_event_t *e) {
    (void)e;
    s_shield_state = SHIELD_IDLE;
    s_shield_cd_start_ms = 0;
    s_shield_msg[0] = 0;
    if (g_shield_timer) { lv_timer_delete(g_shield_timer); g_shield_timer = 0; }
    s_page(3);
}

static void s_shield_confirm_cb(lv_event_t *e) {
    (void)e;
    if (s_shield_state != SHIELD_COOLDOWN) return;
    uint64_t now_ms = (s_asi && s_asi->time && s_asi->time->ticks_ms)
                      ? s_asi->time->ticks_ms() : 0;
    uint64_t elapsed = (now_ms >= s_shield_cd_start_ms) ? (now_ms - s_shield_cd_start_ms) : 0;
    if (elapsed < SHIELD_COOLDOWN_MS) return;

    asi_system_t *sys = s_asi ? s_asi->system : 0;
    if (sys) {
        if (sys->sec_strict_set_enabled) sys->sec_strict_set_enabled(0);
        if (sys->av_set_enabled) sys->av_set_enabled(0);
    }
    sec_cfg_save(0, 0);
    s_shield_state = SHIELD_IDLE;
    s_shield_cd_start_ms = 0;
    if (g_shield_timer) { lv_timer_delete(g_shield_timer); g_shield_timer = 0; }
    scpy(s_shield_msg, sizeof(s_shield_msg), "Arctian Shield koruması kapatıldı.");
    s_page(3);
}

static void s_shield_enable_cb(lv_event_t *e) {
    (void)e;
    asi_system_t *sys = s_asi ? s_asi->system : 0;
    if (sys) {
        if (sys->sec_strict_set_enabled) sys->sec_strict_set_enabled(1);
        if (sys->av_set_enabled) sys->av_set_enabled(1);
    }
    sec_cfg_save(1, 1);
    s_shield_state = SHIELD_IDLE;
    s_shield_cd_start_ms = 0;
    scpy(s_shield_msg, sizeof(s_shield_msg), "Arctian Shield koruması yeniden etkinleştirildi.");
    s_page(3);
}

static void s_status_pill(lv_obj_t *row, const char *label, int on) {
    lv_obj_t *kl = lv_label_create(row);
    lv_label_set_text(kl, label);
    lv_obj_set_style_text_color(kl, lv_color_hex(ADL_TEXT_DIM), 0);
    if (f12) lv_obj_set_style_text_font(kl, f12, 0);
    if (s_mob_mode) {
        lv_obj_set_flex_grow(kl, 1);
        lv_label_set_long_mode(kl, LV_LABEL_LONG_WRAP);
    }

    s_pill_badge(row, on ? "AKTİF" : "KAPALI",
                 on ? 0x22C55Eu : 0xF87171u,
                 on ? (s_dark_glass() ? 0x4ADE80u : 0x15803Du) : 0xF87171u,
                 on ? 0x22C55Eu : 0xF87171u,
                 s_dark_glass() ? 56 : 32);
}

static void s_page_privacy(void) {
    s_phead(3, "Sistem \xe2\x80\xba Gizlilik ve güvenlik", "Gizlilik ve güvenlik",
            "Ekran PIN şifresi, Arctian Shield antivirüs, güvenlik duvarı ve disk şifreleme");

    s_add_lock_pin_card(g_content);

    /* 1. Arctian Shield (Siki Izin + Antivirus) */
    asi_system_t *sys = s_asi ? s_asi->system : 0;
    int strict_on = (sys && sys->sec_strict_is_enabled) ? sys->sec_strict_is_enabled() : 1;
    int av_on = (sys && sys->av_is_enabled) ? sys->av_is_enabled() : 1;

    lv_obj_t *c1 = scard(g_content);
    stitle(c1, "Arctian Shield (Güvenlik)");
    sdesc(c1, "Ring-3 sıkı izin onay kapısı ve yerleşik antivirüs koruması.");

    {
        lv_obj_t *r = srow(c1, s_mob_mode ? LV_SIZE_CONTENT : 30);
        s_status_pill(r, "Sıkı İzin Koruması (Ring-3 Onay Kapısı)", strict_on);
    }
    {
        lv_obj_t *r = srow(c1, s_mob_mode ? LV_SIZE_CONTENT : 30);
        s_status_pill(r, "Yerleşik Antivirüs (Arctian Shield)", av_on);
    }

    const char *alert = (sys && sys->av_get_last_alert) ? sys->av_get_last_alert() : "";
    if (alert && alert[0]) {
        char abuf[224];
        scpy(abuf, sizeof(abuf), "Son engellenen tehdit: ");
        scat(abuf, sizeof(abuf), alert);
        lv_obj_t *al = lv_label_create(c1);
        lv_label_set_text(al, abuf);
        lv_obj_set_style_text_color(al, lv_color_hex(0xF87171), 0);
        if (f12) lv_obj_set_style_text_font(al, f12, 0);
        lv_label_set_long_mode(al, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(al, LV_PCT(100));
    }

    if (strict_on || av_on) {
        if (s_shield_state == SHIELD_IDLE) {
            lv_obj_t *br = srow_start(c1, 44);
            lv_obj_t *boff = sbutton(br, "Güvenlik Kalkanını Kapat", ADL_DANGER, 0xFFFFFF, s_mob_mode ? -100 : 210, 38);
            lv_obj_add_event_cb(boff, s_shield_start_off_cb, LV_EVENT_CLICKED, 0);
        } else if (s_shield_state == SHIELD_PASS_STEP) {
            sdesc(c1, "Adım 1/2: Kalkanı kapatmak için hesap parolanızı doğrulayın.");
            lv_obj_t *pr = srow_start(c1, 46);
            g_shield_pw_ta = lv_textarea_create(pr);
            lv_obj_set_size(g_shield_pw_ta, s_mob_mode ? LV_PCT(100) : 220, s_mob_mode ? s_mdp(40) : 38);
            lv_textarea_set_one_line(g_shield_pw_ta, true);
            lv_textarea_set_password_mode(g_shield_pw_ta, true);
            lv_textarea_set_max_length(g_shield_pw_ta, 31);
            lv_textarea_set_placeholder_text(g_shield_pw_ta, "Hesap parolası");
            s_style_input(g_shield_pw_ta);
            lv_obj_add_event_cb(g_shield_pw_ta, s_shield_pw_focus_cb, LV_EVENT_CLICKED, 0);

            lv_obj_t *bv = sbutton(pr, "Doğrula", s_col_acc(), 0xFFFFFF, 100, 38);
            lv_obj_add_event_cb(bv, s_shield_pw_verify_cb, LV_EVENT_CLICKED, 0);
            lv_obj_t *bc = sbutton(pr, "İptal Et", s_col_btn_sec(), ADL_TEXT, 96, 38);
            lv_obj_add_event_cb(bc, s_shield_cancel_cb, LV_EVENT_CLICKED, 0);
            s_shield_pw_focus_cb(0);
        } else if (s_shield_state == SHIELD_COOLDOWN) {
            sdesc(c1, "Adım 2/2: Güvenlik kalkanını devre dışı bırakmak için 10 dakikalık zorunlu bekleme süresi işliyor.");
            g_shield_cd_lbl = lv_label_create(c1);
            lv_label_set_text(g_shield_cd_lbl, "Ciddi güvenlik değişikliği — 10:00 bekleniyor...");
            lv_obj_set_style_text_color(g_shield_cd_lbl, lv_color_hex(0xFBBF24), 0);
            if (f13) lv_obj_set_style_text_font(g_shield_cd_lbl, f13, 0);
            if (s_mob_mode) {
                lv_label_set_long_mode(g_shield_cd_lbl, LV_LABEL_LONG_WRAP);
                lv_obj_set_width(g_shield_cd_lbl, LV_PCT(100));
            }

            lv_obj_t *cr = srow_start(c1, 44);
            g_shield_confirm_btn = sbutton(cr, "Kalkanı Kapatmayı Onayla", ADL_DANGER, 0xFFFFFF, s_mob_mode ? -100 : 220, 38);
            lv_obj_add_event_cb(g_shield_confirm_btn, s_shield_confirm_cb, LV_EVENT_CLICKED, 0);
            lv_obj_t *bc = sbutton(cr, "İptal Et", s_col_btn_sec(), ADL_TEXT, s_mob_mode ? -100 : 100, 38);
            lv_obj_add_event_cb(bc, s_shield_cancel_cb, LV_EVENT_CLICKED, 0);

            s_shield_cd_refresh();
            if (!g_shield_timer) g_shield_timer = lv_timer_create(s_shield_timer_cb, 250, 0);
        }
    } else {
        lv_obj_t *br = srow_start(c1, 44);
        lv_obj_t *bon = sbutton(br, "Güvenlik Kalkanını Tekrar Aç", 0x2E7D4F, 0xFFFFFF, s_mob_mode ? -100 : 240, 38);
        lv_obj_add_event_cb(bon, s_shield_enable_cb, LV_EVENT_CLICKED, 0);
    }
    if (s_shield_msg[0]) sdesc(c1, s_shield_msg);

    /* 2. Antivirus Tarama */
    lv_obj_t *c2 = scard(g_content);
    stitle(c2, "Antivirüs Tarama");
    sdesc(c2, "C:/indirilenler, C:/belgeler, C:/masaustu ve C:/apps klasörlerini EICAR, zararlı komut ve ELF64 RWX sezgisi ile tarar.");
    lv_obj_t *sr = srow_start(c2, 44);
    lv_obj_t *bs = sbutton(sr, "Şimdi Tara", s_col_acc(), 0xFFFFFF, 130, 38);
    lv_obj_add_event_cb(bs, s_shield_scan_cb, LV_EVENT_CLICKED, 0);
    if (s_scan_has_threat && s_scan_threat_path[0]) {
        lv_obj_t *bq = sbutton(sr, "Karantinaya Al", ADL_DANGER, 0xFFFFFF, 150, 38);
        lv_obj_add_event_cb(bq, s_shield_quarantine_cb, LV_EVENT_CLICKED, 0);
    }
    if (s_scan_msg[0]) {
        lv_obj_t *ml = lv_label_create(c2);
        lv_label_set_text(ml, s_scan_msg);
        lv_obj_set_style_text_color(ml, lv_color_hex(s_scan_has_threat ? 0xF87171 : 0x34D399), 0);
        if (f12) lv_obj_set_style_text_font(ml, f12, 0);
        lv_label_set_long_mode(ml, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(ml, LV_PCT(100));
    }

    lv_obj_t *c3 = scard(g_content);
    stitle(c3, "Güvenlik Duvarı");
    sdesc(c3, "İstenmeyen portları kapatmak için kural tanımlayın. Eşleşmeyen trafik izinlidir.");
    s_page_firewall(c3);

    lv_obj_t *c4 = scard(g_content);
    stitle(c4, "Disk Şifreleme");
    asi_crypt_t *cr = s_asi ? s_asi->crypt : 0;
    int present = (cr && cr->present) ? cr->present() : 0;
    if (present) {
        sdesc(c4, "Disk AES-XTS ile şifreli. Açılışta parola sorulur. Kaldırmak için parolayı girin.");
        skv(c4, "Durum", (cr && cr->status) ? cr->status() : "Açık");
        lv_obj_t *row = srow_start(c4, 52);
        g_crypt_ta = lv_textarea_create(row);
        lv_obj_set_size(g_crypt_ta, s_mob_mode ? LV_PCT(100) : 240, s_mob_mode ? s_mdp(40) : 40);
        lv_textarea_set_one_line(g_crypt_ta, true);
        lv_textarea_set_password_mode(g_crypt_ta, true);
        lv_textarea_set_max_length(g_crypt_ta, 31);
        lv_textarea_set_placeholder_text(g_crypt_ta, "Parola");
        s_style_input(g_crypt_ta);
        lv_obj_t *b = sbutton(row, "Kaldır", ADL_DANGER, 0xFFFFFF, s_mob_mode ? -100 : 110, 40);
        lv_obj_add_event_cb(b, s_crypt_disable_cb, LV_EVENT_CLICKED, 0);
    } else {
        sdesc(c4, "Diski AES-XTS ile şifreleyin. Bir parola belirleyin; sonraki açılışlarda parola sorulur.");
        lv_obj_t *row = srow_start(c4, 52);
        g_crypt_ta = lv_textarea_create(row);
        lv_obj_set_size(g_crypt_ta, s_mob_mode ? LV_PCT(100) : 240, s_mob_mode ? s_mdp(40) : 40);
        lv_textarea_set_one_line(g_crypt_ta, true);
        lv_textarea_set_password_mode(g_crypt_ta, true);
        lv_textarea_set_max_length(g_crypt_ta, 31);
        lv_textarea_set_placeholder_text(g_crypt_ta, "Yeni parola (min 4)");
        s_style_input(g_crypt_ta);
        lv_obj_t *b = sbutton(row, "Şifrele", s_col_acc(), 0xFFFFFF, s_mob_mode ? -100 : 110, 40);
        lv_obj_add_event_cb(b, s_crypt_setup_cb, LV_EVENT_CLICKED, 0);
    }
    if (s_crypt_msg[0]) sdesc(c4, s_crypt_msg);
    if (s_shield_state != SHIELD_PASS_STEP) s_crypt_focus();
}

static void s_page_about(void) {
    s_phead(5, "Sistem \xe2\x80\xba Sistem Bilgisi", "Sistem Bilgisi",
            "Donanım mimarisi, çekirdek, bellek, güç durumu ve uygulamalar");

    s_add_sysinfo_card(g_content, 0);

    lv_obj_t *c2 = scard(g_content);
    stitle(c2, "Güç");
    sdesc(c2, "Pil ve ACPI güç kaynağı bilgileri ile oturum güç denetimleri.");
    if (s_asi && s_asi->power) {
        asi_power_t *pw = s_asi->power;
        int present = pw->present ? pw->present() : 0;
        int pct = pw->percent ? pw->percent() : -1;
        int src = pw->source ? pw->source() : ASI_POWER_AC;
        int chg = pw->charging ? pw->charging() : 0;
        char pb[16];
        if (pct >= 0) { snum(pb, sizeof(pb), (unsigned int)pct); scat(pb, sizeof(pb), "%"); }
        else scpy(pb, sizeof(pb), "--");
        skv(c2, "Güç Kaynağı", src == ASI_POWER_BATTERY ? "Pil" : "AC");
        skv(c2, "Pil", present ? pb : "Yok (AC)");
        if (present) skv(c2, "Şarj", chg ? "Şarj oluyor" : "Deşarj");
        skv(c2, "ACPI", (pw->acpi && pw->acpi()) ? "Var" : "Yok");
    }
    lv_obj_t *r = srow_start(c2, 46);
    lv_obj_t *b1 = sbutton(r, "Yeniden Başlat", s_col_acc(), 0xFFFFFF, s_mob_mode ? -100 : 170, 40);
    lv_obj_add_event_cb(b1, s_reboot_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *b2 = sbutton(r, "Kapat", ADL_DANGER, 0xFFFFFF, s_mob_mode ? -48 : 120, 40);
    lv_obj_add_event_cb(b2, s_shutdown_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *b3 = sbutton(r, "Güç Menüsü", s_col_btn_sec(), ADL_TEXT, s_mob_mode ? -48 : 140, 40);
    lv_obj_add_event_cb(b3, s_power_cb, LV_EVENT_CLICKED, 0);

#ifdef ARCTIAN_MOBILE_BUILD
    if (1) {
#else
    if (s_mob_mode) {
#endif
        lv_obj_t *r_mob = srow_start(c2, 46);
        lv_obj_t *b_fb = sbutton(r_mob, "Fastboot Moduna Geç", s_col_btn_sec(), ADL_TEXT, s_mob_mode ? -100 : 185, 40);
        lv_obj_add_event_cb(b_fb, s_fastboot_cb, LV_EVENT_CLICKED, 0);

        lv_obj_t *b_rst = sbutton(r_mob, "Fabrika Ayarlarına Döndür", 0xFF5F57u, 0xFF5F57u, s_mob_mode ? -100 : 215, 40);
        lv_obj_set_style_bg_opa(b_rst, 36, 0);
        lv_obj_set_style_bg_opa(b_rst, 64, LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(b_rst, 92, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(b_rst, 1, 0);
        lv_obj_set_style_border_color(b_rst, lv_color_hex(0xFF5F57u), 0);
        lv_obj_set_style_border_opa(b_rst, 145, 0);
        lv_obj_add_event_cb(b_rst, s_factory_reset_open_cb, LV_EVENT_CLICKED, 0);
    }

    s_apps_card();

    if (!s_mob_mode) {
        lv_obj_t *c3 = scard(g_content);
        stitle(c3, "Klavye Kısayolları");
        sdesc(c3, "Masaüstü verimliliği için yerleşik sistem kısayolları.");
        skv(c3, "Alt+Tab", "Pencere değiştir");
        skv(c3, "Ctrl+Alt+T", "Terminal aç");
        skv(c3, "Ctrl+Alt+A", "Asistan paneli");
        skv(c3, "Ctrl+Alt+F", "FPS göstergesi");
        skv(c3, "Ctrl+Alt+, / .", "Önceki / sonraki çalışma alanı");
        skv(c3, "Ctrl+C / X / V", "Kopyala / kes / yapıştır");
    }
}

/* ---- Guncelleme sekmesi ---- */
static lv_obj_t *g_upd_plan_lbl;
static lv_obj_t *g_upd_delay_lbl;
static lv_obj_t *g_upd_auto_lbl;

static int s_upd_get(const char *k, int def) {
    return (arctian_settings && arctian_settings->get_int)
           ? arctian_settings->get_int(k, def) : def;
}

static void s_upd_set(const char *k, int v) {
    if (arctian_settings && arctian_settings->set_int)
        arctian_settings->set_int(k, v);
}

static int s_hex_nib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void s_url_decode(char *out, int cap, const char *src) {
    int o = 0;
    if (cap <= 0) return;
    if (!src) { out[0] = 0; return; }
    for (int i = 0; src[i] && o < cap - 1; i++) {
        if (src[i] == '%' && src[i + 1] && src[i + 2]) {
            int hi = s_hex_nib(src[i + 1]), lo = s_hex_nib(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out[o++] = (char)((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        out[o++] = src[i];
    }
    out[o] = 0;
}

static void s_upd_plan_refresh(void) {
    if (!g_upd_plan_lbl) return;
    const update_manifest_t *m = update_manifest();
    int delay = s_upd_get("update_delay_days", 0);
    char b[180];
    scpy(b, sizeof(b), "");
    if (!m->version[0]) {
        scpy(b, sizeof(b), "Sunucu bilgisi yok. Önce 'Kontrol Et'.");
    } else if (m->released) {
        uint64_t need = (uint64_t)m->released + (uint64_t)delay * 86400ull;
        uint64_t now = 0;
        if (s_asi && s_asi->time && s_asi->time->unix_now) now = s_asi->time->unix_now();
        char nb[8];
        scpy(b, sizeof(b), "Sunucu: "); scat(b, sizeof(b), m->version);
        scat(b, sizeof(b), " | gecikme: "); snum(nb, sizeof(nb), (unsigned)delay);
        scat(b, sizeof(b), nb); scat(b, sizeof(b), " gün | ");
        if (!now) scat(b, sizeof(b), "saat yok");
        else if (now >= need) scat(b, sizeof(b), "kurulabilir");
        else {
            uint64_t kalan = (need - now + 86399) / 86400;
            scat(b, sizeof(b), "yaklaşık "); snum(nb, sizeof(nb), (unsigned)kalan);
            scat(b, sizeof(b), nb); scat(b, sizeof(b), " gün sonra kurulur");
        }
    } else {
        scpy(b, sizeof(b), "Sunucu sürümü: "); scat(b, sizeof(b), m->version);
    }
    lv_label_set_text(g_upd_plan_lbl, b);
    if (g_upd_notes_lbl) {
        if (m->notes[0]) {
            char dec[160], line[192];
            s_url_decode(dec, sizeof(dec), m->notes);
            scpy(line, sizeof(line), "Sürüm Notları: ");
            scat(line, sizeof(line), dec);
            lv_label_set_text(g_upd_notes_lbl, line);
            lv_obj_remove_flag(g_upd_notes_lbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(g_upd_notes_lbl, "");
            lv_obj_add_flag(g_upd_notes_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_upd_auto_lbl) {
        lv_label_set_text(g_upd_auto_lbl,
            s_upd_get("update_auto", 1) ? "Otomatik güncellemeler: Açık"
                                        : "Otomatik güncellemeler: Kapalı");
    }
    if (g_upd_delay_lbl) {
        char d[32], nb[8];
        snum(nb, sizeof(nb), (unsigned)delay);
        scpy(d, sizeof(d), "Gecikme: "); scat(d, sizeof(d), nb); scat(d, sizeof(d), " gün");
        lv_label_set_text(g_upd_delay_lbl, d);
    }
}

static void s_upd_delay_cb(lv_event_t *e) {
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int v = s_upd_get("update_delay_days", 0) + delta;
    if (v < 0) v = 0;
    if (v > 30) v = 30;
    s_upd_set("update_delay_days", v);
    s_upd_plan_refresh();
}

static void s_upd_apply_cb2(lv_event_t *e) {
    (void)e;
    if (update_ready()) {
        update_install_now();
        s_upd_refresh();
    } else {
        s_upd_start(1);
    }
    s_upd_plan_refresh();
}

static void s_page_update(void) {
    s_phead(4, "Sistem \xe2\x80\xba Güncelleme", "Güncelleme",
            "Otomatik OTA güncellemeleri, gecikme politikası ve yuva durumu");
    lv_obj_t *c = scard(g_content);
    stitle(c, "Otomatik Güncelleme");
    sdesc(c, "Açıkken sistem yeni sürümü kendisi indirir ve uygun anda kurar. "
             "Kurulum kapanış veya açılışta yapılır; indirme masaüstünü kilitlemez.");
    g_upd_auto_lbl = lv_label_create(c);
    lv_obj_set_style_text_color(g_upd_auto_lbl, lv_color_hex(ADL_TEXT), 0);
    if (f12) lv_obj_set_style_text_font(g_upd_auto_lbl, f12, 0);
    s_add_toggle_desc(c, "Otomatik güncellemeler",
                      "Arka planda yeni OTA paketlerini otomatik denetle ve indir",
                      "update_auto", 1);

    lv_obj_t *c2 = scard(g_content);
    stitle(c2, "Gecikme");
    sdesc(c2, "Yayınlandıktan kaç gün sonra kurulsun? 0 = sonraki kapanış veya açılış.");
    g_upd_delay_lbl = lv_label_create(c2);
    lv_obj_set_style_text_color(g_upd_delay_lbl, lv_color_hex(ADL_TEXT), 0);
    if (f13) lv_obj_set_style_text_font(g_upd_delay_lbl, f13, 0);
    lv_obj_t *r = srow_start(c2, 46);
    lv_obj_t *m10 = sbutton(r, "-10", s_col_btn_sec(), ADL_TEXT, 70, 40);
    lv_obj_add_event_cb(m10, s_upd_delay_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-10);
    lv_obj_t *m1 = sbutton(r, "-1", s_col_btn_sec(), ADL_TEXT, 60, 40);
    lv_obj_add_event_cb(m1, s_upd_delay_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_t *p1 = sbutton(r, "+1", s_col_btn_sec(), ADL_TEXT, 60, 40);
    lv_obj_add_event_cb(p1, s_upd_delay_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    lv_obj_t *p10 = sbutton(r, "+10", s_col_btn_sec(), ADL_TEXT, 70, 40);
    lv_obj_add_event_cb(p10, s_upd_delay_cb, LV_EVENT_CLICKED, (void *)(intptr_t)10);

    lv_obj_t *c3 = scard(g_content);
    stitle(c3, "Durum");
    sdesc(c3, "Etkin A/B sistem yuvası, sunucu adresi ve imza doğrulama durumu.");
    skv(c3, "Kurulu Sürüm", update_applied_version());
    skv(c3, "Derleme", update_current_version());
    skv(c3, "Aktif Yuva", (slot_active() == SLOT_B) ? "Slot B" : "Slot A");
    skv(c3, "Sunucu", update_base_url());
    skv(c3, "Manifesto İmzası", update_manifest_verified() ? "Geçerli" : "Yok");
    skv(c3, "Hazır Paket", update_ready() ? "Var" : "Yok");
    g_upd_plan_lbl = lv_label_create(c3);
    lv_obj_set_style_text_color(g_upd_plan_lbl, lv_color_hex(ADL_TEXT_DIM), 0);
    if (f12) lv_obj_set_style_text_font(g_upd_plan_lbl, f12, 0);
    g_upd_notes_lbl = lv_label_create(c3);
    lv_obj_set_width(g_upd_notes_lbl, LV_PCT(100));
    lv_label_set_long_mode(g_upd_notes_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(g_upd_notes_lbl, lv_color_hex(ADL_TEXT), 0);
    if (f12) lv_obj_set_style_text_font(g_upd_notes_lbl, f12, 0);
    g_upd_msg = lv_label_create(c3);
    lv_obj_set_style_text_color(g_upd_msg, lv_color_hex(ADL_TEXT), 0);
    if (f12) lv_obj_set_style_text_font(g_upd_msg, f12, 0);
    g_upd_bar = lv_bar_create(c3);
    lv_obj_set_size(g_upd_bar, LV_PCT(100), 8);
    lv_bar_set_range(g_upd_bar, 0, 100);
    lv_obj_set_style_bg_color(g_upd_bar, lv_color_hex(s_col_inp()), LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_upd_bar, lv_color_hex(s_col_acc()), LV_PART_INDICATOR);
    lv_obj_add_flag(g_upd_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *r2 = srow_start(c3, 46);
    lv_obj_t *b1 = sbutton(r2, "Kontrol Et", s_col_acc(), 0xFFFFFF, 150, 40);
    lv_obj_add_event_cb(b1, s_upd_check_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *b2 = sbutton(r2, "Kur", s_col_btn_sec(), ADL_TEXT, 110, 40);
    lv_obj_add_event_cb(b2, s_upd_apply_cb2, LV_EVENT_CLICKED, 0);
    sdesc(c3, "\"Kur\" gecikmeyi yok sayar: bu kullanıcı kararıdır.");
    s_upd_refresh();
    s_upd_plan_refresh();
}

/* ---- Kullanici Hesaplari (g_page == 6) ---- */
static void s_acc_focus_cb(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    if (!ta) return;
    if (!g_acc_grp) g_acc_grp = lv_group_create();
    lv_group_remove_all_objs(g_acc_grp);
    lv_group_add_obj(g_acc_grp, ta);
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, g_acc_grp);
    lv_group_focus_obj(ta);
}

static void s_acc_add_cb(lv_event_t *e) {
    (void)e;
    char nm[32], pw[40];
    sfw_read(g_acc_user, nm, sizeof(nm));
    sfw_read(g_acc_pw, pw, sizeof(pw));
    if (!nm[0]) {
        scpy(s_acc_msg, sizeof(s_acc_msg), "Kullanıcı adı boş olamaz.");
        s_page(6);
        return;
    }
    int rc = arctian_auth_create_user(nm, pw[0] ? pw : 0);
    if (rc == 0) scpy(s_acc_msg, sizeof(s_acc_msg), "Hesap oluşturuldu.");
    else scpy(s_acc_msg, sizeof(s_acc_msg), "Hesap oluşturulamadı (zaten var veya sınır aşıldı).");
    s_page(6);
}

static void s_acc_passwd_cb(lv_event_t *e) {
    (void)e;
    char p1[40], p2[40];
    sfw_read(g_pw_new1, p1, sizeof(p1));
    sfw_read(g_pw_new2, p2, sizeof(p2));
    const char *cur = arctian_auth_current();
    if (!cur || !cur[0]) cur = arctian_auth_username();
    if (!cur || !cur[0]) {
        scpy(s_acc_msg, sizeof(s_acc_msg), "Aktif kullanıcı bulunamadı.");
        s_page(6);
        return;
    }
    int rc = arctian_auth_set_password_for(cur, p1, p2);
    if (rc == 0) scpy(s_acc_msg, sizeof(s_acc_msg), "Parola güncellendi.");
    else scpy(s_acc_msg, sizeof(s_acc_msg), "Parolalar uyuşmuyor veya geçersiz.");
    s_page(6);
}

static void s_page_accounts(void) {
    s_phead(6, "Sistem \xe2\x80\xba Hesaplar", "Kullanıcı Hesapları",
            "Kayıtlı yerel kullanıcılar, yeni hesap oluşturma ve parola değiştirme");
    const char *cur = arctian_auth_current();
    if (!cur || !cur[0]) cur = arctian_auth_username();

    lv_obj_t *c1 = scard(g_content);
    stitle(c1, "Kayıtlı Kullanıcılar");
    sdesc(c1, "Sistemde tanımlı kullanıcı hesapları ve UID bilgileri.");
    int n = arctian_auth_user_count();
    if (n <= 0) {
        sdesc(c1, "Henüz kayıtlı kullanıcı yok.");
    } else {
        for (int i = 0; i < n; i++) {
            const char *un = arctian_auth_user_name(i);
            uint32_t uid = arctian_auth_user_uid(i);
            int has_pw = arctian_auth_user_has_password(i);
            char left[64], right[40], nb[12];
            scpy(left, sizeof(left), un);
            if (cur && seq(un, cur)) scat(left, sizeof(left), "  (aktif)");
            snum(nb, sizeof(nb), (unsigned)uid);
            scpy(right, sizeof(right), "UID "); scat(right, sizeof(right), nb);
            scat(right, sizeof(right), has_pw ? " · Parolalı" : " · Parolasız");
            skv(c1, left, right);
        }
    }

    lv_obj_t *c2 = scard(g_content);
    stitle(c2, "Yeni Kullanıcı Ekle");
    sdesc(c2, "Kendi ev klasörüne (C:/Users/<ad>) sahip yeni yerel hesap oluşturun.");
    lv_obj_t *r1 = srow_start(c2, 46);
    g_acc_user = lv_textarea_create(r1);
    lv_obj_set_size(g_acc_user, s_mob_mode ? LV_PCT(100) : 180, s_mob_mode ? s_mdp(40) : 38);
    lv_textarea_set_one_line(g_acc_user, true);
    lv_textarea_set_max_length(g_acc_user, 24);
    lv_textarea_set_placeholder_text(g_acc_user, "Kullanıcı adı");
    s_style_input(g_acc_user);
    lv_obj_add_event_cb(g_acc_user, s_acc_focus_cb, LV_EVENT_CLICKED, 0);

    g_acc_pw = lv_textarea_create(r1);
    lv_obj_set_size(g_acc_pw, s_mob_mode ? LV_PCT(100) : 180, s_mob_mode ? s_mdp(40) : 38);
    lv_textarea_set_one_line(g_acc_pw, true);
    lv_textarea_set_password_mode(g_acc_pw, true);
    lv_textarea_set_max_length(g_acc_pw, 31);
    lv_textarea_set_placeholder_text(g_acc_pw, "Parola (isteğe bağlı)");
    s_style_input(g_acc_pw);
    lv_obj_add_event_cb(g_acc_pw, s_acc_focus_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *badd = sbutton(r1, "Kullanıcı Ekle", s_col_acc(), 0xFFFFFF, s_mob_mode ? -100 : 140, 38);
    lv_obj_add_event_cb(badd, s_acc_add_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *c3 = scard(g_content);
    stitle(c3, "Oturum Parolası Değiştir");
    sdesc(c3, "Aktif kullanıcı hesabı için yeni parola belirleyin.");
    lv_obj_t *r2 = srow_start(c3, 46);
    g_pw_new1 = lv_textarea_create(r2);
    lv_obj_set_size(g_pw_new1, s_mob_mode ? LV_PCT(100) : 180, s_mob_mode ? s_mdp(40) : 38);
    lv_textarea_set_one_line(g_pw_new1, true);
    lv_textarea_set_password_mode(g_pw_new1, true);
    lv_textarea_set_max_length(g_pw_new1, 31);
    lv_textarea_set_placeholder_text(g_pw_new1, "Yeni parola");
    s_style_input(g_pw_new1);
    lv_obj_add_event_cb(g_pw_new1, s_acc_focus_cb, LV_EVENT_CLICKED, 0);

    g_pw_new2 = lv_textarea_create(r2);
    lv_obj_set_size(g_pw_new2, s_mob_mode ? LV_PCT(100) : 180, s_mob_mode ? s_mdp(40) : 38);
    lv_textarea_set_one_line(g_pw_new2, true);
    lv_textarea_set_password_mode(g_pw_new2, true);
    lv_textarea_set_max_length(g_pw_new2, 31);
    lv_textarea_set_placeholder_text(g_pw_new2, "Parola (tekrar)");
    s_style_input(g_pw_new2);
    lv_obj_add_event_cb(g_pw_new2, s_acc_focus_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *bpw = sbutton(r2, "Parola Belirle", s_col_acc(), 0xFFFFFF, s_mob_mode ? -100 : 140, 38);
    lv_obj_add_event_cb(bpw, s_acc_passwd_cb, LV_EVENT_CLICKED, 0);

    if (s_acc_msg[0]) sdesc(c3, s_acc_msg);
}

/* ---- Ayarlarda Arama ---- */
typedef struct {
    const char *title;
    const char *keywords;
    int         page;
    uint8_t     desktop_only;
} s_search_item_t;

static const s_search_item_t s_search_items[] = {
    { "Uygulama Teması (Koyu Cam / Açık / Yüksek Kontrast)", "tema acik koyu cam yuksek kontrast sistem gorunum", 0, 0 },
    { "Vurgu Rengi", "vurgu renk accent mavi", 0, 0 },
    { "Yuvarlak Pencere Köşeleri", "yuvarlak pencere kose", 0, 1 },
    { "Yazı Boyutu ve Yoğunluk", "yazi boyut olcek font yogunluk", 0, 0 },
    { "Ekran Parlaklığı", "parlaklik ekran bright isik", 0, 0 },
    { "Ekran ve Kilit (Zaman Aşımı, Kilit Ekranı)", "ekran zaman asimi kilit uyandirma timeout lockscreen", 0, 0 },
    { "Ekran Şifresi (PIN)", "ekran sifresi pin kilit sifre passcode lock_pin", 3, 0 },
    { "Ses Seviyesi", "ses audio volume hoparlor", 0, 0 },
    { "Erişilebilirlik (Kontrast, Hareket)", "erisilebilirlik kontrast hareket", 0, 0 },
    { "Arka Plan Duvar Kağıdı", "arka plan duvar kagidi wallpaper", 0, 0 },
    { "Ekran Çözünürlüğü", "cozunurluk ekran resolution 1280 1920", 0, 1 },
    { "Ağ Bağlantısı ve DHCP", "ag internet wifi ethernet ip dns gecit dhcp", 1, 0 },
    { "Saat Dilimi (UTC)", "saat dilimi timezone utc istanbul", 2, 0 },
    { "Görev Çubuğu, Saat ve Klavye Düzeni", "gorev cubugu saat 24 klavye turkce calisma alani", 2, 1 },
    { "Arctian Shield ve Antivirüs", "arctian shield antivirus tarama karantina guvenlik kalkan izin", 3, 0 },
    { "Güvenlik Duvarı", "guvenlik duvari firewall port tcp udp", 3, 0 },
    { "Disk Şifreleme (AES-XTS)", "disk sifreleme parola gizlilik guvenlik", 3, 0 },
    { "Sistem Güncelleme", "guncelleme ota otomatik surum", 4, 0 },
    { "Sistem Bilgisi, Güç ve Uygulamalar", "hakkinda sistem bilgisi cekirdek mimari arm64 amd64 tema bellek ram ekran guc pil acpi uygulama paket", 5, 0 },
    { "Kullanıcı Hesapları ve Parola", "kullanici hesap parola sifre ekle", 6, 0 },
};

static void s_mob_set_view(int view);
static void s_mob_open_page(int p);
static void s_rebuild_ui(void);

static void s_mob_rebuild_timer_cb(lv_timer_t *t) {
    (void)t;
    g_rebuild_timer = 0;
    s_mob_dirty_theme = 0;
    if (g_win) s_rebuild_ui();
}

static void s_jump_page_cb(lv_event_t *e) {
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    s_search_q[0] = 0;
    if (g_search_ta) lv_textarea_set_text(g_search_ta, "");
    if (s_mob_mode) {
        s_mob_open_page(p);
    } else {
        s_page(p);
    }
}

static void s_mob_render_search(const char *q) {
    if (!g_mob_cat_card || !g_mob_search_card) return;
    if (!q || !q[0]) {
        lv_obj_set_hidden(g_mob_search_card, true);
        lv_obj_set_hidden(g_mob_cat_card, false);
        lv_obj_clean(g_mob_search_card);
        return;
    }
    lv_obj_set_hidden(g_mob_cat_card, true);
    lv_obj_set_hidden(g_mob_search_card, false);
    lv_obj_clean(g_mob_search_card);

    int n_items = (int)(sizeof(s_search_items) / sizeof(s_search_items[0]));
    int hits = 0;
    for (int i = 0; i < n_items; i++) {
        if (s_mob_mode && s_search_items[i].desktop_only) continue;
        if (!s_has_ci(s_search_items[i].title, q) &&
            !s_has_ci(s_search_items[i].keywords, q) &&
            !s_has_ci(g_nav_labels[s_search_items[i].page], q)) continue;
        hits++;
        lv_obj_t *r = lv_button_create(g_mob_search_card);
        lv_obj_set_width(r, LV_PCT(100));
        lv_obj_set_height(r, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(r, 0, 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(r, lv_color_hex(s_col_nav_hov()), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, 22, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(s_col_hair()), 0);
        lv_obj_set_style_border_opa(r, s_opa_hair(), 0);
        lv_obj_set_style_shadow_width(r, 0, 0);
        lv_obj_set_style_pad_hor(r, s_mdp(16), 0);
        lv_obj_set_style_pad_ver(r, s_mdp(12), 0);
        lv_obj_set_style_pad_row(r, s_mdp(2), 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_add_event_cb(r, s_jump_page_cb, LV_EVENT_CLICKED, (void *)(intptr_t)s_search_items[i].page);

        lv_obj_t *tl = lv_label_create(r);
        lv_label_set_text(tl, s_search_items[i].title);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(tl, LV_PCT(100));
        lv_obj_set_style_text_color(tl, lv_color_hex(ADL_TEXT), 0);
        if (f13) lv_obj_set_style_text_font(tl, f13, 0);

        lv_obj_t *pl = lv_label_create(r);
        lv_label_set_text(pl, g_nav_labels[s_search_items[i].page]);
        lv_obj_set_style_text_color(pl, lv_color_hex(s_col_acc()), 0);
        if (f12) lv_obj_set_style_text_font(pl, f12, 0);
    }
    if (hits == 0) {
        lv_obj_t *empty = lv_label_create(g_mob_search_card);
        lv_label_set_text(empty, "Eşleşen ayar bulunamadı.");
        lv_obj_set_style_text_color(empty, lv_color_hex(ADL_TEXT_DIM), 0);
        if (f13) lv_obj_set_style_text_font(empty, f13, 0);
        lv_obj_set_style_pad_all(empty, s_mdp(18), 0);
    }
}

static void s_render_search(const char *q) {
    s_content_clear();
    s_phead(S_NPAGES, "Ayarlar \xe2\x80\xba Arama", "Arama Sonuçları",
            "Eşleşen ayar kategorisine tek tıkla geçin");
    lv_obj_t *c = scard(g_content);
    int n_items = (int)(sizeof(s_search_items) / sizeof(s_search_items[0]));
    int hits = 0;
    for (int i = 0; i < n_items; i++) {
        if (!s_has_ci(s_search_items[i].title, q) &&
            !s_has_ci(s_search_items[i].keywords, q) &&
            !s_has_ci(g_nav_labels[s_search_items[i].page], q)) continue;
        hits++;
        lv_obj_t *r = srow(c, 44);
        lv_obj_t *col = lv_obj_create(r);
        lv_obj_remove_style_all(col);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *tl = lv_label_create(col);
        lv_label_set_text(tl, s_search_items[i].title);
        lv_obj_set_style_text_color(tl, lv_color_hex(ADL_TEXT), 0);
        if (f13) lv_obj_set_style_text_font(tl, f13, 0);

        lv_obj_t *pl = lv_label_create(col);
        lv_label_set_text(pl, g_nav_labels[s_search_items[i].page]);
        lv_obj_set_style_text_color(pl, lv_color_hex(ADL_TEXT_DIM), 0);
        if (f12) lv_obj_set_style_text_font(pl, f12, 0);

        lv_obj_t *b = sbutton(r, "Git", s_col_acc(), 0xFFFFFF, 72, 32);
        lv_obj_add_event_cb(b, s_jump_page_cb, LV_EVENT_CLICKED, (void *)(intptr_t)s_search_items[i].page);
    }
    if (hits == 0) {
        sdesc(c, "Eşleşen ayar bulunamadı.");
    }
}

static void s_search_changed_cb(lv_event_t *e) {
    (void)e;
    if (!g_search_ta) return;
    scpy(s_search_q, sizeof(s_search_q), lv_textarea_get_text(g_search_ta));
    if (s_mob_mode) {
        s_mob_render_search(s_search_q);
        return;
    }
    if (s_search_q[0]) s_render_search(s_search_q);
    else s_page(g_page);
}

static void s_search_click_cb(lv_event_t *e) {
    (void)e;
    if (!g_search_ta) return;
    if (!g_search_grp) g_search_grp = lv_group_create();
    lv_group_remove_all_objs(g_search_grp);
    lv_group_add_obj(g_search_grp, g_search_ta);
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, g_search_grp);
    lv_group_focus_obj(g_search_ta);
}

static void s_page(int p) {
    if (!g_win || !g_content) return;
    if (p < 0 || p >= S_NPAGES) p = 0;
    g_page = p;
    s_pool_n = 0;
    g_bright_lbl = 0; g_vol_lbl = 0; g_scale_lbl = 0;
    g_crypt_ta = 0;
    g_fw_port = 0; g_fw_name = 0; g_fw_dir = 0; g_fw_proto = 0; g_fw_action = 0; g_fw_ip = 0;
    g_acc_user = 0; g_acc_pw = 0; g_pw_new1 = 0; g_pw_new2 = 0;
    if (g_upd_timer) { lv_timer_delete(g_upd_timer); g_upd_timer = 0; }
    if (g_shield_timer) { lv_timer_delete(g_shield_timer); g_shield_timer = 0; }
    g_shield_pw_ta = 0; g_shield_cd_lbl = 0; g_shield_confirm_btn = 0;
    g_upd_msg = 0; g_upd_bar = 0; g_upd_plan_lbl = 0; g_upd_delay_lbl = 0; g_upd_auto_lbl = 0; g_upd_notes_lbl = 0;
    if (g_crypt_group) lv_group_remove_all_objs(g_crypt_group);
    if (g_acc_grp) lv_group_remove_all_objs(g_acc_grp);
    if (g_shield_grp) lv_group_remove_all_objs(g_shield_grp);
    {
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, 0);
    }
    s_content_clear();
    s_nav_active();
    switch (p) {
        case 0: s_page_view(); break;
        case 1: s_page_network(); break;
        case 2: s_page_notify(); break;
        case 3: s_page_privacy(); break;
        case 4: s_page_update(); break;
        case 5: s_page_about(); break;
        default: s_page_accounts(); break;
    }
}

static void s_build_nav(void) {
    g_nav = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_nav);
    lv_obj_set_size(g_nav, s_nav_w(), LV_PCT(100));
    lv_obj_set_style_bg_color(g_nav, lv_color_hex(s_col_nav_bg()), 0);
    lv_obj_set_style_bg_opa(g_nav, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_nav, 1, 0);
    lv_obj_set_style_border_side(g_nav, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_color(g_nav, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(g_nav, s_opa_card_brd(), 0);
    lv_obj_set_style_pad_hor(g_nav, dk_s(10), 0);
    lv_obj_set_style_pad_top(g_nav, dk_s(12), 0);
    lv_obj_set_style_pad_bottom(g_nav, dk_s(12), 0);
    lv_obj_set_style_pad_row(g_nav, dk_s(5), 0);
    lv_obj_set_flex_flow(g_nav, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(g_nav, LV_OBJ_FLAG_SCROLLABLE);

    const char *uname = arctian_auth_current();
    if (!uname || !uname[0]) uname = arctian_auth_username();
    if (!uname || !uname[0]) uname = "Kullanıcı";

    char initial[5];
    unsigned char c0 = (unsigned char)uname[0];
    if (c0 < 0x80) {
        initial[0] = (c0 >= 'a' && c0 <= 'z') ? (char)(c0 - 32) : (char)c0;
        initial[1] = 0;
    } else {
        int nb = (c0 >= 0xF0) ? 4 : (c0 >= 0xE0) ? 3 : 2;
        int k = 0;
        for (; k < nb && uname[k]; k++) initial[k] = uname[k];
        initial[k] = 0;
    }

    lv_obj_t *av = lv_obj_create(g_nav);
    lv_obj_remove_style_all(av);
    lv_obj_set_size(av, LV_PCT(100), dk_s(62));
    lv_obj_set_style_radius(av, dk_s(20), 0);
    lv_obj_set_style_bg_color(av, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(av, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(av, 1, 0);
    lv_obj_set_style_border_color(av, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(av, s_opa_card_brd(), 0);
    lv_obj_remove_flag(av, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(av, dk_s(12), 0);
    lv_obj_set_style_pad_column(av, dk_s(10), 0);
    lv_obj_set_flex_flow(av, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(av, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *avc = lv_obj_create(av);
    lv_obj_remove_style_all(avc);
    lv_obj_set_size(avc, dk_s(36), dk_s(36));
    lv_obj_set_style_radius(avc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(avc, lv_color_hex(s_col_acc()), 0);
    lv_obj_set_style_bg_opa(avc, s_dark_glass() ? 45 : 34, 0);
    lv_obj_set_style_border_width(avc, 1, 0);
    lv_obj_set_style_border_color(avc, lv_color_hex(s_col_acc()), 0);
    lv_obj_set_style_border_opa(avc, 110, 0);
    lv_obj_remove_flag(avc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *avl = lv_label_create(avc);
    lv_label_set_text(avl, initial);
    lv_obj_set_style_text_color(avl, lv_color_hex(s_dark_glass() ? 0xDBE7FF : s_col_acc()), 0);
    if (f13) lv_obj_set_style_text_font(avl, f13, 0);
    lv_obj_center(avl);

    lv_obj_t *avcol = lv_obj_create(av);
    lv_obj_remove_style_all(avcol);
    lv_obj_set_height(avcol, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(avcol, 1);
    lv_obj_remove_flag(avcol, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(avcol, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *avn = lv_label_create(avcol);
    lv_label_set_text(avn, uname);
    lv_label_set_long_mode(avn, LV_LABEL_LONG_DOT);
    lv_obj_set_width(avn, LV_PCT(100));
    lv_obj_set_style_text_color(avn, lv_color_hex(ADL_TEXT), 0);
    if (f13) lv_obj_set_style_text_font(avn, f13, 0);
    lv_obj_t *avs = lv_label_create(avcol);
    lv_label_set_text(avs, "Yerel hesap");
    lv_obj_set_style_text_color(avs, lv_color_hex(ADL_TEXT_DIM), 0);
    if (f12) lv_obj_set_style_text_font(avs, f12, 0);

    lv_obj_t *sb = lv_obj_create(g_nav);
    lv_obj_remove_style_all(sb);
    lv_obj_set_size(sb, LV_PCT(100), dk_s(38));
    lv_obj_set_style_radius(sb, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(sb, lv_color_hex(s_col_inp()), 0);
    lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sb, 1, 0);
    lv_obj_set_style_border_color(sb, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(sb, s_dark_glass() ? 140 : 185, 0);
    lv_obj_set_style_margin_top(sb, dk_s(4), 0);
    lv_obj_set_style_margin_bottom(sb, dk_s(6), 0);
    lv_obj_remove_flag(sb, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_left(sb, dk_s(14), 0);
    lv_obj_set_style_pad_right(sb, dk_s(10), 0);
    lv_obj_set_style_pad_column(sb, dk_s(8), 0);
    lv_obj_set_flex_flow(sb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sb, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_svg_icon(sb, "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"2\"><circle cx=\"11\" cy=\"11\" r=\"7\"/><path d=\"M20 20l-4-4\"/></svg>", 14);

    g_search_ta = lv_textarea_create(sb);
    lv_obj_remove_style_all(g_search_ta);
    lv_textarea_set_one_line(g_search_ta, true);
    lv_textarea_set_max_length(g_search_ta, 40);
    lv_textarea_set_placeholder_text(g_search_ta, "Ayarlarda ara...");
    lv_obj_set_flex_grow(g_search_ta, 1);
    lv_obj_set_height(g_search_ta, dk_s(24));
    lv_obj_set_style_text_color(g_search_ta, lv_color_hex(ADL_TEXT), 0);
    lv_obj_set_style_text_color(g_search_ta, lv_color_hex(ADL_TEXT_DIM), LV_PART_TEXTAREA_PLACEHOLDER);
    if (f12) lv_obj_set_style_text_font(g_search_ta, f12, 0);
    lv_obj_add_event_cb(g_search_ta, s_search_changed_cb, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(g_search_ta, s_search_click_cb, LV_EVENT_CLICKED, 0);

    for (int i = 0; i < S_NPAGES; i++) {
        lv_obj_t *b = lv_button_create(g_nav);
        lv_obj_set_size(b, LV_PCT(100), dk_s(40));
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(s_col_nav_hov()), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(b, 14, LV_STATE_HOVERED);
        lv_obj_set_style_bg_color(b, lv_color_hex(s_col_nav_hov()), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, 24, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_left(b, dk_s(12), 0);
        lv_obj_set_style_pad_right(b, dk_s(12), 0);
        lv_obj_set_style_pad_column(b, dk_s(10), 0);

        lv_obj_t *rod = lv_obj_create(b);
        lv_obj_remove_style_all(rod);
        lv_obj_set_size(rod, 3, dk_s(18));
        lv_obj_set_style_radius(rod, 2, 0);
        lv_obj_set_style_bg_color(rod, lv_color_hex(s_col_acc()), 0);
        lv_obj_set_style_bg_opa(rod, LV_OPA_TRANSP, 0);
        g_nav_rod[i] = rod;

        s_svg_icon(b, g_nav_icons[i], 16);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, g_nav_labels[i]);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_flex_grow(l, 1);
        lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT_DIM), 0);
        if (f13) lv_obj_set_style_text_font(l, f13, 0);
        lv_obj_add_event_cb(b, s_nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        g_nav_btns[i] = b;
        g_nav_lbl[i] = l;
    }

    s_nav_icon_n = s_icon_n;
}

static void s_build_content(void) {
    g_content = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_content);
    lv_obj_set_height(g_content, LV_PCT(100));
    lv_obj_set_flex_grow(g_content, 1);
    lv_obj_set_style_bg_color(g_content, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(g_content, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_ver(g_content, dk_s(20), 0);
    lv_obj_set_style_pad_hor(g_content, dk_s(24), 0);
    lv_obj_set_style_pad_row(g_content, dk_s(14), 0);
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scroll_dir(g_content, LV_DIR_VER);
}

static void s_mob_set_view(int view) {
    s_mob_view = view ? 1 : 0;
    if (!s_mob_mode) return;
    if (g_mob_list) lv_obj_set_hidden(g_mob_list, s_mob_view != 0);
    if (g_mob_detail_wrap) lv_obj_set_hidden(g_mob_detail_wrap, s_mob_view != 1);
}

static void s_mob_open_page(int p) {
    if (p < 0 || p >= S_NPAGES) p = 0;
    g_page = p;
    s_search_q[0] = 0;
    if (g_search_ta) lv_textarea_set_text(g_search_ta, "");
    if (g_mob_search_card && g_mob_cat_card) {
        lv_obj_set_hidden(g_mob_search_card, true);
        lv_obj_set_hidden(g_mob_cat_card, false);
        lv_obj_clean(g_mob_search_card);
    }
    if (g_mob_top_title) lv_label_set_text(g_mob_top_title, g_nav_labels[p]);
    s_mob_set_view(1);
    s_page(p);
    if (g_content) lv_obj_scroll_to_y(g_content, 0, LV_ANIM_OFF);
}

static void s_mob_cat_cb(lv_event_t *e) {
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    s_mob_open_page(p);
}

static void s_mob_back_cb(lv_event_t *e) {
    (void)e;
    {
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, 0);
    }
    if (g_upd_timer) { lv_timer_delete(g_upd_timer); g_upd_timer = 0; }
    if (g_shield_timer) { lv_timer_delete(g_shield_timer); g_shield_timer = 0; }
    s_mob_set_view(0);
    if (s_mob_dirty_theme) {
        if (g_rebuild_timer) { lv_timer_delete(g_rebuild_timer); g_rebuild_timer = 0; }
        g_rebuild_timer = lv_timer_create(s_mob_rebuild_timer_cb, 1, 0);
        lv_timer_set_repeat_count(g_rebuild_timer, 1);
    }
}

static void s_mob_build_ui(void) {
    int st_h = mobile_shell_is_active() ? mobile_shell_status_h() : 0;
    int nav_h = mobile_shell_is_active() ? mobile_shell_nav_h() : 0;
    if (mobile_shell_is_active()) {
        lv_obj_add_flag(g_win, LV_OBJ_FLAG_USER_4);
    }

    lv_obj_set_flex_flow(g_win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_win, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_bg_color(g_win, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(g_win, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(g_win, 0, 0);
    lv_obj_set_style_pad_row(g_win, 0, 0);
    lv_obj_set_style_pad_column(g_win, 0, 0);

    /* ---- View 0: Main Settings List ---- */
    g_mob_list = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_mob_list);
    lv_obj_set_width(g_mob_list, LV_PCT(100));
    lv_obj_set_flex_grow(g_mob_list, 1);
    lv_obj_set_style_bg_color(g_mob_list, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(g_mob_list, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(g_mob_list, s_mdp(16), 0);
    lv_obj_set_style_pad_top(g_mob_list, st_h + s_mdp(12), 0);
    lv_obj_set_style_pad_bottom(g_mob_list, nav_h + s_mdp(20), 0);
    lv_obj_set_style_pad_row(g_mob_list, s_mdp(14), 0);
    lv_obj_set_flex_flow(g_mob_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_mob_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scroll_dir(g_mob_list, LV_DIR_VER);

    /* Baslik: Ayarlar (Arctian OS Mobile) */
    lv_obj_t *title_lbl = lv_label_create(g_mob_list);
    lv_label_set_text(title_lbl, "Ayarlar");
    lv_obj_set_style_text_color(title_lbl, lv_color_hex(ADL_TEXT), 0);
    if (f26) lv_obj_set_style_text_font(title_lbl, f26, 0);
    lv_obj_set_style_pad_left(title_lbl, s_mdp(6), 0);

    /* User Profile Card (arctian / Yerel hesap) */
    const char *uname = arctian_auth_current();
    if (!uname || !uname[0]) uname = arctian_auth_username();
    if (!uname || !uname[0]) uname = "arctian";

    char initial[5];
    unsigned char c0 = (unsigned char)uname[0];
    if (c0 < 0x80) {
        initial[0] = (c0 >= 'a' && c0 <= 'z') ? (char)(c0 - 32) : (char)c0;
        initial[1] = 0;
    } else {
        int nb = (c0 >= 0xF0) ? 4 : (c0 >= 0xE0) ? 3 : 2;
        int k = 0;
        for (; k < nb && uname[k]; k++) initial[k] = uname[k];
        initial[k] = 0;
    }

    lv_obj_t *av = lv_button_create(g_mob_list);
    lv_obj_set_size(av, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(av, s_mdp(24), 0);
    lv_obj_set_style_bg_color(av, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(av, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(av, lv_color_hex(s_col_nav_hov()), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(av, 22, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(av, 1, 0);
    lv_obj_set_style_border_color(av, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(av, s_opa_card_brd(), 0);
    lv_obj_set_style_shadow_width(av, 0, 0);
    lv_obj_set_style_pad_hor(av, s_mdp(16), 0);
    lv_obj_set_style_pad_ver(av, s_mdp(14), 0);
    lv_obj_set_style_pad_column(av, s_mdp(14), 0);
    lv_obj_set_flex_flow(av, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(av, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(av, s_mob_cat_cb, LV_EVENT_CLICKED, (void *)(intptr_t)6);

    lv_obj_t *avc = lv_obj_create(av);
    lv_obj_remove_style_all(avc);
    lv_obj_set_size(avc, s_mdp(46), s_mdp(46));
    lv_obj_set_style_radius(avc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(avc, lv_color_hex(s_col_acc()), 0);
    lv_obj_set_style_bg_opa(avc, s_dark_glass() ? 45 : 34, 0);
    lv_obj_set_style_border_width(avc, 1, 0);
    lv_obj_set_style_border_color(avc, lv_color_hex(s_col_acc()), 0);
    lv_obj_set_style_border_opa(avc, 110, 0);
    lv_obj_set_scrollable(avc, false);
    lv_obj_set_clickable(avc, false);
    lv_obj_t *avl = lv_label_create(avc);
    lv_label_set_text(avl, initial);
    lv_obj_set_style_text_color(avl, lv_color_hex(s_dark_glass() ? 0xDBE7FF : s_col_acc()), 0);
    if (f16) lv_obj_set_style_text_font(avl, f16, 0);
    lv_obj_center(avl);

    lv_obj_t *avcol = lv_obj_create(av);
    lv_obj_remove_style_all(avcol);
    lv_obj_set_height(avcol, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(avcol, 1);
    lv_obj_set_style_pad_row(avcol, s_mdp(2), 0);
    lv_obj_set_scrollable(avcol, false);
    lv_obj_set_clickable(avcol, false);
    lv_obj_set_flex_flow(avcol, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *avn = lv_label_create(avcol);
    lv_label_set_text(avn, uname);
    lv_label_set_long_mode(avn, LV_LABEL_LONG_DOT);
    lv_obj_set_width(avn, LV_PCT(100));
    lv_obj_set_style_text_color(avn, lv_color_hex(ADL_TEXT), 0);
    if (f16) lv_obj_set_style_text_font(avn, f16, 0);
    lv_obj_t *avs = lv_label_create(avcol);
    lv_label_set_text(avs, "Yerel hesap");
    lv_obj_set_style_text_color(avs, lv_color_hex(ADL_TEXT_DIM), 0);
    if (f12) lv_obj_set_style_text_font(avs, f12, 0);

    lv_obj_t *av_ch = s_svg_icon(av, s_chev_r_svg, s_mdp(16));
    if (av_ch) lv_obj_set_clickable(av_ch, false);

    /* Full-width Pill Search Bar */
    lv_obj_t *sb = lv_obj_create(g_mob_list);
    lv_obj_remove_style_all(sb);
    lv_obj_set_size(sb, LV_PCT(100), s_mdp(44));
    lv_obj_set_style_radius(sb, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(sb, lv_color_hex(s_col_inp()), 0);
    lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sb, 1, 0);
    lv_obj_set_style_border_color(sb, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(sb, s_dark_glass() ? 140 : 185, 0);
    lv_obj_set_scrollable(sb, false);
    lv_obj_set_style_pad_left(sb, s_mdp(16), 0);
    lv_obj_set_style_pad_right(sb, s_mdp(14), 0);
    lv_obj_set_style_pad_column(sb, s_mdp(10), 0);
    lv_obj_set_flex_flow(sb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sb, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(sb, s_search_click_cb, LV_EVENT_CLICKED, 0);

    s_svg_icon(sb, "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"2\"><circle cx=\"11\" cy=\"11\" r=\"7\"/><path d=\"M20 20l-4-4\"/></svg>", s_mdp(16));

    g_search_ta = lv_textarea_create(sb);
    lv_obj_remove_style_all(g_search_ta);
    lv_textarea_set_one_line(g_search_ta, true);
    lv_textarea_set_max_length(g_search_ta, 40);
    lv_textarea_set_placeholder_text(g_search_ta, "Ayarlarda ara...");
    lv_obj_set_flex_grow(g_search_ta, 1);
    lv_obj_set_height(g_search_ta, s_mdp(28));
    lv_obj_set_style_text_color(g_search_ta, lv_color_hex(ADL_TEXT), 0);
    lv_obj_set_style_text_color(g_search_ta, lv_color_hex(ADL_TEXT_DIM), LV_PART_TEXTAREA_PLACEHOLDER);
    if (f13) lv_obj_set_style_text_font(g_search_ta, f13, 0);
    lv_obj_add_event_cb(g_search_ta, s_search_changed_cb, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(g_search_ta, s_search_click_cb, LV_EVENT_CLICKED, 0);

    /* Search results card (hidden unless typing) */
    g_mob_search_card = lv_obj_create(g_mob_list);
    lv_obj_remove_style_all(g_mob_search_card);
    lv_obj_set_width(g_mob_search_card, LV_PCT(100));
    lv_obj_set_height(g_mob_search_card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g_mob_search_card, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(g_mob_search_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_mob_search_card, s_mdp(24), 0);
    lv_obj_set_style_border_width(g_mob_search_card, 1, 0);
    lv_obj_set_style_border_color(g_mob_search_card, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(g_mob_search_card, s_opa_card_brd(), 0);
    lv_obj_set_style_clip_corner(g_mob_search_card, true, 0);
    lv_obj_set_style_pad_all(g_mob_search_card, 0, 0);
    lv_obj_set_style_pad_row(g_mob_search_card, 0, 0);
    lv_obj_set_flex_flow(g_mob_search_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(g_mob_search_card, false);
    lv_obj_set_hidden(g_mob_search_card, true);

    /* Full-width Rounded Category Card List */
    g_mob_cat_card = lv_obj_create(g_mob_list);
    lv_obj_remove_style_all(g_mob_cat_card);
    lv_obj_set_width(g_mob_cat_card, LV_PCT(100));
    lv_obj_set_height(g_mob_cat_card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g_mob_cat_card, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(g_mob_cat_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_mob_cat_card, s_mdp(24), 0);
    lv_obj_set_style_border_width(g_mob_cat_card, 1, 0);
    lv_obj_set_style_border_color(g_mob_cat_card, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(g_mob_cat_card, s_opa_card_brd(), 0);
    lv_obj_set_style_clip_corner(g_mob_cat_card, true, 0);
    lv_obj_set_style_pad_all(g_mob_cat_card, 0, 0);
    lv_obj_set_style_pad_row(g_mob_cat_card, 0, 0);
    lv_obj_set_flex_flow(g_mob_cat_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(g_mob_cat_card, false);

    for (int i = 0; i < S_NPAGES; i++) {
        lv_obj_t *row = lv_button_create(g_mob_cat_card);
        lv_obj_set_size(row, LV_PCT(100), s_mdp(56));
        lv_obj_set_style_radius(row, 0, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(s_col_nav_hov()), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(row, 14, LV_STATE_HOVERED);
        lv_obj_set_style_bg_color(row, lv_color_hex(s_col_nav_hov()), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, 26, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(row, (i < S_NPAGES - 1) ? 1 : 0, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(s_col_hair()), 0);
        lv_obj_set_style_border_opa(row, s_opa_hair(), 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_pad_hor(row, s_mdp(16), 0);
        lv_obj_set_style_pad_column(row, s_mdp(14), 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(row, s_mob_cat_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *badge = lv_obj_create(row);
        lv_obj_remove_style_all(badge);
        lv_obj_set_size(badge, s_mdp(34), s_mdp(34));
        lv_obj_set_style_radius(badge, s_mdp(11), 0);
        lv_obj_set_style_bg_color(badge, lv_color_hex(s_mob_cat_cols[i]), 0);
        lv_obj_set_style_bg_opa(badge, s_dark_glass() ? 52 : 34, 0);
        lv_obj_set_style_border_width(badge, 1, 0);
        lv_obj_set_style_border_color(badge, lv_color_hex(s_mob_cat_cols[i]), 0);
        lv_obj_set_style_border_opa(badge, 80, 0);
        lv_obj_set_scrollable(badge, false);
        lv_obj_set_clickable(badge, false);
        lv_obj_t *ic = s_svg_icon(badge, g_nav_icons[i], s_mdp(18));
        if (ic) {
            lv_obj_set_clickable(ic, false);
            lv_obj_center(ic);
        }

        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, g_nav_labels[i]);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_flex_grow(lbl, 1);
        lv_obj_set_style_text_color(lbl, lv_color_hex(ADL_TEXT), 0);
        if (f13) lv_obj_set_style_text_font(lbl, f13, 0);

        lv_obj_t *ch = s_svg_icon(row, s_chev_r_svg, s_mdp(16));
        if (ch) lv_obj_set_clickable(ch, false);
    }

    /* ---- View 1: Full-Width Detail Page with Mobile Top Bar ---- */
    g_mob_detail_wrap = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_mob_detail_wrap);
    lv_obj_set_width(g_mob_detail_wrap, LV_PCT(100));
    lv_obj_set_flex_grow(g_mob_detail_wrap, 1);
    lv_obj_set_style_bg_color(g_mob_detail_wrap, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(g_mob_detail_wrap, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(g_mob_detail_wrap, 0, 0);
    lv_obj_set_style_pad_top(g_mob_detail_wrap, st_h, 0);
    lv_obj_set_style_pad_row(g_mob_detail_wrap, 0, 0);
    lv_obj_set_flex_flow(g_mob_detail_wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_mob_detail_wrap, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(g_mob_detail_wrap, false);

    g_mob_topbar = lv_obj_create(g_mob_detail_wrap);
    lv_obj_remove_style_all(g_mob_topbar);
    lv_obj_set_size(g_mob_topbar, LV_PCT(100), s_mdp(56));
    lv_obj_set_style_bg_color(g_mob_topbar, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(g_mob_topbar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_mob_topbar, 1, 0);
    lv_obj_set_style_border_side(g_mob_topbar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(g_mob_topbar, lv_color_hex(s_col_hair()), 0);
    lv_obj_set_style_border_opa(g_mob_topbar, s_opa_hair(), 0);
    lv_obj_set_style_pad_hor(g_mob_topbar, s_mdp(14), 0);
    lv_obj_set_style_pad_column(g_mob_topbar, s_mdp(12), 0);
    lv_obj_set_flex_flow(g_mob_topbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_mob_topbar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(g_mob_topbar, false);

    g_mob_back_btn = lv_button_create(g_mob_topbar);
    lv_obj_set_size(g_mob_back_btn, s_mdp(38), s_mdp(38));
    lv_obj_set_style_radius(g_mob_back_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_mob_back_btn, lv_color_hex(s_col_card()), 0);
    lv_obj_set_style_bg_opa(g_mob_back_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(g_mob_back_btn, lv_color_hex(s_col_nav_hov()), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(g_mob_back_btn, 28, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(g_mob_back_btn, 1, 0);
    lv_obj_set_style_border_color(g_mob_back_btn, lv_color_hex(s_col_card_brd()), 0);
    lv_obj_set_style_border_opa(g_mob_back_btn, s_opa_card_brd(), 0);
    lv_obj_set_style_shadow_width(g_mob_back_btn, 0, 0);
    lv_obj_set_style_pad_all(g_mob_back_btn, 0, 0);
    lv_obj_add_event_cb(g_mob_back_btn, s_mob_back_cb, LV_EVENT_CLICKED, 0);
    {
        lv_obj_t *bic = s_svg_icon(g_mob_back_btn, s_chev_l_svg, s_mdp(18));
        if (bic) {
            lv_obj_set_clickable(bic, false);
            lv_obj_center(bic);
        }
    }

    g_mob_top_title = lv_label_create(g_mob_topbar);
    lv_label_set_text(g_mob_top_title, g_nav_labels[g_page]);
    lv_label_set_long_mode(g_mob_top_title, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(g_mob_top_title, 1);
    lv_obj_set_style_text_color(g_mob_top_title, lv_color_hex(ADL_TEXT), 0);
    if (f16) lv_obj_set_style_text_font(g_mob_top_title, f16, 0);

    g_content = lv_obj_create(g_mob_detail_wrap);
    lv_obj_remove_style_all(g_content);
    lv_obj_set_width(g_content, LV_PCT(100));
    lv_obj_set_flex_grow(g_content, 1);
    lv_obj_set_style_bg_color(g_content, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(g_content, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(g_content, s_mdp(14), 0);
    lv_obj_set_style_pad_bottom(g_content, nav_h + s_mdp(14), 0);
    lv_obj_set_style_pad_hor(g_content, s_mdp(14), 0);
    lv_obj_set_style_pad_row(g_content, s_mdp(12), 0);
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scroll_dir(g_content, LV_DIR_VER);

    s_nav_icon_n = s_icon_n;
    s_mob_set_view(s_mob_view);
}

static void s_build_ui(void) {
    s_mob_mode = s_is_mobile();
    s_apply_fonts();
    if (s_mob_mode) {
        s_mob_build_ui();
        if (s_mob_view == 1) s_page(g_page);
    } else {
        lv_obj_set_flex_flow(g_win, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(g_win, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_all(g_win, 0, 0);
        lv_obj_set_style_pad_column(g_win, 0, 0);
        lv_obj_set_style_pad_row(g_win, 0, 0);
        s_build_nav();
        s_build_content();
        s_page(g_page);
    }
}

static void s_rebuild_ui(void) {
    if (!g_win) return;
    if (g_upd_timer) { lv_timer_delete(g_upd_timer); g_upd_timer = 0; }
    if (g_shield_timer) { lv_timer_delete(g_shield_timer); g_shield_timer = 0; }
    if (g_rebuild_timer) { lv_timer_delete(g_rebuild_timer); g_rebuild_timer = 0; }
    s_reset_modal_close();
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, 0);
    if (g_search_grp) lv_group_remove_all_objs(g_search_grp);
    if (g_crypt_group) lv_group_remove_all_objs(g_crypt_group);
    if (g_acc_grp) lv_group_remove_all_objs(g_acc_grp);
    if (g_shield_grp) lv_group_remove_all_objs(g_shield_grp);

    g_bright_lbl = 0; g_vol_lbl = 0; g_scale_lbl = 0;
    g_shield_pw_ta = 0; g_shield_cd_lbl = 0; g_shield_confirm_btn = 0;
    g_search_ta = 0;
    g_upd_msg = 0; g_upd_bar = 0; g_upd_plan_lbl = 0; g_upd_delay_lbl = 0; g_upd_auto_lbl = 0; g_upd_notes_lbl = 0;
    g_fw_port = 0; g_fw_name = 0; g_fw_dir = 0; g_fw_proto = 0; g_fw_action = 0; g_fw_ip = 0;
    g_crypt_ta = 0;
    g_acc_user = 0; g_acc_pw = 0; g_pw_new1 = 0; g_pw_new2 = 0;
    g_nav = 0; g_content = 0;
    g_mob_list = 0; g_mob_cat_card = 0; g_mob_search_card = 0;
    g_mob_detail_wrap = 0; g_mob_topbar = 0; g_mob_top_title = 0; g_mob_back_btn = 0;
    for (int i = 0; i < S_NPAGES; i++) { g_nav_btns[i] = 0; g_nav_lbl[i] = 0; g_nav_rod[i] = 0; }

    for (int i = 0; i < s_icon_n; i++) {
        if (s_icon_buf[i] && s_asi && s_asi->mem) s_asi->mem->free(s_icon_buf[i]);
        s_icon_buf[i] = 0;
    }
    s_icon_n = 0;
    s_nav_icon_n = 0;

    lv_obj_clean(g_win);
    s_build_ui();
}

static void s_relayout(lv_obj_t *win) {
    if (!win || !g_win || win != g_win) return;
    int w = lv_obj_get_width(win);
    int mob = s_is_mobile();
    if (mob != s_mob_mode) {
        s_mob_last_w = w;
        s_rebuild_ui();
    } else if (w > 0 && w != s_mob_last_w) {
        s_mob_last_w = w;
    }
}

static void s_resize_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_SIZE_CHANGED)
        s_relayout(lv_event_get_target(e));
}

static void s_win_del_cb(lv_event_t *e) {
    (void)e;
    if (g_upd_timer) { lv_timer_delete(g_upd_timer); g_upd_timer = 0; }
    if (g_shield_timer) { lv_timer_delete(g_shield_timer); g_shield_timer = 0; }
    if (g_rebuild_timer) { lv_timer_delete(g_rebuild_timer); g_rebuild_timer = 0; }
    s_reset_modal_close();
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, 0);
    if (g_search_grp) { lv_group_delete(g_search_grp); g_search_grp = 0; }
    if (g_crypt_group) { lv_group_delete(g_crypt_group); g_crypt_group = 0; }
    if (g_acc_grp) { lv_group_delete(g_acc_grp); g_acc_grp = 0; }
    if (g_shield_grp) { lv_group_delete(g_shield_grp); g_shield_grp = 0; }
    g_bright_lbl = 0; g_vol_lbl = 0; g_scale_lbl = 0;
    g_shield_pw_ta = 0; g_shield_cd_lbl = 0; g_shield_confirm_btn = 0;
    s_shield_state = SHIELD_IDLE; s_shield_cd_start_ms = 0; s_shield_msg[0] = 0;
    g_search_ta = 0; s_search_q[0] = 0;
    g_upd_msg = 0; g_upd_bar = 0; g_upd_plan_lbl = 0; g_upd_delay_lbl = 0; g_upd_auto_lbl = 0; g_upd_notes_lbl = 0;
    g_fw_port = 0; g_fw_name = 0; g_fw_dir = 0; g_fw_proto = 0; g_fw_action = 0; g_fw_ip = 0;
    g_crypt_ta = 0;
    g_acc_user = 0; g_acc_pw = 0; g_pw_new1 = 0; g_pw_new2 = 0; s_acc_msg[0] = 0;
    g_win = 0; g_nav = 0; g_content = 0;
    g_mob_list = 0; g_mob_cat_card = 0; g_mob_search_card = 0;
    g_mob_detail_wrap = 0; g_mob_topbar = 0; g_mob_top_title = 0; g_mob_back_btn = 0;
    s_mob_mode = 0; s_mob_view = 0; s_mob_last_w = 0; s_mob_dirty_theme = 0;
    s_pin_editing = 0; s_pin_len = 0; s_pin_buf[0] = 0; s_pin_msg[0] = 0;
    for (int i = 0; i < S_NPAGES; i++) { g_nav_btns[i] = 0; g_nav_lbl[i] = 0; g_nav_rod[i] = 0; }
    for (int i = 0; i < s_icon_n; i++) {
        if (s_icon_buf[i] && s_asi && s_asi->mem) s_asi->mem->free(s_icon_buf[i]);
        s_icon_buf[i] = 0;
    }
    s_icon_n = 0;
    s_nav_icon_n = 0;
}

void app_entry(lv_obj_t *win, asi_t *asi) {
    s_asi = asi;
    g_win = win;
    g_nav = 0; g_content = 0; g_page = 0; s_pool_n = 0;
    g_mob_list = 0; g_mob_cat_card = 0; g_mob_search_card = 0;
    g_mob_detail_wrap = 0; g_mob_topbar = 0; g_mob_top_title = 0; g_mob_back_btn = 0;
    s_mob_view = 0; s_mob_last_w = 0; s_mob_dirty_theme = 0;
    s_pin_editing = 0; s_pin_len = 0; s_pin_buf[0] = 0; s_pin_msg[0] = 0;
    s_icon_n = 0; s_nav_icon_n = 0;
    s_search_q[0] = 0; s_acc_msg[0] = 0;
    for (int i = 0; i < S_NPAGES; i++) { g_nav_btns[i] = 0; g_nav_lbl[i] = 0; g_nav_rod[i] = 0; }

    lv_obj_update_layout(win);
    s_mob_last_w = lv_obj_get_width(win);

    s_build_ui();
    arctian_shell_set_relayout(win, s_relayout);
    lv_obj_add_event_cb(win, s_resize_cb, LV_EVENT_SIZE_CHANGED, 0);
    lv_obj_add_event_cb(win, s_win_del_cb, LV_EVENT_DELETE, 0);

#ifdef ARCTIAN_UPDATE_SELFTEST
    if (s_mob_mode) s_mob_open_page(4);
    else s_page(4);
#endif
}
