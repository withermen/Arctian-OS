/* Arctian Mobile Shell (One UI 9 Liquid Frosted Glass) - No-SIM, No-Camera profili.
 *
 * Masaustu cekirdegi ile tam uyumlu; hem ARCTIAN_MOBILE_BUILD derlemelerinde
 * hem de portrait/landscape ekran cozunurluklerinde (480x800, 720x1600,
 * 1080x2400, 1440x3200) dinamik olarak uyarlanir.
 */
#include "dsk.h"
#include "mobile_shell.h"
#include <stdint.h>
#ifdef ARCTIAN_MOBILE_BUILD
#include <fcntl.h>
#include <unistd.h>
#endif

extern double cos(double);
extern double sqrt(double);

typedef struct {
    const char *id;
    const char *label_tr;
    const char *wlf_path;
    const char *fallback_svg;
    uint32_t    col_top;
    uint32_t    col_bot;
    uint8_t     prefer_svg;
} mob_app_def_t;

typedef struct {
    int      light_ui;
    uint32_t glass_bg;
    uint32_t tile_bg;
    uint32_t inset_bg;
    uint32_t txt_col;
    uint32_t muted_col;
    uint32_t bdr_col;
    uint32_t pill_col;
    lv_opa_t glass_opa;
    lv_opa_t tile_opa;
    lv_opa_t bdr_opa;
} mob_theme_t;

/* One UI 9 squircle icerikleri: arka plan kutusu olmadan saf beyaz/vurgulu glifler. */
static const char SVG_MOB_WEBKIT[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<circle cx=\"24\" cy=\"24\" r=\"16\" stroke=\"#FFFFFF\" stroke-width=\"2.6\"/>"
    "<polygon points=\"24,24 33,15 27,27\" fill=\"#EF4444\"/>"
    "<polygon points=\"24,24 15,33 21,21\" fill=\"#FFFFFF\"/>"
    "<circle cx=\"24\" cy=\"24\" r=\"2.4\" fill=\"#FFFFFF\"/>"
    "</svg>";

static const char SVG_MOB_NOTLAR[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<rect x=\"12\" y=\"10\" width=\"24\" height=\"28\" rx=\"4.5\" fill=\"#FFFFFF\"/>"
    "<line x1=\"17\" y1=\"18\" x2=\"31\" y2=\"18\" stroke=\"#D97706\" stroke-width=\"2.6\"/>"
    "<line x1=\"17\" y1=\"24\" x2=\"31\" y2=\"24\" stroke=\"#D97706\" stroke-width=\"2.6\"/>"
    "<line x1=\"17\" y1=\"30\" x2=\"25\" y2=\"30\" stroke=\"#D97706\" stroke-width=\"2.6\"/>"
    "</svg>";

static const char SVG_MOB_WLF[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<path d=\"M12 16 L18 33 L24 21 L30 33 L36 16\" stroke=\"#FFFFFF\" stroke-width=\"3.2\"/>"
    "</svg>";

static const char SVG_MOB_CALC[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<rect x=\"12\" y=\"9\" width=\"24\" height=\"30\" rx=\"4.5\" fill=\"#FFFFFF\"/>"
    "<rect x=\"15.5\" y=\"13\" width=\"17\" height=\"6.5\" rx=\"2\" fill=\"#1D4ED8\"/>"
    "<circle cx=\"17.5\" cy=\"24.5\" r=\"2\" fill=\"#2563EB\"/>"
    "<circle cx=\"24\" cy=\"24.5\" r=\"2\" fill=\"#2563EB\"/>"
    "<circle cx=\"30.5\" cy=\"24.5\" r=\"2\" fill=\"#F59E0B\"/>"
    "<circle cx=\"17.5\" cy=\"30.5\" r=\"2\" fill=\"#2563EB\"/>"
    "<circle cx=\"24\" cy=\"30.5\" r=\"2\" fill=\"#2563EB\"/>"
    "<rect x=\"28.5\" y=\"28.5\" width=\"4\" height=\"7.5\" rx=\"2\" fill=\"#F59E0B\"/>"
    "<circle cx=\"17.5\" cy=\"35.5\" r=\"1.8\" fill=\"#2563EB\"/>"
    "<circle cx=\"24\" cy=\"35.5\" r=\"1.8\" fill=\"#2563EB\"/>"
    "</svg>";

static const char SVG_MOB_METIN[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<path d=\"M14 10 H27 L34 17 V38 H14 Z\" fill=\"#FFFFFF\"/>"
    "<polygon points=\"27,10 34,17 27,17\" fill=\"#FDBA74\"/>"
    "<line x1=\"18\" y1=\"22\" x2=\"30\" y2=\"22\" stroke=\"#EA580C\" stroke-width=\"2.4\"/>"
    "<line x1=\"18\" y1=\"27.5\" x2=\"30\" y2=\"27.5\" stroke=\"#EA580C\" stroke-width=\"2.4\"/>"
    "<line x1=\"18\" y1=\"33\" x2=\"26\" y2=\"33\" stroke=\"#EA580C\" stroke-width=\"2.4\"/>"
    "</svg>";

static const char SVG_MOB_SISTEM[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<rect x=\"10\" y=\"12\" width=\"28\" height=\"24\" rx=\"5\" stroke=\"#FFFFFF\" stroke-width=\"2.6\"/>"
    "<path d=\"M13 24 H18 L21.5 16 L26 32 L29.5 21 L31.5 24 H35\" stroke=\"#FFFFFF\" stroke-width=\"2.6\"/>"
    "</svg>";

static const char SVG_MOB_FOTO[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<rect x=\"10\" y=\"11\" width=\"28\" height=\"26\" rx=\"5\" stroke=\"#FFFFFF\" stroke-width=\"2.6\"/>"
    "<circle cx=\"18.5\" cy=\"19\" r=\"2.8\" fill=\"#FFFFFF\"/>"
    "<polygon points=\"13,34 21,23 27,30 31,25 36,34\" fill=\"#FFFFFF\"/>"
    "</svg>";

static const char SVG_MOB_TAKVIM[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<rect x=\"11\" y=\"13\" width=\"26\" height=\"24\" rx=\"4.5\" fill=\"#FFFFFF\"/>"
    "<rect x=\"11\" y=\"13\" width=\"26\" height=\"7.5\" rx=\"3\" fill=\"#FDA4AF\"/>"
    "<line x1=\"18\" y1=\"9.5\" x2=\"18\" y2=\"15.5\" stroke=\"#FFFFFF\" stroke-width=\"2.8\"/>"
    "<line x1=\"30\" y1=\"9.5\" x2=\"30\" y2=\"15.5\" stroke=\"#FFFFFF\" stroke-width=\"2.8\"/>"
    "<rect x=\"15.5\" y=\"24\" width=\"4\" height=\"4\" rx=\"1\" fill=\"#BE123C\"/>"
    "<rect x=\"22\" y=\"24\" width=\"4\" height=\"4\" rx=\"1\" fill=\"#BE123C\"/>"
    "<rect x=\"28.5\" y=\"24\" width=\"4\" height=\"4\" rx=\"1\" fill=\"#BE123C\"/>"
    "<rect x=\"15.5\" y=\"30\" width=\"4\" height=\"4\" rx=\"1\" fill=\"#BE123C\"/>"
    "<rect x=\"22\" y=\"30\" width=\"4\" height=\"4\" rx=\"1\" fill=\"#BE123C\"/>"
    "</svg>";

static const char SVG_MOB_CUBE[] =
    "<svg viewBox=\"0 0 48 48\" fill=\"none\">"
    "<polygon points=\"24,10 36,17 24,24 12,17\" fill=\"#FFFFFF\" fill-opacity=\"0.35\" stroke=\"#FFFFFF\" stroke-width=\"2.4\"/>"
    "<polygon points=\"12,17 24,24 24,38 12,31\" fill=\"#FFFFFF\" fill-opacity=\"0.15\" stroke=\"#FFFFFF\" stroke-width=\"2.4\"/>"
    "<polygon points=\"36,17 24,24 24,38 36,31\" fill=\"#FFFFFF\" fill-opacity=\"0.25\" stroke=\"#FFFFFF\" stroke-width=\"2.4\"/>"
    "</svg>";

/* SIM/Telefon, SMS ve Kamera kesinlikle disarida birakilmistir. */
static const mob_app_def_t k_mob_apps[] = {
    { "browser",        "Arctian WebKit",   0,                                   SVG_MOB_WEBKIT,  0x0EA5E9u, 0x1D4ED8u, 0 },
    { "arctian_notlar", "Arctian Notlar",   "/apps/arctian_notlar-aarch64.wlf",  SVG_MOB_NOTLAR,  0xFBBF24u, 0xD97706u, 1 },
    { "filemanager",    "Dosya Yöneticisi", 0,                                   SVG_FOLDER,      0x14B8A6u, 0x059669u, 0 },
    { "duckstore",      "DuckStore",        0,                                   SVG_MOB_WLF,     0x6366F1u, 0x4338CAu, 0 },
    { "settings",       "Ayarlar",          0,                                   SVG_SETTINGS,    0x475569u, 0x1E293Bu, 0 },
    { "terminal",       "Terminal",         0,                                   SVG_TERMINAL,    0x262B36u, 0x0B0F17u, 0 },
    { "hesap",          "Hesap Makinesi",   0,                                   SVG_MOB_CALC,    0x3B82F6u, 0x1D4ED8u, 1 },
    { "medya",          "Medya",            0,                                   SVG_MEDIA,       0x38BDF8u, 0x2563EBu, 0 },
    { "blockblast",     "Block Blast",      0,                                   SVG_MOB_WLF,     0x38BDF8u, 0x1D4ED8u, 0 },
};

#define MOB_APP_COUNT     ((int)(sizeof(k_mob_apps) / sizeof(k_mob_apps[0])))
#define MOB_MAX_DYN_TILES 16
#define MOB_MAX_TILES     (MOB_APP_COUNT + MOB_MAX_DYN_TILES)

typedef struct {
    char path[64];
    char label[32];
} mob_dyn_wlf_t;

typedef struct {
    lv_obj_t            *tile;
    const mob_app_def_t *core_def;
    const mob_dyn_wlf_t *dyn_def;
    char                 search_key[96];
} mob_tile_entry_t;

static mob_dyn_wlf_t    s_dyn_wlf[MOB_MAX_DYN_TILES];
static int              s_dyn_wlf_n = 0;

static mob_tile_entry_t s_tiles[MOB_MAX_TILES];
static int              s_tile_n = 0;

static lv_obj_t *s_root          = 0;
static lv_obj_t *s_status_bar    = 0;
static lv_obj_t *s_clk_lbl       = 0;
static lv_obj_t *s_bat_lbl       = 0;
static lv_obj_t *s_hero_card     = 0;
static lv_obj_t *s_hero_clk_lbl  = 0;
static lv_obj_t *s_hero_date_lbl = 0;
static lv_obj_t *s_hero_stat_lbl = 0;
static lv_obj_t *s_grid          = 0;
static lv_obj_t *s_empty_lbl     = 0;
static lv_obj_t *s_search_pill   = 0;
static lv_obj_t *s_search_ta     = 0;
static lv_obj_t *s_search_clr    = 0;
static lv_obj_t *s_nav_pill_area = 0;
static lv_obj_t *s_nav_pill_vis  = 0;
static lv_obj_t *s_switcher      = 0;
static lv_obj_t *s_mob_lock      = 0;
static lv_obj_t *s_mob_lock_clk  = 0;
static lv_obj_t *s_mob_lock_date = 0;
static lv_obj_t *s_mob_lock_clk_box = 0;
static lv_obj_t *s_mob_lock_bot_box = 0;
static lv_obj_t *s_mob_pin_box   = 0;
static lv_obj_t *s_mob_pin_title = 0;
static lv_obj_t *s_mob_pin_dots[12];
static int       s_mob_pin_dot_n = 0;
static lv_obj_t *s_mob_kb        = 0;
static lv_obj_t *s_mob_kb_ta     = 0;
static int       s_search_base_y = 0;

static int       s_cur_w         = 0;
static int       s_cur_h         = 0;
static int       s_top_inset     = 0;
static int       s_bot_inset     = 0;
static uint64_t  s_last_tick_ms  = 0;
static int       s_last_min      = -1;
static int       s_last_day_key  = -1;
static int       s_last_bat      = -999;
static int       s_last_chg      = -1;
static uint64_t  s_last_stat_sec = 0;
static int       s_last_ram_pct  = -1;

static int       s_gest_x0       = 0;
static int       s_gest_y0       = 0;
static int       s_gest_cur_x    = 0;
static int       s_gest_cur_y    = 0;
static int       s_gest_active   = 0;
static int       s_gest_consumed = 0;
static int       s_sb_gest_active   = 0;
static int       s_sb_gest_consumed = 0;
static int       s_sb_x0            = 0;
static int       s_sb_y0            = 0;
static int       s_sb_cur_y         = 0;
static lv_obj_t *s_home_anim_win = 0;
static winrec_t *s_home_anim_rec = 0;

/* Kenar "Dag" (Curved Hill) & Alt Elastik Hap Hareketi Durumu */
#define MOB_EDGE_HIT_PX         28
#define MOB_EDGE_MAX_DEPTH      56.0f
#define MOB_EDGE_TRIG_DEPTH     42.0f
#define MOB_EDGE_HALF_H_MIN     72
#define MOB_EDGE_HALF_H_MAX     96
#define MOB_EDGE_CV_W           64
#define MOB_EDGE_CV_H           200

#define MOB_BOT_HIT_PX          40
#define MOB_BOT_MAX_LIFT        24.0f
#define MOB_BOT_TRIG_LIFT       14.0f
#define MOB_BOT_CENTER_HALF_PX  72
#define MOB_BOT_PAUSE_MS        260u

#define MOB_SPRING_MS           180u

static lv_obj_t   *s_edge_cv          = 0;
static uint32_t   *s_edge_buf         = 0;
static lv_obj_t   *s_recents_hint     = 0;
static lv_obj_t   *s_recents_hint_lbl = 0;
static lv_timer_t *s_dag_timer        = 0;
static lv_indev_t *s_dag_indev        = 0;

static int         s_pill_base_x      = 0;
static int         s_pill_base_y      = 0;
static int         s_pill_base_w      = 0;
static int         s_pill_base_h      = 0;
static uint32_t    s_pill_base_col    = 0xEEF0F6u;

static int         s_edge_cand        = 0;    /* 0=yok, 1=sol, 2=sag */
static int         s_edge_x0          = 0;
static int         s_edge_y0          = 0;
static int         edge_pull_side     = 0;    /* 0=yok, 1=sol, 2=sag */
static int         edge_pull_y        = 0;
static float       edge_pull_dist     = 0.0f;
static float       edge_pull_anim     = 0.0f;
static float       s_edge_anim_from   = 0.0f;
static uint64_t    s_edge_anim_t0     = 0;
static int         s_edge_springing   = 0;
static int         s_edge_engaged     = 0;

static int         s_bot_cand         = 0;
static int         s_bot_zone_mode    = 0;    /* 0=yok, 1=orta hap (home/pause->recents), 2=yan kenar (recents) */
static int         s_bot_x0           = 0;
static int         s_bot_y0           = 0;
static int         bottom_pull_x      = 0;
static float       bottom_pull_dist   = 0.0f;
static float       s_bot_anim         = 0.0f;
static float       s_bot_anim_from    = 0.0f;
static uint64_t    s_bot_anim_t0      = 0;
static int         s_bot_springing    = 0;
static int         s_bot_engaged      = 0;
static int         s_bot_pause_x      = 0;
static int         s_bot_pause_y      = 0;
static uint64_t    s_bot_pause_t0     = 0;
static winrec_t   *s_bot_preview_rec  = 0;
static lv_obj_t   *s_bot_preview_win  = 0;

static int       s_lock_y0       = 0;
static int       s_lock_cur_y    = 0;
static int       s_lock_active   = 0;
static int       s_lock_unlocking = 0;
static int       s_lock_pin_mode  = 0;
static char      s_lock_pin_expected[16];
static char      s_lock_pin_entered[16];
static int       s_lock_pin_len   = 0;
static int       s_lock_underlay_hidden = 0;
static lv_obj_t *s_lock_hid_wins[MAX_WINS];
static int       s_lock_hid_n     = 0;
static int       s_theme_sig_light    = -1;
static int       s_theme_sig_contrast = -1;
static int       s_theme_sig_accent   = -1;
static int       s_mob_sleeping  = 0;
static int       s_mob_saved_bri = 80;

#define MOB_HW_EV_MAX 16
static int       s_hw_ev_q[MOB_HW_EV_MAX];
static int       s_hw_ev_head    = 0;
static int       s_hw_ev_tail    = 0;

void __attribute__((weak)) mt_usb_auth_decide(int allow, int always);
void __attribute__((weak)) mt_reboot_bootloader(void);

static lv_obj_t     *s_usb_auth_overlay = 0;
static lv_obj_t     *s_usb_auth_chk     = 0;
static lv_obj_t     *s_pwr_menu_overlay = 0;
static char          s_usb_auth_host_id[96];
static char          s_usb_auth_host_name[96];
static volatile int  s_usb_auth_pending = 0;
static volatile int  s_usb_auth_lock    = 0;

static const char *const k_mob_days_tr[7] = {
    "Pazar", "Pazartesi", "Salı", "Çarşamba", "Perşembe", "Cuma", "Cumartesi"
};

static int mob_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static char mob_lower(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c + 32);
    return c;
}

static int mob_str_eq_ci(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (mob_lower(*a) != mob_lower(*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int mob_str_contains_ci(const char *hay, const char *needle) {
    if (!needle || !needle[0]) return 1;
    if (!hay || !hay[0]) return 0;
    for (const char *p = hay; *p; p++) {
        const char *h = p;
        const char *n = needle;
        while (*h && *n && mob_lower(*h) == mob_lower(*n)) {
            h++;
            n++;
        }
        if (!*n) return 1;
    }
    return 0;
}

static void mob_str_copy(char *dst, int cap, const char *src) {
    if (!dst || cap <= 0) return;
    int i = 0;
    if (src) {
        while (src[i] && i < cap - 1) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

static void mob_str_cat(char *dst, int cap, int *pos, const char *src) {
    if (!dst || !pos || !src) return;
    for (int i = 0; src[i] && *pos < cap - 1; i++) {
        dst[(*pos)++] = src[i];
    }
    dst[*pos] = 0;
}

static void mob_uint_cat(char *dst, int cap, int *pos, int val, int pad2) {
    if (!dst || !pos || val < 0) return;
    if (pad2 && val < 10 && *pos < cap - 1) dst[(*pos)++] = '0';
    char tmp[12];
    int k = 0;
    if (val == 0) tmp[k++] = '0';
    while (val > 0 && k < (int)sizeof(tmp)) {
        tmp[k++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (k > 0 && *pos < cap - 1) {
        dst[(*pos)++] = tmp[--k];
    }
    dst[*pos] = 0;
}

static void mob_screen_dims(lv_obj_t *scr, int *out_w, int *out_h) {
    int w = 0, h = 0;
    if (g_asi && g_asi->gfx) {
        if (g_asi->gfx->width)  w = g_asi->gfx->width();
        if (g_asi->gfx->height) h = g_asi->gfx->height();
    }
    if ((w <= 0 || h <= 0) && scr) {
        w = (int)lv_obj_get_width(scr);
        h = (int)lv_obj_get_height(scr);
    }
    if (w <= 0) w = 720;
    if (h <= 0) h = 1600;
    *out_w = w;
    *out_h = h;
}

static void mob_active_dims(int *out_w, int *out_h) {
    if (s_cur_w > 0 && s_cur_h > 0) {
        *out_w = s_cur_w;
        *out_h = s_cur_h;
        return;
    }
    mob_screen_dims(lv_screen_active(), out_w, out_h);
}

int ms_dp(int dp) {
    if (dp == 0) return 0;
    if (dp < 0) return -ms_dp(-dp);

    int w = 0, h = 0;
    mob_active_dims(&w, &h);
    int min_dim = (w < h) ? w : h;
    int scale_x1000 = (min_dim * 1000) / 390;
    scale_x1000 = mob_clamp(scale_x1000, 950, 4000);

    int px = (dp * scale_x1000 + 500) / 1000;
    return (px < 1) ? 1 : px;
}

int mobile_shell_safe_top(void) {
    int w = 0, h = 0;
    mob_active_dims(&w, &h);
    int max_top = mob_clamp(h / 4, 24, 320);

    int kv_top = kv_get_int("mobile_safe_top", -1);
    if (kv_top >= 0) return mob_clamp(kv_top, 0, max_top);

    if ((int)ARCTIAN_MOBILE_SAFE_TOP >= 0) {
        return mob_clamp((int)ARCTIAN_MOBILE_SAFE_TOP, 0, max_top);
    }
    if (w > h) return mob_clamp(ms_dp(4), 0, max_top);
    return mob_clamp(ms_dp(12), 0, max_top);
}

int mobile_shell_safe_bottom(void) {
    int w = 0, h = 0;
    mob_active_dims(&w, &h);
    int max_bot = mob_clamp(h / 5, 16, 240);

    int kv_bot = kv_get_int("mobile_safe_bottom", -1);
    if (kv_bot >= 0) return mob_clamp(kv_bot, 0, max_bot);

    if ((int)ARCTIAN_MOBILE_SAFE_BOTTOM >= 0) {
        return mob_clamp((int)ARCTIAN_MOBILE_SAFE_BOTTOM, 0, max_bot);
    }
    (void)w;
    return mob_clamp(ms_dp(6), 0, max_bot);
}

int mobile_shell_is_portrait(int w, int h) {
#ifdef ARCTIAN_MOBILE_BUILD
    if (w <= 0 || h <= 0) return 1;
    return (h >= w) ? 1 : 0;
#else
    return (w > 0 && h > 0 && h > w) ? 1 : 0;
#endif
}

int mobile_shell_is_active(void) {
    return (s_root != 0) ? 1 : 0;
}

int mobile_shell_status_h(void) {
    if (!s_root) return 0;
    if (s_top_inset > 0) return s_top_inset;
    int w = 0, h = 0;
    mob_active_dims(&w, &h);
    int is_land = (w > h) ? 1 : 0;
    return mobile_shell_safe_top() + mob_clamp(ms_dp(is_land ? 28 : 30), 28, 128);
}

int mobile_shell_nav_h(void) {
    if (!s_root) return 0;
    if (s_bot_inset > 0) return s_bot_inset;
    int nav_h = mob_clamp(ms_dp(24), 22, 96);
    return nav_h + mobile_shell_safe_bottom();
}

static void mob_sync_cursor(int hide) {
    lv_indev_t *indev = lv_port_get_indev();
    lv_obj_t *cur = indev ? lv_indev_get_cursor(indev) : 0;
    if (!cur) return;
    if (hide) {
        if (!lv_obj_has_flag(cur, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(cur, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        if (lv_obj_has_flag(cur, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(cur, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_move_foreground(cur);
    }
}

static mob_theme_t mob_get_theme(void) {
    mob_theme_t t;
    t.light_ui  = (adl_light() || adl_contrast()) ? 1 : 0;
    t.glass_bg  = t.light_ui ? ADL_SURFACE   : 0x141B2Du;
    t.tile_bg   = t.light_ui ? ADL_SURFACE_2 : 0x1B243Au;
    t.inset_bg  = t.light_ui ? ADL_BG        : 0x0F1524u;
    t.txt_col   = t.light_ui ? ADL_TEXT      : 0xF8FAFCu;
    t.muted_col = t.light_ui ? ADL_TEXT_DIM  : 0x9BA6B8u;
    t.bdr_col   = t.light_ui ? ADL_BORDER    : 0xFFFFFFu;
    t.pill_col  = t.light_ui ? ADL_TEXT      : 0xEEF0F6u;
    t.glass_opa = adl_contrast() ? 255 : (t.light_ui ? 215 : 138);
    t.tile_opa  = adl_contrast() ? 255 : (t.light_ui ? 225 : 155);
    t.bdr_opa   = adl_contrast() ? 180 : (t.light_ui ? 96 : 26);
    return t;
}

static void mob_apply_glass(lv_obj_t *obj, const mob_theme_t *th,
                            uint32_t bg_col, lv_opa_t bg_opa, int radius) {
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(bg_col), 0);
    lv_obj_set_style_bg_opa(obj, bg_opa, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(th->bdr_col), 0);
    lv_obj_set_style_border_opa(obj, th->bdr_opa, 0);
    lv_obj_set_style_shadow_width(obj, ms_dp(20), 0);
    lv_obj_set_style_shadow_color(obj, lv_color_hex(0x000000u), 0);
    lv_obj_set_style_shadow_opa(obj, th->light_ui ? 28 : 68, 0);
    lv_obj_set_style_shadow_ofs_y(obj, ms_dp(5), 0);
    lv_obj_set_scrollable(obj, false);
}

static void mob_add_specular_edge(lv_obj_t *parent, const mob_theme_t *th, int w, int inset_x) {
    int ew = w - 2 * inset_x;
    if (ew <= 8) return;
    lv_obj_t *edge = lv_obj_create(parent);
    lv_obj_remove_style_all(edge);
    lv_obj_add_flag(edge, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_scrollable(edge, false);
    lv_obj_set_clickable(edge, false);
    lv_obj_set_size(edge, ew, 1);
    lv_obj_set_style_bg_color(edge, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_bg_opa(edge, th->light_ui ? 96 : 32, 0);
    lv_obj_align(edge, LV_ALIGN_TOP_MID, 0, 1);
}

static void mob_obj_null_del_cb(lv_event_t *e) {
    lv_obj_t **slot = (lv_obj_t **)lv_event_get_user_data(e);
    if (slot) *slot = 0;
}

static void mob_root_del_cb(lv_event_t *e) {
    (void)e;
    s_root          = 0;
    s_hero_card     = 0;
    s_hero_clk_lbl  = 0;
    s_hero_date_lbl = 0;
    s_hero_stat_lbl = 0;
    s_grid          = 0;
    s_empty_lbl     = 0;
    s_search_pill   = 0;
    s_search_ta     = 0;
    s_search_clr    = 0;
    s_search_base_y = 0;
    s_tile_n        = 0;
    s_last_tick_ms  = 0;
    s_last_min      = -1;
    s_last_day_key  = -1;
    s_last_bat      = -999;
    s_last_chg      = -1;
    s_last_stat_sec = 0;
    s_last_ram_pct  = -1;
}

static void mob_status_del_cb(lv_event_t *e) {
    (void)e;
    s_status_bar       = 0;
    s_clk_lbl          = 0;
    s_bat_lbl          = 0;
    s_sb_gest_active   = 0;
    s_sb_gest_consumed = 0;
}

static void mob_adapt_windows(void);

static void mob_switcher_close(void) {
    if (s_switcher && lv_obj_is_valid(s_switcher)) {
        lv_obj_t *sw = s_switcher;
        s_switcher = 0;
        lv_obj_delete(sw);
    } else {
        s_switcher = 0;
    }
    mob_adapt_windows();
}

static void mob_dag_teardown(void);
static void mob_bot_preview_reset(void);
static void mob_bot_render_pill(void);
static void mob_lock_underlay_set(int hide);

static void mob_destroy_layers(void) {
    mob_dag_teardown();
    mob_switcher_close();
    mob_lock_underlay_set(0);
    if (s_mob_kb && lv_obj_is_valid(s_mob_kb)) {
        lv_obj_t *ko = s_mob_kb;
        s_mob_kb    = 0;
        s_mob_kb_ta = 0;
        lv_obj_delete(ko);
    }
    s_mob_kb    = 0;
    s_mob_kb_ta = 0;
    if (s_mob_lock && lv_obj_is_valid(s_mob_lock)) {
        lv_anim_delete(s_mob_lock, NULL);
        lv_obj_t *lo = s_mob_lock;
        s_mob_lock = 0;
        lv_obj_delete(lo);
    }
    if (s_usb_auth_overlay && lv_obj_is_valid(s_usb_auth_overlay)) {
        lv_obj_t *uo = s_usb_auth_overlay;
        s_usb_auth_overlay = 0;
        s_usb_auth_chk     = 0;
        lv_obj_delete(uo);
    }
    s_usb_auth_overlay = 0;
    s_usb_auth_chk     = 0;
    if (s_pwr_menu_overlay && lv_obj_is_valid(s_pwr_menu_overlay)) {
        lv_obj_t *po = s_pwr_menu_overlay;
        s_pwr_menu_overlay = 0;
        lv_obj_delete(po);
    }
    s_pwr_menu_overlay = 0;
    s_mob_lock         = 0;
    s_mob_lock_clk     = 0;
    s_mob_lock_date    = 0;
    s_mob_lock_clk_box = 0;
    s_mob_lock_bot_box = 0;
    s_mob_pin_box      = 0;
    s_mob_pin_title    = 0;
    s_mob_pin_dot_n    = 0;
    s_lock_active      = 0;
    s_lock_unlocking   = 0;
    s_lock_pin_mode    = 0;
    s_lock_pin_len     = 0;
    s_home_anim_win  = 0;
    s_home_anim_rec  = 0;
    if (s_nav_pill_vis && lv_obj_is_valid(s_nav_pill_vis)) {
        lv_obj_t *pv = s_nav_pill_vis;
        s_nav_pill_vis = 0;
        lv_obj_delete(pv);
    }
    s_nav_pill_vis = 0;
    s_pill_base_x  = 0;
    s_pill_base_y  = 0;
    s_pill_base_w  = 0;
    s_pill_base_h  = 0;
    if (s_nav_pill_area && lv_obj_is_valid(s_nav_pill_area)) {
        lv_obj_t *o = s_nav_pill_area;
        s_nav_pill_area = 0;
        lv_obj_delete(o);
    }
    s_nav_pill_area = 0;
    if (s_status_bar && lv_obj_is_valid(s_status_bar)) {
        lv_obj_t *o = s_status_bar;
        s_status_bar = 0;
        lv_obj_delete(o);
    }
    s_status_bar = 0;
    if (s_root && lv_obj_is_valid(s_root)) {
        lv_obj_t *o = s_root;
        s_root = 0;
        lv_obj_delete(o);
    }
    s_root = 0;
}

void mobile_shell_destroy(void) {
    mob_destroy_layers();
#ifndef ARCTIAN_MOBILE_BUILD
    mob_sync_cursor(0);
#endif
}

static void mob_status_qs_cb(lv_event_t *e) {
    (void)e;
    mobile_shell_kb_hide();
    mob_switcher_close();
    qc_show_quick_at(1);
}

static void mob_status_open_half(int start_x) {
    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    if (sw <= 0) sw = 480;
    mobile_shell_kb_hide();
    mob_switcher_close();
    if (start_x < sw / 2) {
        qc_show_notif_at(1);
    } else {
        qc_show_quick_at(1);
    }
}

static void mob_status_gesture_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_indev_t *indev = lv_indev_get_act();
        lv_point_t pt = { 0, 0 };
        if (indev) lv_indev_get_point(indev, &pt);
        s_sb_x0            = (int)pt.x;
        s_sb_y0            = (int)pt.y;
        s_sb_cur_y         = s_sb_y0;
        s_sb_gest_active   = 1;
        s_sb_gest_consumed = 0;
    } else if (code == LV_EVENT_PRESSING) {
        if (!s_sb_gest_active || s_sb_gest_consumed) return;
        lv_indev_t *indev = lv_indev_get_act();
        if (indev) {
            lv_point_t pt = { (lv_coord_t)s_sb_x0, (lv_coord_t)s_sb_cur_y };
            lv_indev_get_point(indev, &pt);
            s_sb_cur_y = (int)pt.y;
        }
        if ((s_sb_cur_y - s_sb_y0) >= ms_dp(18)) {
            s_sb_gest_consumed = 1;
            s_sb_gest_active   = 0;
            mob_status_open_half(s_sb_x0);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!s_sb_gest_active) return;
        s_sb_gest_active = 0;
        if (s_sb_gest_consumed) return;
        lv_indev_t *indev = lv_indev_get_act();
        if (indev) {
            lv_point_t pt = { (lv_coord_t)s_sb_x0, (lv_coord_t)s_sb_cur_y };
            lv_indev_get_point(indev, &pt);
            s_sb_cur_y = (int)pt.y;
        }
        int dy_down = s_sb_cur_y - s_sb_y0;
        if (dy_down >= ms_dp(18) || code == LV_EVENT_RELEASED) {
            s_sb_gest_consumed = 1;
            mob_status_open_half(s_sb_x0);
        }
    }
}

static int mob_fs_stat_any(const char *path, char *resolved_out, int resolved_cap, asi_stat_t *st_out) {
    if (!g_asi || !g_asi->fs || !path || !path[0]) return 0;

    char alt[80];
    const char *cands[2] = { path, 0 };
    if (path[0] == '/') {
        alt[0] = 'C';
        alt[1] = ':';
        mob_str_copy(alt + 2, (int)sizeof(alt) - 2, path);
        cands[1] = alt;
    }

    for (int i = 0; i < 2; i++) {
        const char *p = cands[i];
        if (!p || !p[0]) continue;
        asi_stat_t st;
        if (g_asi->fs->stat && g_asi->fs->stat(p, &st) == 0 && !st.is_dir && st.size >= 64u) {
            if (resolved_out) mob_str_copy(resolved_out, resolved_cap, p);
            if (st_out) *st_out = st;
            return 1;
        }
        if (g_asi->fs->find && g_asi->fs->find(0, p) != 0) {
            if (resolved_out) mob_str_copy(resolved_out, resolved_cap, p);
            if (st_out) {
                st_out->size = 64u;
                st_out->is_dir = 0;
            }
            return 1;
        }
    }
    return 0;
}

static int mob_focus_existing_wlf(const uint8_t *hdr_buf, uint32_t got) {
    if (got < WLF_HEADER_SIZE) return 0;
    const wlf_header_t *wh = (const wlf_header_t *)hdr_buf;
    if (wh->magic != WLF_MAGIC) return 0;
    for (int i = 0; i < MAX_WINS; i++) {
        winrec_t *r = g_recs[i];
        if (!r || !r->win || !lv_obj_is_valid(r->win)) continue;
        if ((wh->title[0] && mob_str_eq_ci(r->title, wh->title)) ||
            (wh->name[0] && mob_str_eq_ci(r->title, wh->name))) {
            if (s_home_anim_win == r->win) {
                s_home_anim_win = 0;
                s_home_anim_rec = 0;
            }
            lv_anim_delete(r->win, NULL);
            lv_obj_set_style_opa(r->win, LV_OPA_COVER, 0);
            lv_obj_set_pos(r->win, 0, 0);
            lv_obj_set_hidden(r->win, false);
            lv_obj_move_foreground(r->win);
            return 1;
        }
    }
    return 0;
}

int wlf_launch_path(const char *path) {
    if (!path || !path[0] || !g_asi || !g_asi->fs) return -1;

    char resolved[80];
    asi_stat_t st;
    if (!mob_fs_stat_any(path, resolved, (int)sizeof(resolved), &st)) {
        return -1;
    }

    int is_ring3_elf = 0;
    uint8_t hdr_buf[WLF_HEADER_SIZE];
    uint32_t got = 0;
    if (g_asi->fs->read_path) {
        got = g_asi->fs->read_path(resolved, hdr_buf, (uint32_t)sizeof(hdr_buf));
    }
    if (got == 0) {
        (void)afs_read_at(resolved, hdr_buf, (uint32_t)sizeof(hdr_buf), &got);
    }
    if (got >= 4u && hdr_buf[0] == 0x7Fu && hdr_buf[1] == 'E' &&
        hdr_buf[2] == 'L' && hdr_buf[3] == 'F') {
        is_ring3_elf = 1;
    } else if (got >= WLF_HEADER_SIZE) {
        const wlf_header_t *wh = (const wlf_header_t *)hdr_buf;
        if (wh->magic == WLF_MAGIC && (wh->flags & WLF_FLAG_RING3_ELF)) {
            is_ring3_elf = 1;
        }
    }

    if (mob_focus_existing_wlf(hdr_buf, got)) {
        return 0;
    }

    if (is_ring3_elf && g_asi->posix && g_asi->posix->spawn_elf_path) {
        dsk_loading_show("Uygulama başlatılıyor...");
        char *argv[2] = { resolved, 0 };
        int rc = g_asi->posix->spawn_elf_path(resolved, argv, 1);
        if (rc >= 0) return 0;
        dsk_loading_hide();
        return rc;
    }

    if (wlf_scan_one(resolved) == 0 && got >= WLF_HEADER_SIZE) {
        const wlf_header_t *wh = (const wlf_header_t *)hdr_buf;
        int di = dyn_find(wh->name);
        if (di >= 0) {
            open_registry_app(arctian_app_count + di);
            return 0;
        }
    }

    if (g_asi->posix && g_asi->posix->spawn_elf_path) {
        dsk_loading_show("Uygulama başlatılıyor...");
        char *argv[2] = { resolved, 0 };
        int rc = g_asi->posix->spawn_elf_path(resolved, argv, 1);
        if (rc >= 0) return 0;
        dsk_loading_hide();
        return rc;
    }
    return -1;
}

int launch_wlf(const char *path) {
    return wlf_launch_path(path);
}

static void mob_webkit_launch(void) {
    static const char *const k_titles[4] = {
        "Arctian WebKit", "Tarayici", "Arctian Tarayıcısı", "Arctian Browser"
    };
    for (int i = 0; i < 4; i++) {
        winrec_t *existing = win_find(k_titles[i]);
        if (existing && existing->win && lv_obj_is_valid(existing->win)) {
            lv_anim_delete(existing->win, NULL);
            lv_obj_set_style_opa(existing->win, LV_OPA_COVER, 0);
            lv_obj_set_y(existing->win, 0);
            lv_obj_set_hidden(existing->win, false);
            lv_obj_move_foreground(existing->win);
            mobile_shell_adapt_now();
            return;
        }
    }

    if (mob_fs_stat_any("/webkit.wlf", 0, 0, 0)) {
        arctian_shell_launch("browser");
        return;
    }

    int idx = app_idx_by_name("browser");
    if (idx >= 0) {
        open_registry_app(idx);
        mobile_shell_adapt_now();
        return;
    }

    arctian_shell_launch("browser");
}

static lv_obj_t *s_notlar_ta = 0;

static void mob_notlar_save_cb(lv_event_t *e) {
    (void)e;
    if (!s_notlar_ta || !g_asi || !g_asi->fs) return;
    const char *txt = lv_textarea_get_text(s_notlar_ta);
    if (!txt) txt = "";
    uint32_t n = 0;
    while (txt[n]) n++;
    void *f = 0;
    if (g_asi->fs->find_in) f = g_asi->fs->find_in("C:/belgeler", "notlar.txt");
    if (!f && g_asi->fs->create_in) f = g_asi->fs->create_in("C:/belgeler", "notlar.txt", 0);
    if (f && g_asi->fs->write) g_asi->fs->write(f, txt, n);
}

static void mob_notlar_launch(void) {
    if (wlf_launch_path("/apps/arctian_notlar-aarch64.wlf") == 0) return;
    if (wlf_launch_path("/apps/arctian_notlar.wlf") == 0) return;

    int di = dyn_find("arctian_notlar");
    if (di >= 0) {
        open_registry_app(arctian_app_count + di);
        return;
    }

    /* Yerlesik Arctian Notlar (32-bit/fallback) */
    winrec_t *existing = win_find("Arctian Notlar");
    if (existing && existing->win) {
        lv_obj_set_hidden(existing->win, false);
        lv_obj_move_foreground(existing->win);
        mobile_shell_adapt_now();
        return;
    }
    lv_obj_t *body = create_window("Arctian Notlar", 460, 740);
    if (!body) return;
    lv_obj_t *win = lv_obj_get_parent(body);
    if (win) lv_obj_set_user_flag(win, 4, true);

    lv_obj_set_style_bg_color(body, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(body, mobile_shell_status_h() + ms_dp(8), 0);
    lv_obj_set_style_pad_bottom(body, mobile_shell_nav_h() + ms_dp(12), 0);
    lv_obj_set_style_pad_left(body, ms_dp(16), 0);
    lv_obj_set_style_pad_right(body, ms_dp(16), 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, ms_dp(12), 0);

    lv_obj_t *hdr = lv_obj_create(body);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), ms_dp(44));
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ttl = lv_label_create(hdr);
    lv_label_set_text(ttl, "Arctian Notlar");
    lv_obj_set_style_text_color(ttl, lv_color_hex(ADL_TEXT), 0);
    lv_obj_set_style_text_font(ttl, adl_font_get(24), 0);

    lv_obj_t *sbtn = lv_obj_create(hdr);
    lv_obj_remove_style_all(sbtn);
    lv_obj_set_size(sbtn, LV_SIZE_CONTENT, ms_dp(34));
    lv_obj_set_style_pad_hor(sbtn, ms_dp(16), 0);
    lv_obj_set_style_radius(sbtn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(sbtn, lv_color_hex(ADL_ACCENT), 0);
    lv_obj_set_style_bg_opa(sbtn, LV_OPA_COVER, 0);
    lv_obj_set_clickable(sbtn, true);
    lv_obj_add_event_cb(sbtn, mob_notlar_save_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *sl = lv_label_create(sbtn);
    lv_label_set_text(sl, "Kaydet");
    lv_obj_set_style_text_color(sl, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_text_font(sl, adl_font_get(14), 0);
    lv_obj_center(sl);

    s_notlar_ta = lv_textarea_create(body);
    lv_obj_set_width(s_notlar_ta, LV_PCT(100));
    lv_obj_set_flex_grow(s_notlar_ta, 1);
    lv_obj_set_style_bg_color(s_notlar_ta, lv_color_hex(ADL_SURFACE_2), 0);
    lv_obj_set_style_bg_opa(s_notlar_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_notlar_ta, ms_dp(20), 0);
    lv_obj_set_style_border_width(s_notlar_ta, 1, 0);
    lv_obj_set_style_border_color(s_notlar_ta, lv_color_hex(ADL_BORDER), 0);
    lv_obj_set_style_border_opa(s_notlar_ta, 40, 0);
    lv_obj_set_style_pad_all(s_notlar_ta, ms_dp(16), 0);
    lv_obj_set_style_text_color(s_notlar_ta, lv_color_hex(ADL_TEXT), 0);
    lv_obj_set_style_text_font(s_notlar_ta, adl_font_get(16), 0);
    lv_textarea_set_placeholder_text(s_notlar_ta, "Notunuzu buraya yazin...");

    char buf[2048];
    uint32_t out_n = 0;
    if (g_asi && g_asi->fs && g_asi->fs->read_path) {
        out_n = g_asi->fs->read_path("C:/belgeler/notlar.txt", buf, sizeof(buf) - 1);
    }
    if (out_n > 0 && out_n < sizeof(buf)) {
        buf[out_n] = 0;
        lv_textarea_set_text(s_notlar_ta, buf);
    } else {
        lv_textarea_set_text(s_notlar_ta, "Arctian OS Mobile Notlar\n\nBuraya dokunup yazabilirsiniz.");
    }
    mobile_shell_adapt_now();
}

static void mob_launch_core_app(const mob_app_def_t *def) {
    if (!def) return;
    mobile_shell_kb_hide();
    mob_switcher_close();
    qc_close_panels();

    if (mob_str_eq_ci(def->id, "browser")) {
        mob_webkit_launch();
        return;
    }
    if (mob_str_eq_ci(def->id, "arctian_notlar")) {
        mob_notlar_launch();
        return;
    }
    if (def->wlf_path && wlf_launch_path(def->wlf_path) == 0) {
        return;
    }
    int idx = app_idx_by_name(def->id);
    if (idx >= 0) {
        open_registry_app(idx);
        return;
    }
    arctian_shell_launch(def->id);
}

static void mob_launch_dyn_app(const mob_dyn_wlf_t *item) {
    if (!item || !item->path[0]) return;
    mobile_shell_kb_hide();
    mob_switcher_close();
    qc_close_panels();
    if (wlf_launch_path(item->path) < 0) {
        show_error_window("Uygulama açılamadı", item->path);
    }
}

static void mob_app_launch_cb(lv_event_t *e) {
    const mob_app_def_t *def = (const mob_app_def_t *)lv_event_get_user_data(e);
    mob_launch_core_app(def);
}

static void mob_dyn_wlf_launch_cb(lv_event_t *e) {
    const mob_dyn_wlf_t *item = (const mob_dyn_wlf_t *)lv_event_get_user_data(e);
    mob_launch_dyn_app(item);
}

/* Mobil No-SIM / No-Camera politikasina gore yasakli uygulama adlari. */
static int mob_is_blocked_name(const char *nm) {
    static const char *const k_blk[] = {
        "phone", "telefon", "dialer", "sms", "message", "mesaj",
        "camera", "kamera", "cellular", "modem"
    };
    if (!nm || !nm[0]) return 0;
    for (int i = 0; i < (int)(sizeof(k_blk) / sizeof(k_blk[0])); i++) {
        if (mob_str_contains_ci(nm, k_blk[i])) return 1;
    }
    return 0;
}

static int mob_is_core_wlf(const char *child) {
    static const char *const k_skip[] = {
        "rpi_diag.wlf", "rpi_diag-aarch64.wlf",
        "terminal.wlf", "terminal-aarch64.wlf",
        "dosya.wlf", "dosya-aarch64.wlf",
        "hesap.wlf", "hesap-aarch64.wlf",
        "medya.wlf", "medya-aarch64.wlf",
        "firefox-mobile-aarch64.wlf", "firefox-aarch64.wlf", "firefox.wlf",
        "arctian_notlar-aarch64.wlf", "arctian_notlar.wlf"
    };
    if (mob_is_blocked_name(child)) return 1;
    for (int i = 0; i < (int)(sizeof(k_skip) / sizeof(k_skip[0])); i++) {
        if (mob_str_eq_ci(child, k_skip[i])) return 1;
    }
    return 0;
}

static lv_obj_t *mob_find_body(lv_obj_t *win) {
    if (!win) return 0;
    uint32_t n = lv_obj_get_child_cnt(win);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *ch = lv_obj_get_child(win, (int32_t)i);
        if (ch && lv_obj_has_flag(ch, LV_OBJ_FLAG_USER_2)) return ch;
    }
    return 0;
}

static void mob_suppress_desktop_chrome(void) {
    if (g_icon_layer && lv_obj_is_valid(g_icon_layer)) {
        lv_obj_delete(g_icon_layer);
        g_icon_layer = 0;
        for (int i = 0; i < MAX_DICONS; i++) {
            g_dicons[i].cell = 0;
        }
        g_dicon_count = 0;
        g_sel_count   = 0;
    }
    if (g_rubber && lv_obj_is_valid(g_rubber) && !lv_obj_is_hidden(g_rubber)) {
        lv_obj_set_hidden(g_rubber, true);
    }
    if (g_taskbar && lv_obj_is_valid(g_taskbar) && !lv_obj_is_hidden(g_taskbar)) {
        lv_obj_set_hidden(g_taskbar, true);
    }
    if (g_start_menu && lv_obj_is_valid(g_start_menu) && !lv_obj_is_hidden(g_start_menu)) {
        lv_obj_set_hidden(g_start_menu, true);
    }
    if (s_root && lv_obj_is_valid(s_root) && g_wallpaper && lv_obj_is_valid(g_wallpaper) &&
        lv_obj_get_parent(g_wallpaper) == lv_obj_get_parent(s_root)) {
        int wi = (int)lv_obj_get_index(g_wallpaper);
        int ri = (int)lv_obj_get_index(s_root);
        if (ri <= wi) {
            lv_obj_move_to_index(s_root, wi + 1);
        }
    }
}

static void mob_adapt_windows(void) {
    if (!s_root) return;
    mob_suppress_desktop_chrome();
    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    if (sw <= 0 || sh <= 0) return;

    int has_visible_app = 0;
    int body_y = s_top_inset;
    int body_h = sh - s_top_inset - s_bot_inset;
    if (body_h < ms_dp(180)) {
        body_y = 0;
        body_h = sh - s_bot_inset;
    }
    if (body_h < 120) body_h = sh;

    for (int i = 0; i < MAX_WINS; i++) {
        winrec_t *r = g_recs[i];
        if (!r || !r->win || !lv_obj_is_valid(r->win)) continue;
        if (lv_obj_is_hidden(r->win)) continue;
        has_visible_app = 1;

        /* Tam ekran USER_3 pencereleri kenardan kenara kalir; normal uygulama
         * pencereleri masaustu cercevesi olmadan (0,0)-(sw,sh) ekrani doldurur. */
        if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_3)) continue;

        /* Swipe-up ana ekran animasyonu surerken pencere geometrisini ezme */
        if (s_home_anim_win && r->win == s_home_anim_win &&
            winrec_alive(s_home_anim_rec) && s_home_anim_rec == r) {
            continue;
        }

        if (!lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_1)) {
            win_set_maximized(r->win, 1);
            lv_anim_delete(r->win, NULL);
            lv_obj_set_style_opa(r->win, LV_OPA_COVER, 0);
        }
        lv_obj_set_style_clip_corner(r->win, false, 0);
        lv_obj_set_style_radius(r->win, 0, 0);
        lv_obj_set_style_border_width(r->win, 0, 0);
        lv_obj_set_style_shadow_width(r->win, 0, 0);
        lv_obj_set_style_shadow_opa(r->win, 0, 0);
        lv_obj_set_style_bg_color(r->win, lv_color_hex(ADL_BG), 0);
        lv_obj_set_style_bg_opa(r->win, LV_OPA_COVER, 0);

        if (lv_obj_get_style_opa(r->win, 0) != LV_OPA_COVER) {
            lv_obj_set_style_opa(r->win, LV_OPA_COVER, 0);
        }
        if (lv_obj_get_x(r->win) != 0 || lv_obj_get_y(r->win) != 0 ||
            lv_obj_get_width(r->win) != sw || lv_obj_get_height(r->win) != sh) {
            lv_anim_delete(r->win, NULL);
            lv_obj_set_style_opa(r->win, LV_OPA_COVER, 0);
            lv_obj_set_pos(r->win, 0, 0);
            lv_obj_set_size(r->win, sw, sh);
        }

        lv_obj_t *body = mob_find_body(r->win);
        if (body) {
            int body_changed = 0;
            if (lv_obj_has_flag(body, LV_OBJ_FLAG_USER_4)) {
                if (lv_obj_get_x(body) != 0 || lv_obj_get_y(body) != 0 ||
                    lv_obj_get_width(body) != sw || lv_obj_get_height(body) != sh) {
                    lv_obj_set_pos(body, 0, 0);
                    lv_obj_set_size(body, sw, sh);
                    body_changed = 1;
                }
            } else {
                if (lv_obj_get_x(body) != 0 || lv_obj_get_y(body) != body_y ||
                    lv_obj_get_width(body) != sw || lv_obj_get_height(body) != body_h) {
                    lv_obj_set_pos(body, 0, body_y);
                    lv_obj_set_size(body, sw, body_h);
                    body_changed = 1;
                }
            }
            if (body_changed && r->relayout) {
                r->relayout(body);
            }
        }
    }

    if (s_status_bar && lv_obj_is_valid(s_status_bar)) {
        int overlay_open = qc_is_open() || (s_switcher && lv_obj_is_valid(s_switcher));
        if (overlay_open || !has_visible_app) {
            lv_obj_set_style_bg_opa(s_status_bar, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(s_status_bar, 0, 0);
        } else {
            lv_obj_set_style_bg_color(s_status_bar, lv_color_hex(ADL_BG), 0);
            lv_obj_set_style_bg_opa(s_status_bar, 185, 0);
            lv_obj_set_style_border_width(s_status_bar, 0, 0);
        }
    }
}

void mobile_shell_adapt_now(void) {
    if (!s_root) return;
    mob_adapt_windows();
    mob_sync_cursor(1);
}

void mobile_shell_set_locked(int locked) {
    if (s_root && lv_obj_is_valid(s_root)) {
        lv_obj_set_hidden(s_root, locked ? true : false);
    }
    if (s_status_bar && lv_obj_is_valid(s_status_bar)) {
        lv_obj_set_hidden(s_status_bar, locked ? true : false);
    }
    if (s_nav_pill_area && lv_obj_is_valid(s_nav_pill_area)) {
        lv_obj_set_hidden(s_nav_pill_area, locked ? true : false);
    }
    if (s_nav_pill_vis && lv_obj_is_valid(s_nav_pill_vis)) {
        lv_obj_set_hidden(s_nav_pill_vis, locked ? true : false);
    }
    if (locked) {
        s_edge_cand      = 0;
        s_edge_engaged   = 0;
        s_edge_springing = 0;
        edge_pull_side   = 0;
        edge_pull_dist   = 0.0f;
        edge_pull_anim   = 0.0f;
        s_bot_cand       = 0;
        s_bot_zone_mode  = 0;
        s_bot_engaged    = 0;
        s_bot_springing  = 0;
        bottom_pull_dist = 0.0f;
        s_bot_anim       = 0.0f;
        if (s_edge_cv && lv_obj_is_valid(s_edge_cv)) lv_obj_set_hidden(s_edge_cv, true);
        if (s_recents_hint && lv_obj_is_valid(s_recents_hint)) lv_obj_set_hidden(s_recents_hint, true);
        mob_bot_preview_reset();
        mob_bot_render_pill();
        mobile_shell_kb_hide();
        mob_switcher_close();
    }
}

/* ---------------------------------------------------------------- */
/* Arama hapi ile canli filtreleme                                   */
/* ---------------------------------------------------------------- */

static void mob_filter_apps(const char *query) {
    const char *q = query ? query : "";
    int visible = 0;
    for (int i = 0; i < s_tile_n; i++) {
        if (!s_tiles[i].tile || !lv_obj_is_valid(s_tiles[i].tile)) continue;
        int match = (!q[0]) || mob_str_contains_ci(s_tiles[i].search_key, q);
        lv_obj_set_hidden(s_tiles[i].tile, !match);
        if (match) visible++;
    }
    if (s_empty_lbl && lv_obj_is_valid(s_empty_lbl)) {
        lv_obj_set_hidden(s_empty_lbl, !(visible == 0 && q[0]));
    }
    if (s_search_clr && lv_obj_is_valid(s_search_clr)) {
        lv_obj_set_hidden(s_search_clr, !q[0]);
    }
}

static void mob_search_changed_cb(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    const char *txt = ta ? lv_textarea_get_text(ta) : "";
    mob_filter_apps(txt);
}

static void mob_search_ready_cb(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    const char *txt = ta ? lv_textarea_get_text(ta) : "";
    if (!txt || !txt[0]) return;
    for (int i = 0; i < s_tile_n; i++) {
        if (!s_tiles[i].tile || lv_obj_is_hidden(s_tiles[i].tile)) continue;
        if (s_tiles[i].core_def) {
            mob_launch_core_app(s_tiles[i].core_def);
        } else if (s_tiles[i].dyn_def) {
            mob_launch_dyn_app(s_tiles[i].dyn_def);
        }
        return;
    }
}

static void mob_search_clear_cb(lv_event_t *e) {
    (void)e;
    if (s_search_ta && lv_obj_is_valid(s_search_ta)) {
        lv_textarea_set_text(s_search_ta, "");
    }
    mob_filter_apps("");
}

static void mob_search_pill_click_cb(lv_event_t *e) {
    (void)e;
    if (s_search_ta && lv_obj_is_valid(s_search_ta)) {
        lv_obj_add_state(s_search_ta, LV_STATE_FOCUSED);
        mobile_shell_kb_attach(s_search_ta);
    }
}

/* ---------------------------------------------------------------- */
/* Global Otomatik Ekran Klavyesi (Arctian OS Mobile)               */
/* ---------------------------------------------------------------- */

static void mob_kb_sync_search_pill(int kb_visible, int kb_top_y) {
    if (!s_search_pill || !lv_obj_is_valid(s_search_pill)) return;
    if (s_search_base_y <= 0) return;

    if (kb_visible && s_mob_kb_ta && s_mob_kb_ta == s_search_ta &&
        s_cur_w > 0 && s_cur_h > 0 && s_cur_w <= s_cur_h) {
        int srch_h = (int)lv_obj_get_height(s_search_pill);
        if (srch_h <= 0) srch_h = mob_clamp(ms_dp(44), 38, 164);
        int lifted_y = kb_top_y - srch_h - ms_dp(8);
        int min_y = s_top_inset + ms_dp(4);
        if (lifted_y < min_y) lifted_y = min_y;
        lv_obj_set_y(s_search_pill, lifted_y);
        lv_obj_move_foreground(s_search_pill);
    } else {
        lv_obj_set_y(s_search_pill, s_search_base_y);
    }
}

static void mob_kb_style(lv_obj_t *kb) {
    if (!kb) return;
    int key_r = mob_clamp(ms_dp(10), 10, 22);
    lv_font_t *f_kb = adl_font_get(mob_clamp(ms_dp(15), 14, 42));
    if (!f_kb) f_kb = adl_font();

    lv_obj_set_style_radius(kb, ms_dp(16), 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x111623u), 0);
    lv_obj_set_style_bg_opa(kb, 240, 0);
    lv_obj_set_style_border_width(kb, 1, 0);
    lv_obj_set_style_border_color(kb, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(kb, 28, 0);
    lv_obj_set_style_pad_all(kb, ms_dp(6), 0);
    lv_obj_set_style_pad_row(kb, ms_dp(5), 0);
    lv_obj_set_style_pad_column(kb, ms_dp(4), 0);
    lv_obj_set_style_shadow_width(kb, ms_dp(18), 0);
    lv_obj_set_style_shadow_color(kb, lv_color_hex(0x000000u), 0);
    lv_obj_set_style_shadow_opa(kb, 110, 0);
    lv_obj_set_style_shadow_ofs_y(kb, -ms_dp(4), 0);

    lv_obj_set_style_radius(kb, key_r, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x1D2538u), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, 232, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 1, LV_PART_ITEMS);
    lv_obj_set_style_border_color(kb, lv_color_hex(0xFFFFFFu), LV_PART_ITEMS);
    lv_obj_set_style_border_opa(kb, 22, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(0xF8FAFCu), LV_PART_ITEMS);
    if (f_kb) lv_obj_set_style_text_font(kb, f_kb, LV_PART_ITEMS);

    lv_obj_set_style_bg_color(kb, lv_color_hex(0x2A3652u), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(kb, 242, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(kb, lv_color_hex(0xE2E8F0u), LV_PART_ITEMS | LV_STATE_CHECKED);

    lv_obj_set_style_bg_color(kb, lv_color_hex(0x38BDF8u), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(kb, 210, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(kb, lv_color_hex(0xFFFFFFu), LV_PART_ITEMS | LV_STATE_PRESSED);
}

static const char *const k_mob_kb_lc_map[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "Sil", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", ".", "Git", "\n",
    "1#?", "/", " ", "-", "_", "Kapat", ""
};
static const lv_buttonmatrix_ctrl_t k_mob_kb_lc_ctrl[] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2, 1, 1, 1, 1, 1, 1, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2, 1, 5, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2
};

static const char *const k_mob_kb_uc_map[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "Sil", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", ".", "Git", "\n",
    "1#?", "/", " ", "-", "_", "Kapat", ""
};
static const lv_buttonmatrix_ctrl_t k_mob_kb_uc_ctrl[] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2, 1, 1, 1, 1, 1, 1, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2, 1, 5, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2
};

static const char *const k_mob_kb_sp_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "%", "&", "*", "(", ")", "-", "Sil", "\n",
    "abc", "+", "=", "/", ":", ";", "!", "?", ".", "Git", "\n",
    "ABC", "_", " ", ",", "\"", "Kapat", ""
};
static const lv_buttonmatrix_ctrl_t k_mob_kb_sp_ctrl[] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2, 1, 1, 1, 1, 1, 1, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2, 1, 5, 1, 1, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2
};

static void mob_kb_custom_val_cb(lv_event_t *e) {
    lv_obj_t *kb = lv_event_get_target(e);
    if (!kb || !s_mob_kb_ta || !lv_obj_is_valid(s_mob_kb_ta)) return;
    uint32_t bid = lv_buttonmatrix_get_selected_button(kb);
    if (bid == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char *txt = lv_buttonmatrix_get_button_text(kb, bid);
    if (!txt) return;

    if (lv_strcmp(txt, "Sil") == 0) {
        lv_textarea_delete_char(s_mob_kb_ta);
        lv_event_stop_processing(e);
        return;
    }
    if (lv_strcmp(txt, "Git") == 0) {
        lv_obj_t *ta = s_mob_kb_ta;
        mobile_shell_kb_hide();
        if (ta && lv_obj_is_valid(ta)) {
            lv_obj_send_event(ta, LV_EVENT_READY, NULL);
        }
        lv_event_stop_processing(e);
        return;
    }
    if (lv_strcmp(txt, "Kapat") == 0) {
        lv_obj_t *ta = s_mob_kb_ta;
        mobile_shell_kb_hide();
        if (ta && lv_obj_is_valid(ta)) {
            lv_obj_send_event(ta, LV_EVENT_CANCEL, NULL);
        }
        lv_event_stop_processing(e);
        return;
    }
    if (lv_strcmp(txt, "ABC") == 0) {
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
        lv_event_stop_processing(e);
        return;
    }
    if (lv_strcmp(txt, "abc") == 0) {
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
        lv_event_stop_processing(e);
        return;
    }
    if (lv_strcmp(txt, "1#?") == 0) {
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_SPECIAL);
        lv_event_stop_processing(e);
        return;
    }
    lv_textarea_add_text(s_mob_kb_ta, txt);
    lv_event_stop_processing(e);
}

static void mob_kb_del_cb(lv_event_t *e) {
    (void)e;
    s_mob_kb    = 0;
    s_mob_kb_ta = 0;
}

static void mob_kb_event_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        lv_obj_t *ta = s_mob_kb_ta;
        mobile_shell_kb_hide();
        if (ta && lv_obj_is_valid(ta)) {
            lv_obj_send_event(ta, code, NULL);
        }
    }
}

void mobile_shell_kb_hide(void) {
    s_mob_kb_ta = 0;
    if (s_mob_kb && lv_obj_is_valid(s_mob_kb)) {
        lv_obj_t *prev = lv_keyboard_get_textarea(s_mob_kb);
        if (prev && lv_obj_is_valid(prev)) {
            lv_keyboard_set_textarea(s_mob_kb, NULL);
        }
        if (!lv_obj_is_hidden(s_mob_kb)) {
            lv_obj_set_hidden(s_mob_kb, true);
        }
    }
    mob_kb_sync_search_pill(0, 0);
}

void mobile_shell_kb_attach(lv_obj_t *ta) {
    if (!s_root || s_mob_sleeping) return;
    if (!ta || !lv_obj_is_valid(ta)) return;
    if (ta == s_mob_kb) return;
    if (!lv_obj_check_type(ta, &lv_textarea_class)) return;
    if (s_mob_lock && lv_obj_is_valid(s_mob_lock) &&
        !lv_obj_is_hidden(s_mob_lock)) {
        return;
    }

    lv_obj_t *top_layer = lv_layer_top();
    if (!top_layer) top_layer = lv_screen_active();
    if (!top_layer) return;

    int created = 0;
    if (!s_mob_kb || !lv_obj_is_valid(s_mob_kb)) {
        s_mob_kb = lv_keyboard_create(top_layer);
        if (!s_mob_kb) return;
        lv_obj_remove_event_cb(s_mob_kb, lv_keyboard_def_event_cb);
        lv_keyboard_set_map(s_mob_kb, LV_KEYBOARD_MODE_TEXT_LOWER, k_mob_kb_lc_map, k_mob_kb_lc_ctrl);
        lv_keyboard_set_map(s_mob_kb, LV_KEYBOARD_MODE_TEXT_UPPER, k_mob_kb_uc_map, k_mob_kb_uc_ctrl);
        lv_keyboard_set_map(s_mob_kb, LV_KEYBOARD_MODE_SPECIAL,    k_mob_kb_sp_map, k_mob_kb_sp_ctrl);
        mob_kb_style(s_mob_kb);
        lv_keyboard_set_mode(s_mob_kb, LV_KEYBOARD_MODE_TEXT_LOWER);
        lv_obj_add_event_cb(s_mob_kb, mob_kb_custom_val_cb, LV_EVENT_VALUE_CHANGED, 0);
        lv_obj_add_event_cb(s_mob_kb, mob_kb_event_cb, LV_EVENT_READY, 0);
        lv_obj_add_event_cb(s_mob_kb, mob_kb_event_cb, LV_EVENT_CANCEL, 0);
        lv_obj_add_event_cb(s_mob_kb, mob_kb_del_cb, LV_EVENT_DELETE, 0);
        created = 1;
    }

    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    int nav_h = mobile_shell_nav_h();
    int min_h = mob_clamp(ms_dp(150), 140, sh / 2);
    int max_h = (sh * 44) / 100;
    if (max_h < min_h) max_h = min_h;
    int kb_h = mob_clamp((sh * 34) / 100, min_h, max_h);
    int kb_w = sw - ms_dp(8);
    if (kb_w < 200) kb_w = sw;

    lv_obj_set_size(s_mob_kb, kb_w, kb_h);
    lv_obj_align(s_mob_kb, LV_ALIGN_BOTTOM_MID, 0, -nav_h);

    int was_hidden = lv_obj_is_hidden(s_mob_kb) ? 1 : 0;
    int ta_changed = (s_mob_kb_ta != ta) ? 1 : 0;

    if (created || was_hidden || ta_changed) {
        s_mob_kb_ta = ta;
        lv_keyboard_set_textarea(s_mob_kb, ta);
        if (was_hidden || ta_changed) {
            lv_keyboard_set_mode(s_mob_kb, LV_KEYBOARD_MODE_TEXT_LOWER);
        }
        lv_obj_set_hidden(s_mob_kb, false);
    }

    lv_obj_move_foreground(s_mob_kb);
    if (s_nav_pill_area && lv_obj_is_valid(s_nav_pill_area)) {
        lv_obj_move_foreground(s_nav_pill_area);
    }
    if (s_nav_pill_vis && lv_obj_is_valid(s_nav_pill_vis)) {
        lv_obj_move_foreground(s_nav_pill_vis);
    }

    mob_kb_sync_search_pill(1, sh - nav_h - kb_h);
}

void mobile_shell_on_obj_event(lv_obj_t *obj, lv_event_code_t code) {
    if (!mobile_shell_is_active() || !obj) return;

    if (code == LV_EVENT_DELETE) {
        if (obj == s_mob_kb_ta) {
            mobile_shell_kb_hide();
        }
        return;
    }

    if (code != LV_EVENT_FOCUSED && code != LV_EVENT_CLICKED && code != LV_EVENT_DEFOCUSED) {
        return;
    }
    if (obj == s_mob_kb) return;
    if (!lv_obj_is_valid(obj)) return;

    if (code == LV_EVENT_FOCUSED || code == LV_EVENT_CLICKED) {
        if (lv_obj_check_type(obj, &lv_textarea_class)) {
            mobile_shell_kb_attach(obj);
        }
    } else if (code == LV_EVENT_DEFOCUSED) {
        if (obj == s_mob_kb_ta) {
            lv_obj_t *act = lv_indev_get_active_obj();
            if (act && act != obj && lv_obj_is_valid(act) &&
                lv_obj_check_type(act, &lv_textarea_class)) {
                return;
            }
            mobile_shell_kb_hide();
        }
    }
}

/* ---------------------------------------------------------------- */
/* Son Uygulamalar / Uygulama Degistirici (Recent Apps Switcher)     */
/* ---------------------------------------------------------------- */

static void mob_switcher_open(void);

static void mob_switcher_card_cb(lv_event_t *e) {
    winrec_t *r = (winrec_t *)lv_event_get_user_data(e);
    mob_switcher_close();
    if (!r || !winrec_alive(r) || !r->win || !lv_obj_is_valid(r->win)) return;
    if (s_home_anim_win == r->win) {
        s_home_anim_win = 0;
        s_home_anim_rec = 0;
    }
    lv_anim_delete(r->win, NULL);
    lv_obj_set_style_opa(r->win, LV_OPA_COVER, 0);
    lv_obj_set_pos(r->win, 0, 0);
    lv_obj_set_hidden(r->win, false);
    lv_obj_move_foreground(r->win);
    if (s_status_bar && lv_obj_is_valid(s_status_bar)) lv_obj_move_foreground(s_status_bar);
    if (s_nav_pill_area && lv_obj_is_valid(s_nav_pill_area)) lv_obj_move_foreground(s_nav_pill_area);
    if (s_nav_pill_vis && lv_obj_is_valid(s_nav_pill_vis)) lv_obj_move_foreground(s_nav_pill_vis);
    mob_adapt_windows();
}

static void mob_switcher_close_app_cb(lv_event_t *e) {
    winrec_t *r = (winrec_t *)lv_event_get_user_data(e);
    if (r && winrec_alive(r)) {
        win_close_rec(r);
    }
    mob_switcher_close();
    for (int i = 0; i < MAX_WINS; i++) {
        if (g_recs[i] && g_recs[i]->win && lv_obj_is_valid(g_recs[i]->win)) {
            mob_switcher_open();
            break;
        }
    }
}

static void mob_switcher_close_all_cb(lv_event_t *e) {
    (void)e;
    for (int i = 0; i < MAX_WINS; i++) {
        if (g_recs[i] && g_recs[i]->win) {
            win_close_rec(g_recs[i]);
        }
    }
    mob_switcher_close();
}

static void mob_switcher_backdrop_cb(lv_event_t *e) {
    if (lv_event_get_target(e) == s_switcher) {
        mob_switcher_close();
    }
}

static void mob_switcher_open(void) {
    mobile_shell_kb_hide();
    mob_switcher_close();
    qc_close_panels();

    lv_obj_t *scr = lv_screen_active();
    if (!scr) return;

    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    mob_theme_t th = mob_get_theme();

    s_switcher = lv_obj_create(scr);
    lv_obj_remove_style_all(s_switcher);
    lv_obj_set_size(s_switcher, sw, sh);
    lv_obj_set_pos(s_switcher, 0, 0);
    lv_obj_set_style_bg_color(s_switcher, lv_color_hex(th.light_ui ? ADL_BG : 0x070B14u), 0);
    lv_obj_set_style_bg_opa(s_switcher, th.light_ui ? 220 : 205, 0);
    lv_obj_set_scrollable(s_switcher, false);
    lv_obj_set_clickable(s_switcher, true);
    lv_obj_add_event_cb(s_switcher, mob_switcher_backdrop_cb, LV_EVENT_CLICKED, 0);
    lv_obj_add_event_cb(s_switcher, mob_obj_null_del_cb, LV_EVENT_DELETE, &s_switcher);

    int side_pd = ms_dp(18);
    int hdr_y = s_top_inset + ms_dp(8);

    lv_font_t *f_hdr = adl_font_get(mob_clamp(ms_dp(15), 14, 54));
    lv_font_t *f_sub = adl_font_get(mob_clamp(ms_dp(12), 11, 44));
    if (!f_hdr) f_hdr = adl_font();
    if (!f_sub) f_sub = adl_font();

    lv_obj_t *hdr = lv_obj_create(s_switcher);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, sw - 2 * side_pd, ms_dp(34));
    lv_obj_set_pos(hdr, side_pd, hdr_y);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(hdr, false);
    lv_obj_set_clickable(hdr, false);

    lv_obj_t *hl = lv_label_create(hdr);
    lv_label_set_text(hl, "Son Uygulamalar");
    lv_obj_set_style_text_color(hl, lv_color_hex(th.txt_col), 0);
    lv_obj_set_style_text_font(hl, f_hdr, 0);

    int open_cnt = 0;
    for (int i = 0; i < MAX_WINS; i++) {
        if (g_recs[i] && g_recs[i]->win && lv_obj_is_valid(g_recs[i]->win)) open_cnt++;
    }

    if (open_cnt > 0) {
        lv_obj_t *clr_all = lv_obj_create(hdr);
        mob_apply_glass(clr_all, &th, th.tile_bg, th.tile_opa, LV_RADIUS_CIRCLE);
        lv_obj_set_size(clr_all, LV_SIZE_CONTENT, ms_dp(28));
        lv_obj_set_style_pad_hor(clr_all, ms_dp(12), 0);
        lv_obj_set_clickable(clr_all, true);
        lv_obj_add_event_cb(clr_all, mob_switcher_close_all_cb, LV_EVENT_CLICKED, 0);
        lv_obj_t *cl = lv_label_create(clr_all);
        lv_label_set_text(cl, "Tümünü Kapat");
        lv_obj_set_style_text_color(cl, lv_color_hex(th.txt_col), 0);
        lv_obj_set_style_text_font(cl, f_sub, 0);
        lv_obj_center(cl);
    }

    int list_y = hdr_y + ms_dp(44);
    int list_h = (sh - s_bot_inset) - list_y - ms_dp(12);
    if (list_h < ms_dp(120)) list_h = ms_dp(120);

    lv_obj_t *list = lv_obj_create(s_switcher);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, sw - 2 * side_pd, list_h);
    lv_obj_set_pos(list, side_pd, list_y);
    lv_obj_set_flex_flow(list, (sw > sh) ? LV_FLEX_FLOW_ROW_WRAP : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, ms_dp(10), 0);
    lv_obj_set_style_pad_column(list, ms_dp(10), 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);

    if (open_cnt == 0) {
        lv_obj_t *empty = lv_obj_create(list);
        mob_apply_glass(empty, &th, th.glass_bg, th.glass_opa, ms_dp(22));
        lv_obj_set_size(empty, sw - 2 * side_pd, ms_dp(96));
        lv_obj_t *el = lv_label_create(empty);
        lv_label_set_text(el, "Arka planda açık uygulama yok");
        lv_obj_set_style_text_color(el, lv_color_hex(th.muted_col), 0);
        lv_obj_set_style_text_font(el, f_sub, 0);
        lv_obj_center(el);
    } else {
        int card_w = (sw > sh) ? ((sw - 2 * side_pd - ms_dp(10)) / 2) : (sw - 2 * side_pd);
        int card_h = ms_dp(74);
        int ico_sz = ms_dp(36);
        for (int i = 0; i < MAX_WINS; i++) {
            winrec_t *r = g_recs[i];
            if (!r || !r->win || !lv_obj_is_valid(r->win)) continue;

            lv_obj_t *card = lv_obj_create(list);
            mob_apply_glass(card, &th, th.glass_bg, th.glass_opa, ms_dp(20));
            lv_obj_set_size(card, card_w, card_h);
            lv_obj_set_style_pad_hor(card, ms_dp(14), 0);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_clickable(card, true);
            lv_obj_add_event_cb(card, mob_switcher_card_cb, LV_EVENT_CLICKED, r);

            lv_obj_t *left = lv_obj_create(card);
            lv_obj_remove_style_all(left);
            lv_obj_set_size(left, card_w - ms_dp(72), card_h - ms_dp(12));
            lv_obj_set_flex_flow(left, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(left, ms_dp(12), 0);
            lv_obj_set_scrollable(left, false);
            lv_obj_set_clickable(left, false);

            int ai = app_idx_by_title(r->title);
            if (ai < 0 && (mob_str_contains_ci(r->title, "WebKit") || mob_str_contains_ci(r->title, "Taray"))) {
                ai = app_idx_by_name("browser");
            }
            const arctian_app_t *app = (ai >= 0) ? app_get(ai) : 0;
            lv_obj_t *ic = (app && ((app->icon_png && app->icon_png_len > 0) ||
                                    (app->icon_svg && app->icon_svg[0])))
                           ? make_app_icon(left, app, ico_sz)
                           : make_icon(left, SVG_MOB_WLF, ico_sz);
            if (ic) lv_obj_set_clickable(ic, false);

            lv_obj_t *meta = lv_obj_create(left);
            lv_obj_remove_style_all(meta);
            lv_obj_set_size(meta, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(meta, ms_dp(2), 0);
            lv_obj_set_scrollable(meta, false);
            lv_obj_set_clickable(meta, false);

            lv_obj_t *tl = lv_label_create(meta);
            lv_label_set_text(tl, r->title[0] ? r->title : "Uygulama");
            lv_obj_set_style_text_color(tl, lv_color_hex(th.txt_col), 0);
            lv_obj_set_style_text_font(tl, f_hdr, 0);
            lv_obj_set_width(tl, card_w - ms_dp(130));
            lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);

            lv_obj_t *st = lv_label_create(meta);
            lv_label_set_text(st, lv_obj_is_hidden(r->win) ? "Simge Durumu" : "Etkin");
            lv_obj_set_style_text_color(st, lv_color_hex(0x38BDF8u), 0);
            lv_obj_set_style_text_font(st, f_sub, 0);

            lv_obj_t *xbtn = lv_obj_create(card);
            mob_apply_glass(xbtn, &th, th.tile_bg, th.tile_opa, LV_RADIUS_CIRCLE);
            lv_obj_set_size(xbtn, ms_dp(30), ms_dp(30));
            lv_obj_set_clickable(xbtn, true);
            lv_obj_add_event_cb(xbtn, mob_switcher_close_app_cb, LV_EVENT_CLICKED, r);
            lv_obj_t *xl = lv_label_create(xbtn);
            lv_label_set_text(xl, "X");
            lv_obj_set_style_text_color(xl, lv_color_hex(th.txt_col), 0);
            lv_obj_set_style_text_font(xl, f_sub, 0);
            lv_obj_center(xl);
        }
    }

    lv_obj_move_foreground(s_switcher);
    mob_adapt_windows();
}

static void mob_switcher_show(void) {
    mob_switcher_open();
}

static void mob_switcher_toggle(void) {
    if (s_switcher && lv_obj_is_valid(s_switcher)) {
        mob_switcher_close();
    } else {
        mob_switcher_open();
    }
}

/* ---------------------------------------------------------------- */
/* Alt Hareket Gezinme Cubugu (Home / Recents / Back Gestures)      */
/* ---------------------------------------------------------------- */

static void mob_close_transient_panels(void) {
    mobile_shell_kb_hide();
    qc_close_panels();
    net_panel_close();
    bat_panel_close();
    menu_close();
    dialog_close();
}

static void mob_anim_y_cb(void *var, int32_t v) {
    lv_obj_set_y((lv_obj_t *)var, v);
}

static void mob_anim_opa_cb(void *var, int32_t v) {
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void mob_home_anim_done_cb(lv_anim_t *a) {
    winrec_t *r = (winrec_t *)lv_anim_get_user_data(a);
    lv_obj_t *w = (lv_obj_t *)a->var;
    if (s_home_anim_win == w) {
        s_home_anim_win = 0;
        s_home_anim_rec = 0;
    }
    if (!w || !lv_obj_is_valid(w)) return;
    if (r && winrec_alive(r) && r->win == w) {
        if (r == winrec_top()) {
            win_active_minimize();
        } else {
            lv_obj_add_flag(w, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_add_flag(w, LV_OBJ_FLAG_HIDDEN);
    }
    /* Sonraki acilista temiz gorunsun diye opa=255 ve y=0 geri yuklenir */
    lv_obj_set_style_opa(w, LV_OPA_COVER, 0);
    lv_obj_set_y(w, 0);
    mob_adapt_windows();
}

static void mob_action_home(void) {
    if (s_switcher && lv_obj_is_valid(s_switcher)) {
        mob_switcher_close();
        return;
    }
    mob_close_transient_panels();
    winrec_t *top = winrec_top();
    if (top && top->win && lv_obj_is_valid(top->win) && !lv_obj_is_hidden(top->win)) {
        if (g_reduce_motion) {
            win_active_minimize();
            mob_adapt_windows();
            return;
        }
        if (s_home_anim_win == top->win && winrec_alive(s_home_anim_rec)) {
            return;
        }
        if (s_home_anim_win && winrec_alive(s_home_anim_rec) &&
            s_home_anim_rec->win == s_home_anim_win && lv_obj_is_valid(s_home_anim_win)) {
            lv_anim_delete(s_home_anim_win, NULL);
            lv_obj_set_style_opa(s_home_anim_win, LV_OPA_COVER, 0);
            lv_obj_set_y(s_home_anim_win, 0);
        }
        s_home_anim_win = top->win;
        s_home_anim_rec = top;

        int slide_y = -mob_clamp(ms_dp(52), 40, 180);
        int cur_y = (int)lv_obj_get_y(top->win);
        lv_opa_t cur_opa = lv_obj_get_style_opa(top->win, 0);
        if (cur_opa < 40) cur_opa = LV_OPA_COVER;
        lv_anim_delete(top->win, NULL);

        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, top->win);
        lv_anim_set_values(&ay, cur_y, slide_y);
        lv_anim_set_duration(&ay, 180);
        lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ay, mob_anim_y_cb);
        lv_anim_start(&ay);

        lv_anim_t ao;
        lv_anim_init(&ao);
        lv_anim_set_var(&ao, top->win);
        lv_anim_set_values(&ao, (int32_t)cur_opa, LV_OPA_TRANSP);
        lv_anim_set_duration(&ao, 180);
        lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ao, mob_anim_opa_cb);
        lv_anim_set_completed_cb(&ao, mob_home_anim_done_cb);
        lv_anim_set_user_data(&ao, top);
        lv_anim_start(&ao);
        return;
    }
    if (s_search_ta && lv_obj_is_valid(s_search_ta)) {
        const char *q = lv_textarea_get_text(s_search_ta);
        if (q && q[0]) {
            lv_textarea_set_text(s_search_ta, "");
            mob_filter_apps("");
        }
    }
}

static void mob_action_back(void) {
    if (s_switcher && lv_obj_is_valid(s_switcher)) {
        mob_switcher_close();
        return;
    }
    if (s_mob_kb && lv_obj_is_valid(s_mob_kb) && !lv_obj_is_hidden(s_mob_kb)) {
        mobile_shell_kb_hide();
        return;
    }
    if (qc_is_open()) {
        qc_close_panels();
        return;
    }
    mob_close_transient_panels();
    winrec_t *top = winrec_top();
    if (top && top->win && !lv_obj_is_hidden(top->win)) {
        win_active_minimize();
        mob_adapt_windows();
        return;
    }
    if (s_search_ta && lv_obj_is_valid(s_search_ta)) {
        const char *q = lv_textarea_get_text(s_search_ta);
        if (q && q[0]) {
            lv_textarea_set_text(s_search_ta, "");
            mob_filter_apps("");
        }
    }
}

static void mob_pill_visual_pressed(int pressed) {
    if (!s_nav_pill_vis || !lv_obj_is_valid(s_nav_pill_vis)) return;
    if (s_bot_engaged || s_bot_springing) return;
    lv_obj_set_style_bg_opa(s_nav_pill_vis, pressed ? 245 : 200, 0);
}

static void mob_gesture_nav_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_indev_t *indev = lv_indev_get_act();
        lv_point_t pt = { 0, 0 };
        if (indev) lv_indev_get_point(indev, &pt);
        s_gest_x0 = (int)pt.x;
        s_gest_y0 = (int)pt.y;
        s_gest_cur_x = s_gest_x0;
        s_gest_cur_y = s_gest_y0;
        s_gest_active = 1;
        s_gest_consumed = 0;
        mob_pill_visual_pressed(1);
    } else if (code == LV_EVENT_PRESSING) {
        if (!s_gest_active || s_gest_consumed) return;
        lv_indev_t *indev = lv_indev_get_act();
        if (indev) {
            lv_point_t pt = { (lv_coord_t)s_gest_cur_x, (lv_coord_t)s_gest_cur_y };
            lv_indev_get_point(indev, &pt);
            s_gest_cur_x = (int)pt.x;
            s_gest_cur_y = (int)pt.y;
        }
    } else if (code == LV_EVENT_LONG_PRESSED) {
        if (s_bot_engaged) return;
        s_gest_consumed = 1;
        s_gest_active = 0;
        s_bot_cand = 0;
        mob_pill_visual_pressed(0);
        mob_switcher_toggle();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST ||
               code == LV_EVENT_INDEV_RESET) {
        mob_pill_visual_pressed(0);
        if (!s_gest_active) return;
        s_gest_active = 0;
        if (s_gest_consumed || s_bot_engaged || code != LV_EVENT_RELEASED) return;

        lv_indev_t *indev = lv_indev_get_act();
        if (indev) {
            lv_point_t pt = { (lv_coord_t)s_gest_cur_x, (lv_coord_t)s_gest_cur_y };
            lv_indev_get_point(indev, &pt);
            s_gest_cur_x = (int)pt.x;
            s_gest_cur_y = (int)pt.y;
        }
        int dx = s_gest_cur_x - s_gest_x0;

        if (dx <= -ms_dp(28)) {
            s_gest_consumed = 1;
            mob_action_back();
        } else if (dx >= ms_dp(28)) {
            s_gest_consumed = 1;
            mob_switcher_toggle();
        }
    } else if (code == LV_EVENT_CLICKED) {
        /* Duz dokunmada (tap) Ana Ekran tetiklenmez; sadece kaydirma gecerlidir */
        s_gest_consumed = 0;
    }
}

/* ---------------------------------------------------------------- */
/* Kenar (Back) & Alt (Home) "Dag" (Curved Hill) Hareket Motoru     */
/* ---------------------------------------------------------------- */

static uint64_t mob_dag_now_ms(void) {
    if (g_asi && g_asi->time && g_asi->time->ticks_ms) {
        return g_asi->time->ticks_ms();
    }
    return (uint64_t)lv_tick_get();
}

static float mob_dag_clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float mob_dag_rubber(float raw_px, float max_depth, float knee) {
    if (raw_px <= 0.0f) return 0.0f;
    return (max_depth * raw_px) / (raw_px + knee);
}

static uint32_t mob_dag_argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint8_t mob_dag_lerp_u8(uint8_t a, uint8_t b, float t) {
    t = mob_dag_clampf(t, 0.0f, 1.0f);
    return (uint8_t)((float)a + ((float)b - (float)a) * t + 0.5f);
}

static uint32_t mob_dag_blend_over(uint32_t dst, uint8_t fr, uint8_t fg, uint8_t fb, float fa) {
    if (fa <= 0.002f) return dst;
    if (fa >= 0.998f) return mob_dag_argb(255, fr, fg, fb);
    float da = (float)((dst >> 24) & 0xFFu) / 255.0f;
    float dr = (float)((dst >> 16) & 0xFFu);
    float dg = (float)((dst >> 8)  & 0xFFu);
    float db = (float)(dst & 0xFFu);
    float oa = fa + da * (1.0f - fa);
    if (oa <= 0.002f) return 0u;
    float rr = ((float)fr * fa + dr * da * (1.0f - fa)) / oa;
    float rg = ((float)fg * fa + dg * da * (1.0f - fa)) / oa;
    float rb = ((float)fb * fa + db * da * (1.0f - fa)) / oa;
    int ia = (int)(oa * 255.0f + 0.5f);
    int ir = (int)(rr + 0.5f);
    int ig = (int)(rg + 0.5f);
    int ib = (int)(rb + 0.5f);
    if (ia > 255) ia = 255;
    if (ir > 255) ir = 255;
    if (ig > 255) ig = 255;
    if (ib > 255) ib = 255;
    return mob_dag_argb((uint8_t)ia, (uint8_t)ir, (uint8_t)ig, (uint8_t)ib);
}

static uint32_t mob_dag_shade_px(float dist_in, float inv_n, float tip_fade,
                                 uint8_t bg_r, uint8_t bg_g, uint8_t bg_b, float glass_a,
                                 uint8_t rim_r, uint8_t rim_g, uint8_t rim_b, float rim_a) {
    float cov = (dist_in >= 0.5f) ? 1.0f : (dist_in + 0.5f);
    float perp = (dist_in > 0.0f) ? (dist_in * inv_n) : 0.0f;

    float rim_w = 0.0f;
    if (perp < 2.3f) {
        rim_w = (perp <= 1.5f) ? 1.0f : ((2.3f - perp) / 0.8f);
        rim_w *= tip_fade;
    }

    if (rim_w > 0.004f) {
        uint32_t base_px = mob_dag_argb((uint8_t)(glass_a + 0.5f), bg_r, bg_g, bg_b);
        uint32_t rimmed = mob_dag_blend_over(base_px, rim_r, rim_g, rim_b, (rim_a / 255.0f) * rim_w);
        uint8_t out_a = (uint8_t)((float)((rimmed >> 24) & 0xFFu) * cov + 0.5f);
        return (rimmed & 0x00FFFFFFu) | ((uint32_t)out_a << 24);
    }
    return mob_dag_argb((uint8_t)(glass_a * cov + 0.5f), bg_r, bg_g, bg_b);
}

static uint32_t mob_dag_stroke_px(uint32_t dst, float d, float radius,
                                  uint8_t cr, uint8_t cg, uint8_t cb,
                                  float vis, float trig_t, float glow_scale) {
    if (trig_t > 0.01f && d < 5.2f) {
        float gt = (5.2f - d) / 5.2f;
        float ga = gt * gt * glow_scale * trig_t * vis;
        dst = mob_dag_blend_over(dst, 56, 189, 248, ga);
    }
    if (d < radius + 0.65f) {
        float sa = (d <= radius - 0.55f) ? 1.0f : ((radius + 0.65f - d) / 1.2f);
        sa = mob_dag_clampf(sa, 0.0f, 1.0f) * vis;
        dst = mob_dag_blend_over(dst, cr, cg, cb, sa);
    }
    return dst;
}
static float mob_dag_dist_seg(float px, float py, float ax, float ay, float bx, float by) {
    float vx = bx - ax;
    float vy = by - ay;
    float wx = px - ax;
    float wy = py - ay;
    float len2 = vx * vx + vy * vy;
    float u = (len2 > 1e-6f) ? ((wx * vx + wy * vy) / len2) : 0.0f;
    u = mob_dag_clampf(u, 0.0f, 1.0f);
    float dx = wx - vx * u;
    float dy = wy - vy * u;
    return (float)sqrt((double)(dx * dx + dy * dy));
}

static int mob_dag_clamp_edge_y(int y, int sh) {
    int pad = (sh < 240) ? (sh / 4) : 110;
    if (pad > sh / 2) pad = sh / 2;
    return mob_clamp(y, pad, sh - pad);
}

static float mob_bot_max_lift(int sw) {
    return (sw <= 600) ? MOB_BOT_MAX_LIFT : (float)mob_clamp(ms_dp(24), 24, 68);
}

static float mob_bot_trig_lift(int sw) {
    return (sw <= 600) ? MOB_BOT_TRIG_LIFT : (mob_bot_max_lift(sw) * 0.58f);
}

static void mob_bot_preview_reset(void) {
    if (s_bot_preview_win && lv_obj_is_valid(s_bot_preview_win) &&
        winrec_alive(s_bot_preview_rec) && s_bot_preview_rec->win == s_bot_preview_win &&
        s_bot_preview_win != s_home_anim_win && !lv_obj_is_hidden(s_bot_preview_win)) {
        lv_obj_set_y(s_bot_preview_win, 0);
        lv_obj_set_style_opa(s_bot_preview_win, LV_OPA_COVER, 0);
    }
    s_bot_preview_win = 0;
    s_bot_preview_rec = 0;
}

static void mob_dag_render_edge(void) {
    if (!s_edge_cv || !lv_obj_is_valid(s_edge_cv) || !s_edge_buf) return;
    if (edge_pull_side == 0 || edge_pull_dist < 0.7f) {
        if (!lv_obj_is_hidden(s_edge_cv)) lv_obj_set_hidden(s_edge_cv, true);
        return;
    }

    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    if (sw <= 0 || sh <= 0) return;

    const int W = MOB_EDGE_CV_W;
    const int H = MOB_EDGE_CV_H;
    const int cy = H / 2;
    const int total = W * H;
    for (int i = 0; i < total; i++) s_edge_buf[i] = 0u;

    float depth = mob_dag_clampf(edge_pull_dist, 0.0f, MOB_EDGE_MAX_DEPTH);
    float prog  = depth / MOB_EDGE_MAX_DEPTH;
    float trig_t = mob_dag_clampf((depth - (MOB_EDGE_TRIG_DEPTH - 8.0f)) / 8.0f, 0.0f, 1.0f);

    int half_h = MOB_EDGE_HALF_H_MIN +
                 (int)((float)(MOB_EDGE_HALF_H_MAX - MOB_EDGE_HALF_H_MIN) * prog + 0.5f);
    if (half_h > cy - 2) half_h = cy - 2;

    float w_arr[MOB_EDGE_CV_H];
    for (int i = 0; i < H; i++) w_arr[i] = 0.0f;
    for (int dy = -half_h; dy <= half_h; dy++) {
        float t = (float)cos((double)(((float)dy / (float)half_h) * 1.5707963f));
        if (t < 0.0f) t = 0.0f;
        w_arr[cy + dy] = depth * t * t * (0.35f + 0.65f * t);
    }

    float fade_in = mob_dag_clampf(depth / 10.0f, 0.0f, 1.0f);
    float glass_a_max = mob_dag_clampf(165.0f + 50.0f * (depth / MOB_EDGE_TRIG_DEPTH), 0.0f, 218.0f) * fade_in;

    uint8_t rim_r = mob_dag_lerp_u8(232, 56, trig_t);
    uint8_t rim_g = mob_dag_lerp_u8(242, 189, trig_t);
    uint8_t rim_b = mob_dag_lerp_u8(255, 248, trig_t);
    float rim_a_base = (155.0f + 85.0f * trig_t) * fade_in;

    for (int y = cy - half_h; y <= cy + half_h; y++) {
        float wf = w_arr[y];
        if (wf < 0.25f) continue;

        float w_prev = (y > cy - half_h) ? w_arr[y - 1] : 0.0f;
        float w_next = (y < cy + half_h) ? w_arr[y + 1] : 0.0f;
        float slope = 0.5f * (w_next - w_prev);
        float inv_n = 1.0f / (float)sqrt((double)(1.0f + slope * slope));
        float tip_fade = mob_dag_clampf(wf / 6.0f, 0.0f, 1.0f);

        float y_norm = (float)(y - cy) / (float)half_h;
        float center_boost = 1.0f - y_norm * y_norm;
        uint8_t bg_r = (uint8_t)(18 + (int)(6.0f * center_boost));
        uint8_t bg_g = (uint8_t)(22 + (int)(8.0f * center_boost));
        uint8_t bg_b = (uint8_t)(32 + (int)(12.0f * center_boost));

        int k_max = (int)wf + 2;
        if (k_max >= W) k_max = W - 1;
        uint32_t *row = &s_edge_buf[y * W];

        for (int k = 0; k <= k_max; k++) {
            float dx_in = wf - (float)k;
            if (dx_in <= -0.5f) break;
            int x = (edge_pull_side == 1) ? k : (W - 1 - k);
            row[x] = mob_dag_shade_px(dx_in, inv_n, tip_fade,
                                      bg_r, bg_g, bg_b, glass_a_max,
                                      rim_r, rim_g, rim_b, rim_a_base);
        }
    }

    /* Tepe icerisinde net < / > geri oku (esik gecince Arctian cyan #38BDF8) */
    float chev_vis = mob_dag_clampf((depth - 8.0f) / 24.0f, 0.0f, 1.0f);
    if (chev_vis > 0.01f) {
        float scale = 0.55f + 0.45f * mob_dag_clampf(depth / MOB_EDGE_TRIG_DEPTH, 0.0f, 1.15f);
        float chev_hh = 7.5f * scale;
        float chev_hw = 4.2f * scale;
        float stroke_r = 1.15f * scale;

        float px_dist = depth * 0.46f;
        float max_cx = depth - chev_hw - 4.0f;
        if (px_dist > max_cx) px_dist = max_cx;
        if (px_dist < chev_hw + 2.0f) px_dist = chev_hw + 2.0f;

        float cx_cv = (edge_pull_side == 1) ? px_dist : ((float)(W - 1) - px_dist);
        float cy_cv = (float)cy;

        float tip_x  = (edge_pull_side == 1) ? (cx_cv + chev_hw) : (cx_cv - chev_hw);
        float back_x = (edge_pull_side == 1) ? (cx_cv - chev_hw) : (cx_cv + chev_hw);
        float top_y  = cy_cv - chev_hh;
        float bot_y  = cy_cv + chev_hh;

        uint8_t cr = mob_dag_lerp_u8(255, 56, trig_t);
        uint8_t cg = mob_dag_lerp_u8(255, 189, trig_t);
        uint8_t cb = mob_dag_lerp_u8(255, 248, trig_t);

        int bx0 = mob_clamp((int)(cx_cv - chev_hw - 7.0f), 0, W - 1);
        int bx1 = mob_clamp((int)(cx_cv + chev_hw + 7.0f), 0, W - 1);
        int by0 = mob_clamp((int)(cy_cv - chev_hh - 7.0f), 0, H - 1);
        int by1 = mob_clamp((int)(cy_cv + chev_hh + 7.0f), 0, H - 1);

        for (int py = by0; py <= by1; py++) {
            uint32_t *row = &s_edge_buf[py * W];
            for (int px = bx0; px <= bx1; px++) {
                float d1 = mob_dag_dist_seg((float)px, (float)py, back_x, top_y, tip_x, cy_cv);
                float d2 = mob_dag_dist_seg((float)px, (float)py, tip_x, cy_cv, back_x, bot_y);
                float d = (d1 < d2) ? d1 : d2;
                row[px] = mob_dag_stroke_px(row[px], d, stroke_r, cr, cg, cb,
                                            chev_vis, trig_t, 0.34f);
            }
        }
    }

    int cv_x = (edge_pull_side == 1) ? 0 : (sw - W);
    int cv_y = mob_clamp(edge_pull_y - cy, 0, (sh > H) ? (sh - H) : 0);
    lv_obj_set_pos(s_edge_cv, cv_x, cv_y);
    if (lv_obj_is_hidden(s_edge_cv)) lv_obj_set_hidden(s_edge_cv, false);
    lv_obj_move_foreground(s_edge_cv);
    lv_obj_invalidate(s_edge_cv);
}

static void mob_bot_render_pill(void) {
    if (!s_nav_pill_vis || !lv_obj_is_valid(s_nav_pill_vis) ||
        s_pill_base_w <= 0 || s_pill_base_h <= 0) {
        if (s_recents_hint && lv_obj_is_valid(s_recents_hint)) {
            lv_obj_set_hidden(s_recents_hint, true);
        }
        mob_bot_preview_reset();
        return;
    }

    if (bottom_pull_dist < 0.35f) {
        lv_obj_set_size(s_nav_pill_vis, s_pill_base_w, s_pill_base_h);
        lv_obj_set_pos(s_nav_pill_vis, s_pill_base_x, s_pill_base_y);
        lv_obj_set_style_bg_color(s_nav_pill_vis, lv_color_hex(s_pill_base_col), 0);
        lv_obj_set_style_bg_opa(s_nav_pill_vis, 200, 0);
        lv_obj_set_style_shadow_width(s_nav_pill_vis, ms_dp(8), 0);
        lv_obj_set_style_shadow_color(s_nav_pill_vis, lv_color_hex(0x000000u), 0);
        lv_obj_set_style_shadow_opa(s_nav_pill_vis, 60, 0);
        lv_obj_set_style_shadow_spread(s_nav_pill_vis, 0, 0);
        if (s_recents_hint && lv_obj_is_valid(s_recents_hint)) {
            lv_obj_set_hidden(s_recents_hint, true);
        }
        if (!s_bot_engaged) {
            mob_bot_preview_reset();
        }
        return;
    }

    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    if (sw <= 0 || sh <= 0) return;

    float max_lift  = mob_bot_max_lift(sw);
    float trig_lift = mob_bot_trig_lift(sw);
    float depth     = mob_dag_clampf(bottom_pull_dist, 0.0f, max_lift);
    float prog      = depth / max_lift;
    float trig_t    = mob_dag_clampf((depth - (trig_lift - 4.0f)) / 4.0f, 0.0f, 1.0f);

    int cur_w = s_pill_base_w;
    int cur_h = s_pill_base_h;
    int cur_x = s_pill_base_x;
    int cur_y = s_pill_base_y;

    if (s_bot_zone_mode == 2) {
        int narrow_w = (int)((float)s_pill_base_w * 0.08f * prog + 0.5f);
        int thick_h  = (int)((float)mob_clamp(ms_dp(2), 1, 6) * prog + 0.5f);
        int lift_y   = (int)(depth * 0.72f + 0.5f);
        cur_w = s_pill_base_w - narrow_w;
        cur_h = s_pill_base_h + thick_h;
        cur_x = (sw - cur_w) / 2;
        cur_y = s_pill_base_y - lift_y - (thick_h / 2);
    } else {
        int stretch_w = (int)((float)s_pill_base_w * 0.12f * prog + 0.5f);
        int thick_h   = (int)((float)mob_clamp(ms_dp(3), 2, 8) * prog + 0.5f);
        int lift_y    = (int)(depth + 0.5f);
        int shift_x   = (int)((float)mob_clamp((bottom_pull_x - sw / 2) / 14, -10, 10) * prog);
        cur_w = s_pill_base_w + stretch_w;
        cur_h = s_pill_base_h + thick_h;
        cur_x = (sw - cur_w) / 2 + shift_x;
        cur_y = s_pill_base_y - lift_y - (thick_h / 2);
    }

    uint8_t br = (uint8_t)((s_pill_base_col >> 16) & 0xFFu);
    uint8_t bg = (uint8_t)((s_pill_base_col >> 8)  & 0xFFu);
    uint8_t bb = (uint8_t)(s_pill_base_col & 0xFFu);
    float cyan_mix = (s_bot_zone_mode == 2)
                   ? mob_dag_clampf(0.25f * prog + 0.65f * trig_t, 0.0f, 0.85f)
                   : (0.72f * trig_t);
    uint8_t pr = mob_dag_lerp_u8(br, 56,  cyan_mix);
    uint8_t pg = mob_dag_lerp_u8(bg, 189, cyan_mix);
    uint8_t pb = mob_dag_lerp_u8(bb, 248, cyan_mix);
    uint32_t pill_rgb = ((uint32_t)pr << 16) | ((uint32_t)pg << 8) | (uint32_t)pb;
    lv_opa_t pill_opa = (lv_opa_t)(200 + (int)(55.0f * mob_dag_clampf(prog * 1.4f, 0.0f, 1.0f)));

    lv_obj_set_size(s_nav_pill_vis, cur_w, cur_h);
    lv_obj_set_pos(s_nav_pill_vis, cur_x, cur_y);
    lv_obj_set_style_bg_color(s_nav_pill_vis, lv_color_hex(pill_rgb), 0);
    lv_obj_set_style_bg_opa(s_nav_pill_vis, pill_opa, 0);

    float glow_t = (s_bot_zone_mode == 2) ? mob_dag_clampf(0.25f * prog + 0.75f * trig_t, 0.0f, 1.0f) : trig_t;
    if (glow_t > 0.01f) {
        uint8_t sr = mob_dag_lerp_u8(0, 56,  glow_t);
        uint8_t sg = mob_dag_lerp_u8(0, 189, glow_t);
        uint8_t sb = mob_dag_lerp_u8(0, 248, glow_t);
        uint32_t scol = ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | (uint32_t)sb;
        lv_obj_set_style_shadow_color(s_nav_pill_vis, lv_color_hex(scol), 0);
        lv_obj_set_style_shadow_width(s_nav_pill_vis, ms_dp(8) + (int)((float)ms_dp(12) * glow_t), 0);
        lv_obj_set_style_shadow_opa(s_nav_pill_vis, (lv_opa_t)(60 + (int)(165.0f * glow_t)), 0);
        lv_obj_set_style_shadow_spread(s_nav_pill_vis, (int)((float)ms_dp(3) * glow_t), 0);
    } else {
        lv_obj_set_style_shadow_color(s_nav_pill_vis, lv_color_hex(0x000000u), 0);
        lv_obj_set_style_shadow_width(s_nav_pill_vis, ms_dp(8), 0);
        lv_obj_set_style_shadow_opa(s_nav_pill_vis, 60, 0);
        lv_obj_set_style_shadow_spread(s_nav_pill_vis, 0, 0);
    }
    lv_obj_move_foreground(s_nav_pill_vis);

    /* Cekme sirasinda acik uygulama penceresine hafif yukari kaldirma/solma geri bildirimi */
    int switcher_open = (s_switcher && lv_obj_is_valid(s_switcher)) ? 1 : 0;
    if (s_bot_engaged && !s_bot_springing && !switcher_open) {
        winrec_t *top = winrec_top();
        if (top && top->win && lv_obj_is_valid(top->win) &&
            !lv_obj_is_hidden(top->win) && top->win != s_home_anim_win) {
            if (s_bot_preview_win != top->win) {
                mob_bot_preview_reset();
                s_bot_preview_win = top->win;
                s_bot_preview_rec = top;
            }
            lv_obj_set_y(top->win, -(int)(depth * 0.45f));
            lv_obj_set_style_opa(top->win, (lv_opa_t)(255 - (int)(36.0f * prog)), 0);
        }
    }

    /* Yan bolge veya basili-tutma yaklasirken Son Uygulamalar onizleme hapi */
    uint64_t now = mob_dag_now_ms();
    int show_hint = 0;
    if (s_bot_engaged && !switcher_open) {
        if (s_bot_zone_mode == 2) {
            show_hint = (depth >= 4.0f) ? 1 : 0;
        } else if (s_bot_zone_mode == 1 && depth >= trig_lift * 0.7f &&
                   now >= s_bot_pause_t0 && (now - s_bot_pause_t0) >= 120u) {
            show_hint = 1;
        }
    }
    if (s_recents_hint && lv_obj_is_valid(s_recents_hint)) {
        if (show_hint) {
            if (s_recents_hint_lbl && lv_obj_is_valid(s_recents_hint_lbl)) {
                int open_cnt = 0;
                for (int i = 0; i < MAX_WINS; i++) {
                    if (g_recs[i] && g_recs[i]->win && lv_obj_is_valid(g_recs[i]->win)) open_cnt++;
                }
                if (open_cnt > 0) {
                    char hbuf[36];
                    int p = 0;
                    hbuf[0] = 0;
                    mob_str_cat(hbuf, (int)sizeof(hbuf), &p, "Son Uygulamalar (");
                    mob_uint_cat(hbuf, (int)sizeof(hbuf), &p, open_cnt, 0);
                    mob_str_cat(hbuf, (int)sizeof(hbuf), &p, ")");
                    lv_label_set_text(s_recents_hint_lbl, hbuf);
                } else {
                    lv_label_set_text(s_recents_hint_lbl, "Son Uygulamalar");
                }
            }
            lv_obj_update_layout(s_recents_hint);
            int hw = (int)lv_obj_get_width(s_recents_hint);
            int hh = (int)lv_obj_get_height(s_recents_hint);
            if (hw < 80) hw = ms_dp(132);
            if (hh < 20) hh = ms_dp(28);
            int hx = (sw - hw) / 2;
            int hy = cur_y - hh - ms_dp(12);
            if (hy < s_top_inset + ms_dp(8)) hy = s_top_inset + ms_dp(8);
            lv_obj_set_pos(s_recents_hint, hx, hy);
            lv_obj_set_style_bg_opa(s_recents_hint, (lv_opa_t)(80 + (int)(135.0f * prog)), 0);
            lv_obj_set_style_border_opa(s_recents_hint, (lv_opa_t)(60 + (int)(180.0f * trig_t)), 0);
            if (lv_obj_is_hidden(s_recents_hint)) lv_obj_set_hidden(s_recents_hint, false);
            lv_obj_move_foreground(s_recents_hint);
        } else if (!lv_obj_is_hidden(s_recents_hint)) {
            lv_obj_set_hidden(s_recents_hint, true);
        }
    }
}

static void mob_dag_start_edge_spring(void) {
    if (g_reduce_motion || edge_pull_dist < 0.7f || edge_pull_side == 0) {
        s_edge_springing = 0;
        edge_pull_side   = 0;
        edge_pull_dist   = 0.0f;
        edge_pull_anim   = 0.0f;
        mob_dag_render_edge();
        return;
    }
    s_edge_anim_from = edge_pull_dist;
    s_edge_anim_t0   = mob_dag_now_ms();
    edge_pull_anim   = 0.0f;
    s_edge_springing = 1;
}

static void mob_dag_start_bot_spring(void) {
    if (g_reduce_motion || bottom_pull_dist < 0.35f) {
        s_bot_springing  = 0;
        s_bot_zone_mode  = 0;
        bottom_pull_dist = 0.0f;
        s_bot_anim       = 0.0f;
        mob_bot_render_pill();
        return;
    }
    s_bot_anim_from  = bottom_pull_dist;
    s_bot_anim_t0    = mob_dag_now_ms();
    s_bot_anim       = 0.0f;
    s_bot_springing  = 1;
}

static void mob_dag_cancel_under_touch(lv_indev_t *indev) {
    if (!indev) return;
    lv_obj_t *act = lv_indev_get_active_obj();
    if (act && lv_obj_is_valid(act)) {
        lv_obj_send_event(act, LV_EVENT_PRESS_LOST, indev);
    }
    lv_indev_reset(indev, NULL);
    lv_indev_wait_release(indev);
}

static int mob_dag_blocked_ui(void) {
    if (!s_root || !lv_obj_is_valid(s_root) || s_mob_sleeping) return 1;
    if (s_mob_lock && lv_obj_is_valid(s_mob_lock) && !lv_obj_is_hidden(s_mob_lock)) return 1;
    if (s_usb_auth_overlay && lv_obj_is_valid(s_usb_auth_overlay)) return 1;
    if (s_pwr_menu_overlay && lv_obj_is_valid(s_pwr_menu_overlay)) return 1;
    if (s_sb_gest_active) return 1;
    return 0;
}

static void mob_dag_finish_edge_release(void) {
    int trig = (edge_pull_dist >= MOB_EDGE_TRIG_DEPTH) ? 1 : 0;
    s_edge_engaged = 0;
    s_edge_cand    = 0;
    if (trig) {
        mob_action_back();
    }
    mob_dag_start_edge_spring();
}

static void mob_dag_finish_bot_release(void) {
    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    float trig_lift = mob_bot_trig_lift(sw > 0 ? sw : 480);
    int trig = (bottom_pull_dist >= trig_lift) ? 1 : 0;
    int mode = s_bot_zone_mode;
    s_bot_engaged = 0;
    s_bot_cand    = 0;
    if (s_recents_hint && lv_obj_is_valid(s_recents_hint)) {
        lv_obj_set_hidden(s_recents_hint, true);
    }
    if (trig) {
        if (mode == 2) {
            mob_bot_preview_reset();
            mob_switcher_toggle();
        } else {
            /* mob_action_home mevcut y/opa degerinden devam etsin */
            s_bot_preview_win = 0;
            s_bot_preview_rec = 0;
            mob_action_home();
        }
    } else {
        mob_bot_preview_reset();
    }
    mob_dag_start_bot_spring();
}

static void mob_dag_step_pointer(lv_indev_t *indev, int px, int py, int is_pressed, int from_cb) {
    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    if (sw <= 0 || sh <= 0) return;

    if (s_edge_engaged) {
        if (is_pressed) {
            float raw = (edge_pull_side == 1) ? (float)(px - s_edge_x0) : (float)(s_edge_x0 - px);
            edge_pull_y = mob_dag_clamp_edge_y(py, sh);
            edge_pull_dist = mob_dag_rubber(raw, MOB_EDGE_MAX_DEPTH, 24.0f);
            mob_dag_render_edge();
        } else {
            mob_dag_finish_edge_release();
        }
        return;
    }

    if (s_bot_engaged) {
        if (is_pressed) {
            float raw = (float)(s_bot_y0 - py);
            float max_lift = mob_bot_max_lift(sw);
            bottom_pull_x = px;
            bottom_pull_dist = mob_dag_rubber(raw, max_lift, 20.0f);
            mob_bot_render_pill();
        } else {
            mob_dag_finish_bot_release();
        }
        return;
    }

    if (!is_pressed) {
        if (from_cb && !mob_dag_blocked_ui()) {
            if (s_edge_cand) {
                int raw = (s_edge_cand == 1) ? (px - s_edge_x0) : (s_edge_x0 - px);
                int dy = py - s_edge_y0;
                int abs_dy = (dy < 0) ? -dy : dy;
                if (raw >= 32 && raw > abs_dy) {
                    edge_pull_side = s_edge_cand;
                    edge_pull_y    = mob_dag_clamp_edge_y(py, sh);
                    edge_pull_dist = MOB_EDGE_TRIG_DEPTH;
                    mob_dag_cancel_under_touch(indev);
                    mob_dag_render_edge();
                    mob_dag_finish_edge_release();
                    return;
                }
            } else if (s_bot_cand && !s_gest_consumed) {
                int dy_up = s_bot_y0 - py;
                int dx = px - s_bot_x0;
                int abs_dx = (dx < 0) ? -dx : dx;
                if (dy_up >= 20 && dy_up >= abs_dx) {
                    bottom_pull_x    = px;
                    bottom_pull_dist = mob_bot_trig_lift(sw);
                    mob_dag_cancel_under_touch(indev);
                    mob_bot_render_pill();
                    mob_dag_finish_bot_release();
                    return;
                }
            }
        }
        s_edge_cand = 0;
        s_bot_cand  = 0;
        return;
    }

    if (mob_dag_blocked_ui()) {
        s_edge_cand = 0;
        s_bot_cand  = 0;
        return;
    }

    if (s_edge_cand) {
        int raw = (s_edge_cand == 1) ? (px - s_edge_x0) : (s_edge_x0 - px);
        int dy = py - s_edge_y0;
        int abs_dy = (dy < 0) ? -dy : dy;
        if (abs_dy >= 14 && abs_dy > raw + 4) {
            s_edge_cand = 0;
        } else if (raw >= 8 && raw >= abs_dy) {
            edge_pull_side   = s_edge_cand;
            edge_pull_y      = mob_dag_clamp_edge_y(py, sh);
            edge_pull_dist   = mob_dag_rubber((float)raw, MOB_EDGE_MAX_DEPTH, 24.0f);
            s_edge_cand      = 0;
            s_edge_springing = 0;
            s_edge_engaged   = 1;
            mob_dag_cancel_under_touch(indev);
            mob_dag_render_edge();
        }
    } else if (s_bot_cand) {
        if (s_gest_consumed) {
            s_bot_cand = 0;
            return;
        }
        int dy_up = s_bot_y0 - py;
        int dx = px - s_bot_x0;
        int abs_dx = (dx < 0) ? -dx : dx;
        if (abs_dx >= 14 && abs_dx > dy_up * 2) {
            s_bot_cand = 0;
        } else if (dy_up >= 7 && dy_up >= abs_dx) {
            float max_lift   = mob_bot_max_lift(sw);
            bottom_pull_x    = px;
            bottom_pull_dist = mob_dag_rubber((float)dy_up, max_lift, 20.0f);
            s_bot_cand       = 0;
            s_bot_springing  = 0;
            s_bot_engaged    = 1;
            s_bot_pause_x    = px;
            s_bot_pause_y    = py;
            s_bot_pause_t0   = mob_dag_now_ms();
            mob_dag_cancel_under_touch(indev);
            mob_bot_render_pill();
        }
    }
}

static void mob_dag_indev_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED) {
        return;
    }
    lv_indev_t *indev = (lv_indev_t *)lv_event_get_target(e);
    if (!indev) indev = lv_indev_get_act();
    if (!indev) return;

    lv_point_t pt = { 0, 0 };
    lv_indev_get_point(indev, &pt);
    int px = (int)pt.x;
    int py = (int)pt.y;

    if (code == LV_EVENT_PRESSED) {
        s_edge_cand = 0;
        s_bot_cand  = 0;
        if (mob_dag_blocked_ui() || s_edge_engaged || s_bot_engaged) return;

        int sw = 0, sh = 0;
        mob_active_dims(&sw, &sh);
        if (sw <= 0 || sh <= 0) return;

        int kb_vis = (s_mob_kb && lv_obj_is_valid(s_mob_kb) && !lv_obj_is_hidden(s_mob_kb)) ? 1 : 0;
        int kb_y1 = 0, kb_y2 = 0;
        if (kb_vis) {
            kb_y1 = (int)lv_obj_get_y(s_mob_kb);
            kb_y2 = kb_y1 + (int)lv_obj_get_height(s_mob_kb);
        }

        int bot_zone = (s_bot_inset > MOB_BOT_HIT_PX) ? s_bot_inset : MOB_BOT_HIT_PX;
        if (py >= sh - bot_zone && (!kb_vis || py >= kb_y2)) {
            int center_half = (sw <= 600) ? MOB_BOT_CENTER_HALF_PX
                                          : mob_clamp(s_pill_base_w / 2, MOB_BOT_CENTER_HALF_PX, 240);
            int dx_mid = px - (sw / 2);
            if (dx_mid < 0) dx_mid = -dx_mid;
            s_bot_cand      = 1;
            s_bot_zone_mode = (dx_mid <= center_half) ? 1 : 2;
            s_bot_x0        = px;
            s_bot_y0        = py;
            return;
        }

        int top_guard = (s_top_inset > 44) ? s_top_inset : 44;
        if (py <= top_guard) return;
        if (kb_vis && py >= kb_y1 && py <= kb_y2) return;

        int edge_w = mob_clamp(ms_dp(18), MOB_EDGE_HIT_PX, 40);
        if (px <= edge_w) {
            s_edge_cand = 1;
            s_edge_x0   = px;
            s_edge_y0   = py;
        } else if (px >= sw - edge_w) {
            s_edge_cand = 2;
            s_edge_x0   = px;
            s_edge_y0   = py;
        }
    } else if (code == LV_EVENT_PRESSING) {
        mob_dag_step_pointer(indev, px, py, 1, 1);
    } else if (code == LV_EVENT_RELEASED) {
        mob_dag_step_pointer(indev, px, py, 0, 1);
    }
}

static void mob_dag_timer_cb(lv_timer_t *t) {
    (void)t;
    if (!s_root || !lv_obj_is_valid(s_root)) return;
    mob_suppress_desktop_chrome();

    uint64_t now = mob_dag_now_ms();

    if (s_edge_engaged || s_bot_engaged || s_edge_cand || s_bot_cand) {
        lv_indev_t *indev = s_dag_indev ? s_dag_indev : lv_port_get_indev();
        if (indev) {
            lv_point_t pt = { 0, 0 };
            lv_indev_get_point(indev, &pt);
            int px = (int)pt.x;
            int py = (int)pt.y;
            int is_pr = (lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) ? 1 : 0;
            mob_dag_step_pointer(indev, px, py, is_pr, 0);

            /* Yukari cekip bekletince (pull up and pause) Son Uygulamalar acilir */
            if (is_pr && s_bot_engaged && !(s_switcher && lv_obj_is_valid(s_switcher))) {
                int sw = 0, sh = 0;
                mob_active_dims(&sw, &sh);
                float trig_lift = mob_bot_trig_lift(sw > 0 ? sw : 480);
                int mdx = px - s_bot_pause_x;
                int mdy = py - s_bot_pause_y;
                if (mdx < 0) mdx = -mdx;
                if (mdy < 0) mdy = -mdy;
                if (mdx > 8 || mdy > 8 || bottom_pull_dist < trig_lift) {
                    s_bot_pause_x  = px;
                    s_bot_pause_y  = py;
                    s_bot_pause_t0 = now;
                } else if (now >= s_bot_pause_t0 && (now - s_bot_pause_t0) >= MOB_BOT_PAUSE_MS) {
                    s_bot_engaged = 0;
                    s_bot_cand    = 0;
                    if (s_recents_hint && lv_obj_is_valid(s_recents_hint)) {
                        lv_obj_set_hidden(s_recents_hint, true);
                    }
                    mob_bot_preview_reset();
                    mob_switcher_show();
                    mob_dag_start_bot_spring();
                    mob_dag_cancel_under_touch(indev);
                }
            }
        }
    }

    if (s_edge_springing) {
        uint64_t dt = (now >= s_edge_anim_t0) ? (now - s_edge_anim_t0) : MOB_SPRING_MS;
        float u = mob_dag_clampf((float)dt / (float)MOB_SPRING_MS, 0.0f, 1.0f);
        float inv = 1.0f - u;
        edge_pull_anim = u;
        edge_pull_dist = s_edge_anim_from * inv * inv * inv;
        if (u >= 1.0f || edge_pull_dist < 0.7f) {
            s_edge_springing = 0;
            edge_pull_side   = 0;
            edge_pull_dist   = 0.0f;
            edge_pull_anim   = 1.0f;
        }
        mob_dag_render_edge();
    }

    if (s_bot_springing) {
        uint64_t dt = (now >= s_bot_anim_t0) ? (now - s_bot_anim_t0) : MOB_SPRING_MS;
        float u = mob_dag_clampf((float)dt / (float)MOB_SPRING_MS, 0.0f, 1.0f);
        float inv = 1.0f - u;
        s_bot_anim = u;
        bottom_pull_dist = s_bot_anim_from * inv * inv * inv;
        if (u >= 1.0f || bottom_pull_dist < 0.35f) {
            s_bot_springing  = 0;
            s_bot_zone_mode  = 0;
            bottom_pull_dist = 0.0f;
            s_bot_anim       = 1.0f;
        }
        mob_bot_render_pill();
    }
}

static void mob_dag_edge_del_cb(lv_event_t *e) {
    (void)e;
    s_edge_cv = 0;
    if (s_edge_buf && g_asi && g_asi->mem && g_asi->mem->free) {
        g_asi->mem->free(s_edge_buf);
    }
    s_edge_buf = 0;
}

static void mob_dag_teardown(void) {
    if (s_dag_timer) {
        lv_timer_delete(s_dag_timer);
        s_dag_timer = 0;
    }
    if (s_dag_indev) {
        lv_indev_remove_event_cb_with_user_data(s_dag_indev, mob_dag_indev_cb, NULL);
        s_dag_indev = 0;
    }
    if (s_edge_cv && lv_obj_is_valid(s_edge_cv)) {
        lv_obj_t *o = s_edge_cv;
        s_edge_cv = 0;
        lv_obj_delete(o);
    } else {
        s_edge_cv = 0;
    }
    s_recents_hint_lbl = 0;
    if (s_recents_hint && lv_obj_is_valid(s_recents_hint)) {
        lv_obj_t *o = s_recents_hint;
        s_recents_hint = 0;
        lv_obj_delete(o);
    } else {
        s_recents_hint = 0;
    }
    mob_bot_preview_reset();
    s_edge_cand      = 0;
    s_edge_engaged   = 0;
    s_edge_springing = 0;
    edge_pull_side   = 0;
    edge_pull_y      = 0;
    edge_pull_dist   = 0.0f;
    edge_pull_anim   = 0.0f;
    s_bot_cand       = 0;
    s_bot_zone_mode  = 0;
    s_bot_engaged    = 0;
    s_bot_springing  = 0;
    bottom_pull_x    = 0;
    bottom_pull_dist = 0.0f;
    s_bot_anim       = 0.0f;
    s_bot_pause_t0   = 0;
}

static void mob_dag_init(lv_obj_t *top_layer, int sw, int sh) {
    (void)sw;
    (void)sh;
    if (!top_layer || !g_asi || !g_asi->mem || !g_asi->mem->alloc) return;

    s_edge_buf = (uint32_t *)g_asi->mem->alloc((size_t)MOB_EDGE_CV_W * (size_t)MOB_EDGE_CV_H * 4u);
    if (s_edge_buf) {
        int n = MOB_EDGE_CV_W * MOB_EDGE_CV_H;
        for (int i = 0; i < n; i++) s_edge_buf[i] = 0u;
        s_edge_cv = lv_canvas_create(top_layer);
        lv_obj_remove_style_all(s_edge_cv);
        lv_canvas_set_buffer(s_edge_cv, s_edge_buf, MOB_EDGE_CV_W, MOB_EDGE_CV_H,
                             LV_COLOR_FORMAT_ARGB8888);
        lv_obj_set_ignore_layout(s_edge_cv, true);
        lv_obj_set_scrollable(s_edge_cv, false);
        lv_obj_set_clickable(s_edge_cv, false);
        lv_obj_set_hidden(s_edge_cv, true);
        lv_obj_add_event_cb(s_edge_cv, mob_dag_edge_del_cb, LV_EVENT_DELETE, 0);
    }

    s_recents_hint = lv_obj_create(top_layer);
    lv_obj_remove_style_all(s_recents_hint);
    lv_obj_set_size(s_recents_hint, LV_SIZE_CONTENT, mob_clamp(ms_dp(28), 26, 80));
    lv_obj_set_style_pad_hor(s_recents_hint, ms_dp(14), 0);
    lv_obj_set_style_radius(s_recents_hint, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_recents_hint, lv_color_hex(0x0F172Au), 0);
    lv_obj_set_style_bg_opa(s_recents_hint, 200, 0);
    lv_obj_set_style_border_width(s_recents_hint, 1, 0);
    lv_obj_set_style_border_color(s_recents_hint, lv_color_hex(0x38BDF8u), 0);
    lv_obj_set_style_border_opa(s_recents_hint, 160, 0);
    lv_obj_set_style_shadow_width(s_recents_hint, ms_dp(12), 0);
    lv_obj_set_style_shadow_color(s_recents_hint, lv_color_hex(0x000000u), 0);
    lv_obj_set_style_shadow_opa(s_recents_hint, 90, 0);
    lv_obj_set_ignore_layout(s_recents_hint, true);
    lv_obj_set_scrollable(s_recents_hint, false);
    lv_obj_set_clickable(s_recents_hint, false);
    lv_obj_set_hidden(s_recents_hint, true);
    lv_obj_add_event_cb(s_recents_hint, mob_obj_null_del_cb, LV_EVENT_DELETE, &s_recents_hint);

    s_recents_hint_lbl = lv_label_create(s_recents_hint);
    lv_label_set_text(s_recents_hint_lbl, "Son Uygulamalar");
    lv_obj_set_style_text_color(s_recents_hint_lbl, lv_color_hex(0xF8FAFCu), 0);
    {
        lv_font_t *fh = adl_font_get(mob_clamp(ms_dp(11), 11, 36));
        if (fh) lv_obj_set_style_text_font(s_recents_hint_lbl, fh, 0);
    }
    lv_obj_center(s_recents_hint_lbl);
    lv_obj_add_event_cb(s_recents_hint_lbl, mob_obj_null_del_cb, LV_EVENT_DELETE, &s_recents_hint_lbl);

    s_dag_indev = lv_port_get_indev();
    if (s_dag_indev) {
        lv_indev_add_event_cb(s_dag_indev, mob_dag_indev_cb, LV_EVENT_ALL, NULL);
    }
    s_dag_timer = lv_timer_create(mob_dag_timer_cb, 16, NULL);
}

/* ---------------------------------------------------------------- */
/* Canli Saat, Tarih, Pil & Sistem Saglik Metrikleri                */
/* ---------------------------------------------------------------- */

static void mob_update_clock(void) {
    if (!g_asi || !g_asi->time || !g_asi->time->now) return;
    asi_datetime_t dt;
    if (!g_asi->time->now(&dt)) return;

    int packed_min = dt.hour * 60 + dt.minute;
    if (packed_min != s_last_min) {
        s_last_min = packed_min;

        int h = dt.hour;
        if (!g_opt_clock24) {
            if (h == 0) h = 12;
            else if (h > 12) h -= 12;
        }
        char buf[16];
        int n = 0;
        mob_uint_cat(buf, (int)sizeof(buf), &n, h, 1);
        mob_str_cat(buf, (int)sizeof(buf), &n, ":");
        mob_uint_cat(buf, (int)sizeof(buf), &n, dt.minute, 1);

        if (s_hero_clk_lbl && lv_obj_is_valid(s_hero_clk_lbl)) {
            lv_label_set_text(s_hero_clk_lbl, buf);
        }
        if (s_mob_lock_clk && lv_obj_is_valid(s_mob_lock_clk)) {
            lv_label_set_text(s_mob_lock_clk, buf);
        }
        if (!g_opt_clock24) {
            mob_str_cat(buf, (int)sizeof(buf), &n, (dt.hour < 12) ? " AM" : " PM");
        }
        if (s_clk_lbl && lv_obj_is_valid(s_clk_lbl)) {
            lv_label_set_text(s_clk_lbl, buf);
        }
    }

    int day_key = dt.year * 512 + dt.month * 32 + dt.day;
    if (day_key != s_last_day_key) {
        s_last_day_key = day_key;
        int need_hero_d = (s_hero_date_lbl && lv_obj_is_valid(s_hero_date_lbl)) ? 1 : 0;
        int need_lock_d = (s_mob_lock_date && lv_obj_is_valid(s_mob_lock_date)) ? 1 : 0;
        if (need_hero_d || need_lock_d) {
            char dbuf[48];
            int p = 0;
            dbuf[0] = 0;
            mob_uint_cat(dbuf, (int)sizeof(dbuf), &p, dt.day > 0 ? dt.day : 1, 0);
            mob_str_cat(dbuf, (int)sizeof(dbuf), &p, " ");
            if (dt.month >= 1 && dt.month <= 12) {
                mob_str_cat(dbuf, (int)sizeof(dbuf), &p, g_month_tr[dt.month - 1]);
            }
            if (dt.weekday >= 0 && dt.weekday < 7) {
                mob_str_cat(dbuf, (int)sizeof(dbuf), &p, ", ");
                mob_str_cat(dbuf, (int)sizeof(dbuf), &p, k_mob_days_tr[dt.weekday]);
            }
            if (need_hero_d) lv_label_set_text(s_hero_date_lbl, dbuf);
            if (need_lock_d) lv_label_set_text(s_mob_lock_date, dbuf);
        }
    }
}

/* ---------------------------------------------------------------- */
/* Mobil Swipe-Up Kilit Ekrani (lv_layer_top)                       */
/* ---------------------------------------------------------------- */

static void mob_lock_underlay_set(int hide) {
    if (hide) {
        mob_suppress_desktop_chrome();
        if (!s_lock_underlay_hidden) {
            s_lock_underlay_hidden = 1;
            s_lock_hid_n = 0;
            for (int i = 0; i < MAX_WINS; i++) {
                winrec_t *r = g_recs[i];
                if (!r || !r->win || !lv_obj_is_valid(r->win)) continue;
                if (!lv_obj_is_hidden(r->win)) {
                    if (s_lock_hid_n < MAX_WINS) {
                        s_lock_hid_wins[s_lock_hid_n++] = r->win;
                    }
                    lv_obj_set_hidden(r->win, true);
                }
            }
        }
        mobile_shell_set_locked(1);
    } else if (s_lock_underlay_hidden) {
        s_lock_underlay_hidden = 0;
        for (int i = 0; i < s_lock_hid_n; i++) {
            lv_obj_t *w = s_lock_hid_wins[i];
            if (w && lv_obj_is_valid(w)) {
                lv_obj_set_hidden(w, false);
            }
            s_lock_hid_wins[i] = 0;
        }
        s_lock_hid_n = 0;
        mobile_shell_set_locked(0);
        if (s_root && lv_obj_is_valid(s_root)) {
            mob_adapt_windows();
        }
    }
}

static int mob_lock_read_pin(char *out, int cap) {
    if (!out || cap <= 1) return 0;
    out[0] = 0;
    char raw[64];
    int got = 0;

#ifdef ARCTIAN_MOBILE_BUILD
    {
        int fd = open("/userdata/lock_pin.txt", O_RDONLY);
        if (fd >= 0) {
            ssize_t r = read(fd, raw, sizeof(raw) - 1);
            close(fd);
            if (r > 0) got = (int)r;
        }
    }
#endif

    if (got <= 0 && g_asi && g_asi->fs && g_asi->fs->read_path) {
        static const char *const k_pin_paths[] = {
            "/userdata/lock_pin.txt",
            "C:/userdata/lock_pin.txt",
            "lock_pin.txt"
        };
        for (int i = 0; i < 3; i++) {
            uint32_t r = g_asi->fs->read_path(k_pin_paths[i], raw, (uint32_t)(sizeof(raw) - 1));
            if (r > 0 && r < (uint32_t)sizeof(raw)) {
                got = (int)r;
                break;
            }
        }
    }

    if (got <= 0) return 0;
    raw[got] = 0;

    int n = 0;
    int max_len = (cap - 1 < 12) ? (cap - 1) : 12;
    for (int i = 0; i < got && n < max_len; i++) {
        if (raw[i] >= '0' && raw[i] <= '9') {
            out[n++] = raw[i];
        }
    }
    out[n] = 0;
    return n;
}

static void mob_lock_pin_sync_dots(void) {
    for (int i = 0; i < s_mob_pin_dot_n; i++) {
        lv_obj_t *dot = s_mob_pin_dots[i];
        if (!dot || !lv_obj_is_valid(dot)) continue;
        if (i < s_lock_pin_len) {
            lv_obj_set_style_bg_color(dot, lv_color_hex(0x38BDF8u), 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(dot, lv_color_hex(0x38BDF8u), 0);
            lv_obj_set_style_border_opa(dot, LV_OPA_COVER, 0);
        } else {
            lv_obj_set_style_bg_color(dot, lv_color_hex(0xFFFFFFu), 0);
            lv_obj_set_style_bg_opa(dot, 28, 0);
            lv_obj_set_style_border_color(dot, lv_color_hex(0xFFFFFFu), 0);
            lv_obj_set_style_border_opa(dot, 130, 0);
        }
    }
}

static void mob_lock_exit_pin_mode(void) {
    s_lock_pin_mode = 0;
    s_lock_pin_len  = 0;
    s_lock_pin_entered[0] = 0;
    if (s_mob_pin_box && lv_obj_is_valid(s_mob_pin_box)) {
        lv_obj_set_hidden(s_mob_pin_box, true);
    }
    if (s_mob_lock_clk_box && lv_obj_is_valid(s_mob_lock_clk_box)) {
        lv_obj_set_hidden(s_mob_lock_clk_box, false);
    }
    if (s_mob_lock_bot_box && lv_obj_is_valid(s_mob_lock_bot_box)) {
        lv_obj_set_hidden(s_mob_lock_bot_box, false);
    }
    if (s_mob_lock && lv_obj_is_valid(s_mob_lock)) {
        lv_obj_set_style_bg_opa(s_mob_lock, 72, 0);
        lv_obj_set_y(s_mob_lock, 0);
    }
}

static void mob_lock_del_cb(lv_event_t *e) {
    (void)e;
    s_mob_lock         = 0;
    s_mob_lock_clk     = 0;
    s_mob_lock_date    = 0;
    s_mob_lock_clk_box = 0;
    s_mob_lock_bot_box = 0;
    s_mob_pin_box      = 0;
    s_mob_pin_title    = 0;
    s_mob_pin_dot_n    = 0;
    s_lock_active      = 0;
    s_lock_unlocking   = 0;
    s_lock_pin_mode    = 0;
    s_lock_pin_len     = 0;
    mob_lock_underlay_set(0);
}

static void mob_lock_unlock_done_cb(lv_anim_t *a) {
    lv_obj_t *o = (lv_obj_t *)a->var;
    s_mob_lock         = 0;
    s_mob_lock_clk     = 0;
    s_mob_lock_date    = 0;
    s_mob_lock_clk_box = 0;
    s_mob_lock_bot_box = 0;
    s_mob_pin_box      = 0;
    s_mob_pin_title    = 0;
    s_mob_pin_dot_n    = 0;
    s_lock_active      = 0;
    s_lock_unlocking   = 0;
    s_lock_pin_mode    = 0;
    s_lock_pin_len     = 0;
    if (o && lv_obj_is_valid(o)) {
        lv_obj_delete(o);
    }
    mob_lock_underlay_set(0);
}

static void mob_lock_unlock(void) {
    if (!s_mob_lock || !lv_obj_is_valid(s_mob_lock) || s_lock_unlocking) return;
    s_lock_unlocking = 1;
    s_lock_active    = 0;
    s_lock_pin_mode  = 0;
    lv_obj_set_clickable(s_mob_lock, false);

    if (g_reduce_motion) {
        lv_obj_t *o = s_mob_lock;
        s_mob_lock = 0;
        lv_obj_delete(o);
        mob_lock_underlay_set(0);
        return;
    }

    int cur_y = (int)lv_obj_get_y(s_mob_lock);
    lv_opa_t cur_opa = lv_obj_get_style_opa(s_mob_lock, 0);
    lv_anim_delete(s_mob_lock, NULL);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, s_mob_lock);
    lv_anim_set_values(&ay, cur_y, cur_y - ms_dp(48));
    lv_anim_set_duration(&ay, 180);
    lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ay, mob_anim_y_cb);
    lv_anim_start(&ay);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, s_mob_lock);
    lv_anim_set_values(&ao, cur_opa, LV_OPA_TRANSP);
    lv_anim_set_duration(&ao, 180);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ao, mob_anim_opa_cb);
    lv_anim_set_completed_cb(&ao, mob_lock_unlock_done_cb);
    lv_anim_start(&ao);
}

static void mob_lock_pin_btn_cb(lv_event_t *e) {
    if (s_lock_unlocking || !s_lock_pin_mode) return;
    int key = (int)(intptr_t)lv_event_get_user_data(e);

    if (key == -2) {
        mob_lock_exit_pin_mode();
        return;
    }
    if (key == -1) {
        if (s_lock_pin_len > 0) {
            s_lock_pin_len--;
            s_lock_pin_entered[s_lock_pin_len] = 0;
        }
        if (s_mob_pin_title && lv_obj_is_valid(s_mob_pin_title)) {
            lv_label_set_text(s_mob_pin_title, "PIN Girin");
            lv_obj_set_style_text_color(s_mob_pin_title, lv_color_hex(0xF8FAFCu), 0);
        }
        mob_lock_pin_sync_dots();
        return;
    }
    if (key >= 0 && key <= 9) {
        int exp_len = 0;
        while (s_lock_pin_expected[exp_len]) exp_len++;
        if (exp_len <= 0) {
            mob_lock_unlock();
            return;
        }
        if (s_lock_pin_len < exp_len && s_lock_pin_len < (int)sizeof(s_lock_pin_entered) - 1) {
            s_lock_pin_entered[s_lock_pin_len++] = (char)('0' + key);
            s_lock_pin_entered[s_lock_pin_len] = 0;
        }
        if (s_mob_pin_title && lv_obj_is_valid(s_mob_pin_title)) {
            lv_label_set_text(s_mob_pin_title, "PIN Girin");
            lv_obj_set_style_text_color(s_mob_pin_title, lv_color_hex(0xF8FAFCu), 0);
        }
        mob_lock_pin_sync_dots();

        if (s_lock_pin_len >= exp_len) {
            int ok = 1;
            for (int i = 0; i < exp_len; i++) {
                if (s_lock_pin_entered[i] != s_lock_pin_expected[i]) {
                    ok = 0;
                    break;
                }
            }
            if (ok) {
                mob_lock_unlock();
            } else {
                s_lock_pin_len = 0;
                s_lock_pin_entered[0] = 0;
                mob_lock_pin_sync_dots();
                if (s_mob_pin_title && lv_obj_is_valid(s_mob_pin_title)) {
                    lv_label_set_text(s_mob_pin_title, "Hatalı PIN");
                    lv_obj_set_style_text_color(s_mob_pin_title, lv_color_hex(0xF87171u), 0);
                }
            }
        }
    }
}

static void mob_lock_enter_pin_mode(int exp_len) {
    if (!s_mob_lock || !lv_obj_is_valid(s_mob_lock)) return;
    if (exp_len <= 0) {
        mob_lock_unlock();
        return;
    }

    s_lock_pin_mode = 1;
    s_lock_active   = 0;
    s_lock_pin_len  = 0;
    s_lock_pin_entered[0] = 0;
    lv_obj_set_y(s_mob_lock, 0);
    lv_obj_set_style_bg_opa(s_mob_lock, 128, 0);

    if (s_mob_lock_clk_box && lv_obj_is_valid(s_mob_lock_clk_box)) {
        lv_obj_set_hidden(s_mob_lock_clk_box, true);
    }
    if (s_mob_lock_bot_box && lv_obj_is_valid(s_mob_lock_bot_box)) {
        lv_obj_set_hidden(s_mob_lock_bot_box, true);
    }

    if (s_mob_pin_box && lv_obj_is_valid(s_mob_pin_box)) {
        lv_obj_delete(s_mob_pin_box);
        s_mob_pin_box   = 0;
        s_mob_pin_title = 0;
        s_mob_pin_dot_n = 0;
    }

    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    int panel_w = mob_clamp(sw - ms_dp(36), 250, 360);
    int btn_sz  = mob_clamp((panel_w - ms_dp(76)) / 3, 44, 78);
    int max_btn_h = (sh - ms_dp(180)) / 5;
    if (max_btn_h >= 38 && btn_sz > max_btn_h) btn_sz = max_btn_h;

    lv_font_t *f_ttl  = adl_font_get(mob_clamp(ms_dp(17), 15, 42));
    lv_font_t *f_num  = adl_font_get(mob_clamp(btn_sz / 2 - 2, 16, 36));
    lv_font_t *f_act  = adl_font_get(mob_clamp(ms_dp(13), 12, 28));
    if (!f_ttl) f_ttl = adl_font();
    if (!f_num) f_num = adl_font();
    if (!f_act) f_act = adl_font();

    s_mob_pin_box = lv_obj_create(s_mob_lock);
    lv_obj_remove_style_all(s_mob_pin_box);
    lv_obj_set_width(s_mob_pin_box, panel_w);
    lv_obj_set_height(s_mob_pin_box, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(s_mob_pin_box, ms_dp(28), 0);
    lv_obj_set_style_bg_color(s_mob_pin_box, lv_color_hex(0x0D1322u), 0);
    lv_obj_set_style_bg_opa(s_mob_pin_box, 192, 0);
    lv_obj_set_style_border_width(s_mob_pin_box, 1, 0);
    lv_obj_set_style_border_color(s_mob_pin_box, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(s_mob_pin_box, 34, 0);
    lv_obj_set_style_shadow_width(s_mob_pin_box, ms_dp(24), 0);
    lv_obj_set_style_shadow_color(s_mob_pin_box, lv_color_hex(0x000000u), 0);
    lv_obj_set_style_shadow_opa(s_mob_pin_box, 96, 0);
    lv_obj_set_style_pad_hor(s_mob_pin_box, ms_dp(20), 0);
    lv_obj_set_style_pad_ver(s_mob_pin_box, ms_dp(20), 0);
    lv_obj_set_style_pad_row(s_mob_pin_box, ms_dp(14), 0);
    lv_obj_set_flex_flow(s_mob_pin_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_mob_pin_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(s_mob_pin_box, false);
    lv_obj_center(s_mob_pin_box);

    s_mob_pin_title = lv_label_create(s_mob_pin_box);
    lv_label_set_text(s_mob_pin_title, "PIN Girin");
    lv_obj_set_style_text_color(s_mob_pin_title, lv_color_hex(0xF8FAFCu), 0);
    lv_obj_set_style_text_font(s_mob_pin_title, f_ttl, 0);

    lv_obj_t *dots_row = lv_obj_create(s_mob_pin_box);
    lv_obj_remove_style_all(dots_row);
    lv_obj_set_size(dots_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(dots_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dots_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dots_row, ms_dp(10), 0);
    lv_obj_set_style_pad_bottom(dots_row, ms_dp(4), 0);
    lv_obj_set_scrollable(dots_row, false);

    int dot_cnt = (exp_len > 12) ? 12 : exp_len;
    int dot_sz  = mob_clamp(ms_dp(12), 10, 20);
    s_mob_pin_dot_n = dot_cnt;
    for (int i = 0; i < dot_cnt; i++) {
        lv_obj_t *d = lv_obj_create(dots_row);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, dot_sz, dot_sz);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(d, 2, 0);
        lv_obj_set_scrollable(d, false);
        lv_obj_set_clickable(d, false);
        s_mob_pin_dots[i] = d;
    }
    mob_lock_pin_sync_dots();

    static const char SVG_PIN_BS[] =
        "<svg viewBox=\"0 0 24 24\" fill=\"none\">"
        "<path d=\"M9 6 L3 12 L9 18 H20 V6 Z\" stroke=\"#CBD5E1\" stroke-width=\"2\"/>"
        "<line x1=\"12\" y1=\"9.5\" x2=\"17\" y2=\"14.5\" stroke=\"#CBD5E1\" stroke-width=\"2\"/>"
        "<line x1=\"17\" y1=\"9.5\" x2=\"12\" y2=\"14.5\" stroke=\"#CBD5E1\" stroke-width=\"2\"/>"
        "</svg>";

    static const char *const k_pad_lbl[4][3] = {
        { "1", "2", "3" },
        { "4", "5", "6" },
        { "7", "8", "9" },
        { "İptal", "0", "" }
    };
    static const int k_pad_val[4][3] = {
        { 1, 2, 3 },
        { 4, 5, 6 },
        { 7, 8, 9 },
        { -2, 0, -1 }
    };

    int gap = mob_clamp(ms_dp(12), 8, 20);
    for (int r = 0; r < 4; r++) {
        lv_obj_t *row = lv_obj_create(s_mob_pin_box);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, gap, 0);
        lv_obj_set_scrollable(row, false);

        for (int c = 0; c < 3; c++) {
            int kv = k_pad_val[r][c];
            lv_obj_t *b = lv_button_create(row);
            lv_obj_remove_style_all(b);
            lv_obj_set_size(b, btn_sz, btn_sz);
            lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(b, lv_color_hex((kv < 0) ? 0x162033u : 0x1E293Bu), 0);
            lv_obj_set_style_bg_opa(b, (kv < 0) ? 150 : 205, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFFu), 0);
            lv_obj_set_style_border_opa(b, 28, 0);
            lv_obj_set_style_bg_color(b, lv_color_hex(0x38BDF8u), LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(b, 215, LV_STATE_PRESSED);
            lv_obj_add_event_cb(b, mob_lock_pin_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)kv);

            if (kv == -1) {
                lv_obj_t *bs_ic = make_icon(b, SVG_PIN_BS, mob_clamp(btn_sz / 2 - 4, 16, 28));
                if (bs_ic) {
                    lv_obj_set_clickable(bs_ic, false);
                    lv_obj_center(bs_ic);
                }
            } else {
                lv_obj_t *bl = lv_label_create(b);
                lv_label_set_text(bl, k_pad_lbl[r][c]);
                lv_obj_set_style_text_color(bl, lv_color_hex((kv < 0) ? 0xCBD5E1u : 0xFFFFFFu), 0);
                lv_obj_set_style_text_font(bl, (kv == -2) ? f_act : f_num, 0);
                lv_obj_center(bl);
            }
        }
    }
}

static void mob_lock_handle_swipe_up(void) {
    int pin_len = mob_lock_read_pin(s_lock_pin_expected, (int)sizeof(s_lock_pin_expected));
    if (pin_len > 0) {
        mob_lock_enter_pin_mode(pin_len);
    } else {
        mob_lock_unlock();
    }
}

static void mob_lock_gesture_cb(lv_event_t *e) {
    if (s_lock_unlocking || s_lock_pin_mode) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_indev_t *indev = lv_indev_get_act();
        lv_point_t pt = { 0, 0 };
        if (indev) lv_indev_get_point(indev, &pt);
        s_lock_y0     = (int)pt.y;
        s_lock_cur_y  = s_lock_y0;
        s_lock_active = 1;
    } else if (code == LV_EVENT_PRESSING) {
        if (!s_lock_active) return;
        lv_indev_t *indev = lv_indev_get_act();
        if (indev) {
            lv_point_t pt = { 0, (lv_coord_t)s_lock_cur_y };
            lv_indev_get_point(indev, &pt);
            s_lock_cur_y = (int)pt.y;
        }
        int dy_up = s_lock_y0 - s_lock_cur_y;
        if (dy_up >= ms_dp(30)) {
            s_lock_active = 0;
            mob_lock_handle_swipe_up();
        } else if (s_mob_lock && lv_obj_is_valid(s_mob_lock)) {
            int shift = (dy_up > 0) ? -(dy_up / 2) : 0;
            lv_obj_set_y(s_mob_lock, shift);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!s_lock_active) return;
        s_lock_active = 0;
        lv_indev_t *indev = lv_indev_get_act();
        if (indev) {
            lv_point_t pt = { 0, (lv_coord_t)s_lock_cur_y };
            lv_indev_get_point(indev, &pt);
            s_lock_cur_y = (int)pt.y;
        }
        int dy_up = s_lock_y0 - s_lock_cur_y;
        if (dy_up >= ms_dp(30)) {
            mob_lock_handle_swipe_up();
        } else if (s_mob_lock && lv_obj_is_valid(s_mob_lock)) {
            lv_obj_set_y(s_mob_lock, 0);
        }
    }
}

static void mob_lock_show(void) {
    lv_obj_t *top_layer = lv_layer_top();
    if (!top_layer) top_layer = lv_screen_active();
    if (!top_layer) return;

    mob_switcher_close();
    mob_close_transient_panels();
    mob_lock_underlay_set(1);

    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    int safe_bot = mobile_shell_safe_bottom();

    if (s_mob_lock && lv_obj_is_valid(s_mob_lock)) {
        lv_anim_delete(s_mob_lock, NULL);
        s_lock_unlocking = 0;
        s_lock_active    = 0;
        lv_obj_set_size(s_mob_lock, sw, sh);
        lv_obj_set_pos(s_mob_lock, 0, 0);
        lv_obj_set_style_opa(s_mob_lock, LV_OPA_COVER, 0);
        lv_obj_set_clickable(s_mob_lock, true);
        lv_obj_set_hidden(s_mob_lock, false);
        mob_lock_exit_pin_mode();
        lv_obj_move_foreground(s_mob_lock);
        s_last_min     = -1;
        s_last_day_key = -1;
        mob_update_clock();
        return;
    }

    lv_font_t *f_clk  = adl_font_get(mob_clamp(ms_dp(68), 64, 210));
    lv_font_t *f_date = adl_font_get(mob_clamp(ms_dp(16), 15, 56));
    lv_font_t *f_hint = adl_font_get(mob_clamp(ms_dp(13), 13, 46));
    if (!f_clk)  f_clk  = adl_font();
    if (!f_date) f_date = adl_font();
    if (!f_hint) f_hint = adl_font();

    s_mob_lock = lv_obj_create(top_layer);
    lv_obj_remove_style_all(s_mob_lock);
    lv_obj_set_size(s_mob_lock, sw, sh);
    lv_obj_set_pos(s_mob_lock, 0, 0);
    lv_obj_set_style_bg_color(s_mob_lock, lv_color_hex(0x060A12u), 0);
    lv_obj_set_style_bg_opa(s_mob_lock, 72, 0);
    lv_obj_set_style_opa(s_mob_lock, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(s_mob_lock, false);
    lv_obj_set_clickable(s_mob_lock, true);
    lv_obj_set_press_lock(s_mob_lock, true);
    lv_obj_add_event_cb(s_mob_lock, mob_lock_gesture_cb, LV_EVENT_ALL, 0);
    lv_obj_add_event_cb(s_mob_lock, mob_lock_del_cb, LV_EVENT_DELETE, 0);

    s_mob_lock_clk_box = lv_obj_create(s_mob_lock);
    lv_obj_remove_style_all(s_mob_lock_clk_box);
    lv_obj_set_size(s_mob_lock_clk_box, sw - ms_dp(32), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_mob_lock_clk_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_mob_lock_clk_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_mob_lock_clk_box, ms_dp(6), 0);
    lv_obj_set_scrollable(s_mob_lock_clk_box, false);
    lv_obj_set_clickable(s_mob_lock_clk_box, false);
    lv_obj_align(s_mob_lock_clk_box, LV_ALIGN_CENTER, 0, -ms_dp(36));

    s_mob_lock_clk = lv_label_create(s_mob_lock_clk_box);
    lv_label_set_text(s_mob_lock_clk, "--:--");
    lv_obj_set_style_text_color(s_mob_lock_clk, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_text_font(s_mob_lock_clk, f_clk, 0);
    lv_obj_set_style_text_align(s_mob_lock_clk, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_clickable(s_mob_lock_clk, false);

    s_mob_lock_date = lv_label_create(s_mob_lock_clk_box);
    lv_label_set_text(s_mob_lock_date, "");
    lv_obj_set_style_text_color(s_mob_lock_date, lv_color_hex(0xE2E8F0u), 0);
    lv_obj_set_style_text_font(s_mob_lock_date, f_date, 0);
    lv_obj_set_style_text_align(s_mob_lock_date, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_clickable(s_mob_lock_date, false);

    s_mob_lock_bot_box = lv_obj_create(s_mob_lock);
    lv_obj_remove_style_all(s_mob_lock_bot_box);
    lv_obj_set_size(s_mob_lock_bot_box, sw - ms_dp(32), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_mob_lock_bot_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_mob_lock_bot_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_mob_lock_bot_box, ms_dp(10), 0);
    lv_obj_set_scrollable(s_mob_lock_bot_box, false);
    lv_obj_set_clickable(s_mob_lock_bot_box, false);
    lv_obj_align(s_mob_lock_bot_box, LV_ALIGN_BOTTOM_MID, 0, -(safe_bot + ms_dp(14)));

    lv_obj_t *hlbl = lv_label_create(s_mob_lock_bot_box);
    lv_label_set_text(hlbl, "Yukarı kaydırarak kilidi aç");
    lv_obj_set_style_text_color(hlbl, lv_color_hex(0xE2E8F0u), 0);
    lv_obj_set_style_text_font(hlbl, f_hint, 0);
    lv_obj_set_style_text_align(hlbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_clickable(hlbl, false);

    lv_obj_t *ind = lv_obj_create(s_mob_lock_bot_box);
    lv_obj_remove_style_all(ind);
    lv_obj_set_size(ind, mob_clamp(ms_dp(120), 92, 480), mob_clamp(ms_dp(4), 4, 16));
    lv_obj_set_style_radius(ind, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ind, lv_color_hex(0xEEF0F6u), 0);
    lv_obj_set_style_bg_opa(ind, 200, 0);
    lv_obj_set_scrollable(ind, false);
    lv_obj_set_clickable(ind, false);

    lv_obj_move_foreground(s_mob_lock);
    s_last_min     = -1;
    s_last_day_key = -1;
    mob_update_clock();
}

void mobile_shell_hw_event(int ev) {
    if (!s_root) return;
    int next = (s_hw_ev_head + 1) % MOB_HW_EV_MAX;
    if (next == s_hw_ev_tail) return;
    s_hw_ev_q[s_hw_ev_head] = ev;
    s_hw_ev_head = next;
}

void mobile_shell_usb_auth_request(const char *host_id, const char *host_name) {
    while (__atomic_test_and_set(&s_usb_auth_lock, __ATOMIC_ACQUIRE)) {}
    mob_str_copy(s_usb_auth_host_id, (int)sizeof(s_usb_auth_host_id),
                 (host_id && host_id[0]) ? host_id : "unknown");
    mob_str_copy(s_usb_auth_host_name, (int)sizeof(s_usb_auth_host_name),
                 (host_name && host_name[0]) ? host_name : "Bilinmeyen Bilgisayar");
    __atomic_store_n(&s_usb_auth_pending, 1, __ATOMIC_RELEASE);
    __atomic_clear(&s_usb_auth_lock, __ATOMIC_RELEASE);
}

static void mob_usb_auth_del_cb(lv_event_t *e) {
    (void)e;
    s_usb_auth_overlay = 0;
    s_usb_auth_chk     = 0;
}

static void mob_usb_auth_close(void) {
    if (s_usb_auth_overlay && lv_obj_is_valid(s_usb_auth_overlay)) {
        lv_obj_t *o = s_usb_auth_overlay;
        s_usb_auth_overlay = 0;
        s_usb_auth_chk     = 0;
        lv_obj_delete(o);
    } else {
        s_usb_auth_overlay = 0;
        s_usb_auth_chk     = 0;
    }
}

static void mob_usb_auth_btn_cb(lv_event_t *e) {
    int allow = (int)(intptr_t)lv_event_get_user_data(e);
    int always = 0;
    if (allow && s_usb_auth_chk && lv_obj_is_valid(s_usb_auth_chk)) {
        always = lv_obj_has_state(s_usb_auth_chk, LV_STATE_CHECKED) ? 1 : 0;
    }
    mob_usb_auth_close();
    void (* volatile fn)(int, int) = mt_usb_auth_decide;
    if (fn) fn(allow, always);
}

static void mob_usb_auth_show(const char *host_id, const char *host_name) {
    /* Wake screen if asleep so the user sees the USB trust prompt */
    s_mob_sleeping = 0;
    if (g_asi && g_asi->power && g_asi->power->brightness_get &&
        g_asi->power->brightness_set && g_asi->power->brightness_get() <= 0) {
        int bri = (s_mob_saved_bri > 0) ? s_mob_saved_bri : kv_get_int("bright", 80);
        if (bri <= 0) bri = 80;
        g_asi->power->brightness_set(bri);
    }
    lv_display_trigger_activity(NULL);

    lv_obj_t *top_layer = lv_layer_top();
    if (!top_layer) top_layer = lv_screen_active();
    if (!top_layer) return;

    mobile_shell_kb_hide();
    mob_usb_auth_close();

    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    mob_theme_t th = mob_get_theme();

    lv_font_t *f_title = adl_font_get(mob_clamp(ms_dp(17), 16, 48));
    lv_font_t *f_body  = adl_font_get(mob_clamp(ms_dp(13), 13, 38));
    lv_font_t *f_sub   = adl_font_get(mob_clamp(ms_dp(11), 11, 32));
    if (!f_title) f_title = adl_font();
    if (!f_body)  f_body  = adl_font();
    if (!f_sub)   f_sub   = adl_font();

    s_usb_auth_overlay = lv_obj_create(top_layer);
    lv_obj_remove_style_all(s_usb_auth_overlay);
    lv_obj_set_size(s_usb_auth_overlay, sw, sh);
    lv_obj_set_pos(s_usb_auth_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_usb_auth_overlay, lv_color_hex(0x040710u), 0);
    lv_obj_set_style_bg_opa(s_usb_auth_overlay, 168, 0);
    lv_obj_set_scrollable(s_usb_auth_overlay, false);
    lv_obj_set_clickable(s_usb_auth_overlay, true);
    lv_obj_add_event_cb(s_usb_auth_overlay, mob_usb_auth_del_cb, LV_EVENT_DELETE, 0);

    int card_w = mob_clamp(sw - ms_dp(36), 270, 420);
    lv_obj_t *card = lv_obj_create(s_usb_auth_overlay);
    mob_apply_glass(card, &th, th.glass_bg, adl_contrast() ? 255 : 230, ms_dp(24));
    lv_obj_set_width(card, card_w);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(card, ms_dp(20), 0);
    lv_obj_set_style_pad_row(card, ms_dp(12), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_center(card);
    mob_add_specular_edge(card, &th, card_w, ms_dp(18));

    lv_obj_t *hdr = lv_obj_create(card);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_width(hdr, LV_PCT(100));
    lv_obj_set_height(hdr, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hdr, ms_dp(10), 0);
    lv_obj_set_scrollable(hdr, false);

    lv_obj_t *dot = lv_obj_create(hdr);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, ms_dp(10), ms_dp(10));
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(0x3B82F6u), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(dot, false);

    lv_obj_t *tlbl = lv_label_create(hdr);
    lv_label_set_text(tlbl, "USB Bağlantı İzni");
    lv_obj_set_style_text_color(tlbl, lv_color_hex(th.txt_col), 0);
    if (f_title) lv_obj_set_style_text_font(tlbl, f_title, 0);

    char msg[192];
    int mp = 0;
    msg[0] = 0;
    mob_str_cat(msg, (int)sizeof(msg), &mp, (host_name && host_name[0]) ? host_name : "Bilinmeyen Bilgisayar");
    mob_str_cat(msg, (int)sizeof(msg), &mp, " bilgisayarı bu cihaza erişmek istiyor.");

    lv_obj_t *blbl = lv_label_create(card);
    lv_label_set_text(blbl, msg);
    lv_obj_set_width(blbl, LV_PCT(100));
    lv_label_set_long_mode(blbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(blbl, lv_color_hex(th.txt_col), 0);
    if (f_body) lv_obj_set_style_text_font(blbl, f_body, 0);

    char id_msg[128];
    int ip = 0;
    id_msg[0] = 0;
    mob_str_cat(id_msg, (int)sizeof(id_msg), &ip, "Kimlik: ");
    mob_str_cat(id_msg, (int)sizeof(id_msg), &ip, (host_id && host_id[0]) ? host_id : "-");

    lv_obj_t *idlbl = lv_label_create(card);
    lv_label_set_text(idlbl, id_msg);
    lv_obj_set_width(idlbl, LV_PCT(100));
    lv_label_set_long_mode(idlbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(idlbl, lv_color_hex(th.muted_col), 0);
    if (f_sub) lv_obj_set_style_text_font(idlbl, f_sub, 0);

    s_usb_auth_chk = lv_checkbox_create(card);
    lv_checkbox_set_text(s_usb_auth_chk, "Bu cihaza her zaman güven");
    lv_obj_set_style_text_color(s_usb_auth_chk, lv_color_hex(th.txt_col), 0);
    if (f_body) lv_obj_set_style_text_font(s_usb_auth_chk, f_body, 0);
    lv_obj_set_style_radius(s_usb_auth_chk, ms_dp(6), LV_PART_INDICATOR);
    lv_obj_set_style_border_color(s_usb_auth_chk, lv_color_hex(0x3B82F6u), LV_PART_INDICATOR);
    lv_obj_set_style_border_width(s_usb_auth_chk, 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_usb_auth_chk, lv_color_hex(th.inset_bg), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_usb_auth_chk, lv_color_hex(0x3B82F6u), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_border_color(s_usb_auth_chk, lv_color_hex(0x3B82F6u), LV_PART_INDICATOR | LV_STATE_CHECKED);

    lv_obj_t *brow = lv_obj_create(card);
    lv_obj_remove_style_all(brow);
    lv_obj_set_width(brow, LV_PCT(100));
    lv_obj_set_height(brow, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(brow, ms_dp(4), 0);
    lv_obj_set_style_pad_column(brow, ms_dp(10), 0);
    lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(brow, false);

    lv_obj_t *b_deny = lv_button_create(brow);
    lv_obj_set_flex_grow(b_deny, 1);
    lv_obj_set_height(b_deny, ms_dp(42));
    lv_obj_set_style_radius(b_deny, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b_deny, lv_color_hex(th.tile_bg), 0);
    lv_obj_set_style_bg_opa(b_deny, 210, 0);
    lv_obj_set_style_border_width(b_deny, 1, 0);
    lv_obj_set_style_border_color(b_deny, lv_color_hex(th.bdr_col), 0);
    lv_obj_set_style_border_opa(b_deny, th.bdr_opa, 0);
    lv_obj_set_style_shadow_width(b_deny, 0, 0);
    lv_obj_add_event_cb(b_deny, mob_usb_auth_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)0);
    {
        lv_obj_t *l = lv_label_create(b_deny);
        lv_label_set_text(l, "Reddet");
        lv_obj_set_style_text_color(l, lv_color_hex(th.txt_col), 0);
        if (f_body) lv_obj_set_style_text_font(l, f_body, 0);
        lv_obj_center(l);
    }

    lv_obj_t *b_allow = lv_button_create(brow);
    lv_obj_set_flex_grow(b_allow, 1);
    lv_obj_set_height(b_allow, ms_dp(42));
    lv_obj_set_style_radius(b_allow, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b_allow, lv_color_hex(0x3B82F6u), 0);
    lv_obj_set_style_bg_opa(b_allow, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b_allow, 0, 0);
    lv_obj_set_style_shadow_width(b_allow, 0, 0);
    lv_obj_add_event_cb(b_allow, mob_usb_auth_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    {
        lv_obj_t *l = lv_label_create(b_allow);
        lv_label_set_text(l, "Bu Cihaza Güven");
        lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFFu), 0);
        if (f_body) lv_obj_set_style_text_font(l, f_body, 0);
        lv_obj_center(l);
    }

    lv_obj_move_foreground(s_usb_auth_overlay);
}

static void mob_pwr_menu_del_cb(lv_event_t *e) {
    (void)e;
    s_pwr_menu_overlay = 0;
}

static void mob_pwr_menu_close(void) {
    if (s_pwr_menu_overlay && lv_obj_is_valid(s_pwr_menu_overlay)) {
        lv_obj_t *o = s_pwr_menu_overlay;
        s_pwr_menu_overlay = 0;
        lv_obj_delete(o);
    } else {
        s_pwr_menu_overlay = 0;
    }
}

static void mob_pwr_menu_action_cb(lv_event_t *e) {
    int act = (int)(intptr_t)lv_event_get_user_data(e);
    mob_pwr_menu_close();
    if (act == 1) {
        if (g_asi && g_asi->system && g_asi->system->shutdown) g_asi->system->shutdown();
    } else if (act == 2) {
        if (g_asi && g_asi->system && g_asi->system->reboot) g_asi->system->reboot();
    } else if (act == 3) {
        void (* volatile fn)(void) = mt_reboot_bootloader;
        if (fn) fn();
    }
}

static void mob_pwr_menu_scrim_cb(lv_event_t *e) {
    if (lv_event_get_target(e) == s_pwr_menu_overlay) {
        mob_pwr_menu_close();
    }
}

static lv_obj_t *mob_pwr_menu_btn(lv_obj_t *parent, lv_font_t *font, const char *txt,
                                  uint32_t bg, lv_opa_t bg_opa, uint32_t fg,
                                  uint32_t brd, lv_opa_t brd_opa, int act) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_width(b, LV_PCT(100));
    lv_obj_set_height(b, ms_dp(44));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, bg_opa, 0);
    lv_obj_set_style_border_width(b, brd_opa ? 1 : 0, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(brd), 0);
    lv_obj_set_style_border_opa(b, brd_opa, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, mob_pwr_menu_action_cb, LV_EVENT_CLICKED, (void *)(intptr_t)act);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    if (font) lv_obj_set_style_text_font(l, font, 0);
    lv_obj_center(l);
    return b;
}

static void mob_power_menu_show(void) {
    s_mob_sleeping = 0;
    if (g_asi && g_asi->power && g_asi->power->brightness_get &&
        g_asi->power->brightness_set && g_asi->power->brightness_get() <= 0) {
        int bri = (s_mob_saved_bri > 0) ? s_mob_saved_bri : kv_get_int("bright", 80);
        if (bri <= 0) bri = 80;
        g_asi->power->brightness_set(bri);
    }
    lv_display_trigger_activity(NULL);

    lv_obj_t *top_layer = lv_layer_top();
    if (!top_layer) top_layer = lv_screen_active();
    if (!top_layer) return;

    mobile_shell_kb_hide();
    mob_pwr_menu_close();

    int sw = 0, sh = 0;
    mob_active_dims(&sw, &sh);
    mob_theme_t th = mob_get_theme();

    lv_font_t *f_title = adl_font_get(mob_clamp(ms_dp(17), 16, 48));
    lv_font_t *f_btn   = adl_font_get(mob_clamp(ms_dp(14), 13, 38));
    if (!f_title) f_title = adl_font();
    if (!f_btn)   f_btn   = adl_font();

    s_pwr_menu_overlay = lv_obj_create(top_layer);
    lv_obj_remove_style_all(s_pwr_menu_overlay);
    lv_obj_set_size(s_pwr_menu_overlay, sw, sh);
    lv_obj_set_pos(s_pwr_menu_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_pwr_menu_overlay, lv_color_hex(0x040710u), 0);
    lv_obj_set_style_bg_opa(s_pwr_menu_overlay, 168, 0);
    lv_obj_set_scrollable(s_pwr_menu_overlay, false);
    lv_obj_set_clickable(s_pwr_menu_overlay, true);
    lv_obj_add_event_cb(s_pwr_menu_overlay, mob_pwr_menu_scrim_cb, LV_EVENT_CLICKED, 0);
    lv_obj_add_event_cb(s_pwr_menu_overlay, mob_pwr_menu_del_cb, LV_EVENT_DELETE, 0);

    int card_w = mob_clamp(sw - ms_dp(64), 250, 340);
    lv_obj_t *card = lv_obj_create(s_pwr_menu_overlay);
    mob_apply_glass(card, &th, th.glass_bg, adl_contrast() ? 255 : 232, ms_dp(24));
    lv_obj_set_width(card, card_w);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(card, ms_dp(18), 0);
    lv_obj_set_style_pad_row(card, ms_dp(10), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_center(card);
    mob_add_specular_edge(card, &th, card_w, ms_dp(18));

    lv_obj_t *tlbl = lv_label_create(card);
    lv_label_set_text(tlbl, "Güç Menüsü");
    lv_obj_set_style_text_color(tlbl, lv_color_hex(th.txt_col), 0);
    if (f_title) lv_obj_set_style_text_font(tlbl, f_title, 0);
    lv_obj_set_style_pad_bottom(tlbl, ms_dp(4), 0);

    mob_pwr_menu_btn(card, f_btn, "Kapat", 0xFF5F57u, LV_OPA_COVER, 0xFFFFFFu, 0, 0, 1);
    mob_pwr_menu_btn(card, f_btn, "Yeniden Başlat", 0x3B82F6u, LV_OPA_COVER, 0xFFFFFFu, 0, 0, 2);
    mob_pwr_menu_btn(card, f_btn, "Fastboot", th.tile_bg, 220, th.txt_col, th.bdr_col, th.bdr_opa, 3);
    mob_pwr_menu_btn(card, f_btn, "İptal", th.inset_bg, 190, th.muted_col, th.bdr_col, th.bdr_opa, 0);

    lv_obj_move_foreground(s_pwr_menu_overlay);
}

static void mob_update_battery(void) {
    if (!s_bat_lbl || !lv_obj_is_valid(s_bat_lbl)) return;
    int pct = -1;
    int present = 0;
    int chg = 0;
    if (g_asi && g_asi->power) {
        if (g_asi->power->present)  present = g_asi->power->present();
        if (g_asi->power->percent)  pct = g_asi->power->percent();
        if (g_asi->power->charging) chg = g_asi->power->charging();
    }
    if (pct < 0 && !present) pct = 100;
    if (pct == s_last_bat && chg == s_last_chg) return;
    s_last_bat = pct;
    s_last_chg = chg;

    char buf[16];
    int n = 0;
    if (pct >= 0) {
        if (pct > 100) pct = 100;
        mob_uint_cat(buf, (int)sizeof(buf), &n, pct, 0);
        buf[n++] = '%';
    } else {
        buf[n++] = '-';
        buf[n++] = '-';
    }
    if (chg) buf[n++] = '+';
    buf[n] = 0;
    lv_label_set_text(s_bat_lbl, buf);
}

static void mob_update_health(uint64_t now_ms) {
    if (!s_hero_stat_lbl || !lv_obj_is_valid(s_hero_stat_lbl)) return;

    uint64_t up_sec = now_ms / 1000u;
    int ram_pct = 0;
    if (g_asi && g_asi->mem && g_asi->mem->info) {
        asi_meminfo_t mi;
        mi.total = 0; mi.used = 0; mi.free = 0;
        mi.heap_total = 0; mi.heap_used = 0;
        g_asi->mem->info(&mi);
        uint64_t used_b = mi.used + mi.heap_used;
        uint64_t tot_b  = mi.total ? mi.total : mi.heap_total;
        if (tot_b > 0) {
            ram_pct = (int)((used_b * 100u) / tot_b);
            ram_pct = mob_clamp(ram_pct, 1, 99);
        }
    }

    uint64_t up_min = up_sec / 60u;
    if (up_min == s_last_stat_sec && ram_pct == s_last_ram_pct && s_last_ram_pct >= 0) {
        return;
    }
    s_last_stat_sec = up_min;
    s_last_ram_pct  = ram_pct;

    char buf[40];
    int p = 0;
    buf[0] = 0;
    mob_str_cat(buf, (int)sizeof(buf), &p, "RAM %");
    mob_uint_cat(buf, (int)sizeof(buf), &p, ram_pct > 0 ? ram_pct : 18, 0);
    mob_str_cat(buf, (int)sizeof(buf), &p, "  •  ");
    int hrs = (int)(up_min / 60u);
    int mins = (int)(up_min % 60u);
    if (hrs > 0) {
        mob_uint_cat(buf, (int)sizeof(buf), &p, hrs, 0);
        mob_str_cat(buf, (int)sizeof(buf), &p, "sa ");
    }
    mob_uint_cat(buf, (int)sizeof(buf), &p, mins, 0);
    mob_str_cat(buf, (int)sizeof(buf), &p, "dk");
    lv_label_set_text(s_hero_stat_lbl, buf);
}

void mobile_shell_tick(void) {
    if (!s_root) return;

    int nw = 0, nh = 0;
    mob_screen_dims(lv_screen_active(), &nw, &nh);
    if (nw > 0 && nh > 0 && (nw != s_cur_w || nh != s_cur_h)) {
        mobile_shell_on_resize(lv_screen_active(), nw, nh);
        return;
    }

    mob_suppress_desktop_chrome();
    {
        int cur_l = adl_light() ? 1 : 0;
        int cur_c = adl_contrast() ? 1 : 0;
        int cur_a = g_accent_idx;
        if ((s_theme_sig_light >= 0) &&
            (cur_l != s_theme_sig_light || cur_c != s_theme_sig_contrast || cur_a != s_theme_sig_accent) &&
            !(s_mob_lock && lv_obj_is_valid(s_mob_lock) && !lv_obj_is_hidden(s_mob_lock))) {
            mobile_shell_on_resize(lv_screen_active(), s_cur_w, s_cur_h);
            return;
        }
    }

    /* Hardware key events (1=Power wake, 2=Vol+, 3=Vol-) */
    while (s_hw_ev_tail != s_hw_ev_head) {
        int ev = s_hw_ev_q[s_hw_ev_tail];
        s_hw_ev_tail = (s_hw_ev_tail + 1) % MOB_HW_EV_MAX;
        if (ev == 1) {
            s_mob_sleeping = 0;
            if (g_asi && g_asi->power && g_asi->power->brightness_get &&
                g_asi->power->brightness_set && g_asi->power->brightness_get() <= 0) {
                int bri = (s_mob_saved_bri > 0) ? s_mob_saved_bri : kv_get_int("bright", 80);
                if (bri <= 0) bri = 80;
                g_asi->power->brightness_set(bri);
            }
            lv_display_trigger_activity(NULL);
            const char *ls = kv_get("mobile_lockscreen", "1");
            if (!ls || ls[0] != '0') {
                mob_lock_show();
            }
        } else if (ev == 2) {
            if (!s_mob_sleeping) {
                lv_display_trigger_activity(NULL);
                qc_vol_step(10);
            }
        } else if (ev == 3) {
            if (!s_mob_sleeping) {
                lv_display_trigger_activity(NULL);
                qc_vol_step(-10);
            }
        } else if (ev == 4) {
            mob_power_menu_show();
        }
    }

    /* Pending USB debug trust dialog request from arctian_bridge thread */
    if (__atomic_load_n(&s_usb_auth_pending, __ATOMIC_ACQUIRE)) {
        char hid[96], hname[96];
        while (__atomic_test_and_set(&s_usb_auth_lock, __ATOMIC_ACQUIRE)) {}
        mob_str_copy(hid, (int)sizeof(hid), s_usb_auth_host_id);
        mob_str_copy(hname, (int)sizeof(hname), s_usb_auth_host_name);
        __atomic_store_n(&s_usb_auth_pending, 0, __ATOMIC_RELEASE);
        __atomic_clear(&s_usb_auth_lock, __ATOMIC_RELEASE);
        mob_usb_auth_show(hid, hname);
    }

    /* Configurable Screen Timeout */
    int timeout_s = kv_get_int("screen_timeout", 60);
    if (timeout_s > 0 && !s_mob_sleeping &&
        lv_display_get_inactive_time(NULL) >= (uint32_t)timeout_s * 1000U) {
        int cur = (g_asi && g_asi->power && g_asi->power->brightness_get)
                  ? g_asi->power->brightness_get() : kv_get_int("bright", 100);
        if (cur > 0) s_mob_saved_bri = cur;
        else s_mob_saved_bri = kv_get_int("bright", 100);
        if (s_mob_saved_bri <= 0) s_mob_saved_bri = 80;
        if (g_asi && g_asi->power && g_asi->power->brightness_set) {
            g_asi->power->brightness_set(0);
        }
        s_mob_sleeping = 1;
    } else if (s_mob_sleeping && lv_display_get_inactive_time(NULL) < 500U) {
        s_mob_sleeping = 0;
        if (g_asi && g_asi->power && g_asi->power->brightness_set) {
            int bri = (s_mob_saved_bri > 0) ? s_mob_saved_bri : kv_get_int("bright", 80);
            if (bri <= 0) bri = 80;
            g_asi->power->brightness_set(bri);
        }
        const char *ls = kv_get("mobile_lockscreen", "1");
        if (!ls || ls[0] != '0') {
            mob_lock_show();
        }
    }

    mob_adapt_windows();
    mob_sync_cursor(1);

    uint64_t now_ms = (g_asi && g_asi->time && g_asi->time->ticks_ms)
                      ? g_asi->time->ticks_ms() : 0;
    if (s_last_tick_ms && now_ms && (now_ms - s_last_tick_ms) < 500u) return;
    s_last_tick_ms = now_ms;

    mob_update_clock();
    mob_update_battery();
    mob_update_health(now_ms);
}

/* ---------------------------------------------------------------- */
/* Squircle Uygulama Karosu Olusturucu                              */
/* ---------------------------------------------------------------- */

static void mob_dyn_style(const char *path, const char *label,
                          uint32_t *col_top, uint32_t *col_bot,
                          const char **svg_out, int *prefer_svg) {
    if (mob_str_contains_ci(path, "metin") || mob_str_contains_ci(label, "metin")) {
        *col_top = 0xFB7185u; *col_bot = 0xEA580Cu;
        *svg_out = SVG_MOB_METIN; *prefer_svg = 1;
    } else if (mob_str_contains_ci(path, "sistem") || mob_str_contains_ci(label, "sistem")) {
        *col_top = 0x34D399u; *col_bot = 0x059669u;
        *svg_out = SVG_MOB_SISTEM; *prefer_svg = 1;
    } else if (mob_str_contains_ci(path, "foto") || mob_str_contains_ci(label, "foto")) {
        *col_top = 0xEC4899u; *col_bot = 0xF97316u;
        *svg_out = SVG_MOB_FOTO; *prefer_svg = 1;
    } else if (mob_str_contains_ci(path, "takvim") || mob_str_contains_ci(label, "takvim")) {
        *col_top = 0xF43F5Eu; *col_bot = 0xBE123Cu;
        *svg_out = SVG_MOB_TAKVIM; *prefer_svg = 1;
    } else if (mob_str_contains_ci(path, "cube") || mob_str_contains_ci(label, "cube")) {
        *col_top = 0x06B6D4u; *col_bot = 0x2563EBu;
        *svg_out = SVG_MOB_CUBE; *prefer_svg = 1;
    } else {
        *col_top = 0x38BDF8u; *col_bot = 0x0284C7u;
        *svg_out = SVG_MOB_WLF; *prefer_svg = 0;
    }
}

static void mob_build_app_tile(lv_obj_t *grid, const mob_theme_t *th,
                               int tile_w, int tile_h, int box_sz, int squircle_r,
                               int app_ico_sz, lv_font_t *f_tile,
                               const char *label_txt, const arctian_app_t *app,
                               const char *fallback_svg,
                               uint32_t col_top, uint32_t col_bot, int prefer_svg,
                               lv_event_cb_t click_cb, void *ud,
                               const mob_app_def_t *core_def,
                               const mob_dyn_wlf_t *dyn_def,
                               const char *extra_key) {
    lv_obj_t *tile = lv_obj_create(grid);
    lv_obj_remove_style_all(tile);
    adl_focus_ring_attach(tile);
    lv_obj_set_size(tile, tile_w, tile_h);
    lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(tile, ms_dp(6), 0);
    lv_obj_set_style_radius(tile, squircle_r, 0);
    lv_obj_set_style_bg_color(tile, lv_color_hex(th->txt_col), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(tile, 20, LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(tile, 38, LV_STATE_PRESSED);
    lv_obj_set_scrollable(tile, false);
    lv_obj_set_clickable(tile, true);
    lv_obj_add_event_cb(tile, click_cb, LV_EVENT_CLICKED, ud);

    int use_png = (!prefer_svg && app && app->icon_png && app->icon_png_len > 0) ? 1 : 0;
    const uint8_t *png_ptr = app ? app->icon_png : 0;
    uint32_t png_len = app ? app->icon_png_len : 0;
    int use_app_svg = (!prefer_svg && !use_png && app && app->icon_svg && app->icon_svg[0]) ? 1 : 0;

    lv_obj_t *box = lv_obj_create(tile);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, box_sz, box_sz);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_clickable(box, false);

    lv_obj_t *ic = 0;
    if (use_png && png_ptr && png_len > 0) {
        /* PNG tabanli ikonlar kendi rozetini/siluetini tasir; dis kutu yok. */
        lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(box, 0, 0);
        lv_obj_set_style_shadow_width(box, 0, 0);
        ic = make_icon_png(box, png_ptr, png_len, box_sz);
    } else {
        /* SVG uygulamalari icin tek katmanli canli One UI 9 squircle rozeti. */
        lv_obj_set_style_radius(box, squircle_r, 0);
        lv_obj_set_style_bg_color(box, lv_color_hex(col_top), 0);
        lv_obj_set_style_bg_grad_color(box, lv_color_hex(col_bot), 0);
        lv_obj_set_style_bg_grad_dir(box, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, lv_color_hex(0xFFFFFFu), 0);
        lv_obj_set_style_border_opa(box, 30, 0);
        lv_obj_set_style_shadow_width(box, ms_dp(14), 0);
        lv_obj_set_style_shadow_color(box, lv_color_hex(0x000000u), 0);
        lv_obj_set_style_shadow_opa(box, th->light_ui ? 34 : 68, 0);
        lv_obj_set_style_shadow_ofs_y(box, ms_dp(5), 0);
        lv_obj_set_style_clip_corner(box, true, 0);

        const char *svg = use_app_svg ? app->icon_svg : (fallback_svg ? fallback_svg : SVG_MOB_WLF);
        ic = make_icon(box, svg, app_ico_sz);
    }

    if (ic) {
        lv_obj_set_clickable(ic, false);
        lv_obj_center(ic);
    }

    lv_obj_t *lbl_pill = lv_obj_create(tile);
    lv_obj_remove_style_all(lbl_pill);
    lv_obj_set_size(lbl_pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(lbl_pill, lv_color_hex(th->light_ui ? 0xFFFFFFu : 0x0B1120u), 0);
    lv_obj_set_style_bg_opa(lbl_pill, th->light_ui ? 132 : 52, 0);
    lv_obj_set_style_radius(lbl_pill, ms_dp(10), 0);
    lv_obj_set_style_pad_hor(lbl_pill, ms_dp(7), 0);
    lv_obj_set_style_pad_ver(lbl_pill, ms_dp(2), 0);
    lv_obj_set_scrollable(lbl_pill, false);
    lv_obj_set_clickable(lbl_pill, false);

    lv_obj_t *tlbl = lv_label_create(lbl_pill);
    lv_label_set_text(tlbl, label_txt ? label_txt : "");
    lv_obj_set_style_text_color(tlbl, lv_color_hex(th->light_ui ? th->txt_col : 0xFFFFFFu), 0);
    lv_obj_set_style_text_font(tlbl, f_tile, 0);
    lv_obj_set_style_text_align(tlbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_all(tlbl, 0, 0);
    lv_label_set_long_mode(tlbl, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_max_lines(tlbl, 2);
    lv_obj_set_size(tlbl, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(tlbl, tile_w - ms_dp(10), 0);
    lv_obj_center(tlbl);

    if (s_tile_n < MOB_MAX_TILES) {
        mob_tile_entry_t *ent = &s_tiles[s_tile_n++];
        ent->tile     = tile;
        ent->core_def = core_def;
        ent->dyn_def  = dyn_def;
        int p = 0;
        ent->search_key[0] = 0;
        if (label_txt) mob_str_cat(ent->search_key, (int)sizeof(ent->search_key), &p, label_txt);
        if (extra_key && extra_key[0]) {
            mob_str_cat(ent->search_key, (int)sizeof(ent->search_key), &p, " ");
            mob_str_cat(ent->search_key, (int)sizeof(ent->search_key), &p, extra_key);
        }
    }
}

/* ---------------------------------------------------------------- */
/* Ana Yerlesim Kurulumu (Portrait & Landscape Responsive)          */
/* ---------------------------------------------------------------- */

static void mobile_shell_build_dims(lv_obj_t *scr, int sw, int sh) {
    if (!scr) scr = lv_screen_active();
    if (!scr) return;

    char saved_query[36];
    saved_query[0] = 0;
    if (s_search_ta && lv_obj_is_valid(s_search_ta)) {
        const char *qt = lv_textarea_get_text(s_search_ta);
        if (qt && qt[0]) mob_str_copy(saved_query, (int)sizeof(saved_query), qt);
    }

    mob_destroy_layers();

    if (sw <= 0 || sh <= 0) {
        mob_screen_dims(scr, &sw, &sh);
    }
    s_cur_w = sw;
    s_cur_h = sh;

    int is_land   = (sw > sh) ? 1 : 0;
    int safe_top  = mobile_shell_safe_top();
    int safe_bot  = mobile_shell_safe_bottom();
    mob_theme_t th = mob_get_theme();

    int bar_h   = mob_clamp(ms_dp(is_land ? 28 : 30), 28, 128);
    int nav_h   = mob_clamp(ms_dp(26), 24, 96);
    int side_pd = ms_dp(16);
    int content_w = sw - 2 * side_pd;
    if (content_w < 220) {
        side_pd = 8;
        content_w = sw - 16;
    }

    s_top_inset = safe_top + bar_h;
    s_bot_inset = nav_h + safe_bot;

    lv_font_t *f_stat = adl_font_get(mob_clamp(ms_dp(13), 14, 52));
    lv_font_t *f_hero = adl_font_get(mob_clamp(ms_dp(29), 28, 120));
    lv_font_t *f_sm   = adl_font_get(mob_clamp(ms_dp(13), 13, 48));
    lv_font_t *f_xs   = adl_font_get(mob_clamp(ms_dp(11), 13, 44));
    lv_font_t *f_hdr  = adl_font_get(mob_clamp(ms_dp(15), 15, 58));
    if (!f_stat) f_stat = adl_font();
    if (!f_hero) f_hero = adl_font();
    if (!f_sm)   f_sm   = adl_font();
    if (!f_xs)   f_xs   = f_sm;
    if (!f_hdr)  f_hdr  = adl_font();

    /* Kok katman: ana ekran icerigi; acik pencerelerin altinda kalir */
    s_root = lv_obj_create(scr);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, sw, sh);
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_set_scrollable(s_root, false);
    lv_obj_set_clickable(s_root, false);
    lv_obj_add_event_cb(s_root, mob_root_del_cb, LV_EVENT_DELETE, 0);

    if (g_wallpaper && lv_obj_get_parent(g_wallpaper) == scr) {
        int wi = (int)lv_obj_get_index(g_wallpaper);
        lv_obj_move_to_index(s_root, wi + 1);
    } else {
        lv_obj_move_to_index(s_root, 0);
    }

    /* ---------------------------------------------------------------- */
    /* 1) Ust Durum Cubugu (Saat + #38BDF8 Nokta | Wi-Fi + Pil; SIM yok)*/
    /* ---------------------------------------------------------------- */
    lv_obj_t *top_layer = lv_layer_top();
    if (!top_layer) top_layer = scr;
    int total_top_h = safe_top + bar_h;

    s_status_bar = lv_obj_create(top_layer);
    lv_obj_remove_style_all(s_status_bar);
    lv_obj_set_size(s_status_bar, sw, total_top_h);
    lv_obj_set_pos(s_status_bar, 0, 0);
    lv_obj_set_style_pad_top(s_status_bar, safe_top, 0);
    lv_obj_set_style_bg_opa(s_status_bar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_status_bar, 0, 0);
    lv_obj_set_scrollable(s_status_bar, false);
    lv_obj_set_clickable(s_status_bar, true);
    lv_obj_set_press_lock(s_status_bar, true);
    lv_obj_add_event_cb(s_status_bar, mob_status_gesture_cb, LV_EVENT_PRESSED, 0);
    lv_obj_add_event_cb(s_status_bar, mob_status_gesture_cb, LV_EVENT_PRESSING, 0);
    lv_obj_add_event_cb(s_status_bar, mob_status_gesture_cb, LV_EVENT_RELEASED, 0);
    lv_obj_add_event_cb(s_status_bar, mob_status_gesture_cb, LV_EVENT_PRESS_LOST, 0);
    lv_obj_add_event_cb(s_status_bar, mob_status_del_cb, LV_EVENT_DELETE, 0);

    lv_obj_t *left_box = lv_obj_create(s_status_bar);
    lv_obj_remove_style_all(left_box);
    lv_obj_set_scrollable(left_box, false);
    lv_obj_set_clickable(left_box, false);
    lv_obj_set_size(left_box, LV_SIZE_CONTENT, bar_h);
    lv_obj_set_flex_flow(left_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(left_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(left_box, ms_dp(7), 0);
    lv_obj_align(left_box, LV_ALIGN_LEFT_MID, side_pd, 0);

    s_clk_lbl = lv_label_create(left_box);
    lv_label_set_text(s_clk_lbl, "--:--");
    lv_obj_set_style_text_color(s_clk_lbl, lv_color_hex(th.txt_col), 0);
    lv_obj_set_style_text_font(s_clk_lbl, f_stat, 0);

    {
        int dot_sz = mob_clamp(ms_dp(7), 6, 28);
        lv_obj_t *pdot = lv_obj_create(left_box);
        lv_obj_remove_style_all(pdot);
        lv_obj_set_scrollable(pdot, false);
        lv_obj_set_clickable(pdot, false);
        lv_obj_set_size(pdot, dot_sz, dot_sz);
        lv_obj_set_style_radius(pdot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(pdot, lv_color_hex(0x38BDF8u), 0);
        lv_obj_set_style_bg_opa(pdot, LV_OPA_COVER, 0);
        lv_obj_set_style_shadow_width(pdot, ms_dp(8), 0);
        lv_obj_set_style_shadow_color(pdot, lv_color_hex(0x38BDF8u), 0);
        lv_obj_set_style_shadow_opa(pdot, 210, 0);
    }

    lv_obj_t *right_box = lv_obj_create(s_status_bar);
    lv_obj_remove_style_all(right_box);
    lv_obj_set_scrollable(right_box, false);
    lv_obj_set_clickable(right_box, false);
    lv_obj_set_size(right_box, LV_SIZE_CONTENT, bar_h);
    lv_obj_set_flex_flow(right_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right_box, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(right_box, ms_dp(8), 0);
    lv_obj_align(right_box, LV_ALIGN_RIGHT_MID, -side_pd, 0);

    int ico_sz = mob_clamp(ms_dp(16), 14, 62);
    {
        lv_obj_t *wic = make_icon(right_box, th.light_ui ? SVG_TB_WIFI_D : SVG_DK_WIFI, ico_sz);
        if (wic) lv_obj_set_clickable(wic, false);
    }

    s_bat_lbl = lv_label_create(right_box);
    lv_label_set_text(s_bat_lbl, "100%");
    lv_obj_set_style_text_color(s_bat_lbl, lv_color_hex(th.txt_col), 0);
    lv_obj_set_style_text_font(s_bat_lbl, f_stat, 0);

    {
        lv_obj_t *bic = make_icon(right_box, th.light_ui ? SVG_TB_BATTERY_D : SVG_TB_BATTERY, ico_sz + ms_dp(2));
        if (bic) lv_obj_set_clickable(bic, false);
    }

    /* ---------------------------------------------------------------- */
    /* 2) One UI 9 Hafif Buzlu Cam Hero Saat & Kompakt Saglik Hapi      */
    /* ---------------------------------------------------------------- */
    int hero_y = s_top_inset + ms_dp(is_land ? 4 : 8);
    int hero_h = is_land ? ms_dp(74) : ms_dp(90);
    int srch_h = mob_clamp(ms_dp(44), 38, 164);
    int srch_w = is_land ? ((content_w * 38) / 100) : content_w;
    int hero_w = is_land ? (content_w - srch_w - ms_dp(12)) : content_w;

    s_hero_card = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_hero_card);
    lv_obj_set_style_radius(s_hero_card, ms_dp(28), 0);
    lv_obj_set_style_bg_color(s_hero_card, lv_color_hex(th.light_ui ? ADL_SURFACE : 0x1A253Bu), 0);
    lv_obj_set_style_bg_opa(s_hero_card, adl_contrast() ? 255 : (th.light_ui ? 205 : 88), 0);
    lv_obj_set_style_border_width(s_hero_card, 1, 0);
    lv_obj_set_style_border_color(s_hero_card, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(s_hero_card, adl_contrast() ? 180 : (th.light_ui ? 90 : 28), 0);
    lv_obj_set_style_shadow_width(s_hero_card, ms_dp(20), 0);
    lv_obj_set_style_shadow_color(s_hero_card, lv_color_hex(0x000000u), 0);
    lv_obj_set_style_shadow_opa(s_hero_card, th.light_ui ? 24 : 46, 0);
    lv_obj_set_style_shadow_ofs_y(s_hero_card, ms_dp(5), 0);
    lv_obj_set_scrollable(s_hero_card, false);
    lv_obj_set_size(s_hero_card, hero_w, hero_h);
    lv_obj_set_pos(s_hero_card, side_pd, hero_y);
    lv_obj_set_style_pad_hor(s_hero_card, ms_dp(18), 0);
    lv_obj_set_style_pad_ver(s_hero_card, ms_dp(10), 0);
    lv_obj_set_flex_flow(s_hero_card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_hero_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_hero_card, ms_dp(10), 0);
    lv_obj_set_clickable(s_hero_card, false);
    mob_add_specular_edge(s_hero_card, &th, hero_w, ms_dp(24));

    /* Sol: Buyuk net saat + tarih */
    lv_obj_t *hero_left = lv_obj_create(s_hero_card);
    lv_obj_remove_style_all(hero_left);
    lv_obj_set_size(hero_left, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(hero_left, 1);
    lv_obj_set_flex_flow(hero_left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(hero_left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(hero_left, ms_dp(2), 0);
    lv_obj_set_scrollable(hero_left, false);
    lv_obj_set_clickable(hero_left, false);

    s_hero_clk_lbl = lv_label_create(hero_left);
    lv_label_set_text(s_hero_clk_lbl, "--:--");
    lv_obj_set_style_text_color(s_hero_clk_lbl, lv_color_hex(th.light_ui ? th.txt_col : 0xFFFFFFu), 0);
    lv_obj_set_style_text_font(s_hero_clk_lbl, is_land ? f_hdr : f_hero, 0);

    s_hero_date_lbl = lv_label_create(hero_left);
    lv_label_set_text(s_hero_date_lbl, "Arctian OS Mobile");
    lv_obj_set_style_text_color(s_hero_date_lbl, lv_color_hex(th.light_ui ? th.muted_col : 0xE2E8F0u), 0);
    lv_obj_set_style_text_font(s_hero_date_lbl, f_sm, 0);
    lv_label_set_long_mode(s_hero_date_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(s_hero_date_lbl, LV_PCT(100));

    /* Sag: Kompakt One UI 9 Sistem Saglik Hapi */
    lv_obj_t *health = lv_obj_create(s_hero_card);
    lv_obj_remove_style_all(health);
    lv_obj_set_size(health, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(health, ms_dp(20), 0);
    lv_obj_set_style_bg_color(health, lv_color_hex(th.light_ui ? ADL_BG : 0x0F172Au), 0);
    lv_obj_set_style_bg_opa(health, adl_contrast() ? 255 : (th.light_ui ? 175 : 78), 0);
    lv_obj_set_style_border_width(health, 1, 0);
    lv_obj_set_style_border_color(health, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(health, adl_contrast() ? 160 : (th.light_ui ? 64 : 24), 0);
    lv_obj_set_style_pad_hor(health, ms_dp(12), 0);
    lv_obj_set_style_pad_ver(health, ms_dp(8), 0);
    lv_obj_set_flex_flow(health, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(health, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_row(health, ms_dp(3), 0);
    lv_obj_set_scrollable(health, false);
    lv_obj_set_clickable(health, true);
    lv_obj_add_event_cb(health, mob_status_qs_cb, LV_EVENT_CLICKED, 0);

    {
        lv_obj_t *top_r = lv_obj_create(health);
        lv_obj_remove_style_all(top_r);
        lv_obj_set_size(top_r, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(top_r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(top_r, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(top_r, ms_dp(5), 0);
        lv_obj_set_scrollable(top_r, false);
        lv_obj_set_clickable(top_r, false);

        lv_obj_t *gdot = lv_obj_create(top_r);
        lv_obj_remove_style_all(gdot);
        lv_obj_set_size(gdot, ms_dp(7), ms_dp(7));
        lv_obj_set_style_radius(gdot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(gdot, lv_color_hex(0x10B981u), 0);
        lv_obj_set_style_bg_opa(gdot, LV_OPA_COVER, 0);
        lv_obj_set_scrollable(gdot, false);
        lv_obj_set_clickable(gdot, false);

        lv_obj_t *hlbl = lv_label_create(top_r);
        lv_label_set_text(hlbl, "Arctian Mobile");
        lv_obj_set_style_text_color(hlbl, lv_color_hex(th.light_ui ? th.txt_col : 0xF8FAFCu), 0);
        lv_obj_set_style_text_font(hlbl, f_xs, 0);

        lv_obj_t *sep_lbl = lv_label_create(top_r);
        lv_label_set_text(sep_lbl, "•");
        lv_obj_set_style_text_color(sep_lbl, lv_color_hex(th.light_ui ? th.muted_col : 0x94A3B8u), 0);
        lv_obj_set_style_text_font(sep_lbl, f_xs, 0);

        lv_obj_t *olbl = lv_label_create(top_r);
        lv_label_set_text(olbl, "Optimum");
        lv_obj_set_style_text_color(olbl, lv_color_hex(0x34D399u), 0);
        lv_obj_set_style_text_font(olbl, f_xs, 0);

        s_hero_stat_lbl = lv_label_create(health);
        lv_label_set_text(s_hero_stat_lbl, "RAM %18  •  0dk");
        lv_obj_set_style_text_color(s_hero_stat_lbl, lv_color_hex(th.light_ui ? th.muted_col : 0xCBD5E1u), 0);
        lv_obj_set_style_text_font(s_hero_stat_lbl, f_xs, 0);
    }

    /* ---------------------------------------------------------------- */
    /* 3) Yuzen Cam Arama Hapi ("Uygulama veya .WLF ara...")            */
    /*    Portrait: alt hareket cubugunun ustunde; Landscape: sag ustte */
    /* ---------------------------------------------------------------- */
    int srch_x = is_land ? (side_pd + hero_w + ms_dp(12)) : side_pd;
    int srch_y = is_land ? (hero_y + (hero_h - srch_h) / 2)
                         : (sh - s_bot_inset - srch_h - ms_dp(10));
    s_search_base_y = is_land ? 0 : srch_y;

    s_search_pill = lv_obj_create(s_root);
    mob_apply_glass(s_search_pill, &th,
                    th.light_ui ? ADL_SURFACE : 0x162034u,
                    adl_contrast() ? 255 : (th.light_ui ? 205 : 96),
                    LV_RADIUS_CIRCLE);
    lv_obj_set_size(s_search_pill, srch_w, srch_h);
    lv_obj_set_pos(s_search_pill, srch_x, srch_y);
    lv_obj_set_clickable(s_search_pill, true);
    lv_obj_add_event_cb(s_search_pill, mob_search_pill_click_cb, LV_EVENT_CLICKED, 0);

    {
        lv_obj_t *sic = make_icon(s_search_pill, th.light_ui ? SVG_SEARCH_D : SVG_DK_SEARCH, ms_dp(16));
        if (sic) {
            lv_obj_set_clickable(sic, false);
            lv_obj_align(sic, LV_ALIGN_LEFT_MID, ms_dp(14), 0);
        }
    }

    s_search_ta = lv_textarea_create(s_search_pill);
    lv_obj_remove_style_all(s_search_ta);
    lv_textarea_set_one_line(s_search_ta, true);
    lv_textarea_set_max_length(s_search_ta, 32);
    lv_textarea_set_placeholder_text(s_search_ta, "Uygulama veya .WLF ara...");
    lv_obj_set_style_bg_opa(s_search_ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_search_ta, 0, 0);
    lv_obj_set_style_text_color(s_search_ta, lv_color_hex(th.txt_col), 0);
    lv_obj_set_style_text_color(s_search_ta, lv_color_hex(th.muted_col), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_font(s_search_ta, f_sm, 0);
    lv_obj_set_style_pad_all(s_search_ta, 0, 0);
    lv_obj_set_height(s_search_ta, LV_SIZE_CONTENT);
    lv_obj_set_width(s_search_ta, srch_w - ms_dp(66));
    lv_obj_align(s_search_ta, LV_ALIGN_LEFT_MID, ms_dp(38), 0);
    lv_obj_add_event_cb(s_search_ta, mob_search_changed_cb, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(s_search_ta, mob_search_ready_cb, LV_EVENT_READY, 0);

    s_search_clr = lv_obj_create(s_search_pill);
    lv_obj_remove_style_all(s_search_clr);
    lv_obj_set_size(s_search_clr, ms_dp(24), ms_dp(24));
    lv_obj_set_style_radius(s_search_clr, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_search_clr, lv_color_hex(th.txt_col), 0);
    lv_obj_set_style_bg_opa(s_search_clr, 28, 0);
    lv_obj_align(s_search_clr, LV_ALIGN_RIGHT_MID, -ms_dp(10), 0);
    lv_obj_set_scrollable(s_search_clr, false);
    lv_obj_set_clickable(s_search_clr, true);
    lv_obj_set_hidden(s_search_clr, true);
    lv_obj_add_event_cb(s_search_clr, mob_search_clear_cb, LV_EVENT_CLICKED, 0);
    {
        lv_obj_t *xl = lv_label_create(s_search_clr);
        lv_label_set_text(xl, "x");
        lv_obj_set_style_text_color(xl, lv_color_hex(th.txt_col), 0);
        lv_obj_set_style_text_font(xl, f_sm, 0);
        lv_obj_center(xl);
    }

    /* ---------------------------------------------------------------- */
    /* 4) 4-Sutun (Portrait) / 6-Sutun (Landscape) Squircle Izgarasi    */
    /* ---------------------------------------------------------------- */
    int grid_y = hero_y + hero_h + ms_dp(is_land ? 10 : 18);
    int grid_bot = is_land ? (sh - s_bot_inset - ms_dp(8)) : (srch_y - ms_dp(12));
    int grid_h = grid_bot - grid_y;
    if (grid_h < ms_dp(120)) grid_h = ms_dp(120);

    const int cols = is_land ? 6 : 4;
    int col_gap    = ms_dp(is_land ? 10 : 12);
    int row_gap    = ms_dp(is_land ? 10 : 14);
    int tile_w     = (content_w - (cols - 1) * col_gap) / cols;
    int box_sz     = ms_dp(54);
    if (box_sz > tile_w - ms_dp(4)) box_sz = tile_w - ms_dp(4);
    int squircle_r = ms_dp(17);
    int app_ico_sz = mob_clamp((box_sz * 88) / 100, 26, 156);
    int lbl_px     = mob_clamp(ms_dp(11), 13, 44);
    lv_font_t *f_tile = adl_font_get(lbl_px);
    if (!f_tile) f_tile = f_sm;
    int tile_h     = box_sz + (lbl_px * 2) + ms_dp(22);

    s_grid = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_grid);
    lv_obj_set_size(s_grid, content_w, grid_h);
    lv_obj_set_pos(s_grid, side_pd, grid_y);
    lv_obj_set_flex_flow(s_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(s_grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(s_grid, col_gap, 0);
    lv_obj_set_style_pad_row(s_grid, row_gap, 0);
    lv_obj_set_scroll_dir(s_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_grid, LV_SCROLLBAR_MODE_AUTO);

    s_tile_n = 0;

    for (int i = 0; i < MOB_APP_COUNT; i++) {
        const mob_app_def_t *def = &k_mob_apps[i];
        int idx = app_idx_by_name(def->id);
        const arctian_app_t *app = (idx >= 0) ? app_get(idx) : 0;

        const char *extra = def->wlf_path ? def->wlf_path : def->id;
        if (mob_str_eq_ci(def->id, "arctian_notlar")) {
            extra = "roca notlar /apps/arctian_notlar-aarch64.wlf";
        } else if (mob_str_eq_ci(def->id, "browser")) {
            extra = "webkit browser tarayici arctian tarayicisi internet web";
        }
        mob_build_app_tile(s_grid, &th, tile_w, tile_h, box_sz, squircle_r,
                           app_ico_sz, f_tile, def->label_tr, app,
                           def->fallback_svg, def->col_top, def->col_bot, def->prefer_svg,
                           mob_app_launch_cb, (void *)def,
                           def, 0, extra);
    }

    /* /apps altindaki diger .wlf paketlerini otomatik kesfet (SIM/Kamera haric) */
    s_dyn_wlf_n = 0;
    if (g_asi && g_asi->fs && g_asi->fs->count_dir && g_asi->fs->list_dir) {
        static const char *const k_apps_dirs[2] = { "/apps", "C:/apps" };
        for (int ad = 0; ad < 2 && s_dyn_wlf_n < MOB_MAX_DYN_TILES; ad++) {
            const char *apps_dir = k_apps_dirs[ad];
            int n = g_asi->fs->count_dir(apps_dir);
            if (n <= 0) continue;
            for (int i = 0; i < n && s_dyn_wlf_n < MOB_MAX_DYN_TILES; i++) {
                char child[64];
                int isdir = 0;
                if (g_asi->fs->list_dir(apps_dir, i, child, (int)sizeof(child), &isdir) != 0) continue;
                if (isdir || !wlf_is_package_name(child) || mob_is_core_wlf(child)) continue;

                mob_dyn_wlf_t *item = &s_dyn_wlf[s_dyn_wlf_n];
                int pl = 0;
                item->path[0] = 0;
                mob_str_cat(item->path, (int)sizeof(item->path), &pl, "/apps/");
                mob_str_cat(item->path, (int)sizeof(item->path), &pl, child);

                int dup = 0;
                for (int j = 0; j < s_dyn_wlf_n; j++) {
                    if (mob_str_eq_ci(s_dyn_wlf[j].path, item->path)) { dup = 1; break; }
                }
                if (dup) continue;

                mob_str_copy(item->label, (int)sizeof(item->label), child);
                int ll = 0;
                while (item->label[ll]) ll++;
                if (ll > 4) item->label[ll - 4] = 0;
                if (item->label[0] >= 'a' && item->label[0] <= 'z') {
                    item->label[0] = (char)(item->label[0] - 32);
                }

                const arctian_app_t *dapp = 0;
                for (int ai = arctian_app_count; ai < app_total(); ai++) {
                    const arctian_app_t *cand = app_get(ai);
                    if (cand && (mob_str_eq_ci(cand->name, item->label) ||
                                 mob_str_eq_ci(cand->title, item->label))) {
                        dapp = cand;
                        break;
                    }
                }
                if (dapp && (dapp->flags & ARCTIAN_APP_NO_DESKTOP)) continue;
                if (dapp && (mob_is_blocked_name(dapp->name) || mob_is_blocked_name(dapp->title))) continue;
                if (dapp && dapp->title[0]) {
                    mob_str_copy(item->label, (int)sizeof(item->label), dapp->title);
                }
                s_dyn_wlf_n++;

                uint32_t d_top = 0x38BDF8u, d_bot = 0x0284C7u;
                const char *d_svg = SVG_MOB_WLF;
                int d_pref_svg = 0;
                mob_dyn_style(item->path, item->label, &d_top, &d_bot, &d_svg, &d_pref_svg);

                mob_build_app_tile(s_grid, &th, tile_w, tile_h, box_sz, squircle_r,
                                   app_ico_sz, f_tile, item->label, dapp,
                                   d_svg, d_top, d_bot, d_pref_svg,
                                   mob_dyn_wlf_launch_cb, (void *)item,
                                   0, item, item->path);
            }
        }
    }

    s_empty_lbl = lv_label_create(s_grid);
    lv_label_set_text(s_empty_lbl, "Eşleşen uygulama yok");
    lv_obj_set_width(s_empty_lbl, content_w);
    lv_obj_set_style_text_align(s_empty_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_empty_lbl, lv_color_hex(th.muted_col), 0);
    lv_obj_set_style_text_font(s_empty_lbl, f_sm, 0);
    lv_obj_set_hidden(s_empty_lbl, true);

    /* ---------------------------------------------------------------- */
    /* 5) Modern Alt Hareket Gezinme Cubugu (Dock YOK; salt Gesture Pill)*/
    /* ---------------------------------------------------------------- */
    s_nav_pill_area = lv_obj_create(top_layer);
    lv_obj_remove_style_all(s_nav_pill_area);
    lv_obj_set_size(s_nav_pill_area, sw, s_bot_inset);
    lv_obj_set_pos(s_nav_pill_area, 0, sh - s_bot_inset);
    lv_obj_set_style_bg_opa(s_nav_pill_area, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollable(s_nav_pill_area, false);
    lv_obj_set_clickable(s_nav_pill_area, true);
    lv_obj_set_press_lock(s_nav_pill_area, true);
    lv_obj_add_event_cb(s_nav_pill_area, mob_gesture_nav_cb, LV_EVENT_ALL, 0);
    lv_obj_add_event_cb(s_nav_pill_area, mob_obj_null_del_cb, LV_EVENT_DELETE, &s_nav_pill_area);

    {
        int pill_w = mob_clamp(ms_dp(120), 92, 480);
        int pill_h = mob_clamp(ms_dp(4), 4, 16);
        int pill_bot_gap = safe_bot + mob_clamp(ms_dp(7), 4, 24);
        int pill_x = (sw - pill_w) / 2;
        int pill_y = sh - pill_bot_gap - pill_h;
        s_pill_base_x   = pill_x;
        s_pill_base_y   = pill_y;
        s_pill_base_w   = pill_w;
        s_pill_base_h   = pill_h;
        s_pill_base_col = th.pill_col;

        lv_obj_t *pill = lv_obj_create(top_layer);
        lv_obj_remove_style_all(pill);
        lv_obj_set_ignore_layout(pill, true);
        lv_obj_set_size(pill, pill_w, pill_h);
        lv_obj_set_pos(pill, pill_x, pill_y);
        lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(pill, lv_color_hex(th.pill_col), 0);
        lv_obj_set_style_bg_opa(pill, 200, 0);
        lv_obj_set_style_shadow_width(pill, ms_dp(8), 0);
        lv_obj_set_style_shadow_color(pill, lv_color_hex(0x000000u), 0);
        lv_obj_set_style_shadow_opa(pill, 60, 0);
        lv_obj_set_scrollable(pill, false);
        lv_obj_set_clickable(pill, false);
        s_nav_pill_vis = pill;
        lv_obj_add_event_cb(pill, mob_obj_null_del_cb, LV_EVENT_DELETE, &s_nav_pill_vis);
    }

    mob_dag_init(top_layer, sw, sh);
    mob_suppress_desktop_chrome();
    s_theme_sig_light    = adl_light() ? 1 : 0;
    s_theme_sig_contrast = adl_contrast() ? 1 : 0;
    s_theme_sig_accent   = g_accent_idx;

    if (saved_query[0] && s_search_ta && lv_obj_is_valid(s_search_ta)) {
        lv_textarea_set_text(s_search_ta, saved_query);
        mob_filter_apps(saved_query);
    }

    s_last_min      = -1;
    s_last_day_key  = -1;
    s_last_bat      = -999;
    s_last_chg      = -1;
    s_last_ram_pct  = -1;
    s_last_stat_sec = 0;

    mob_update_clock();
    mob_update_battery();
    uint64_t now_ms = (g_asi && g_asi->time && g_asi->time->ticks_ms)
                      ? g_asi->time->ticks_ms() : 0;
    mob_update_health(now_ms);
    mob_adapt_windows();
    mob_sync_cursor(1);
}

void mobile_shell_init_overlay(lv_obj_t *scr) {
    if (!scr) scr = lv_screen_active();
    if (!scr) return;
    int sw = 0, sh = 0;
    mob_screen_dims(scr, &sw, &sh);
    mobile_shell_build_dims(scr, sw, sh);
}

void mobile_shell_on_resize(lv_obj_t *scr, int w, int h) {
    if (!scr) scr = lv_screen_active();
    if (!scr) return;
    if (w <= 0 || h <= 0) {
        mob_screen_dims(scr, &w, &h);
    }
    mobile_shell_build_dims(scr, w, h);
}
