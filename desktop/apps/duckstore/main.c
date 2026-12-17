/* ==================================================================
 * DuckStore - Arctian uygulama magazasi
 *
 *   - Microsoft Store benzeri arayuz (sol navigasyon + icerik)
 *   - Sunucudan feed ceker, uygulama detaylarini gosterir, arar
 *   - Tek tikla kurar (.wlf paketi -> AFS), acar, kaldirir
 *   - Hesap yok, oturum yok.
 *
 * Ag protokolu (DSF - line tabanli feed):
 *     #duckstore-feed 1
 *     @app
 *     id=hesapmakinesi
 *     title=Hesap%20Makinesi
 *     category=Araclar
 *     version=1.0
 *     publisher=Arctian
 *     size=24576
 *     desc=...
 *     package=/packages/hesapmakinesi.wlf
 *     icon=<percent-encoded SVG>
 *
 * Taban adres sabittir (DS_DEFAULT_URL).
 * ================================================================== */
#include "app.h"
#include "dsk.h"
#include "wlf.h"
#include "adl_wolf.h"
#include "mobile_shell.h"
#include "svg.h"
#include <stdint.h>
#if defined(__ANDROID__) || defined(__linux__)
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/* ---------------- Platform algilama (Mobile / ARM Desktop / PC x86_64) ---------------- */
#if defined(ARCTIAN_MOBILE_BUILD)
#define DS_PLAT_MOBILE      1
#define DS_PLAT_ARM_DESKTOP 0
#define DS_PLAT_PC_DESKTOP  0
#define DS_PLAT_ID          "mobile"
#define DS_PLAT_BADGE       "Arctian OS Mobile Mağazası"
#if defined(__aarch64__)
#define DS_ARCH_STR         "aarch64"
#elif defined(__arm__)
#define DS_ARCH_STR         "armv7"
#else
#define DS_ARCH_STR         ARCTIAN_ARCH_NAME
#endif
#elif defined(__aarch64__) || defined(__arm__)
#define DS_PLAT_MOBILE      0
#define DS_PLAT_ARM_DESKTOP 1
#define DS_PLAT_PC_DESKTOP  0
#define DS_PLAT_ID          "arm-desktop"
#define DS_PLAT_BADGE       "ARM64 Masaüstü Mağazası"
#if defined(__aarch64__)
#define DS_ARCH_STR         "aarch64"
#else
#define DS_ARCH_STR         "arm"
#endif
#else
#define DS_PLAT_MOBILE      0
#define DS_PLAT_ARM_DESKTOP 0
#define DS_PLAT_PC_DESKTOP  1
#define DS_PLAT_ID          "x86_64"
#define DS_PLAT_BADGE       "AMD64 PC Mağazası"
#define DS_ARCH_STR         "x86_64"
#endif

typedef struct { uint32_t hash; int size; uint32_t *buf; } ds_icon_cache_t;
static ds_icon_cache_t g_icon_cache[96];
static int g_icon_cache_n;
static uint32_t ds_icon_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (; s && *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h ? h : 1u;
}

#define DS_MAX_APPS   48
#define DS_MAX_WALLS  24
#define DS_URL_MAX    288
#define DS_ICON_MAX   1200
#define DS_DESC_MAX   220
#define DS_PKG_MAX    288
#define DS_IMG_MAX    288
#define DS_QUERY_MAX  64
#define DS_WP_MAX     (6u * 1024u * 1024u)   /* arka plan PNG ust siniri (~6 MB) */
#define DS_WP_SLACK   (8u * 1024u)           /* HTTP basliklari icin pay */
#define DS_CATALOG_URL \
    "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/catalog.txt"

/* ---------------- Durum ---------------- */
typedef struct {
    char id[32];
    char title[48];
    char category[32];
    char version[16];
    char publisher[32];
    char size[16];
    char desc[DS_DESC_MAX];
    char pkg[DS_PKG_MAX];
    char pkg_arm64[DS_PKG_MAX];
    char pkg_x64[DS_PKG_MAX];
    char pkg_mobile[DS_PKG_MAX];
    char arch[24];
    char platform[48];
    char icon[DS_ICON_MAX];
    char perm[64];
    int  is_system;
    uint8_t from_feed;
    uint8_t from_installed;
} ds_app_t;

typedef enum {
    PAGE_HOME = 0,
    PAGE_SEARCH,
    PAGE_CATS,
    PAGE_LIB,
    PAGE_UPDATES,
    PAGE_WALLS,
    PAGE_DETAIL
} ds_page_t;

typedef struct {
    char id[32];
    char title[48];
    char author[32];
    char size[16];
    char img[DS_IMG_MAX];
} ds_wall_t;

static asi_t *s_asi;

static ds_app_t g_apps[DS_MAX_APPS];
static int      g_app_count = 0;
static int      g_feed_ok = 0;
static int      g_offline_fallback = 0;
static int      g_is_dsf = 0;

static ds_wall_t g_walls[DS_MAX_WALLS];
static int       g_wall_count = 0;
static int       g_wall_ok = 0;

/* Yuklu (.wp) arka plan dosya adlari (sayfa cizimi icin) */
static char g_inst_wp[DS_MAX_WALLS][40];
static int  g_inst_wp_count = 0;

/* Buyuk indirmeler icin yeniden kullanilan tampon */
static uint8_t  *g_dl_buf = 0;
static uint32_t  g_dl_cap = 0;

static char     g_catalog_url[DS_URL_MAX];
static char     g_base_url[DS_URL_MAX];
static char     g_query[DS_QUERY_MAX];
static char     g_filter_cat[32];

static ds_page_t g_page = PAGE_HOME;
static int       g_detail_idx = -1;
static int       g_confirm_idx = -1;

static lv_obj_t *g_win;
static lv_obj_t *g_toolbar;
static lv_obj_t *g_body;
static lv_obj_t *g_nav;
static lv_obj_t *g_content;
static lv_obj_t *g_status;
static lv_obj_t *g_nav_btns[6];
static lv_obj_t *g_nav_rod[6];
static lv_obj_t *g_nav_lbl[6];
static lv_obj_t *g_search_ta;
static lv_obj_t *g_back_btn;
static lv_obj_t *g_fwd_btn;

/* Sayfa gecmisi (geri / ileri dugmeleri icin tek adim) */
typedef struct { ds_page_t page; int detail; } ds_hist_t;
static ds_hist_t g_back_st  = { PAGE_HOME, -1 };
static ds_hist_t g_fwd_st   = { PAGE_HOME, -1 };
static int       g_has_back = 0;
static int       g_has_fwd  = 0;

/* Arctian OS basliklari icin paylasilan font boyutlari (adl_wolf font onbellegi) */
static lv_font_t *s_font_big = 0;     /* 24 px — hero basligi */
static lv_font_t *s_font_small = 0;   /* 12 px — etiket / rozet */
static lv_font_t *s_font_sec = 0;     /* 16 px — bolum basligi */

/* Mobil tek sutun OLED koyu tema arayuz durumu ve widget'lari */
enum {
    DS_MOB_TAB_TODAY = 0,
    DS_MOB_TAB_GAMES,
    DS_MOB_TAB_APPS,
    DS_MOB_TAB_LIBRARY,
    DS_MOB_TAB_SEARCH
};

#define DS_MAX_LOCAL_PKGS 24
typedef struct {
    char     path[160];
    char     name[64];
    uint32_t size;
    uint8_t  is_wlf;
    uint8_t  from_posix;
} ds_local_pkg_t;

static ds_local_pkg_t g_local_pkgs[DS_MAX_LOCAL_PKGS];
static int            g_local_pkg_count = 0;

static int        s_mob_mode = 0;
static int        s_mob_tab = DS_MOB_TAB_TODAY;
static int        s_mob_search_open = 1;
static int        s_mob_lib_filter = 0; /* 0=Tumu, 1=Yuklu, 2=Yerel .WLF */
static int        s_mob_info_open = 0;
static char       s_mob_games_cat[32];
static char       s_mob_apps_cat[32];
static int        s_last_st_h = -1;
static int        s_last_nav_h = -1;
static int        s_last_win_w = 0;
static char       s_status_msg[160];
static uint32_t   s_status_col = 0;
static char       s_mob_installing_id[64];
static int        s_mob_install_pct = 0;

static lv_obj_t  *g_mob_header = 0;
static lv_obj_t  *g_mob_header_brand = 0;
static lv_obj_t  *g_mob_header_title = 0;
static lv_obj_t  *g_mob_search_bar = 0;
static lv_obj_t  *g_mob_search_clr = 0;
static lv_obj_t  *g_mob_pills = 0;
static lv_obj_t  *g_mob_status_bar = 0;
static lv_obj_t  *g_mob_prog_bar = 0;
static lv_obj_t  *g_mob_tabbar = 0;
static lv_obj_t  *g_mob_tab_btns[5];
static lv_obj_t  *g_mob_tab_icons[5];
static lv_obj_t  *g_mob_tab_lbls[5];
static lv_obj_t  *g_mob_lib_badge = 0;
static lv_obj_t  *g_mob_lib_badge_lbl = 0;
static lv_font_t *s_font_mob_big = 0;
static lv_font_t *s_font_mob_hero = 0;
static lv_font_t *s_font_mob_title = 0;
static lv_font_t *s_font_mob_desc = 0;
static lv_font_t *s_font_mob_small = 0;

/* Nav ikonlari (spec:24 viewBox,1.8 stroke,16 px, currentColor ≈ #C9CED8) */
static const char *DS_NAV_IC[6][2] = {
    /* pasif / aktif ayni; aktiflik zemin + sol cubuk + metin rengi ile */
    { "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#C9CED8\" stroke-width=\"1.8\"><path d=\"M3 11l9-7 9 7v9a1 1 0 0 1-1 1h-5v-6H9v6H4a1 1 0 0 1-1-1z\"/></svg>", 0 },
    { "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#C9CED8\" stroke-width=\"1.8\"><circle cx=\"11\" cy=\"11\" r=\"7\"/><path d=\"M20 20l-4-4\"/></svg>", 0 },
    { "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#C9CED8\" stroke-width=\"1.8\"><rect x=\"4\" y=\"4\" width=\"6\" height=\"6\" rx=\"1\"/><rect x=\"14\" y=\"4\" width=\"6\" height=\"6\" rx=\"1\"/><rect x=\"4\" y=\"14\" width=\"6\" height=\"6\" rx=\"1\"/><rect x=\"14\" y=\"14\" width=\"6\" height=\"6\" rx=\"1\"/></svg>", 0 },
    { "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#C9CED8\" stroke-width=\"1.8\"><path d=\"M4 4h16v12H4zM8 20h8M12 16v4\"/></svg>", 0 },
    { "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#C9CED8\" stroke-width=\"1.8\"><path d=\"M12 4v12m0 0l-5-5m5 5l5-5M4 20h16\"/></svg>", 0 },
    { "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#C9CED8\" stroke-width=\"1.8\"><rect x=\"3\" y=\"4\" width=\"18\" height=\"16\" rx=\"2\"/><circle cx=\"9\" cy=\"10\" r=\"2\"/><path d=\"M21 17l-5-5-9 9\"/></svg>", 0 }
};

/* ---------------- Kucuk string yardimcilari ---------------- */
static int dlen(const char *s) { int n = 0; if (s) while (s[n]) n++; return n; }

static void dcpy(char *d, int cap, const char *s) {
    int i = 0;
    if (cap <= 0) return;
    if (!s) { d[0] = 0; return; }
    for (; s[i] && i < cap - 1; i++) d[i] = s[i];
    d[i] = 0;
}

static void dcat(char *d, int cap, const char *s) {
    int i = dlen(d);
    int j = 0;
    for (; s[j] && i < cap - 1; i++, j++) d[i] = s[j];
    d[i] = 0;
}

static int deq(const char *a, const char *b) {
    int i = 0;
    for (; a[i] && b[i]; i++) if (a[i] != b[i]) return 0;
    return a[i] == b[i];
}

static int dlow(char c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int deq_ci(const char *a, const char *b) {
    int i = 0;
    for (; a[i] && b[i]; i++) if (dlow(a[i]) != dlow(b[i])) return 0;
    return a[i] == b[i];
}

static int dhas_ci(const char *hay, const char *needle) {
    if (!needle || !needle[0]) return 1;
    for (; *hay; hay++) {
        const char *h = hay, *n = needle;
        while (*h && *n && dlow(*h) == dlow(*n)) { h++; n++; }
        if (!*n) return 1;
    }
    return 0;
}

static int dstarts(const char *s, const char *p) {
    while (*p) { if (*s != *p) return 0; s++; p++; }
    return 1;
}

static int hex_nib2(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void pct_dec(char *dst, int cap, const char *src, int len) {
    int o = 0;
    for (int i = 0; i < len && o < cap - 1; i++) {
        char c = src[i];
        if (c == '%' && i + 2 < len) {
            int hi = hex_nib2(src[i + 1]), lo = hex_nib2(src[i + 2]);
            if (hi >= 0 && lo >= 0) { dst[o++] = (char)((hi << 4) | lo); i += 2; continue; }
        }
        dst[o++] = c;
    }
    dst[o] = 0;
}

static int key_is(const char *k, int klen, const char *want) {
    int i = 0;
    for (; want[i]; i++) {
        if (i >= klen) return 0;
        if (dlow(k[i]) != want[i]) return 0;
    }
    return i == klen;
}

static int ds_ends_ci(const char *s, const char *sfx) {
    int sl = dlen(s), xl = dlen(sfx);
    if (sl < xl) return 0;
    return deq_ci(s + (sl - xl), sfx);
}

static int ds_csv_has(const char *csv, const char *tok) {
    if (!csv || !csv[0] || !tok || !tok[0]) return 0;
    const char *p = csv;
    while (*p) {
        while (*p == ',' || *p == ';' || *p == '|' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != ',' && *p != ';' && *p != '|' && *p != ' ' && *p != '\t') p++;
        int tl = (int)(p - s);
        if (key_is(s, tl, tok)) return 1;
    }
    return 0;
}

static int ds_arch_ok(const char *arch) {
    if (!arch || !arch[0]) return 1;
    if (ds_csv_has(arch, "any") || ds_csv_has(arch, "all")) return 1;
#if DS_PLAT_MOBILE
    if (ds_csv_has(arch, "mobile") || ds_csv_has(arch, "armv7") ||
        ds_csv_has(arch, "armv7a") || ds_csv_has(arch, "arm") ||
        ds_csv_has(arch, "armeabi-v7a") || ds_csv_has(arch, "aarch64") ||
        ds_csv_has(arch, "arm64"))
        return 1;
    return 0;
#elif DS_PLAT_ARM_DESKTOP
    if (ds_csv_has(arch, "aarch64") || ds_csv_has(arch, "arm64") ||
        ds_csv_has(arch, "arm-desktop"))
        return 1;
#if defined(__arm__)
    if (ds_csv_has(arch, "arm") || ds_csv_has(arch, "armv7")) return 1;
#endif
    return 0;
#else
    if (ds_csv_has(arch, "x86_64") || ds_csv_has(arch, "amd64")) return 1;
    return 0;
#endif
}

static int ds_app_platform_ok(const ds_app_t *a) {
    if (!a) return 0;
    if (a->from_installed) return 1;

    if (a->platform[0]) {
        int plat_match = 0;
        if (ds_csv_has(a->platform, "all") || ds_csv_has(a->platform, "any")) {
            plat_match = 1;
        }
#if DS_PLAT_MOBILE
        else if (ds_csv_has(a->platform, "mobile")) {
            plat_match = 1;
        }
#elif DS_PLAT_ARM_DESKTOP
        else if (ds_csv_has(a->platform, "arm-desktop") ||
                 ds_csv_has(a->platform, "aarch64") ||
                 ds_csv_has(a->platform, "arm64") ||
                 ds_csv_has(a->platform, "rpi") ||
                 ds_csv_has(a->platform, "desktop")) {
            plat_match = 1;
        }
#else
        else if (ds_csv_has(a->platform, "x86_64") ||
                 ds_csv_has(a->platform, "amd64") ||
                 ds_csv_has(a->platform, "pc") ||
                 ds_csv_has(a->platform, "pc-desktop") ||
                 ds_csv_has(a->platform, "desktop")) {
            plat_match = 1;
        }
#endif
        if (!plat_match) return 0;
    }

    if (!ds_arch_ok(a->arch)) return 0;

    int has_mob_clue = dhas_ci(a->id, "mobile") ||
                       dhas_ci(a->pkg, "mobile") ||
                       a->pkg_mobile[0] != 0;

#if DS_PLAT_MOBILE
    if (ds_ends_ci(a->pkg, "-x86_64.wlf") || ds_ends_ci(a->pkg, "-amd64.wlf"))
        return 0;
    if (!a->platform[0]) {
        if (a->arch[0]) {
            if (ds_csv_has(a->arch, "mobile") || ds_csv_has(a->arch, "any") ||
                ds_csv_has(a->arch, "all") || ds_csv_has(a->arch, "armv7") ||
                ds_csv_has(a->arch, "armv7a") || ds_csv_has(a->arch, "armeabi-v7a"))
                return 1;
            /* Untagged aarch64/arm64 entry is assumed RPi desktop unless mobile-tagged. */
            return has_mob_clue ? 1 : 0;
        }
        return has_mob_clue ? 1 : 0;
    }
    return 1;
#elif DS_PLAT_ARM_DESKTOP
    if (has_mob_clue && !ds_csv_has(a->platform, "arm-desktop") &&
        !ds_csv_has(a->platform, "aarch64") && !ds_csv_has(a->platform, "desktop"))
        return 0;
    return 1;
#else
    if (has_mob_clue && !ds_csv_has(a->platform, "x86_64") &&
        !ds_csv_has(a->platform, "amd64") && !ds_csv_has(a->platform, "desktop"))
        return 0;
    if (!a->platform[0] && !a->arch[0]) {
        if (dhas_ci(a->id, "rpi")) return 0;
        if (!a->pkg_x64[0] &&
            (ds_ends_ci(a->pkg, "-aarch64.wlf") || ds_ends_ci(a->pkg, "-arm64.wlf")))
            return 0;
    }
    return 1;
#endif
}

static void ds_pick_pkg(const ds_app_t *a, char *out, int cap) {
    if (!a || !out || cap <= 0) return;
    out[0] = 0;
#if DS_PLAT_MOBILE
    if (a->pkg_mobile[0]) {
        dcpy(out, cap, a->pkg_mobile);
        return;
    }
    if (a->pkg[0]) {
        dcpy(out, cap, a->pkg);
        return;
    }
    if (a->pkg_arm64[0]) {
        dcpy(out, cap, a->pkg_arm64);
        return;
    }
    if (a->id[0]) {
        dcpy(out, cap, "/");
        dcat(out, cap, a->id);
        dcat(out, cap, "-mobile.wlf");
    }
#elif DS_PLAT_ARM_DESKTOP
    if (a->pkg_arm64[0]) {
        dcpy(out, cap, a->pkg_arm64);
        return;
    }
    if (a->pkg[0]) {
        if (ds_csv_has(a->arch, "any") ||
            ds_ends_ci(a->pkg, "-aarch64.wlf") ||
            ds_ends_ci(a->pkg, "-arm64.wlf")) {
            dcpy(out, cap, a->pkg);
            return;
        }
        if (ds_ends_ci(a->pkg, ".wlf")) {
            int n = dlen(a->pkg) - 4;
            if (n >= cap) n = cap - 1;
            for (int i = 0; i < n; i++) out[i] = a->pkg[i];
            out[n] = 0;
            dcat(out, cap, "-aarch64.wlf");
            return;
        }
        dcpy(out, cap, a->pkg);
        return;
    }
    if (a->id[0]) {
        dcpy(out, cap, "/");
        dcat(out, cap, a->id);
        dcat(out, cap, "-aarch64.wlf");
    }
#else
    if (a->pkg_x64[0]) {
        dcpy(out, cap, a->pkg_x64);
        return;
    }
    if (a->pkg[0]) {
        dcpy(out, cap, a->pkg);
        return;
    }
    if (a->id[0]) {
        dcpy(out, cap, "/");
        dcat(out, cap, a->id);
        dcat(out, cap, ".wlf");
    }
#endif
}

/* ---------------- Renk / ikon ---------------- */
static uint32_t ds_color_for(const char *id) {
    unsigned h = 2166136261u;
    for (; id && *id; id++) { h ^= (unsigned char)*id; h *= 16777619u; }
    static const uint32_t pal[8] = {
        0x3B82F6, 0x8B5CF6, 0xEC4899, 0xF59E0B,
        0x10B981, 0xEF4444, 0x06B6D4, 0x6366F1
    };
    return pal[h & 7];
}

static lv_obj_t *ds_svg_icon(lv_obj_t *parent, const char *svg, int size) {
    if (!svg || !svg[0] || !s_asi || !s_asi->mem) return 0;
    uint32_t h = ds_icon_hash(svg);
    for (int i = 0; i < g_icon_cache_n; i++) {
        if (g_icon_cache[i].hash == h && g_icon_cache[i].size == size) {
            lv_obj_t *cc = lv_canvas_create(parent);
            lv_obj_remove_style_all(cc);
            lv_canvas_set_buffer(cc, g_icon_cache[i].buf, size, size, LV_COLOR_FORMAT_ARGB8888);
            return cc;
        }
    }
    /* Eskiden onebek dolunca tampon ayrilip sahiplenilmiyordu; canvas
     * silindiginde buffer havada kaliyordu. Artik onebek doluyken hic
     * ayirmiyoruz, cagiran renkli kutuya duser. Ayrica render hatasinda
     * de tampon birakiliyor. */
    if (g_icon_cache_n >= 96) return 0;
    uint32_t *buf = (uint32_t *)s_asi->mem->alloc((size_t)size * size * 4u);
    if (!buf) return 0;
    if (svg_render(svg, size, size, buf) != 0) {
        s_asi->mem->free(buf);
        return 0;
    }
    g_icon_cache[g_icon_cache_n].hash = h;
    g_icon_cache[g_icon_cache_n].size = size;
    g_icon_cache[g_icon_cache_n].buf = buf;
    g_icon_cache_n++;
    lv_obj_t *c = lv_canvas_create(parent);
    lv_obj_remove_style_all(c);
    lv_canvas_set_buffer(c, buf, size, size, LV_COLOR_FORMAT_ARGB8888);
    return c;
}

static lv_obj_t *ds_tile(lv_obj_t *parent, const char *text, uint32_t color, int size, int radius) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, size, size);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    char one[3];
    one[0] = text && text[0] ? text[0] : '?';
    int n = 1;
    if (text && text[0] && text[1]) { one[1] = text[1]; n = 2; }
    one[n] = 0;
    lv_obj_t *l = lv_label_create(o);
    lv_label_set_text(l, one);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(l);
    return o;
}

/* Bir uygulama icin ikon (SVG varsa) veya renkli harf kutucugu uretir. */
static lv_obj_t *ds_app_icon(lv_obj_t *parent, const ds_app_t *a, int size) {
    lv_obj_t *ic = ds_svg_icon(parent, a->icon, size);
    if (ic) return ic;
    return ds_tile(parent, a->title[0] ? a->title : a->id, ds_color_for(a->id), size, size / 5);
}

/* ---------------- Arctian OS Mobile tema & yardimci widget'lar ---------------- */
static int ds_dark_glass(void) { return !adl_light() && !adl_contrast(); }
static uint32_t ds_col_card(void)     { return ADL_SURFACE_2; }
static uint32_t ds_col_card_brd(void) { return ADL_BORDER; }
static lv_opa_t ds_opa_card_brd(void) { return ds_dark_glass() ? 140 : 200; }
static uint32_t ds_col_nav_bg(void)   { return ds_dark_glass() ? ADL_BG : ADL_SURFACE; }
static uint32_t ds_col_nav_on(void)   { return ADL_SURFACE_2; }
static uint32_t ds_col_inp(void)      { return ADL_SURFACE; }

/* Mobil OLED koyu renk token'lari */
static uint32_t ds_mob_bg(void)        { return ds_dark_glass() ? 0x000000u : ADL_BG; }
static uint32_t ds_mob_elev1(void)     { return ds_dark_glass() ? 0x1C1C1Eu : ds_col_card(); }
static uint32_t ds_mob_elev2(void)     { return ds_dark_glass() ? 0x2C2C2Eu : ADL_SURFACE; }
static uint32_t ds_mob_elev3(void)     { return ds_dark_glass() ? 0x3A3A3Cu : ADL_SURFACE_2; }
static uint32_t ds_mob_bar_bg(void)    { return ds_dark_glass() ? 0x141416u : ADL_SURFACE; }
static uint32_t ds_mob_footer_bg(void) { return ds_dark_glass() ? 0x121216u : ADL_SURFACE; }
static uint32_t ds_mob_accent(void)    { return ds_dark_glass() ? 0x0A84FFu : ADL_ACCENT; }
static uint32_t ds_mob_txt(void)       { return ds_dark_glass() ? 0xFFFFFFu : ADL_TEXT; }
static uint32_t ds_mob_txt_sec(void)   { return ds_dark_glass() ? 0x8E8E93u : ADL_TEXT_DIM; }
static uint32_t ds_mob_txt_body(void)  { return ds_dark_glass() ? 0xD4D4D8u : ADL_TEXT; }
static uint32_t ds_mob_brd_col(void)   { return ds_dark_glass() ? 0xFFFFFFu : ds_col_card_brd(); }
static lv_opa_t ds_mob_brd_opa(void)   { return ds_dark_glass() ? 26 : ds_opa_card_brd(); }

static int ds_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int ds_is_mobile(void) {
    if (mobile_shell_is_active()) return 1;
    int w = g_win ? lv_obj_get_width(g_win) : 0;
    int h = g_win ? lv_obj_get_height(g_win) : 0;
    if ((w <= 0 || h <= 0) && s_asi && s_asi->gfx) {
        if (w <= 0 && s_asi->gfx->width)  w = s_asi->gfx->width();
        if (h <= 0 && s_asi->gfx->height) h = s_asi->gfx->height();
    }
    if (w > 0 && w <= 560) return 1;
    return (w > 0 && h > w && w < 820) ? 1 : 0;
}

static int ds_u(int dp) {
    if (s_mob_mode) return mobile_shell_is_active() ? ms_dp(dp) : dp;
    return dk_s(dp);
}

static int ds_mob_radius(int dp) {
    if (!s_mob_mode) return dk_s(dp);
    return mobile_shell_is_active() ? ds_clamp(ms_dp(dp), dp, dp * 2) : dp;
}

static void ds_refresh_fonts(void) {
    s_font_big   = adl_font_get(24);
    s_font_small = adl_font_get(12);
    s_font_sec   = adl_font_get(16);
    if (s_mob_mode && mobile_shell_is_active()) {
        s_font_mob_big   = adl_font_get(ds_clamp(ms_dp(24), 24, 72));
        s_font_mob_hero  = adl_font_get(ds_clamp(ms_dp(18), 18, 60));
        s_font_mob_title = adl_font_get(ds_clamp(ms_dp(13), 15, 52));
        s_font_mob_desc  = adl_font_get(ds_clamp(ms_dp(11), 13, 44));
        s_font_mob_small = adl_font_get(ds_clamp(ms_dp(9),  11, 36));
    } else if (s_mob_mode) {
        s_font_mob_big   = adl_font_get(28);
        s_font_mob_hero  = adl_font_get(20);
        s_font_mob_title = adl_font_get(15);
        s_font_mob_desc  = adl_font_get(13);
        s_font_mob_small = adl_font_get(11);
    } else {
        s_font_mob_big   = 0;
        s_font_mob_hero  = 0;
        s_font_mob_title = 0;
        s_font_mob_desc  = 0;
        s_font_mob_small = 0;
    }
}

static void ds_style_card(lv_obj_t *c, int radius_dp, int pad_dp) {
    lv_obj_set_style_radius(c, s_mob_mode ? ds_mob_radius(radius_dp) : dk_s(radius_dp), 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(s_mob_mode ? ds_mob_elev1() : ds_col_card()), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(s_mob_mode ? ds_mob_brd_col() : ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(c, s_mob_mode ? ds_mob_brd_opa() : ds_opa_card_brd(), 0);
    lv_obj_set_style_pad_all(c, ds_u(pad_dp), 0);
}

static void ds_size_fmt(char *out, int cap, const char *sz) {
    if (!out || cap <= 0) return;
    if (!sz || !sz[0]) { dcpy(out, cap, "?"); return; }
    int has_unit = 0;
    for (int i = 0; sz[i]; i++) {
        if (sz[i] == 'B' || sz[i] == 'b') { has_unit = 1; break; }
    }
    dcpy(out, cap, sz);
    if (!has_unit) dcat(out, cap, " KB");
}

static lv_obj_t *ds_badge_pill(lv_obj_t *parent, const char *txt,
                               uint32_t bg, uint32_t fg) {
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, LV_SIZE_CONTENT, dk_s(26));
    lv_obj_set_style_radius(p, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(p, ds_opa_card_brd(), 0);
    lv_obj_set_style_pad_hor(p, dk_s(9), 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    if (s_font_small) lv_obj_set_style_text_font(l, s_font_small, 0);
    return p;
}

static lv_obj_t *ds_button(lv_obj_t *parent, const char *txt, uint32_t bg,
                           uint32_t fg, int w, int h) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, dk_s(10), 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    lv_obj_center(l);
    return b;
}

/* Ikincil dugme: cam yuzey + 1 px kenarlik + pill */
static lv_obj_t *ds_button_ol(lv_obj_t *parent, const char *txt, int w, int h) {
    lv_obj_t *b = ds_button(parent, txt, ADL_SURFACE, ADL_TEXT, w, h);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(b, ds_opa_card_brd(), 0);
    return b;
}

/*16 px stroke ikon (spec:24 viewBox,1.8 stroke) */
static lv_obj_t *ds_icon(lv_obj_t *parent, const char *svg, int size) {
    lv_obj_t *ic = ds_svg_icon(parent, svg, size);
    if (ic) return ic;
    return ds_tile(parent, "?", ADL_SURFACE_2, size, 4);
}

static void ds_status(const char *msg, uint32_t col) {
    dcpy(s_status_msg, sizeof(s_status_msg), msg ? msg : "");
    s_status_col = col;
    if (!g_status) return;
    lv_label_set_text(g_status, s_status_msg);
    lv_obj_set_style_text_color(g_status, lv_color_hex(col), 0);
    if (g_mob_prog_bar) {
        if (s_mob_installing_id[0] && s_mob_install_pct > 0) {
            lv_bar_set_value(g_mob_prog_bar, s_mob_install_pct, LV_ANIM_OFF);
            lv_obj_set_hidden(g_mob_prog_bar, false);
        } else {
            lv_obj_set_hidden(g_mob_prog_bar, true);
        }
    }
    if (g_mob_status_bar) {
        int show = (s_status_msg[0] || s_mob_installing_id[0]) ? 1 : 0;
        lv_obj_set_hidden(g_mob_status_bar, !show);
    }
}

static void ds_render_now(void) {
    if (!s_asi || !s_asi->gfx) return;
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(lv_display_get_default());
    if (s_asi->gfx->present) s_asi->gfx->present();
}

/* ---------------- Ag ---------------- */
static const char *ds_http_get(const char *url, uint32_t *len_out) {
    if (!s_asi || !s_asi->net) return 0;
    if (s_asi->net->link_type && s_asi->net->link_type() == ASI_LINK_NONE) return 0;
    if (dstarts(url, "https://") && s_asi->net->https_get)
        return s_asi->net->https_get(url, len_out);
    return s_asi->net->http_get ? s_asi->net->http_get(url, len_out) : 0;
}

static void ds_make_url(char *out, int cap, const char *path) {
    if (!path || !path[0]) { out[0] = 0; return; }
    if (dstarts(path, "http://") || dstarts(path, "https://")) dcpy(out, cap, path);
    else {
        dcpy(out, cap, g_base_url);
        int bl = dlen(out);
        if (path[0] != '/' && bl > 0 && out[bl - 1] != '/') dcat(out, cap, "/");
        dcat(out, cap, path);
    }
}

static void ds_app_wlf_path(const char *id, char *out, int cap) {
    dcpy(out, cap, "C:/apps/");
    dcat(out, cap, id);
    dcat(out, cap, ".wlf");
}

/* C:/apps/<id>.wlf varligini ve WLF_FLAG_SYSTEM / AFS_MODE_PROTECTED
 * korumasini dogrudan dosya ve sicil uzerinden denetler. */
static void ds_pkg_state(const char *id, int *out_inst, int *out_sys) {
    int inst = (arctian_store && arctian_store->installed) ? arctian_store->installed(id) : 0;
    int sys  = (arctian_store && arctian_store->is_system) ? arctian_store->is_system(id) : 0;
    if (s_asi && s_asi->fs && s_asi->fs->stat && id && id[0]) {
        char path[96];
        ds_app_wlf_path(id, path, sizeof(path));
        asi_stat_t st;
        if (s_asi->fs->stat(path, &st) == 0 && !st.is_dir && st.size >= WLF_HEADER_SIZE) {
            inst = 1;
            if (st.mode & AFS_MODE_PROTECTED) sys = 1;
            if (!sys && s_asi->fs->read_path) {
                wlf_header_t hdr;
                if (s_asi->fs->read_path(path, &hdr, (uint32_t)sizeof(hdr)) >= (uint32_t)sizeof(hdr) &&
                    hdr.magic == WLF_MAGIC && (hdr.flags & WLF_FLAG_SYSTEM)) {
                    sys = 1;
                }
            }
        }
    }
    if (out_inst) *out_inst = inst;
    if (out_sys)  *out_sys  = sys;
}

static int ds_is_system(const char *id) {
    int sys = 0;
    ds_pkg_state(id, 0, &sys);
    return sys;
}

/* ---------------- Yapilandirma (C:/etc/store.cfg + wfstore.txt) ---------------- */
static int ds_cfg_read_file(const char *path, char *out, int cap) {
    if (!s_asi || !s_asi->fs || !s_asi->fs->read_path) return -1;
    char buf[320];
    uint32_t n = s_asi->fs->read_path(path, buf, sizeof(buf) - 1);
    if (n == 0) return -1;
    buf[n] = 0;
    uint32_t i = 0;
    while (i < n) {
        uint32_t s = i;
        while (i < n && buf[i] != '\n' && buf[i] != '\r') i++;
        uint32_t e = i;
        while (i < n && (buf[i] == '\n' || buf[i] == '\r')) i++;
        while (s < e && (buf[s] == ' ' || buf[s] == '\t')) s++;
        while (e > s && (buf[e - 1] == ' ' || buf[e - 1] == '\t')) e--;
        if (e <= s || buf[s] == '#') continue;
        buf[e] = 0;
        const char *v = buf + s;
        if (dstarts(v, "catalog=")) v += 8;
        else if (dstarts(v, "url=")) v += 4;
        while (*v == ' ' || *v == '\t') v++;
        if (v[0]) {
            dcpy(out, cap, v);
            return 0;
        }
    }
    return -1;
}

static void ds_cfg_load(void) {
    dcpy(g_catalog_url, sizeof(g_catalog_url), DS_CATALOG_URL);
    if (ds_cfg_read_file("C:/etc/store.cfg", g_catalog_url, sizeof(g_catalog_url)) != 0)
        ds_cfg_read_file("C:/etc/wfstore.txt", g_catalog_url, sizeof(g_catalog_url));

    /* g_base_url: goreli paket yollari icin kok URL */
    dcpy(g_base_url, sizeof(g_base_url), g_catalog_url);
    int last_sl = -1;
    for (int i = 0; g_base_url[i]; i++) {
        if (g_base_url[i] == '/' && i > 8) last_sl = i;
    }
    if (dhas_ci(g_base_url, ".txt") || dhas_ci(g_base_url, ".json") || dhas_ci(g_base_url, "/v1/")) {
        if (last_sl > 8) g_base_url[last_sl] = 0;
    } else {
        int n = dlen(g_base_url);
        while (n > 8 && g_base_url[n - 1] == '/') g_base_url[--n] = 0;
    }
}

/* ---------------- Yerlesik katalog (cevrimdisi + zengin meta) ---------------- */
typedef struct {
    const char *id;
    const char *title;
    const char *category;
    const char *version;
    const char *publisher;
    const char *size;
    const char *desc;
    const char *pkg;
    const char *perm;
    const char *icon;
    int         is_system;
    const char *arch;
    const char *pkg_arm64;
    const char *platform;
    const char *pkg_mobile;
} ds_builtin_t;

static const ds_builtin_t g_builtin_apps[] = {
    {
        "firefox_mobile", "Firefox Mobile", "İnternet", "161.0.1", "Mozilla / Arctian", "168 MB",
        "Dokunmatik ekran ve mobil görünüm için optimize edilmiş hızlı web tarayıcı.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/firefox-mobile-aarch64.wlf",
        "net,fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FF7139\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M3.6 9h16.8M3.6 15h16.8M12 3a13 13 0 0 1 0 18M12 3a13 13 0 0 0 0 18\"/></svg>",
        0, "mobile", 0, "mobile",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/firefox-mobile-aarch64.wlf"
    },
    {
        "notlar", "Arctian Notlar", "Uygulamalar", "1.2", "Arctian", "48 KB",
        "Hızlı mobil not defteri, yapılacaklar listesi ve çevrimdışı yerel senkronizasyon.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/notlar-mobile.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FBBF24\" stroke-width=\"1.8\"><path d=\"M14 3H6a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V9z\"/><path d=\"M14 3v6h6M8 13h8M8 17h5\"/></svg>",
        0, "mobile", 0, "mobile",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/notlar-mobile.wlf"
    },
    {
        "firefox", "Mozilla Firefox 161", "İnternet", "161.0.1", "Mozilla / Arctian", "169 MB",
        "Tam masaüstü Firefox (Wayland, Gecko, DevTools, Türkçe).",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/firefox.wlf",
        "net,fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FF7139\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M3.6 9h16.8M3.6 15h16.8M12 3a13 13 0 0 1 0 18M12 3a13 13 0 0 0 0 18\"/></svg>",
        0, "aarch64,x86_64",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/firefox-aarch64.wlf",
        "arm-desktop,x86_64", 0
    },
    {
        "rpi_diag", "Raspberry Pi Tanı", "Sistem", "1.0", "Arctian", "14 KB",
        "Raspberry Pi 4 donanım, sıcaklık, GPIO ve Genet/SDIO ağ tanılama aracı.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/rpi_diag-aarch64.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#22C55E\" stroke-width=\"1.8\"><rect x=\"4\" y=\"4\" width=\"16\" height=\"16\" rx=\"3\"/><path d=\"M9 9h6v6H9zM9 2v2M15 2v2M9 20v2M15 20v2M2 9h2M2 15h2M20 9h2M20 15h2\"/></svg>",
        0, "aarch64",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/rpi_diag-aarch64.wlf",
        "arm-desktop", 0
    },
    {
        "doom", "DOOM", "Oyunlar", "1.10", "id Software / Arctian", "513 KB",
        "Klasik id Software birinci şahıs nişancı oyunu — Ring-3 motoru ve DOOM1.WAD desteği.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/doom.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#EF4444\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 3v4M12 17v4M3 12h4M17 12h4\"/><circle cx=\"12\" cy=\"12\" r=\"2.5\"/></svg>",
        0, "any", 0, "mobile,arm-desktop,x86_64", 0
    },
    {
        "raycaster", "3D Raycaster", "Oyunlar", "1.0", "Arctian", "86 KB",
        "Gerçek zamanlı 3B ışın izlemeli labirent motoru — yüksek hızlı Ring-3 framebuffer çizimi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/raycaster.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#A855F7\" stroke-width=\"1.8\"><path d=\"M12 3l8 4.5v9L12 21l-8-4.5v-9L12 3z\"/><path d=\"M12 12l8-4.5M12 12v9M12 12L4 7.5\"/></svg>",
        0, "any", 0, "mobile,arm-desktop,x86_64", 0
    },
    {
        "medya", "Medya Oynatıcı", "Medya", "1.0", "Arctian", "207 KB",
        "WAV, MP3, OGG ve FLAC ses/medya oynatıcı — spektrum görselleştirici ve çalma listesi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/medya.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#EC4899\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M10 8l6 4-6 4V8z\"/></svg>",
        1, "any",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/medya-aarch64.wlf",
        "mobile,arm-desktop,x86_64", 0
    },
    {
        "safak", "Şafak", "Ofis", "0.8.4", "Arctian", "39 KB",
        "Arctian Ofis başlangıç ekranı — son belgeler, arama ve tek tıkla uygulama başlatıcı.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/safak.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#93C5FD\" stroke-width=\"1.8\"><rect x=\"3\" y=\"3\" width=\"8\" height=\"8\" rx=\"1.5\"/><rect x=\"13\" y=\"3\" width=\"8\" height=\"8\" rx=\"1.5\"/><rect x=\"3\" y=\"13\" width=\"8\" height=\"8\" rx=\"1.5\"/><rect x=\"13\" y=\"13\" width=\"8\" height=\"8\" rx=\"1.5\"/></svg>",
        0, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "murekkep", "Mürekkep", "Ofis", "0.8.5", "Arctian", "55 KB",
        "Markdown ve düz metin belge editörü. Aç / Farklı Kaydet penceresi ile tüm klasörlerde çalışır.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/murekkep.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.8\"><path d=\"M14 3H6a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V9z\"/><path d=\"M14 3v6h6M8 13h8M8 17h6\"/></svg>",
        0, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "abakus", "Abaküs", "Ofis", "0.8.4", "Arctian", "66 KB",
        "Hücreli hesap tablosu — TOPLA/ORT formülleri, iki sayfa ve CSV Aç / Farklı Kaydet desteği.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/abakus.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#34D399\" stroke-width=\"1.8\"><rect x=\"3\" y=\"3\" width=\"18\" height=\"18\" rx=\"2\"/><path d=\"M3 9h18M3 15h18M9 3v18M15 3v18\"/></svg>",
        0, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "sahne", "Sahne", "Ofis", "0.8.4", "Arctian", "61 KB",
        "Slayt sunum editörü — yerinde metin düzenleme, tema seçimi ve .sln Aç / Farklı Kaydet.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/sahne.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FB923C\" stroke-width=\"1.8\"><rect x=\"2\" y=\"4\" width=\"20\" height=\"13\" rx=\"2\"/><path d=\"M8 21h8M12 17v4M7 10h10\"/></svg>",
        0, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "mercek", "Mercek", "Ofis", "0.8.6", "Arctian", "50 KB",
        "PDF ve PNG belge görüntüleyici — sayfa gezintisi, yakınlaştırma ve FlateDecode desteği.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/mercek.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#F87171\" stroke-width=\"1.8\"><circle cx=\"11\" cy=\"11\" r=\"7\"/><path d=\"M20 20l-4-4\"/></svg>",
        0, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "python", "Python", "Geliştirici", "1.0", "Arctian", "615 KB",
        "MicroPython yorumlayıcısı ve etkileşimli REPL — .py betiklerini doğrudan çalıştırır.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/python.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#3B82F6\" stroke-width=\"1.8\"><path d=\"M8 7l-4 5 4 5M16 7l4 5-4 5M13 5l-2 14\"/></svg>",
        1, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "lua", "Lua 5.4", "Geliştirici", "5.4.7", "Arctian", "351 KB",
        "Resmi Lua 5.4.7 betik dili yorumlayıcısı ve etkileşimli kabuk ortamı.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/lua.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.8\"><circle cx=\"11\" cy=\"13\" r=\"7\"/><circle cx=\"18\" cy=\"6\" r=\"2\"/></svg>",
        1, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "sqlite3", "SQLite 3", "Geliştirici", "3.54.1", "Arctian", "1.5 MB",
        "SQLite 3 gömülü ilişkisel veritabanı motoru ve komut satırı SQL istemcisi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/sqlite3.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#06B6D4\" stroke-width=\"1.8\"><ellipse cx=\"12\" cy=\"6\" rx=\"7\" ry=\"3\"/><path d=\"M5 6v12c0 1.66 3.13 3 7 3s7-1.34 7-3V6M5 12c0 1.66 3.13 3 7 3s7-1.34 7-3\"/></svg>",
        1, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "make", "GNU Make", "Geliştirici", "4.4.1", "GNU / Arctian", "341 KB",
        "GNU Make 4.4.1 derleme otomasyon aracı — Makefile projelerini yerel olarak derler.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/make.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#F59E0B\" stroke-width=\"1.8\"><path d=\"M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.77-3.77a6 6 0 0 1-7.94 7.94l-6.91 6.91a2.12 2.12 0 0 1-3-3l6.91-6.91a6 6 0 0 1 7.94-7.94l-3.76 3.76z\"/></svg>",
        1, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "nano", "Nano", "Geliştirici", "1.0", "GNU / Arctian", "67 KB",
        "Terminal tabanlı hafif ve hızlı metin düzenleyici — kod ve yapılandırma dosyaları için.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/nano.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#10B981\" stroke-width=\"1.8\"><path d=\"M12 20h9M16.5 3.5a2.12 2.12 0 0 1 3 3L7 19l-4 1 1-4L16.5 3.5z\"/></svg>",
        1, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "fetch", "Fetch", "Geliştirici", "1.0", "Arctian", "543 KB",
        "TLS 1.3 destekli HTTPS komut satırı indiricisi ve REST API istemcisi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/fetch.wlf",
        "net,fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#38BDF8\" stroke-width=\"1.8\"><path d=\"M12 3v12m0 0l-4-4m4 4l4-4M4 17v2a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-2\"/></svg>",
        1, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    },
    {
        "tcc", "TCC", "Geliştirici", "0.9.27", "Bellard / Arctian", "367 KB",
        "Tiny C Compiler 0.9.27 — x86_64 Arctian OS üzerinde doğrudan hızlı C derleyicisi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/tcc.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#818CF8\" stroke-width=\"1.8\"><rect x=\"4\" y=\"4\" width=\"16\" height=\"16\" rx=\"2\"/><path d=\"M9 9h6v6H9zM9 1v3M15 1v3M9 20v3M15 20v3M1 9h3M1 15h3M20 9h3M20 15h3\"/></svg>",
        1, "x86_64", 0, "x86_64", 0
    },
    {
        "busybox", "BusyBox", "Geliştirici", "1.0", "Arctian", "383 KB",
        "POSIX kabuk ve temel UNIX araç takımı (sh, ls, grep, sed, awk, cat ve daha fazlası).",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/busybox.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><rect x=\"3\" y=\"4\" width=\"18\" height=\"16\" rx=\"2\"/><path d=\"M7 10l3 3-3 3M13 16h4\"/></svg>",
        1, "aarch64,x86_64", 0, "arm-desktop,x86_64", 0
    }
};
#define DS_BUILTIN_N ((int)(sizeof(g_builtin_apps) / sizeof(g_builtin_apps[0])))

static int ds_find_ci(const char *id) {
    for (int i = 0; i < g_app_count; i++) {
        if (deq_ci(g_apps[i].id, id)) return i;
    }
    return -1;
}

static void ds_enrich_app(ds_app_t *a) {
    if (!a || !a->id[0]) return;
    for (int i = 0; i < DS_BUILTIN_N; i++) {
        if (deq_ci(a->id, g_builtin_apps[i].id)) {
            const ds_builtin_t *b = &g_builtin_apps[i];
            if (!a->title[0])     dcpy(a->title, sizeof(a->title), b->title);
            if (!a->category[0])  dcpy(a->category, sizeof(a->category), b->category);
            if (!a->version[0])   dcpy(a->version, sizeof(a->version), b->version);
            if (!a->publisher[0]) dcpy(a->publisher, sizeof(a->publisher), b->publisher);
            if (!a->size[0])      dcpy(a->size, sizeof(a->size), b->size);
            if (!a->desc[0])      dcpy(a->desc, sizeof(a->desc), b->desc);
            if (!a->pkg[0])       dcpy(a->pkg, sizeof(a->pkg), b->pkg);
            if (!a->pkg_arm64[0] && b->pkg_arm64 && b->pkg_arm64[0])
                dcpy(a->pkg_arm64, sizeof(a->pkg_arm64), b->pkg_arm64);
            if (!a->pkg_mobile[0] && b->pkg_mobile && b->pkg_mobile[0])
                dcpy(a->pkg_mobile, sizeof(a->pkg_mobile), b->pkg_mobile);
            if (!a->arch[0] && b->arch && b->arch[0])
                dcpy(a->arch, sizeof(a->arch), b->arch);
            if (!a->platform[0] && b->platform && b->platform[0])
                dcpy(a->platform, sizeof(a->platform), b->platform);
            if (!a->perm[0])      dcpy(a->perm, sizeof(a->perm), b->perm);
            if (!a->icon[0])      dcpy(a->icon, sizeof(a->icon), b->icon);
            if (b->is_system)     a->is_system = 1;
            return;
        }
    }
    if (!a->title[0]) dcpy(a->title, sizeof(a->title), a->id);
    if (!a->category[0]) dcpy(a->category, sizeof(a->category), "Genel");
    if (!a->publisher[0]) dcpy(a->publisher, sizeof(a->publisher), "Arctian");
}

static void ds_seed_builtins(void) {
    g_app_count = 0;
    for (int i = 0; i < DS_BUILTIN_N && g_app_count < DS_MAX_APPS; i++) {
        ds_app_t tmp;
        for (unsigned k = 0; k < sizeof(tmp); k++) ((char *)&tmp)[k] = 0;
        dcpy(tmp.id, sizeof(tmp.id), g_builtin_apps[i].id);
        ds_enrich_app(&tmp);
        if (!ds_app_platform_ok(&tmp)) continue;
        g_apps[g_app_count++] = tmp;
    }
}

static void ds_merge_installed(void) {
    if (!arctian_store || !arctian_store->count_installed) return;
    int cnt = arctian_store->count_installed();
    for (int i = 0; i < cnt && g_app_count < DS_MAX_APPS; i++) {
        const char *id = arctian_store->installed_id(i);
        if (!id || !id[0]) continue;
        if (ds_find_ci(id) >= 0) continue;
        ds_app_t *a = &g_apps[g_app_count++];
        for (unsigned k = 0; k < sizeof(*a); k++) ((char *)a)[k] = 0;
        dcpy(a->id, sizeof(a->id), id);
        const char *t = arctian_store->installed_title(i);
        const char *v = arctian_store->installed_version_at(i);
        if (t && t[0]) dcpy(a->title, sizeof(a->title), t);
        if (v && v[0]) dcpy(a->version, sizeof(a->version), v);
        dcpy(a->category, sizeof(a->category), "Yüklü");
        dcpy(a->publisher, sizeof(a->publisher), "Arctian");
        dcpy(a->desc, sizeof(a->desc), "Cihazda kurulu Ring-3 .wlf uygulaması.");
        dcpy(a->platform, sizeof(a->platform), DS_PLAT_ID);
        a->from_installed = 1;
        a->is_system = ds_is_system(id);
    }
}

static void ds_load_offline_catalog(void) {
    ds_seed_builtins();
    ds_merge_installed();
    g_feed_ok = g_app_count > 0;
    g_offline_fallback = 1;
    g_is_dsf = 0;
}

/* ---------------- Feed ayristirma (DSF @app + JSON + catalog.txt) ---------------- */
static void ds_merge_entry(const ds_app_t *src) {
    if (!src || !src->id[0]) return;
    int idx = ds_find_ci(src->id);
    ds_app_t merged;
    if (idx >= 0) {
        merged = g_apps[idx];
        if (merged.from_feed && ds_app_platform_ok(&merged) &&
            (src->arch[0] || src->platform[0])) {
            ds_app_t probe = *src;
            ds_enrich_app(&probe);
            if (!ds_app_platform_ok(&probe)) return;
        }
    } else {
        for (unsigned k = 0; k < sizeof(merged); k++) ((char *)&merged)[k] = 0;
        dcpy(merged.id, sizeof(merged.id), src->id);
    }
    if (src->from_feed)     merged.from_feed = 1;
    if (src->title[0])      dcpy(merged.title, sizeof(merged.title), src->title);
    if (src->category[0])   dcpy(merged.category, sizeof(merged.category), src->category);
    if (src->version[0])    dcpy(merged.version, sizeof(merged.version), src->version);
    if (src->publisher[0])  dcpy(merged.publisher, sizeof(merged.publisher), src->publisher);
    if (src->size[0])       dcpy(merged.size, sizeof(merged.size), src->size);
    if (src->desc[0])       dcpy(merged.desc, sizeof(merged.desc), src->desc);
    if (src->pkg[0])        dcpy(merged.pkg, sizeof(merged.pkg), src->pkg);
    if (src->pkg_arm64[0])  dcpy(merged.pkg_arm64, sizeof(merged.pkg_arm64), src->pkg_arm64);
    if (src->pkg_x64[0])    dcpy(merged.pkg_x64, sizeof(merged.pkg_x64), src->pkg_x64);
    if (src->pkg_mobile[0]) dcpy(merged.pkg_mobile, sizeof(merged.pkg_mobile), src->pkg_mobile);
    if (src->arch[0])       dcpy(merged.arch, sizeof(merged.arch), src->arch);
    if (src->platform[0])   dcpy(merged.platform, sizeof(merged.platform), src->platform);
    if (src->icon[0])       dcpy(merged.icon, sizeof(merged.icon), src->icon);
    if (src->perm[0])       dcpy(merged.perm, sizeof(merged.perm), src->perm);
    ds_enrich_app(&merged);

    if (!ds_app_platform_ok(&merged)) return;
    if (idx >= 0) {
        g_apps[idx] = merged;
    } else if (g_app_count < DS_MAX_APPS) {
        g_apps[g_app_count++] = merged;
    }
}

static uint32_t ds_json_ws(const char *t, uint32_t n, uint32_t i) {
    while (i < n && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) i++;
    return i;
}

static uint32_t ds_json_str(const char *t, uint32_t n, uint32_t i, char *out, int cap) {
    if (out && cap > 0) out[0] = 0;
    if (i >= n || t[i] != '"') return i;
    i++;
    int o = 0;
    while (i < n && t[i] != '"') {
        char c = t[i++];
        if (c == '\\' && i < n) {
            char e = t[i++];
            if (e == 'n') c = '\n';
            else if (e == 'r') c = '\r';
            else if (e == 't') c = '\t';
            else c = e;
        }
        if (out && o < cap - 1) out[o++] = c;
    }
    if (i < n && t[i] == '"') i++;
    if (out && cap > 0) out[o] = 0;
    return i;
}

static uint32_t ds_json_skip(const char *t, uint32_t n, uint32_t i) {
    if (i >= n) return i;
    if (t[i] == '"') return ds_json_str(t, n, i, 0, 0);
    if (t[i] == '{' || t[i] == '[') {
        char open = t[i], close = (open == '{') ? '}' : ']';
        int depth = 0;
        while (i < n) {
            if (t[i] == '"') { i = ds_json_str(t, n, i, 0, 0); continue; }
            if (t[i] == open) depth++;
            else if (t[i] == close) { depth--; i++; if (depth <= 0) break; continue; }
            i++;
        }
        return i;
    }
    while (i < n && t[i] != ',' && t[i] != '}' && t[i] != ']' &&
           t[i] != ' ' && t[i] != '\t' && t[i] != '\r' && t[i] != '\n') i++;
    return i;
}

static void ds_json_assign(ds_app_t *a, const char *key, const char *val) {
    if (!a || !key[0] || !val[0]) return;
    int kl = dlen(key);
    if (key_is(key, kl, "id") || key_is(key, kl, "name")) dcpy(a->id, sizeof(a->id), val);
    else if (key_is(key, kl, "title")) dcpy(a->title, sizeof(a->title), val);
    else if (key_is(key, kl, "category")) dcpy(a->category, sizeof(a->category), val);
    else if (key_is(key, kl, "version")) dcpy(a->version, sizeof(a->version), val);
    else if (key_is(key, kl, "publisher") || key_is(key, kl, "author")) dcpy(a->publisher, sizeof(a->publisher), val);
    else if (key_is(key, kl, "size")) dcpy(a->size, sizeof(a->size), val);
    else if (key_is(key, kl, "desc") || key_is(key, kl, "description")) dcpy(a->desc, sizeof(a->desc), val);
    else if (key_is(key, kl, "package") || key_is(key, kl, "pkg") ||
             key_is(key, kl, "url") || key_is(key, kl, "download_url")) dcpy(a->pkg, sizeof(a->pkg), val);
    else if (key_is(key, kl, "pkg_aarch64") || key_is(key, kl, "pkg_arm64")) dcpy(a->pkg_arm64, sizeof(a->pkg_arm64), val);
    else if (key_is(key, kl, "pkg_x86_64") || key_is(key, kl, "pkg_x64")) dcpy(a->pkg_x64, sizeof(a->pkg_x64), val);
    else if (key_is(key, kl, "pkg_mobile")) dcpy(a->pkg_mobile, sizeof(a->pkg_mobile), val);
    else if (key_is(key, kl, "arch")) dcpy(a->arch, sizeof(a->arch), val);
    else if (key_is(key, kl, "platform") || key_is(key, kl, "platforms") || key_is(key, kl, "target"))
        dcpy(a->platform, sizeof(a->platform), val);
    else if (key_is(key, kl, "icon")) dcpy(a->icon, sizeof(a->icon), val);
    else if (key_is(key, kl, "permissions") || key_is(key, kl, "perm")) dcpy(a->perm, sizeof(a->perm), val);
}

static uint32_t ds_json_parse_obj(const char *t, uint32_t n, uint32_t i) {
    if (i >= n || t[i] != '{') return i;
    i++;
    ds_app_t tmp;
    for (unsigned k = 0; k < sizeof(tmp); k++) ((char *)&tmp)[k] = 0;
    tmp.from_feed = 1;
    while (i < n) {
        i = ds_json_ws(t, n, i);
        if (i >= n) break;
        if (t[i] == '}') { i++; break; }
        if (t[i] == ',') { i++; continue; }
        if (t[i] != '"') { i++; continue; }
        char key[32];
        i = ds_json_str(t, n, i, key, sizeof(key));
        i = ds_json_ws(t, n, i);
        if (i < n && t[i] == ':') i++;
        i = ds_json_ws(t, n, i);
        if (i >= n) break;
        if (t[i] == '"') {
            char val[DS_ICON_MAX];
            i = ds_json_str(t, n, i, val, sizeof(val));
            ds_json_assign(&tmp, key, val);
        } else if (t[i] == '[') {
            i++;
            char joined[128];
            joined[0] = 0;
            while (i < n) {
                i = ds_json_ws(t, n, i);
                if (i >= n) break;
                if (t[i] == ']') { i++; break; }
                if (t[i] == ',') { i++; continue; }
                if (t[i] == '"') {
                    char item[48];
                    i = ds_json_str(t, n, i, item, sizeof(item));
                    if (item[0]) {
                        if (joined[0]) dcat(joined, sizeof(joined), ",");
                        dcat(joined, sizeof(joined), item);
                    }
                } else {
                    i = ds_json_skip(t, n, i);
                }
            }
            ds_json_assign(&tmp, key, joined);
        } else {
            uint32_t vs = i;
            i = ds_json_skip(t, n, i);
            int vl = (int)(i - vs);
            if (vl > 0 && vl < 32) {
                char num[32];
                for (int k = 0; k < vl; k++) num[k] = t[vs + (uint32_t)k];
                num[vl] = 0;
                if (!deq_ci(num, "null")) ds_json_assign(&tmp, key, num);
            }
        }
    }
    if (tmp.id[0]) ds_merge_entry(&tmp);
    return i;
}

static void ds_json_parse(const char *t, uint32_t n) {
    uint32_t i = ds_json_ws(t, n, 0);
    if (i < n && t[i] == '{') {
        i++;
        while (i < n) {
            i = ds_json_ws(t, n, i);
            if (i >= n || t[i] == '}') break;
            if (t[i] == ',') { i++; continue; }
            if (t[i] != '"') { i++; continue; }
            char key[32];
            i = ds_json_str(t, n, i, key, sizeof(key));
            i = ds_json_ws(t, n, i);
            if (i < n && t[i] == ':') i++;
            i = ds_json_ws(t, n, i);
            int kl = dlen(key);
            if (i < n && t[i] == '[' &&
                (key_is(key, kl, "apps") || key_is(key, kl, "packages") || key_is(key, kl, "catalog"))) {
                i++;
                while (i < n) {
                    i = ds_json_ws(t, n, i);
                    if (i >= n) break;
                    if (t[i] == ']') { i++; break; }
                    if (t[i] == ',') { i++; continue; }
                    if (t[i] == '{') i = ds_json_parse_obj(t, n, i);
                    else i = ds_json_skip(t, n, i);
                }
            } else {
                i = ds_json_skip(t, n, i);
            }
        }
    } else if (i < n && t[i] == '[') {
        i++;
        while (i < n) {
            i = ds_json_ws(t, n, i);
            if (i >= n || t[i] == ']') break;
            if (t[i] == ',') { i++; continue; }
            if (t[i] == '{') i = ds_json_parse_obj(t, n, i);
            else i = ds_json_skip(t, n, i);
        }
    }
}

static void ds_feed_parse(const char *t, uint32_t n, int merge_builtins) {
    g_app_count = 0;
    g_is_dsf = 0;
    if (merge_builtins) ds_seed_builtins();

    uint32_t ws0 = ds_json_ws(t, n, 0);
    if (ws0 < n && (t[ws0] == '{' || t[ws0] == '[')) {
        ds_json_parse(t, n);
        if (merge_builtins) ds_merge_installed();
        return;
    }

    for (uint32_t i = 0; i + 4 <= n; i++) {
        if ((i == 0 || t[i - 1] == '\n' || t[i - 1] == '\r') &&
            t[i] == '@' && t[i + 1] == 'a' && t[i + 2] == 'p' && t[i + 3] == 'p') {
            g_is_dsf = 1;
            break;
        }
    }

    ds_app_t tmp;
    int has_tmp = 0;
    uint32_t i = 0;
    while (i < n) {
        uint32_t ls = i;
        while (i < n && t[i] != '\n' && t[i] != '\r') i++;
        uint32_t le = i;
        while (i < n && (t[i] == '\n' || t[i] == '\r')) i++;
        int ll = (int)(le - ls);
        if (ll <= 0 || t[ls] == '#') continue;

        if (g_is_dsf) {
            if (ll == 4 && t[ls] == '@' && t[ls + 1] == 'a' &&
                t[ls + 2] == 'p' && t[ls + 3] == 'p') {
                if (has_tmp) ds_merge_entry(&tmp);
                for (unsigned k = 0; k < sizeof(tmp); k++) ((char *)&tmp)[k] = 0;
                tmp.from_feed = 1;
                has_tmp = 1;
                continue;
            }
            if (!has_tmp) continue;

            uint32_t eq = ls;
            while (eq < le && t[eq] != '=') eq++;
            if (eq >= le) continue;
            int klen = (int)(eq - ls);
            const char *key = t + ls;
            char val[DS_ICON_MAX];
            pct_dec(val, sizeof(val), t + eq + 1, (int)(le - eq - 1));

            if (key_is(key, klen, "id")) dcpy(tmp.id, sizeof(tmp.id), val);
            else if (key_is(key, klen, "title")) dcpy(tmp.title, sizeof(tmp.title), val);
            else if (key_is(key, klen, "category")) dcpy(tmp.category, sizeof(tmp.category), val);
            else if (key_is(key, klen, "version")) dcpy(tmp.version, sizeof(tmp.version), val);
            else if (key_is(key, klen, "publisher")) dcpy(tmp.publisher, sizeof(tmp.publisher), val);
            else if (key_is(key, klen, "size")) dcpy(tmp.size, sizeof(tmp.size), val);
            else if (key_is(key, klen, "desc")) dcpy(tmp.desc, sizeof(tmp.desc), val);
            else if (key_is(key, klen, "package")) dcpy(tmp.pkg, sizeof(tmp.pkg), val);
            else if (key_is(key, klen, "pkg_aarch64") || key_is(key, klen, "pkg_arm64"))
                dcpy(tmp.pkg_arm64, sizeof(tmp.pkg_arm64), val);
            else if (key_is(key, klen, "pkg_x86_64"))
                dcpy(tmp.pkg_x64, sizeof(tmp.pkg_x64), val);
            else if (key_is(key, klen, "pkg_mobile"))
                dcpy(tmp.pkg_mobile, sizeof(tmp.pkg_mobile), val);
            else if (key_is(key, klen, "arch")) dcpy(tmp.arch, sizeof(tmp.arch), val);
            else if (key_is(key, klen, "platform") || key_is(key, klen, "platforms") || key_is(key, klen, "target"))
                dcpy(tmp.platform, sizeof(tmp.platform), val);
            else if (key_is(key, klen, "icon")) dcpy(tmp.icon, sizeof(tmp.icon), val);
            else if (key_is(key, klen, "permissions")) dcpy(tmp.perm, sizeof(tmp.perm), val);
        } else {
            /* Satir bazli katalog: ad=url (veya ad.arch=, ad.platform=, ad.pkg_aarch64=) */
            uint32_t eq = ls;
            while (eq < le && t[eq] != '=') eq++;
            if (eq <= ls || eq >= le) continue;
            for (unsigned k = 0; k < sizeof(tmp); k++) ((char *)&tmp)[k] = 0;

            uint32_t dot = ls;
            while (dot < eq && t[dot] != '.') dot++;
            int idlen = (int)(dot - ls);
            if (idlen <= 0) continue;
            if (idlen >= (int)sizeof(tmp.id)) idlen = (int)sizeof(tmp.id) - 1;
            for (int k = 0; k < idlen; k++) tmp.id[k] = t[ls + (uint32_t)k];
            tmp.id[idlen] = 0;

            char val[DS_PKG_MAX];
            int vlen = (int)(le - eq - 1);
            if (vlen >= (int)sizeof(val)) vlen = (int)sizeof(val) - 1;
            for (int k = 0; k < vlen; k++) val[k] = t[eq + 1 + (uint32_t)k];
            val[vlen] = 0;

            if (dot < eq) {
                const char *sub = t + dot + 1;
                int slen = (int)(eq - dot - 1);
                if (key_is(sub, slen, "arch")) dcpy(tmp.arch, sizeof(tmp.arch), val);
                else if (key_is(sub, slen, "platform") || key_is(sub, slen, "platforms") || key_is(sub, slen, "target"))
                    dcpy(tmp.platform, sizeof(tmp.platform), val);
                else if (key_is(sub, slen, "pkg_aarch64") || key_is(sub, slen, "pkg_arm64"))
                    dcpy(tmp.pkg_arm64, sizeof(tmp.pkg_arm64), val);
                else if (key_is(sub, slen, "pkg_x86_64"))
                    dcpy(tmp.pkg_x64, sizeof(tmp.pkg_x64), val);
                else if (key_is(sub, slen, "pkg_mobile"))
                    dcpy(tmp.pkg_mobile, sizeof(tmp.pkg_mobile), val);
                else continue;
            } else {
                dcpy(tmp.pkg, sizeof(tmp.pkg), val);
            }

            ds_merge_entry(&tmp);
        }
    }
    if (g_is_dsf && has_tmp) ds_merge_entry(&tmp);
    if (merge_builtins) ds_merge_installed();
}

static int ds_feed_load(void) {
    char url[DS_URL_MAX + 24];
    dcpy(url, sizeof(url), g_catalog_url);
    if (!dhas_ci(url, ".txt") && !dhas_ci(url, ".json") && !dhas_ci(url, "/v1/")) {
        int n = dlen(url);
        while (n > 8 && url[n - 1] == '/') url[--n] = 0;
        dcat(url, sizeof(url), "/v1/feed");
    }
    uint32_t len = 0;
    const char *body = ds_http_get(url, &len);
    if (!body || len == 0) {
        ds_load_offline_catalog();
        return -1;
    }
    ds_feed_parse(body, len, 1);
    if (g_app_count == 0) {
        ds_load_offline_catalog();
        return -1;
    }
    g_feed_ok = 1;
    g_offline_fallback = 0;
    return 0;
}

/* ---------------- Arama (sunucu, yoksa yerel) ---------------- */
static void ds_url_encode(char *dst, int cap, const char *src) {
    static const char hx[] = "0123456789ABCDEF";
    int o = 0;
    for (; *src && o < cap - 3; src++) {
        unsigned char c = (unsigned char)*src;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[o++] = (char)c;
        } else {
            dst[o++] = '%'; dst[o++] = hx[(c >> 4) & 0xF]; dst[o++] = hx[c & 0xF];
        }
    }
    dst[o] = 0;
}

static int ds_search_server(const char *q) {
    char enc[DS_QUERY_MAX * 3];
    ds_url_encode(enc, sizeof(enc), q);
    char url[DS_URL_MAX + sizeof(enc) + 24];
    dcpy(url, sizeof(url), g_base_url);
    dcat(url, sizeof(url), "/v1/search?q=");
    dcat(url, sizeof(url), enc);
    uint32_t len = 0;
    const char *body = ds_http_get(url, &len);
    if (!body || len == 0) return -1;
    ds_feed_parse(body, len, 0);
    return g_app_count > 0 ? 0 : -1;
}

/* ---------------- Arka plan (wallpaper) feed ---------------- */
static void ds_wall_parse(const char *t, uint32_t n) {
    g_wall_count = 0;
    ds_wall_t *cur = 0;
    uint32_t i = 0;
    while (i < n) {
        uint32_t ls = i;
        while (i < n && t[i] != '\n' && t[i] != '\r') i++;
        uint32_t le = i;
        while (i < n && (t[i] == '\n' || t[i] == '\r')) i++;
        int ll = (int)(le - ls);
        if (ll <= 0) continue;
        if (t[ls] == '#') continue;
        if (ll == 5 && t[ls] == '@' && t[ls + 1] == 'w' && t[ls + 2] == 'a' &&
            t[ls + 3] == 'l' && t[ls + 4] == 'l') {
            if (g_wall_count >= DS_MAX_WALLS) { cur = 0; continue; }
            cur = &g_walls[g_wall_count++];
            for (unsigned k = 0; k < sizeof(*cur); k++) ((char *)cur)[k] = 0;
            continue;
        }
        if (!cur) continue;
        uint32_t eq = ls;
        while (eq < le && t[eq] != '=') eq++;
        if (eq >= le) continue;
        int klen = (int)(eq - ls);
        const char *key = t + ls;
        char val[DS_IMG_MAX];
        pct_dec(val, sizeof(val), t + eq + 1, (int)(le - eq - 1));
        if (key_is(key, klen, "id")) dcpy(cur->id, sizeof(cur->id), val);
        else if (key_is(key, klen, "title")) dcpy(cur->title, sizeof(cur->title), val);
        else if (key_is(key, klen, "author")) dcpy(cur->author, sizeof(cur->author), val);
        else if (key_is(key, klen, "size")) dcpy(cur->size, sizeof(cur->size), val);
        else if (key_is(key, klen, "image")) dcpy(cur->img, sizeof(cur->img), val);
    }
}

static int ds_walls_load(void) {
    char url[DS_URL_MAX + 24];
    dcpy(url, sizeof(url), g_base_url);
    dcat(url, sizeof(url), "/v1/wallpapers");
    uint32_t len = 0;
    const char *body = ds_http_get(url, &len);
    if (!body || len == 0) { g_wall_ok = 0; return -1; }
    ds_wall_parse(body, len);
    g_wall_ok = g_wall_count > 0;
    return g_wall_ok ? 0 : -1;
}

/* ---------------- Islemler ---------------- */
static void ds_rebuild(void);

/* ---------------- Arka plan (fiber) ag isleri ----------------
 * Ag islemleri kendi yigini uzerinde calisir; arayuz donmaz. Is biter
 * UI karesinde done() cagrilir. Ayni anda tek is calisir, fazlasi kuyruga alinir. */
typedef struct {
    void (*work)(void *user);
    void (*done)(void *user);
    void *user;
} ds_job_t;

static ds_job_t g_job;
static ds_job_t g_pending;
static int      g_has_pending = 0;

static void ds_job_run(void *arg) {
    ds_job_t *j = (ds_job_t *)arg;
    j->work(j->user);
}

static void ds_job_finish(int status, void *arg) {
    (void)status; (void)arg;
    ds_job_t j = g_job;
    if (j.done) j.done(j.user);
    if (g_has_pending) {
        g_has_pending = 0;
        g_job = g_pending;
        if (s_asi->net->submit(ds_job_run, ds_job_finish, &g_job) != 0) g_job.done = 0;
    }
}

/* Isi arka plana alir (1) veya fiber yoksa senkron icin 0 dondurur. */
static int ds_async(void (*work)(void *), void (*done)(void *), void *user) {
    if (!s_asi || !s_asi->net || !s_asi->net->submit) return 0;
    if (s_asi->net->busy && s_asi->net->busy()) {
        g_pending.work = work; g_pending.done = done; g_pending.user = user;
        g_has_pending = 1;
        return 1;
    }
    g_job.work = work; g_job.done = done; g_job.user = user;
    return s_asi->net->submit(ds_job_run, ds_job_finish, &g_job) == 0 ? 1 : 0;
}

/* Feed (uygulama listesi) */
static int g_feed_rc;
static void ds_feed_work(void *u) { (void)u; g_feed_rc = ds_feed_load(); }
static void ds_feed_done(void *u) {
    (void)u;
    if (g_feed_rc == 0) ds_status("Katalog hazır — " DS_PLAT_BADGE, ADL_OK);
    else if (g_offline_fallback) ds_status("Çevrimdışı katalog — " DS_PLAT_BADGE, ADL_TEXT_DIM);
    else ds_status("Sunucuya ulaşılamadı — " DS_PLAT_BADGE, ADL_DANGER);
    ds_rebuild();
}
static void ds_feed_fetch(void) {
    if (!ds_async(ds_feed_work, ds_feed_done, 0)) {
        g_feed_rc = ds_feed_load();
        ds_feed_done(0);
    }
}

/* Sunucu arama */
static int g_search_rc;
static void ds_search_work(void *u) { (void)u; g_search_rc = ds_search_server(g_query); }
static void ds_search_done(void *u) {
    (void)u;
    if (g_search_rc != 0 && g_app_count == 0) { ds_feed_fetch(); return; }
    ds_status("", ADL_OK);
    ds_rebuild();
}
static void ds_search_fetch(void) {
    if (!g_is_dsf) {
        ds_rebuild();
        return;
    }
    if (!ds_async(ds_search_work, ds_search_done, 0)) {
        g_search_rc = ds_search_server(g_query);
        ds_search_done(0);
    }
}

/* Arka plan (wallpaper) listesi */
static int g_walls_rc;
static void ds_walls_work(void *u) {
    (void)u;
    if (!g_is_dsf && dstarts(g_catalog_url, "https://github.com/")) {
        g_wall_ok = 0;
        g_walls_rc = -1;
        return;
    }
    g_walls_rc = ds_walls_load();
}
static void ds_walls_done(void *u) {
    (void)u;
    if (g_walls_rc == 0) ds_status("", ADL_OK);
    ds_rebuild();
}
static void ds_walls_fetch(void) {
    if (!ds_async(ds_walls_work, ds_walls_done, 0)) {
        g_walls_rc = ds_walls_load();
        ds_walls_done(0);
    }
}

/* Uygulama kurulumu: akisli indirme fiber'de (buyuk paketler dahil),
 * RSA-2048 dogrulama + C:/apps/<id>.wlf yazimi + baslat menusu taramasi done'da. */
static char g_inst_url[DS_PKG_MAX + DS_URL_MAX];
static uint8_t *g_inst_alloc;
static const char *g_inst_body;
static uint32_t g_inst_len;

static void ds_install_work(void *u) {
    (void)u;
    g_inst_alloc = 0;
    g_inst_body = 0;
    g_inst_len = 0;
    if (s_asi && s_asi->net && s_asi->net->download && s_asi->mem && s_asi->mem->alloc) {
        uint32_t want = 0;
        int probed = 0;
        if (s_asi->net->dl_size && s_asi->net->dl_size(g_inst_url, &want) == 0 &&
            want > WLF_HEADER_SIZE && want <= WLF_MAX_PACKAGE) {
            probed = 1;
        }
        uint32_t cap_buf = probed ? want + 4096u : (2u * 1024u * 1024u);
        if (cap_buf > WLF_MAX_PACKAGE) cap_buf = WLF_MAX_PACKAGE;
        uint8_t *buf = (uint8_t *)s_asi->mem->alloc(cap_buf);
        if (buf) {
            uint32_t len = 0;
            int drc = s_asi->net->download(g_inst_url, buf, cap_buf, &len);
            if (drc == 0 && len >= WLF_HEADER_SIZE) {
                g_inst_alloc = buf;
                g_inst_body = (const char *)buf;
                g_inst_len = len;
                return;
            }
            if (s_asi->mem->free) s_asi->mem->free(buf);
        }
        return;
    }
    uint32_t len = 0;
    const char *body = ds_http_get(g_inst_url, &len);
    if (body && len > 0) { g_inst_body = body; g_inst_len = len; }
}

static int ds_validate_roca_wlf(const uint8_t *buf, uint32_t len, char *err, int cap) {
    if (!buf || len < 4u) {
        dcpy(err, cap, "Reddedildi: Geçersiz veya boş paket. Yalnızca Roca .wlf kurulabilir.");
        return -1;
    }
    if (buf[0] == 0x7Fu && buf[1] == 'E' && buf[2] == 'L' && buf[3] == 'F') {
        dcpy(err, cap, "Reddedildi: Ham ELF ikilisi desteklenmez. Yalnızca Roca .wlf kurulabilir.");
        return -1;
    }
    if (buf[0] == 'P' && buf[1] == 'K') {
        dcpy(err, cap, "Reddedildi: .apk/.zip desteklenmez. Yalnızca Roca .wlf kurulabilir.");
        return -1;
    }
    if ((buf[0] == 'M' && buf[1] == 'Z') || (buf[0] == '#' && buf[1] == '!')) {
        dcpy(err, cap, "Reddedildi: Üçüncü parti ikili/betik desteklenmez. Yalnızca Roca .wlf kurulabilir.");
        return -1;
    }
    uint32_t magic = (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) |
                     ((uint32_t)buf[2] << 16) | ((uint32_t)buf[3] << 24);
    if (magic != WLF_MAGIC) {
        dcpy(err, cap, "Reddedildi: Yalnızca Roca ile derlenmiş .wlf uygulamaları kabul edilir.");
        return -1;
    }
    if (len < WLF_HEADER_SIZE) {
        dcpy(err, cap, "Reddedildi: Bozuk veya eksik Roca .wlf başlığı.");
        return -1;
    }
    return 0;
}

static void ds_write_userdata_wlf(const char *id, const void *buf, uint32_t len) {
    if (!id || !id[0] || !buf || len < WLF_HEADER_SIZE) return;
    char fn[64];
    dcpy(fn, sizeof(fn), id);
    dcat(fn, sizeof(fn), ".wlf");

    if (s_asi && s_asi->fs && s_asi->fs->create_in && s_asi->fs->write) {
        if (s_asi->fs->mkdir) s_asi->fs->mkdir("/userdata/apps");
        void *h = s_asi->fs->create_in("/userdata/apps", fn, 0);
        if (h) s_asi->fs->write(h, buf, len);
    }
#if defined(__ANDROID__) || defined(__linux__)
    mkdir("/userdata", 0755);
    mkdir("/userdata/apps", 0755);
    {
        char full[128];
        dcpy(full, sizeof(full), "/userdata/apps/");
        dcat(full, sizeof(full), fn);
        FILE *fp = fopen(full, "wb");
        if (fp) {
            fwrite(buf, 1, len, fp);
            fclose(fp);
        }
    }
#endif
}

static void ds_remove_userdata_wlf(const char *id) {
    if (!id || !id[0]) return;
    char full[128];
    dcpy(full, sizeof(full), "/userdata/apps/");
    dcat(full, sizeof(full), id);
    dcat(full, sizeof(full), ".wlf");
    if (s_asi && s_asi->fs && s_asi->fs->remove) s_asi->fs->remove(full);
#if defined(__ANDROID__) || defined(__linux__)
    unlink(full);
#endif
}

static int ds_install_wlf_bytes(const char *fallback_id, const void *body, uint32_t len) {
    char err[140];
    err[0] = 0;
    if (ds_validate_roca_wlf((const uint8_t *)body, len, err, sizeof(err)) != 0) {
        s_mob_installing_id[0] = 0;
        s_mob_install_pct = 0;
        ds_status(err, ADL_DANGER);
        ds_render_now();
        ds_rebuild();
        return -1;
    }
    if (!arctian_store || !arctian_store->install) {
        s_mob_installing_id[0] = 0;
        s_mob_install_pct = 0;
        ds_status("Uygulama platformu yok", ADL_DANGER);
        ds_render_now();
        ds_rebuild();
        return -1;
    }
    s_mob_install_pct = 75;
    ds_status("Roca .wlf doğrulanıyor ve kuruluyor...", ADL_WARN);
    ds_render_now();

    int r = arctian_store->install(body, len, err, sizeof(err));
    if (r == 0) {
        const wlf_header_t *wh = (const wlf_header_t *)body;
        const char *app_id = (wh->name[0]) ? wh->name : fallback_id;
        if (s_mob_mode || DS_PLAT_MOBILE) {
            ds_write_userdata_wlf(app_id, body, len);
        }
        if (arctian_store->refresh) arctian_store->refresh();
        s_mob_installing_id[0] = 0;
        s_mob_install_pct = 0;
        ds_status(s_mob_mode ? "Kuruldu ve ana ekrana eklendi (.wlf)"
                             : "Kuruldu ve Başlat Menüsüne eklendi", ADL_OK);
    } else {
        s_mob_installing_id[0] = 0;
        s_mob_install_pct = 0;
        ds_status(err[0] ? err : "Kurulamadı (Roca .wlf doğrulaması başarısız)", ADL_DANGER);
    }
    ds_render_now();
    ds_rebuild();
    return r;
}

static void ds_install_done(void *u) {
    (void)u;
    if (!g_inst_body || g_inst_len == 0 || g_inst_len > WLF_MAX_PACKAGE) {
        if (g_inst_alloc && s_asi && s_asi->mem && s_asi->mem->free) {
            s_asi->mem->free(g_inst_alloc);
        }
        g_inst_alloc = 0; g_inst_body = 0; g_inst_len = 0;
        s_mob_installing_id[0] = 0;
        s_mob_install_pct = 0;
        ds_status("İndirilemedi (ağ/sunucu)", ADL_DANGER);
        ds_render_now();
        ds_rebuild();
        return;
    }
    char fallback_id[64];
    dcpy(fallback_id, sizeof(fallback_id), s_mob_installing_id);
    const char *body = g_inst_body;
    uint32_t len = g_inst_len;
    uint8_t *alloc_p = g_inst_alloc;
    g_inst_alloc = 0; g_inst_body = 0; g_inst_len = 0;

    (void)ds_install_wlf_bytes(fallback_id, body, len);
    if (alloc_p && s_asi && s_asi->mem && s_asi->mem->free) {
        s_asi->mem->free(alloc_p);
    }
}

static void ds_do_install(int idx) {
    if (idx < 0 || idx >= g_app_count) return;
    ds_app_t *a = &g_apps[idx];
    if (!ds_app_platform_ok(a)) {
        ds_status("Paket bu platformla uyumsuz", ADL_DANGER);
        ds_render_now();
        return;
    }
    if (!s_mob_mode && a->perm[0] && g_confirm_idx != idx) {
        g_confirm_idx = idx;
        g_detail_idx = idx;
        g_page = PAGE_DETAIL;
        ds_rebuild();
        return;
    }
    g_confirm_idx = -1;
    char pkg_url[DS_PKG_MAX];
    ds_pick_pkg(a, pkg_url, sizeof(pkg_url));
    if (!pkg_url[0]) { ds_status("Paket adresi yok", ADL_DANGER); ds_render_now(); return; }
    if (!arctian_store || !arctian_store->install) {
        ds_status("Uygulama platformu yok", ADL_DANGER); ds_render_now(); return;
    }
    dcpy(s_mob_installing_id, sizeof(s_mob_installing_id), a->id);
    s_mob_install_pct = 30;
    ds_make_url(g_inst_url, sizeof(g_inst_url), pkg_url);
    ds_status("İndiriliyor ve doğrulanıyor...", ADL_WARN);
    if (s_mob_mode) ds_rebuild();
    ds_render_now();

    if (!ds_async(ds_install_work, ds_install_done, 0)) {
        ds_install_work(0);
        ds_install_done(0);
    }
}

static void ds_do_uninstall(int idx) {
    if (idx < 0 || idx >= g_app_count) return;
    ds_app_t *a = &g_apps[idx];
    if (ds_is_system(a->id)) {
        ds_status("Sistem uygulaması kaldırılamaz.", ADL_DANGER);
        ds_render_now();
        return;
    }
    if (!arctian_store || !arctian_store->uninstall) return;
    int r = arctian_store->uninstall(a->id);
    if (r == 0) {
        if (s_mob_mode || DS_PLAT_MOBILE) ds_remove_userdata_wlf(a->id);
        if (arctian_store->refresh) arctian_store->refresh();
        ds_status("Kaldırıldı", ADL_OK);
    } else if (r == -2) ds_status("Uygulama açık; önce kapat", ADL_WARN);
    else if (r == -3) ds_status("Sistem uygulaması kaldırılamaz.", ADL_DANGER);
    else ds_status("Kaldırılamadı", ADL_DANGER);
    ds_render_now();
    ds_rebuild();
}

static void ds_sync_disk_apps(void) {
    if (!s_asi || !s_asi->fs || !s_asi->fs->stat || !arctian_store || !arctian_store->installed) return;
    int changed = 0;
    for (int i = 0; i < g_app_count; i++) {
        if (arctian_store->installed(g_apps[i].id)) continue;
        char path[96];
        ds_app_wlf_path(g_apps[i].id, path, sizeof(path));
        asi_stat_t st;
        if (s_asi->fs->stat(path, &st) == 0 && !st.is_dir && st.size >= WLF_HEADER_SIZE) {
            if (wlf_scan_one(path) == 0) changed = 1;
        }
    }
    if (changed && arctian_store->refresh) arctian_store->refresh();
}

static void ds_do_open_id(const char *id) {
    if (!id || !id[0] || !arctian_store || !arctian_store->launch) return;
    if (arctian_store->installed && !arctian_store->installed(id)) {
        char path[96];
        ds_app_wlf_path(id, path, sizeof(path));
        wlf_scan_one(path);
        if (arctian_store->refresh) arctian_store->refresh();
    }
    if (arctian_store->launch(id) != 0) {
        ds_status("Açılamadı", ADL_DANGER);
        ds_render_now();
    }
}

static void ds_do_open(int idx) {
    if (idx < 0 || idx >= g_app_count) return;
    ds_do_open_id(g_apps[idx].id);
}

/* ---------------- Navigasyon ---------------- */
/* Spec: aktif oge #1e2330 zemin + sol kenarda3 px #60a5fa cubuk,
 * metin beyaz; pasif oge zeminsiz, soluk metin. */
static void ds_set_nav_active(void) {
    static const ds_page_t map[6] = {
        PAGE_HOME, PAGE_SEARCH, PAGE_CATS, PAGE_LIB, PAGE_UPDATES, PAGE_WALLS
    };
    for (int i = 0; i < 6; i++) {
        if (!g_nav_btns[i]) continue;
        int active = (g_page == map[i]);
        lv_obj_set_style_bg_color(g_nav_btns[i],
            lv_color_hex(active ? ds_col_nav_on() : ds_col_nav_bg()), 0);
        lv_obj_set_style_border_width(g_nav_btns[i], active ? 1 : 0, 0);
        lv_obj_set_style_border_color(g_nav_btns[i], lv_color_hex(ds_col_card_brd()), 0);
        lv_obj_set_style_border_opa(g_nav_btns[i], active ? ds_opa_card_brd() : 0, 0);
        if (g_nav_rod[i]) {
            if (active) lv_obj_remove_flag(g_nav_rod[i], LV_OBJ_FLAG_HIDDEN);
            else        lv_obj_add_flag(g_nav_rod[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (g_nav_lbl[i]) lv_obj_set_style_text_color(g_nav_lbl[i],
            lv_color_hex(active ? ADL_TEXT : ADL_TEXT_DIM), 0);
    }
}

typedef struct { int page; } ds_navctx_t;
static ds_navctx_t g_navctx[6];

static void ds_nav_cb(lv_event_t *e) {
    ds_navctx_t *c = (ds_navctx_t *)lv_event_get_user_data(e);
    if (!c) return;
    if ((ds_page_t)c->page != g_page) {
        g_back_st.page = g_page; g_back_st.detail = g_detail_idx;
        g_has_back = 1; g_has_fwd = 0;
    }
    g_page = (ds_page_t)c->page;
    g_detail_idx = -1;
    ds_rebuild();
    if (g_page == PAGE_HOME) ds_feed_fetch();
}

/* Arac satiri geri / ileri (tek adimlik sayfa gecmisi) */
static void ds_tb_back_cb(lv_event_t *e) {
    (void)e;
    if (!g_has_back) return;
    g_fwd_st.page = g_page; g_fwd_st.detail = g_detail_idx; g_has_fwd = 1;
    g_page = g_back_st.page;
    g_detail_idx = g_back_st.detail;
    g_has_back = 0;
    g_confirm_idx = -1;
    ds_rebuild();
}

static void ds_tb_fwd_cb(lv_event_t *e) {
    (void)e;
    if (!g_has_fwd) return;
    g_back_st.page = g_page; g_back_st.detail = g_detail_idx; g_has_back = 1;
    g_page = g_fwd_st.page;
    g_detail_idx = g_fwd_st.detail;
    g_has_fwd = 0;
    g_confirm_idx = -1;
    ds_rebuild();
}

static void ds_open_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ds_do_open(idx);
}

static void ds_install_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ds_do_install(idx);
}

static void ds_confirm_yes_cb(lv_event_t *e) {
    (void)e;
    int idx = g_confirm_idx;
    if (idx >= 0) ds_do_install(idx);
}

static void ds_confirm_no_cb(lv_event_t *e) {
    (void)e;
    g_confirm_idx = -1;
    ds_rebuild();
}

static void ds_detail_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    g_back_st.page = g_page; g_back_st.detail = g_detail_idx;
    g_has_back = 1; g_has_fwd = 0;
    g_detail_idx = idx;
    g_confirm_idx = -1;
    g_page = PAGE_DETAIL;
    ds_rebuild();
}

static void ds_back_cb(lv_event_t *e) {
    (void)e;
    if (g_has_back) { ds_tb_back_cb(e); return; }
    g_detail_idx = -1;
    g_confirm_idx = -1;
    g_page = PAGE_HOME;
    ds_rebuild();
}

static void ds_uninstall_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ds_do_uninstall(idx);
}

/* Kitapliktaki kurulu uygulamalar icin id tabanli islemler (feed'de olmasa da calisir). */
static void ds_open_id_cb(lv_event_t *e) {
    const char *id = (const char *)lv_event_get_user_data(e);
    ds_do_open_id(id);
}

static void ds_uninstall_id_cb(lv_event_t *e) {
    const char *id = (const char *)lv_event_get_user_data(e);
    if (ds_is_system(id)) {
        ds_status("Sistem uygulaması kaldırılamaz.", ADL_DANGER);
        ds_render_now();
        return;
    }
    if (!arctian_store || !arctian_store->uninstall) return;
    int r = arctian_store->uninstall(id);
    if (r == 0) {
        if (s_mob_mode || DS_PLAT_MOBILE) ds_remove_userdata_wlf(id);
        if (arctian_store->refresh) arctian_store->refresh();
        ds_status("Kaldırıldı", ADL_OK);
    } else if (r == -2) ds_status("Uygulama açık; önce kapat", ADL_WARN);
    else if (r == -3) ds_status("Sistem uygulaması kaldırılamaz.", ADL_DANGER);
    else ds_status("Kaldırılamadı", ADL_DANGER);
    ds_render_now();
    ds_rebuild();
}

static void ds_refresh_cb(lv_event_t *e) {
    (void)e;
    ds_status("Guncelleniyor...", ADL_WARN);
    ds_render_now();
    ds_feed_fetch();
}

static void ds_search_cb(lv_event_t *e) {
    (void)e;
    const char *q = g_search_ta ? lv_textarea_get_text(g_search_ta) : "";
    dcpy(g_query, sizeof(g_query), q);
    g_page = PAGE_SEARCH;
    if (g_query[0] && g_is_dsf) {
        ds_status("Aranıyor...", ADL_WARN);
        ds_render_now();
        ds_search_fetch();
        return;
    }
    ds_rebuild();
}

static void ds_cat_cb(lv_event_t *e) {
    const char *cat = (const char *)lv_event_get_user_data(e);
    dcpy(g_filter_cat, sizeof(g_filter_cat), cat);
    g_page = PAGE_CATS;
    ds_rebuild();
}

static void ds_win_del_cb(lv_event_t *e) {
    (void)e;
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, 0);
    g_win = 0; g_toolbar = 0; g_body = 0;
    g_nav = 0; g_content = 0; g_status = 0;
    g_search_ta = 0; g_back_btn = 0; g_fwd_btn = 0;
    g_mob_header = 0; g_mob_header_brand = 0; g_mob_header_title = 0;
    g_mob_search_bar = 0; g_mob_search_clr = 0;
    g_mob_pills = 0; g_mob_status_bar = 0; g_mob_prog_bar = 0;
    g_mob_tabbar = 0; g_mob_lib_badge = 0; g_mob_lib_badge_lbl = 0;
    for (int i = 0; i < 5; i++) {
        g_mob_tab_btns[i] = 0; g_mob_tab_icons[i] = 0; g_mob_tab_lbls[i] = 0;
    }
    s_mob_mode = 0; s_mob_tab = DS_MOB_TAB_TODAY; s_mob_search_open = 1;
    s_mob_lib_filter = 0; s_mob_info_open = 0;
    s_mob_games_cat[0] = 0; s_mob_apps_cat[0] = 0;
    s_last_st_h = -1; s_last_nav_h = -1; s_last_win_w = 0;
    s_status_msg[0] = 0; s_mob_installing_id[0] = 0; s_mob_install_pct = 0;
    g_has_back = 0; g_has_fwd = 0;
    for (int i = 0; i < 6; i++) {
        g_nav_btns[i] = 0; g_nav_rod[i] = 0; g_nav_lbl[i] = 0;
    }
    s_font_big = 0;
    s_font_small = 0;
    s_font_sec = 0;
    s_font_mob_big = 0;
    s_font_mob_hero = 0;
    s_font_mob_title = 0;
    s_font_mob_desc = 0;
    s_font_mob_small = 0;
    int busy = (s_asi && s_asi->net && s_asi->net->busy && s_asi->net->busy()) || g_has_pending;
    if (!busy && s_asi && s_asi->mem && s_asi->mem->free) {
        if (g_dl_buf) {
            s_asi->mem->free(g_dl_buf);
            g_dl_buf = 0;
            g_dl_cap = 0;
        }
        for (int i = 0; i < g_icon_cache_n; i++) {
            if (g_icon_cache[i].buf) {
                s_asi->mem->free(g_icon_cache[i].buf);
                g_icon_cache[i].buf = 0;
            }
        }
        g_icon_cache_n = 0;
    }
}

/* ---------------- Kartlar ---------------- */
static int ds_app_matches(const ds_app_t *a) {
    if (!ds_app_platform_ok(a)) return 0;
    if (!g_query[0] && !g_filter_cat[0]) return 1;
    int ok = 1;
    if (g_query[0])
        ok = dhas_ci(a->title, g_query) || dhas_ci(a->publisher, g_query) ||
             dhas_ci(a->category, g_query) || dhas_ci(a->id, g_query);
    if (ok && g_filter_cat[0]) ok = deq_ci(a->category, g_filter_cat);
    return ok;
}

static lv_obj_t *ds_action_row(lv_obj_t *parent, int idx, int h_dp) {
    ds_app_t *a = &g_apps[idx];
    int inst = 0, sys = 0;
    ds_pkg_state(a->id, &inst, &sys);
    int installing = (s_mob_installing_id[0] && deq_ci(s_mob_installing_id, a->id));

    lv_obj_t *br = lv_obj_create(parent);
    lv_obj_remove_style_all(br);
    lv_obj_set_size(br, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(br, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(br, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(br, ds_u(6), 0);
    lv_obj_set_scrollable(br, false);

    lv_font_t *bf = s_mob_mode ? (s_font_mob_desc ? s_font_mob_desc : s_font_small) : s_font_small;
    int bh = ds_u(h_dp);

    if (installing) {
        lv_obj_t *pb = ds_button(br, "Yükleniyor...", ADL_WARN, 0x111827u, ds_u(112), bh);
        if (bf) lv_obj_set_style_text_font(pb, bf, 0);
        lv_obj_set_clickable(pb, false);
    } else if (inst && sys) {
        lv_obj_t *ob = ds_button(br, "Aç", ADL_OK, 0xFFFFFF, ds_u(56), bh);
        if (bf) lv_obj_set_style_text_font(ob, bf, 0);
        lv_obj_add_event_cb(ob, ds_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
        ds_badge_pill(br, "Sistem (Korumalı)",
                      ds_dark_glass() ? 0x1E293Bu : ADL_SURFACE_2, 0x94A3B8u);
    } else if (inst) {
        lv_obj_t *ob = ds_button(br, "Aç", ADL_OK, 0xFFFFFF, ds_u(62), bh);
        if (bf) lv_obj_set_style_text_font(ob, bf, 0);
        lv_obj_add_event_cb(ob, ds_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);

        lv_obj_t *db = ds_button_ol(br, "Kaldır", ds_u(72), bh);
        if (bf) lv_obj_set_style_text_font(db, bf, 0);
        lv_obj_add_event_cb(db, ds_uninstall_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    } else if (!ds_app_platform_ok(a)) {
        ds_badge_pill(br, "Platform uyumsuz",
                      ds_dark_glass() ? 0x2B1B24u : ADL_SURFACE_2, ADL_DANGER);
    } else {
        lv_obj_t *ib = ds_button(br, s_mob_mode ? "Yükle" : "Kur", ADL_ACCENT, 0xFFFFFF, ds_u(78), bh);
        if (bf) lv_obj_set_style_text_font(ib, bf, 0);
        lv_obj_add_event_cb(ib, ds_install_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    }
    return br;
}

/* Arctian OS uygulama karti: radius = dk_s(20) */
static lv_obj_t *ds_card(lv_obj_t *parent, int idx) {
    ds_app_t *a = &g_apps[idx];
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, dk_s(244), LV_SIZE_CONTENT);
    ds_style_card(c, 20, 16);
    lv_obj_set_style_pad_row(c, dk_s(7), 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *top = lv_obj_create(c);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);

    (void)ds_app_icon(top, a, dk_s(36));

    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *sz = lv_label_create(top);
    lv_label_set_text(sz, sbuf);
    lv_obj_set_style_text_color(sz, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(sz, s_font_small, 0);

    lv_obj_t *t = lv_label_create(c);
    lv_label_set_text(t, a->title[0] ? a->title : a->id);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(t, lv_color_hex(ADL_TEXT), 0);

    lv_obj_t *cat = lv_label_create(c);
    lv_label_set_text_fmt(cat, "%s  -  v%s",
        a->category[0] ? a->category : "Genel",
        a->version[0] ? a->version : "-");
    lv_obj_set_width(cat, LV_PCT(100));
    lv_label_set_long_mode(cat, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(cat, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(cat, s_font_small, 0);

    lv_obj_t *br = ds_action_row(c, idx, 26);
    lv_obj_set_style_pad_top(br, dk_s(2), 0);

    lv_obj_add_event_cb(c, ds_detail_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return c;
}

static lv_obj_t *ds_section(lv_obj_t *parent, const char *title) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, title);
    lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT), 0);
    if (s_font_sec) lv_obj_set_style_text_font(l, s_font_sec, 0);
    lv_obj_set_style_pad_top(l, dk_s(14), 0);
    lv_obj_set_style_pad_bottom(l, dk_s(6), 0);
    return l;
}

static lv_obj_t *ds_grid(lv_obj_t *parent) {
    lv_obj_t *g = lv_obj_create(parent);
    lv_obj_remove_style_all(g);
    lv_obj_set_width(g, LV_PCT(100));
    lv_obj_set_height(g, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(g, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(g, dk_s(10), 0);
    lv_obj_set_style_pad_row(g, dk_s(10), 0);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    return g;
}

/* One cikan uygulama (Arctian OS hero karti) */
static lv_obj_t *ds_hero(lv_obj_t *parent, int idx) {
    ds_app_t *a = &g_apps[idx];
    lv_obj_t *hero = lv_obj_create(parent);
    lv_obj_remove_style_all(hero);
    lv_obj_set_size(hero, LV_PCT(100), LV_SIZE_CONTENT);
    ds_style_card(hero, 20, 20);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hero, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hero, dk_s(18), 0);
    lv_obj_remove_flag(hero, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ibox = lv_obj_create(hero);
    lv_obj_remove_style_all(ibox);
    lv_obj_set_size(ibox, dk_s(64), dk_s(64));
    lv_obj_set_style_radius(ibox, dk_s(18), 0);
    lv_obj_set_style_bg_color(ibox, lv_color_hex(ds_dark_glass() ? 0x1E293Bu : 0x2B3A5Cu), 0);
    lv_obj_set_style_bg_opa(ibox, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ibox, 1, 0);
    lv_obj_set_style_border_color(ibox, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(ibox, ds_opa_card_brd(), 0);
    lv_obj_t *ic = ds_app_icon(ibox, a, dk_s(36));
    if (ic) lv_obj_center(ic);

    lv_obj_t *col = lv_obj_create(hero);
    lv_obj_remove_style_all(col);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, dk_s(3), 0);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *kick = lv_label_create(col);
    lv_label_set_text(kick, "ÖNE ÇIKAN UYGULAMA");
    lv_obj_set_style_text_color(kick, lv_color_hex(0x7FA8F0), 0);
    if (s_font_small) lv_obj_set_style_text_font(kick, s_font_small, 0);
    lv_obj_set_style_text_letter_space(kick, 2, 0);

    lv_obj_t *ttl = lv_label_create(col);
    lv_label_set_text(ttl, a->title[0] ? a->title : a->id);
    lv_obj_set_width(ttl, LV_PCT(100));
    lv_label_set_long_mode(ttl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(ttl, lv_color_hex(ADL_TEXT), 0);
    if (s_font_big) lv_obj_set_style_text_font(ttl, s_font_big, 0);

    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *meta = lv_label_create(col);
    lv_label_set_text_fmt(meta, "%s  -  %s  -  v%s  -  %s",
        a->publisher[0] ? a->publisher : "Arctian",
        a->category[0] ? a->category : "Genel",
        a->version[0] ? a->version : "-",
        sbuf);
    lv_obj_set_style_text_color(meta, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(meta, s_font_small, 0);

    lv_obj_t *br = ds_action_row(col, idx, 28);
    lv_obj_set_style_pad_top(br, dk_s(4), 0);
    lv_obj_t *b2 = ds_button_ol(br, "Ayrıntılar", dk_s(88), dk_s(28));
    if (s_font_small) lv_obj_set_style_text_font(b2, s_font_small, 0);
    lv_obj_add_event_cb(b2, ds_detail_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return hero;
}

/* "Onerilenler" Arctian OS karti */
static lv_obj_t *ds_rec_card(lv_obj_t *parent, int idx) {
    ds_app_t *a = &g_apps[idx];
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    ds_style_card(c, 20, 16);
    lv_obj_set_style_pad_row(c, dk_s(6), 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);

    (void)ds_app_icon(c, a, dk_s(36));

    lv_obj_t *t = lv_label_create(c);
    lv_label_set_text(t, a->title[0] ? a->title : a->id);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(t, lv_color_hex(ADL_TEXT), 0);

    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *mt = lv_label_create(c);
    lv_label_set_text_fmt(mt, "%s  -  v%s  -  %s",
        a->category[0] ? a->category : "Genel",
        a->version[0] ? a->version : "-",
        sbuf);
    lv_obj_set_width(mt, LV_PCT(100));
    lv_label_set_long_mode(mt, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(mt, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(mt, s_font_small, 0);

    lv_obj_t *br = ds_action_row(c, idx, 26);
    lv_obj_set_style_pad_top(br, dk_s(2), 0);
    lv_obj_add_event_cb(c, ds_detail_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return c;
}

/* "Populer" listesi satiri */
static void ds_pop_row(lv_obj_t *parent, int idx, int rank) {
    ds_app_t *a = &g_apps[idx];
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), dk_s(52));
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, dk_s(10), 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(row, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(row, ds_dark_glass() ? 14 : 60, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *no = lv_label_create(row);
    lv_label_set_text_fmt(no, "%d", rank);
    lv_obj_set_style_text_color(no, lv_color_hex(ADL_TEXT_DIM), 0);
    lv_obj_set_width(no, dk_s(20));
    if (s_font_small) lv_obj_set_style_text_font(no, s_font_small, 0);

    (void)ds_app_icon(row, a, dk_s(30));

    lv_obj_t *col = lv_obj_create(row);
    lv_obj_remove_style_all(col);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(col, 0, 0);
    lv_obj_set_style_pad_row(col, 1, 0);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(col);
    lv_label_set_text(t, a->title[0] ? a->title : a->id);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(t, lv_color_hex(ADL_TEXT), 0);

    lv_obj_t *mt = lv_label_create(col);
    lv_label_set_text_fmt(mt, "%s  -  %s",
        a->category[0] ? a->category : "Genel",
        a->publisher[0] ? a->publisher : "-");
    lv_obj_set_width(mt, LV_PCT(100));
    lv_label_set_long_mode(mt, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(mt, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(mt, s_font_small, 0);

    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *sz = lv_label_create(row);
    lv_label_set_text(sz, sbuf);
    lv_obj_set_width(sz, dk_s(72));
    lv_label_set_long_mode(sz, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(sz, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(sz, s_font_small, 0);

    (void)ds_action_row(row, idx, 28);

    lv_obj_add_event_cb(row, ds_detail_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
}

/* ---------------- Sayfalar ---------------- */
static void ds_page_home(void) {
    if (!g_feed_ok) {
        ds_load_offline_catalog();
    }

    int vis[DS_MAX_APPS];
    int vis_n = 0;
    for (int i = 0; i < g_app_count; i++) {
        if (ds_app_platform_ok(&g_apps[i])) vis[vis_n++] = i;
    }

    if (vis_n == 0) {
        ds_section(g_content, "MAĞAZA");
        lv_obj_t *m = lv_label_create(g_content);
        lv_label_set_text(m, "Bu platform için uyumlu uygulama yok.");
        lv_obj_set_style_text_color(m, lv_color_hex(ADL_TEXT_DIM), 0);
        return;
    }

    /* 1. One cikan uygulama */
    ds_hero(g_content, vis[0]);

    /* 2. Onerilenler: uc esit kart + tiklanabilir "Tumunu gor >" */
    if (vis_n > 1) {
        lv_obj_t *hdr = lv_obj_create(g_content);
        lv_obj_remove_style_all(hdr);
        lv_obj_set_size(hdr, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_top(hdr, dk_s(10), 0);
        lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *ht = lv_label_create(hdr);
        lv_label_set_text(ht, "Önerilenler");
        lv_obj_set_style_text_color(ht, lv_color_hex(ADL_TEXT), 0);
        if (s_font_sec) lv_obj_set_style_text_font(ht, s_font_sec, 0);
        lv_obj_t *more = lv_label_create(hdr);
        lv_label_set_text(more, "Tümünü gör >");
        lv_obj_set_style_text_color(more, lv_color_hex(0x7FA8F0), 0);
        if (s_font_small) lv_obj_set_style_text_font(more, s_font_small, 0);
        lv_obj_add_flag(more, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(more, ds_cat_cb, LV_EVENT_CLICKED, (void *)"");

        lv_obj_t *row = lv_obj_create(g_content);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, dk_s(10), 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        int n = vis_n < 4 ? vis_n : 4;
        for (int i = 1; i < n; i++) ds_rec_card(row, vis[i]);
    }

    /* 3. Populer: uygulamalarin sirali listesi (ilk alti) */
    if (vis_n > 0) {
        ds_section(g_content, "Popüler");
        lv_obj_t *col = lv_obj_create(g_content);
        lv_obj_remove_style_all(col);
        lv_obj_set_size(col, LV_PCT(100), LV_SIZE_CONTENT);
        ds_style_card(col, 20, 14);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);
        int rank = 1;
        int lim = vis_n < 6 ? vis_n : 6;
        for (int i = 0; i < lim; i++) ds_pop_row(col, vis[i], rank++);
    }

    /* 4. Tum Ring-3 & Ofis uygulamalari izgarasi */
    ds_section(g_content, "Tüm Uygulamalar");
    lv_obj_t *grid = ds_grid(g_content);
    for (int i = 0; i < vis_n; i++) ds_card(grid, vis[i]);
}

static void ds_page_search(void) {
    /* Arama kutusu arac satirinda yasar (spec: tek arama kutusu);
     * bu sayfa yalnizca sonuclari gosterir. */
    if (g_search_ta && g_query[0]) lv_textarea_set_text(g_search_ta, g_query);

    ds_section(g_content, g_query[0] ? "Sonuçlar" : "Tüm Uygulamalar");
    lv_obj_t *grid = ds_grid(g_content);
    int shown = 0;
    for (int i = 0; i < g_app_count; i++) {
        if (!ds_app_matches(&g_apps[i])) continue;
        ds_card(grid, i);
        shown++;
    }
    if (shown == 0) {
        lv_obj_t *m = lv_label_create(g_content);
        lv_label_set_text(m, "Sonuç bulunamadı.");
        lv_obj_set_style_text_color(m, lv_color_hex(ADL_TEXT_DIM), 0);
    }
}

static lv_obj_t *ds_cat_pill(lv_obj_t *parent, const char *txt, int active) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, LV_SIZE_CONTENT, dk_s(32));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(active ? ADL_ACCENT : ds_col_card()), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, active ? 0 : 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(b, ds_opa_card_brd(), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, dk_s(14), 0);
    lv_obj_set_style_pad_ver(b, dk_s(4), 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(active ? 0xFFFFFFu : ADL_TEXT), 0);
    if (s_font_small) lv_obj_set_style_text_font(l, s_font_small, 0);
    lv_obj_center(l);
    return b;
}

static void ds_page_cats(void) {
    ds_section(g_content, "Kategoriler");
    lv_obj_t *row = lv_obj_create(g_content);
    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(row, dk_s(8), 0);
    lv_obj_set_style_pad_row(row, dk_s(8), 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *all = ds_cat_pill(row, "Tümü", g_filter_cat[0] == 0);
    lv_obj_add_event_cb(all, ds_cat_cb, LV_EVENT_CLICKED, (void *)"");

    /* Kategorileri katalogdan topla (tekil, yalniz uyumlu platform). */
    for (int i = 0; i < g_app_count; i++) {
        if (!ds_app_platform_ok(&g_apps[i])) continue;
        const char *cat = g_apps[i].category[0] ? g_apps[i].category : "Genel";
        int seen = 0;
        for (int j = 0; j < i; j++) {
            if (!ds_app_platform_ok(&g_apps[j])) continue;
            const char *cj = g_apps[j].category[0] ? g_apps[j].category : "Genel";
            if (deq_ci(cj, cat)) { seen = 1; break; }
        }
        if (seen) continue;
        lv_obj_t *b = ds_cat_pill(row, cat, deq_ci(g_filter_cat, cat));
        /* user_data: kalici isaretci gerekir; g_apps icindeki kategori dizisi sabit. */
        lv_obj_add_event_cb(b, ds_cat_cb, LV_EVENT_CLICKED, (void *)cat);
    }

    ds_section(g_content, g_filter_cat[0] ? g_filter_cat : "Tüm Uygulamalar");
    lv_obj_t *grid = ds_grid(g_content);
    for (int i = 0; i < g_app_count; i++) {
        if (!ds_app_matches(&g_apps[i])) continue;
        ds_card(grid, i);
    }
}

static ds_app_t *ds_find_feed(const char *id) {
    for (int i = 0; i < g_app_count; i++) if (deq_ci(g_apps[i].id, id)) return &g_apps[i];
    return 0;
}

static void ds_page_lib(void) {
    int cnt = arctian_store && arctian_store->count_installed
              ? arctian_store->count_installed() : 0;
    ds_section(g_content, "Kitaplığım");
    if (cnt == 0) {
        lv_obj_t *m = lv_label_create(g_content);
        lv_label_set_text(m, "Henüz yüklü uygulama yok.");
        lv_obj_set_style_text_color(m, lv_color_hex(ADL_TEXT_DIM), 0);
        return;
    }
    lv_obj_t *list = lv_obj_create(g_content);
    lv_obj_remove_style_all(list);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_height(list, LV_SIZE_CONTENT);
    ds_style_card(list, 20, 14);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < cnt; i++) {
        const char *id = arctian_store->installed_id(i);
        if (!id) continue;
        const char *title = arctian_store->installed_title(i);
        const char *ver = arctian_store->installed_version_at(i);
        ds_app_t *fa = ds_find_feed(id);

        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), dk_s(52));
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, dk_s(10), 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(ds_col_card_brd()), 0);
        lv_obj_set_style_border_opa(row, ds_dark_glass() ? 14 : 60, 0);

        (void)(fa ? ds_app_icon(row, fa, dk_s(30))
                  : ds_tile(row, title ? title : id, ds_color_for(id), dk_s(30), dk_s(7)));

        lv_obj_t *col = lv_obj_create(row);
        lv_obj_remove_style_all(col);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(col, 0, 0);
        lv_obj_set_style_pad_row(col, 1, 0);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *tl = lv_label_create(col);
        lv_label_set_text(tl, title ? title : id);
        lv_obj_set_style_text_color(tl, lv_color_hex(ADL_TEXT), 0);
        lv_obj_set_width(tl, LV_PCT(100));
        lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);

        lv_obj_t *vl = lv_label_create(col);
        lv_label_set_text_fmt(vl, "Sürüm %s", ver && ver[0] ? ver : "-");
        lv_obj_set_style_text_color(vl, lv_color_hex(ADL_TEXT_DIM), 0);
        if (s_font_small) lv_obj_set_style_text_font(vl, s_font_small, 0);

        lv_obj_t *ob = ds_button(row, "Aç", ADL_OK, 0xFFFFFF, dk_s(56), dk_s(28));
        if (s_font_small) lv_obj_set_style_text_font(ob, s_font_small, 0);
        lv_obj_add_event_cb(ob, ds_open_id_cb, LV_EVENT_CLICKED, (void *)id);

        if (ds_is_system(id)) {
            ds_badge_pill(row, "Sistem (Korumalı)",
                          ds_dark_glass() ? 0x1E293Bu : ADL_SURFACE_2, 0x94A3B8u);
        } else {
            lv_obj_t *db = ds_button_ol(row, "Kaldır", dk_s(72), dk_s(28));
            if (s_font_small) lv_obj_set_style_text_font(db, s_font_small, 0);
            lv_obj_add_event_cb(db, ds_uninstall_id_cb, LV_EVENT_CLICKED, (void *)id);
        }
    }
}

static void ds_page_updates(void) {
    lv_obj_t *hdr = lv_obj_create(g_content);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_bottom(hdr, 6, 0);
    lv_obj_t *ht = lv_label_create(hdr);
    lv_label_set_text(ht, "Güncellemeler");
    lv_obj_set_style_text_color(ht, lv_color_hex(ADL_TEXT), 0);
    if (s_font_sec) lv_obj_set_style_text_font(ht, s_font_sec, 0);
    lv_obj_t *rb = ds_button_ol(hdr, "Yenile", dk_s(80), dk_s(28));
    if (s_font_small) lv_obj_set_style_text_font(rb, s_font_small, 0);
    lv_obj_add_event_cb(rb, ds_refresh_cb, LV_EVENT_CLICKED, 0);

    int cnt = arctian_store && arctian_store->count_installed
              ? arctian_store->count_installed() : 0;
    int found = 0;
    lv_obj_t *grid = ds_grid(g_content);
    for (int i = 0; i < cnt; i++) {
        const char *id = arctian_store->installed_id(i);
        if (!id) continue;
        const char *iver = arctian_store->installed_version_at(i);
        ds_app_t *fa = ds_find_feed(id);
        if (!fa || !ds_app_platform_ok(fa)) continue;
        if (fa->version[0] && !deq(iver ? iver : "", fa->version)) {
            ds_card(grid, (int)(fa - g_apps));
            found++;
        }
    }
    if (!found) {
        lv_obj_t *m = lv_label_create(g_content);
        lv_label_set_text(m, "Tüm uygulamalar güncel.");
        lv_obj_set_style_text_color(m, lv_color_hex(ADL_OK), 0);
    }
}

/* ---------------- Arka plan islemleri ---------------- */
static void ds_wall_fname(const char *id, char *out, int cap) {
    dcpy(out, cap, id);
    dcat(out, cap, ".wp");
}
static int ds_wall_installed(const char *id) {
    if (!s_asi || !s_asi->fs || !s_asi->fs->find) return 0;
    char fn[40];
    ds_wall_fname(id, fn, sizeof(fn));
    return s_asi->fs->find(0, fn) != 0;
}
static const char *ds_wall_active_name(void) {
    return (arctian_store && arctian_store->wallpaper_name)
           ? arctian_store->wallpaper_name() : "";
}
static void ds_wall_apply_file(const char *fn) {
    if (!arctian_store || !arctian_store->set_wallpaper) return;
    int r = arctian_store->set_wallpaper(fn);
    ds_status(r == 0 ? "Arka plan uygulandi" : "Arka plan uygulanamadi",
              r == 0 ? ADL_OK : ADL_DANGER);
    ds_render_now();
    ds_rebuild();
}
static void ds_wall_default(void) {
    if (arctian_store && arctian_store->set_wallpaper) {
        arctian_store->set_wallpaper("");
        ds_status("Varsayilan arka plan", ADL_OK);
    }
    ds_render_now();
    ds_rebuild();
}
/* Arka plan indirme: ag + disk yazimi fiber'de, uygulama (UI) done'da. */
static int  g_wall_dl_idx = -1;
static char g_wall_dl_url[DS_IMG_MAX + DS_URL_MAX];
static char g_wall_dl_fn[40];
static uint32_t g_wall_dl_len = 0;
static int  g_wall_dl_rc = -1;

static void ds_wall_dl_work(void *u) {
    (void)u;
    g_wall_dl_rc = -1;
    g_wall_dl_len = 0;
    g_wall_dl_fn[0] = 0;

    uint32_t len = 0;
    int r = s_asi->net->download(g_wall_dl_url, g_dl_buf, g_dl_cap, &len);
    if (r != 0 || len < 8 || len > DS_WP_MAX) return;

    if (!s_asi->fs || !s_asi->fs->create) return;
    ds_wall_fname(g_walls[g_wall_dl_idx].id, g_wall_dl_fn, sizeof(g_wall_dl_fn));
    void *h = s_asi->fs->create(0, g_wall_dl_fn, 0);
    if (!h || s_asi->fs->write(h, g_dl_buf, len) != 0) { g_wall_dl_fn[0] = 0; return; }

    g_wall_dl_len = len;
    g_wall_dl_rc = 0;
}

static void ds_wall_dl_done(void *u) {
    (void)u;
    if (g_wall_dl_fn[0] && g_wall_dl_rc == 0) {
        ds_wall_apply_file(g_wall_dl_fn);
        return;
    }
    if (!s_asi->fs || !s_asi->fs->create) ds_status("AFS yok", ADL_DANGER);
    else if (!g_dl_buf) ds_status("Bellek yok", ADL_DANGER);
    else ds_status("Indirilemedi veya cok buyuk", ADL_DANGER);
    ds_render_now();
}

static void ds_wall_download(int idx) {
    if (idx < 0 || idx >= g_wall_count) return;
    ds_wall_t *w = &g_walls[idx];
    if (!w->img[0]) { ds_status("Gorsel adresi yok", ADL_DANGER); ds_render_now(); return; }
    if (!s_asi || !s_asi->net || !s_asi->net->download) {
        ds_status("Ag indirme API yok", ADL_DANGER); ds_render_now(); return;
    }
    if (!g_dl_buf) {
        g_dl_buf = (uint8_t *)s_asi->mem->alloc(DS_WP_MAX + DS_WP_SLACK);
        g_dl_cap = g_dl_buf ? (DS_WP_MAX + DS_WP_SLACK) : 0;
    }
    if (!g_dl_buf) { ds_status("Bellek yok", ADL_DANGER); ds_render_now(); return; }

    g_wall_dl_idx = idx;
    ds_make_url(g_wall_dl_url, sizeof(g_wall_dl_url), w->img);
    g_wall_dl_rc = -1;
    g_wall_dl_len = 0;
    g_wall_dl_fn[0] = 0;
    ds_status("Indiriliyor...", ADL_WARN);
    ds_render_now();

    if (!ds_async(ds_wall_dl_work, ds_wall_dl_done, 0)) {
        ds_wall_dl_work(0);
        ds_wall_dl_done(0);
    }
}
static void ds_wall_remove_file(const char *fn) {
    if (!s_asi || !s_asi->fs || !s_asi->fs->remove) return;
    const char *act = ds_wall_active_name();
    int was_active = (act && act[0] && deq(act, fn));
    s_asi->fs->remove(fn);
    if (was_active && arctian_store && arctian_store->set_wallpaper)
        arctian_store->set_wallpaper("");
    ds_status("Kaldirildi", ADL_OK);
    ds_render_now();
    ds_rebuild();
}

static void ds_wall_default_cb(lv_event_t *e) { (void)e; ds_wall_default(); }
static void ds_wall_inst_apply_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx >= 0 && idx < g_inst_wp_count) ds_wall_apply_file(g_inst_wp[idx]);
}
static void ds_wall_inst_remove_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx >= 0 && idx < g_inst_wp_count) ds_wall_remove_file(g_inst_wp[idx]);
}
static void ds_wall_download_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ds_wall_download(idx);
}
static void ds_wall_store_apply_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_wall_count) return;
    char fn[40];
    ds_wall_fname(g_walls[idx].id, fn, sizeof(fn));
    ds_wall_apply_file(fn);
}
static void ds_wall_store_remove_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_wall_count) return;
    char fn[40];
    ds_wall_fname(g_walls[idx].id, fn, sizeof(fn));
    ds_wall_remove_file(fn);
}
static void ds_wall_refresh_cb(lv_event_t *e) {
    (void)e;
    ds_status("Yenileniyor...", ADL_WARN);
    ds_render_now();
    ds_walls_fetch();
}

static void ds_page_walls(void) {
    ds_section(g_content, "Arka Planlar");

    lv_obj_t *bar = lv_obj_create(g_content);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), 44);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 8, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *def = ds_button_ol(bar, "Varsayilan", 140, 38);
    lv_obj_add_event_cb(def, ds_wall_default_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *ref = ds_button(bar, "Yenile", ADL_ACCENT, 0xFFFFFF, 110, 38);
    lv_obj_add_event_cb(ref, ds_wall_refresh_cb, LV_EVENT_CLICKED, 0);

    const char *act = ds_wall_active_name();
    lv_obj_t *actl = lv_label_create(g_content);
    lv_label_set_text_fmt(actl, "Aktif: %s",
                          (act && act[0]) ? act : "Varsayilan (gomulu)");
    lv_obj_set_style_text_color(actl, lv_color_hex(ADL_TEXT_DIM), 0);

    /* Yuklu (.wp) arka planlar (AFS) */
    g_inst_wp_count = 0;
    if (s_asi && s_asi->fs && s_asi->fs->count && s_asi->fs->name) {
        int n = s_asi->fs->count();
        for (int i = 0; i < n && g_inst_wp_count < DS_MAX_WALLS; i++) {
            const char *nm = s_asi->fs->name(i);
            int l = nm ? dlen(nm) : 0;
            if (l < 4) continue;
            if (!(nm[l - 3] == '.' && dlow(nm[l - 2]) == 'w' && dlow(nm[l - 1]) == 'p'))
                continue;
            dcpy(g_inst_wp[g_inst_wp_count], 40, nm);
            g_inst_wp_count++;
        }
    }

    ds_section(g_content, "Yuklu Arka Planlar");
    if (g_inst_wp_count == 0) {
        lv_obj_t *m = lv_label_create(g_content);
        lv_label_set_text(m, "Henuz indirilmis arka plan yok.");
        lv_obj_set_style_text_color(m, lv_color_hex(ADL_TEXT_DIM), 0);
    } else {
        lv_obj_t *list = lv_obj_create(g_content);
        lv_obj_remove_style_all(list);
        lv_obj_set_width(list, LV_PCT(100));
        lv_obj_set_height(list, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(list, 6, 0);
        lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLLABLE);
        for (int i = 0; i < g_inst_wp_count; i++) {
            lv_obj_t *row = lv_obj_create(list);
            lv_obj_remove_style_all(row);
            lv_obj_set_size(row, LV_PCT(100), 60);
            lv_obj_set_style_radius(row, 20, 0);
            lv_obj_set_style_bg_color(row, lv_color_hex(ADL_SURFACE_2), 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_color(row, lv_color_hex(ds_col_card_brd()), 0);
            lv_obj_set_style_border_opa(row, ds_opa_card_brd(), 0);
            lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t *tile = ds_tile(row, g_inst_wp[i], ds_color_for(g_inst_wp[i]), 40, 8);
            lv_obj_align(tile, LV_ALIGN_LEFT_MID, 10, 0);
            lv_obj_t *tl = lv_label_create(row);
            lv_label_set_text(tl, g_inst_wp[i]);
            lv_obj_set_style_text_color(tl, lv_color_hex(ADL_TEXT), 0);
            lv_obj_align(tl, LV_ALIGN_LEFT_MID, 62, 0);
            int isact = (act && act[0] && deq(act, g_inst_wp[i]));
            lv_obj_t *ab = ds_button(row, isact ? "Aktif" : "Uygula",
                                     isact ? ADL_OK : ADL_ACCENT, 0xFFFFFF, 92, 34);
            lv_obj_align(ab, LV_ALIGN_RIGHT_MID, -100, 0);
            if (!isact)
                lv_obj_add_event_cb(ab, ds_wall_inst_apply_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_obj_t *rb = ds_button(row, "Kaldir", ADL_DANGER, 0xFFFFFF, 84, 34);
            lv_obj_align(rb, LV_ALIGN_RIGHT_MID, -10, 0);
            lv_obj_add_event_cb(rb, ds_wall_inst_remove_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }
    }

    /* Magazadan indirilebilir arka planlar */
    ds_section(g_content, "Magazadan");
    if (!g_wall_ok) {
        lv_obj_t *m = lv_label_create(g_content);
        lv_obj_set_width(m, LV_PCT(96));
        lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
        lv_label_set_text(m, "Çevrimiçi arka plan beslemesi bağlı değil. Yerel .wp dosyaları kullanılabilir.");
        lv_obj_set_style_text_color(m, lv_color_hex(ADL_TEXT_DIM), 0);
        return;
    }
    for (int i = 0; i < g_wall_count; i++) {
        ds_wall_t *w = &g_walls[i];
        lv_obj_t *row = lv_obj_create(g_content);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 68);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(ADL_SURFACE_2), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(ds_col_card_brd()), 0);
        lv_obj_set_style_border_opa(row, ds_opa_card_brd(), 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *tile = ds_tile(row, w->title[0] ? w->title : w->id,
                                 ds_color_for(w->id), 44, 8);
        lv_obj_align(tile, LV_ALIGN_LEFT_MID, 10, 0);
        lv_obj_t *tl = lv_label_create(row);
        lv_label_set_text(tl, w->title[0] ? w->title : w->id);
        lv_obj_set_width(tl, 300);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_color(tl, lv_color_hex(ADL_TEXT), 0);
        lv_obj_align(tl, LV_ALIGN_LEFT_MID, 66, -10);
        lv_obj_t *sl = lv_label_create(row);
        lv_label_set_text_fmt(sl, "%s  -  %s B",
                              w->author[0] ? w->author : "Arctian",
                              w->size[0] ? w->size : "?");
        lv_obj_set_style_text_color(sl, lv_color_hex(ADL_TEXT_DIM), 0);
        lv_obj_align(sl, LV_ALIGN_LEFT_MID, 66, 12);
        int inst = ds_wall_installed(w->id);
        lv_obj_t *ab = ds_button(row, inst ? "Uygula" : "Indir",
                                 inst ? ADL_OK : ADL_ACCENT, 0xFFFFFF, 96, 36);
        lv_obj_align(ab, LV_ALIGN_RIGHT_MID, -104, 0);
        if (inst)
            lv_obj_add_event_cb(ab, ds_wall_store_apply_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        else
            lv_obj_add_event_cb(ab, ds_wall_download_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        if (inst) {
            lv_obj_t *rb = ds_button(row, "Kaldir", ADL_DANGER, 0xFFFFFF, 84, 36);
            lv_obj_align(rb, LV_ALIGN_RIGHT_MID, -12, 0);
            lv_obj_add_event_cb(rb, ds_wall_store_remove_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }
    }
}

static lv_obj_t *ds_mob_icon_badge(lv_obj_t *parent, const ds_app_t *a,
                                   const char *fallback_name, uint32_t col, int box_dp);

static void ds_mob_page_detail(void) {
    int idx = g_detail_idx;
    if (idx < 0 || idx >= g_app_count) { g_page = PAGE_HOME; return; }
    ds_app_t *a = &g_apps[idx];
    uint32_t col = ds_color_for(a->id);

    /* Ust geri satiri */
    lv_obj_t *nav_row = lv_obj_create(g_content);
    lv_obj_remove_style_all(nav_row);
    lv_obj_set_size(nav_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(nav_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nav_row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(nav_row, false);

    lv_obj_t *back = ds_button(nav_row, "< Geri", ds_mob_elev2(), ds_mob_accent(), ds_u(82), ds_u(32));
    if (s_font_mob_desc) lv_obj_set_style_text_font(back, s_font_mob_desc, 0);
    lv_obj_add_event_cb(back, ds_back_cb, LV_EVENT_CLICKED, 0);

    ds_badge_pill(nav_row, a->category[0] ? a->category : "Uygulama",
                  ds_mob_elev1(), ds_mob_txt_sec());

    /* Uygulama ust baslik blogu (buyuk squircle ikon + isim + butonlar) */
    lv_obj_t *top = lv_obj_create(g_content);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(top, ds_u(4), 0);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, ds_u(14), 0);
    lv_obj_set_scrollable(top, false);

    ds_mob_icon_badge(top, a, a->id, col, 78);

    lv_obj_t *col_info = lv_obj_create(top);
    lv_obj_remove_style_all(col_info);
    lv_obj_set_flex_grow(col_info, 1);
    lv_obj_set_height(col_info, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(col_info, ds_u(3), 0);
    lv_obj_set_flex_flow(col_info, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(col_info, false);

    lv_obj_t *t = lv_label_create(col_info);
    lv_label_set_text(t, a->title[0] ? a->title : a->id);
    lv_obj_set_style_text_color(t, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_hero) lv_obj_set_style_text_font(t, s_font_mob_hero, 0);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);

    lv_obj_t *pub = lv_label_create(col_info);
    lv_label_set_text(pub, a->publisher[0] ? a->publisher : "Arctian");
    lv_obj_set_style_text_color(pub, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_desc) lv_obj_set_style_text_font(pub, s_font_mob_desc, 0);
    lv_obj_set_width(pub, LV_PCT(100));
    lv_label_set_long_mode(pub, LV_LABEL_LONG_DOT);

    lv_obj_t *act_wrap = ds_action_row(col_info, idx, 32);
    lv_obj_set_style_pad_top(act_wrap, ds_u(6), 0);

    /* Yatay metrik seridi (4 sutun, ust-alt ince cizgi) */
    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *metrics = lv_obj_create(g_content);
    lv_obj_remove_style_all(metrics);
    lv_obj_set_size(metrics, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_border_width(metrics, 1, 0);
    lv_obj_set_style_border_side(metrics, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(metrics, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(metrics, ds_mob_brd_opa(), 0);
    lv_obj_set_style_pad_ver(metrics, ds_u(10), 0);
    lv_obj_set_flex_flow(metrics, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(metrics, LV_FLEX_ALIGN_SPACE_AROUND,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(metrics, false);

    const char *m_lbls[4] = { "BİÇİM", "SÜRÜM", "BOYUT", "PLATFORM" };
    const char *m_vals[4] = {
        ".WLF",
        a->version[0] ? a->version : "-",
        sbuf,
        DS_ARCH_STR
    };
    for (int m = 0; m < 4; m++) {
        lv_obj_t *cell = lv_obj_create(metrics);
        lv_obj_remove_style_all(cell);
        lv_obj_set_flex_grow(cell, 1);
        lv_obj_set_height(cell, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(cell, ds_u(2), 0);
        if (m < 3) {
            lv_obj_set_style_border_width(cell, 1, 0);
            lv_obj_set_style_border_side(cell, LV_BORDER_SIDE_RIGHT, 0);
            lv_obj_set_style_border_color(cell, lv_color_hex(ds_mob_brd_col()), 0);
            lv_obj_set_style_border_opa(cell, ds_mob_brd_opa(), 0);
        }
        lv_obj_set_scrollable(cell, false);

        lv_obj_t *ml = lv_label_create(cell);
        lv_label_set_text(ml, m_lbls[m]);
        lv_obj_set_style_text_color(ml, lv_color_hex(ds_mob_txt_sec()), 0);
        if (s_font_mob_small) lv_obj_set_style_text_font(ml, s_font_mob_small, 0);

        lv_obj_t *mv = lv_label_create(cell);
        lv_label_set_text(mv, m_vals[m]);
        lv_obj_set_style_text_color(mv, lv_color_hex(ds_mob_txt()), 0);
        if (s_font_mob_title) lv_obj_set_style_text_font(mv, s_font_mob_title, 0);
    }

    if (g_confirm_idx == idx) {
        lv_obj_t *cbox = lv_obj_create(g_content);
        lv_obj_remove_style_all(cbox);
        lv_obj_set_size(cbox, LV_PCT(100), LV_SIZE_CONTENT);
        ds_style_card(cbox, 20, 14);
        lv_obj_set_flex_flow(cbox, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(cbox, ds_u(10), 0);
        lv_obj_set_scrollable(cbox, false);

        lv_obj_t *warn = lv_label_create(cbox);
        lv_obj_set_width(warn, LV_PCT(100));
        lv_label_set_long_mode(warn, LV_LABEL_LONG_WRAP);
        lv_label_set_text_fmt(warn,
            "Kurulum onayı — İstenen izinler: %s. RSA-2048 imzası doğrulanarak kurulacak.",
            a->perm);
        lv_obj_set_style_text_color(warn, lv_color_hex(ADL_WARN), 0);
        if (s_font_mob_desc) lv_obj_set_style_text_font(warn, s_font_mob_desc, 0);

        lv_obj_t *brow = lv_obj_create(cbox);
        lv_obj_remove_style_all(brow);
        lv_obj_set_size(brow, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(brow, ds_u(10), 0);
        lv_obj_set_scrollable(brow, false);

        lv_obj_t *yes = ds_button(brow, "Onayla ve Kur", ADL_OK, 0xFFFFFF, ds_u(148), ds_u(36));
        if (s_font_mob_desc) lv_obj_set_style_text_font(yes, s_font_mob_desc, 0);
        lv_obj_add_event_cb(yes, ds_confirm_yes_cb, LV_EVENT_CLICKED, 0);
        lv_obj_t *no = ds_button(brow, "Vazgeç", ds_mob_elev2(), ds_mob_txt(), ds_u(96), ds_u(36));
        if (s_font_mob_desc) lv_obj_set_style_text_font(no, s_font_mob_desc, 0);
        lv_obj_add_event_cb(no, ds_confirm_no_cb, LV_EVENT_CLICKED, 0);
    }

    /* Onizleme / Paket karti */
    lv_obj_t *pvw = lv_obj_create(g_content);
    lv_obj_remove_style_all(pvw);
    lv_obj_set_size(pvw, LV_PCT(100), ds_u(118));
    lv_obj_set_style_radius(pvw, ds_mob_radius(20), 0);
    lv_obj_set_style_bg_color(pvw, lv_color_hex(ds_dark_glass() ? 0x101828u : 0xEFF6FFu), 0);
    lv_obj_set_style_bg_grad_color(pvw, lv_color_hex(ds_dark_glass() ? 0x1E293Bu : 0xDBEAFEu), 0);
    lv_obj_set_style_bg_grad_dir(pvw, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_bg_opa(pvw, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pvw, 1, 0);
    lv_obj_set_style_border_color(pvw, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(pvw, ds_mob_brd_opa(), 0);
    lv_obj_set_style_pad_all(pvw, ds_u(14), 0);
    lv_obj_set_flex_flow(pvw, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pvw, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(pvw, false);

    lv_obj_t *pvw_top = lv_label_create(pvw);
    lv_label_set_text(pvw_top, "ROCA .WLF PAKET DOĞRULAMASI");
    lv_obj_set_style_text_color(pvw_top, lv_color_hex(ds_mob_accent()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(pvw_top, s_font_mob_small, 0);

    lv_obj_t *pvw_mid = lv_label_create(pvw);
    lv_label_set_text(pvw_mid, "Ring-3 izole çalıştırma ve RSA-2048 imza denetimi etkin");
    lv_obj_set_width(pvw_mid, LV_PCT(100));
    lv_label_set_long_mode(pvw_mid, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(pvw_mid, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(pvw_mid, s_font_mob_title, 0);

    lv_obj_t *pvw_bot = lv_label_create(pvw);
    lv_label_set_text(pvw_bot, DS_PLAT_BADGE);
    lv_obj_set_style_text_color(pvw_bot, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(pvw_bot, s_font_mob_small, 0);

    /* Aciklama ve Dogrulanmis Gelistirici karti */
    lv_obj_t *dcard = lv_obj_create(g_content);
    lv_obj_remove_style_all(dcard);
    lv_obj_set_size(dcard, LV_PCT(100), LV_SIZE_CONTENT);
    ds_style_card(dcard, 20, 14);
    lv_obj_set_flex_flow(dcard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(dcard, ds_u(8), 0);
    lv_obj_set_scrollable(dcard, false);

    lv_obj_t *dh = lv_label_create(dcard);
    lv_label_set_text(dh, "Açıklama");
    lv_obj_set_style_text_color(dh, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(dh, s_font_mob_title, 0);

    lv_obj_t *d = lv_label_create(dcard);
    lv_obj_set_width(d, LV_PCT(100));
    lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
    lv_label_set_text(d, a->desc[0] ? a->desc : "Açıklama yok.");
    lv_obj_set_style_text_color(d, lv_color_hex(ds_mob_txt_body()), 0);
    if (s_font_mob_desc) lv_obj_set_style_text_font(d, s_font_mob_desc, 0);

    lv_obj_t *dev_row = lv_obj_create(dcard);
    lv_obj_remove_style_all(dev_row);
    lv_obj_set_size(dev_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(dev_row, ds_mob_radius(12), 0);
    lv_obj_set_style_bg_color(dev_row, lv_color_hex(ds_mob_elev2()), 0);
    lv_obj_set_style_bg_opa(dev_row, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(dev_row, ds_u(12), 0);
    lv_obj_set_style_pad_ver(dev_row, ds_u(9), 0);
    lv_obj_set_flex_flow(dev_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dev_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(dev_row, false);

    lv_obj_t *dev_l = lv_label_create(dev_row);
    lv_label_set_text_fmt(dev_l, "%s · Doğrulanmış Geliştirici",
                          a->publisher[0] ? a->publisher : "Arctian");
    lv_obj_set_style_text_color(dev_l, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(dev_l, s_font_mob_small, 0);

    ds_badge_pill(dev_row, "Roca", ds_mob_elev3(), ds_mob_accent());

    if (a->perm[0]) {
        lv_obj_t *pcard = lv_obj_create(g_content);
        lv_obj_remove_style_all(pcard);
        lv_obj_set_size(pcard, LV_PCT(100), LV_SIZE_CONTENT);
        ds_style_card(pcard, 20, 14);
        lv_obj_set_flex_flow(pcard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(pcard, ds_u(4), 0);
        lv_obj_set_scrollable(pcard, false);

        lv_obj_t *ph = lv_label_create(pcard);
        lv_label_set_text(ph, "İstenen İzinler");
        lv_obj_set_style_text_color(ph, lv_color_hex(ds_mob_txt()), 0);
        if (s_font_mob_title) lv_obj_set_style_text_font(ph, s_font_mob_title, 0);

        lv_obj_t *p = lv_label_create(pcard);
        lv_obj_set_width(p, LV_PCT(100));
        lv_label_set_long_mode(p, LV_LABEL_LONG_WRAP);
        lv_label_set_text_fmt(p, "%s", a->perm);
        lv_obj_set_style_text_color(p, lv_color_hex(ADL_WARN), 0);
        if (s_font_mob_desc) lv_obj_set_style_text_font(p, s_font_mob_desc, 0);
    }
}

static void ds_page_detail(void) {
    if (s_mob_mode) { ds_mob_page_detail(); return; }
    int idx = g_detail_idx;
    if (idx < 0 || idx >= g_app_count) { g_page = PAGE_HOME; ds_page_home(); return; }
    ds_app_t *a = &g_apps[idx];

    lv_obj_t *back = ds_button_ol(g_content, "< Geri", dk_s(82), dk_s(30));
    if (s_font_small) lv_obj_set_style_text_font(back, s_font_small, 0);
    lv_obj_add_event_cb(back, ds_back_cb, LV_EVENT_CLICKED, 0);

    /* Baslik paneli (Arctian OS hero karti) */
    lv_obj_t *head = lv_obj_create(g_content);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    ds_style_card(head, 20, 20);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, dk_s(20), 0);
    lv_obj_remove_flag(head, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ibox = lv_obj_create(head);
    lv_obj_remove_style_all(ibox);
    lv_obj_set_size(ibox, dk_s(84), dk_s(84));
    lv_obj_set_style_radius(ibox, dk_s(18), 0);
    lv_obj_set_style_bg_color(ibox, lv_color_hex(ds_dark_glass() ? 0x1E293Bu : 0x2B3A5Cu), 0);
    lv_obj_set_style_bg_opa(ibox, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ibox, 1, 0);
    lv_obj_set_style_border_color(ibox, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(ibox, ds_opa_card_brd(), 0);
    lv_obj_t *ic = ds_app_icon(ibox, a, dk_s(44));
    if (ic) lv_obj_center(ic);

    lv_obj_t *col = lv_obj_create(head);
    lv_obj_remove_style_all(col);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(col, dk_s(4), 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(col);
    lv_label_set_text(t, a->title[0] ? a->title : a->id);
    lv_obj_set_style_text_color(t, lv_color_hex(ADL_TEXT), 0);
    if (s_font_big) lv_obj_set_style_text_font(t, s_font_big, 0);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);

    lv_obj_t *pub = lv_label_create(col);
    lv_label_set_text_fmt(pub, "%s  -  %s", a->publisher[0] ? a->publisher : "Arctian",
                          a->category[0] ? a->category : "Genel");
    lv_obj_set_style_text_color(pub, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(pub, s_font_small, 0);

    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *meta = lv_label_create(col);
    lv_label_set_text_fmt(meta, "Sürüm %s   Boyut %s",
                          a->version[0] ? a->version : "-",
                          sbuf);
    lv_obj_set_style_text_color(meta, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(meta, s_font_small, 0);

    lv_obj_t *br = ds_action_row(col, idx, 32);
    lv_obj_set_style_pad_top(br, dk_s(6), 0);

    if (g_confirm_idx == idx) {
        lv_obj_t *cbox = lv_obj_create(g_content);
        lv_obj_remove_style_all(cbox);
        lv_obj_set_size(cbox, LV_PCT(100), LV_SIZE_CONTENT);
        ds_style_card(cbox, 20, 18);
        lv_obj_set_flex_flow(cbox, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(cbox, dk_s(8), 0);
        lv_obj_remove_flag(cbox, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *warn = lv_label_create(cbox);
        lv_obj_set_width(warn, LV_PCT(100));
        lv_label_set_long_mode(warn, LV_LABEL_LONG_WRAP);
        lv_label_set_text_fmt(warn,
            "Kurulum onayı — İstenen izinler: %s. RSA-2048 imzası doğrulanarak kurulacak.",
            a->perm);
        lv_obj_set_style_text_color(warn, lv_color_hex(ADL_WARN), 0);

        lv_obj_t *brow = lv_obj_create(cbox);
        lv_obj_remove_style_all(brow);
        lv_obj_set_size(brow, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(brow, dk_s(10), 0);
        lv_obj_remove_flag(brow, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *yes = ds_button(brow, "Onayla ve Kur", ADL_OK, 0xFFFFFF, dk_s(150), dk_s(34));
        lv_obj_add_event_cb(yes, ds_confirm_yes_cb, LV_EVENT_CLICKED, 0);
        lv_obj_t *no = ds_button_ol(brow, "Vazgeç", dk_s(100), dk_s(34));
        lv_obj_add_event_cb(no, ds_confirm_no_cb, LV_EVENT_CLICKED, 0);
    }

    ds_section(g_content, "Açıklama");
    lv_obj_t *d = lv_label_create(g_content);
    lv_obj_set_width(d, LV_PCT(96));
    lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
    lv_label_set_text(d, a->desc[0] ? a->desc : "Açıklama yok.");
    lv_obj_set_style_text_color(d, lv_color_hex(ADL_TEXT), 0);

    if (a->perm[0]) {
        ds_section(g_content, "İstenen İzinler");
        lv_obj_t *p = lv_label_create(g_content);
        lv_obj_set_width(p, LV_PCT(96));
        lv_label_set_long_mode(p, LV_LABEL_LONG_WRAP);
        lv_label_set_text_fmt(p, "%s", a->perm);
        lv_obj_set_style_text_color(p, lv_color_hex(ADL_WARN), 0);
    }
}

/* ---------------- Yerel .WLF tarayici & Mobil App Store sayfalari ---------------- */
static void ds_size_bytes_fmt(char *out, int cap, uint32_t bytes) {
    if (!out || cap <= 0) return;
    if (bytes >= 1048576u) {
        uint32_t mb = (bytes + 524288u) / 1048576u;
        char nb[12];
        int n = 0, k = 0;
        if (mb == 0) nb[n++] = '0';
        while (mb) { nb[n++] = (char)('0' + (mb % 10u)); mb /= 10u; }
        while (n && k < cap - 4) out[k++] = nb[--n];
        out[k] = 0;
        dcat(out, cap, " MB");
    } else if (bytes >= 1024u) {
        uint32_t kb = (bytes + 512u) / 1024u;
        char nb[12];
        int n = 0, k = 0;
        if (kb == 0) nb[n++] = '0';
        while (kb) { nb[n++] = (char)('0' + (kb % 10u)); kb /= 10u; }
        while (n && k < cap - 4) out[k++] = nb[--n];
        out[k] = 0;
        dcat(out, cap, " KB");
    } else {
        char nb[12];
        int n = 0, k = 0;
        if (bytes == 0) nb[n++] = '0';
        while (bytes) { nb[n++] = (char)('0' + (bytes % 10u)); bytes /= 10u; }
        while (n && k < cap - 3) out[k++] = nb[--n];
        out[k] = 0;
        dcat(out, cap, " B");
    }
}

static int ds_local_pkg_wanted(const char *nm) {
    if (!nm || !nm[0] || nm[0] == '.') return 0;
    if (ds_ends_ci(nm, ".wlf") || ds_ends_ci(nm, ".apk") || ds_ends_ci(nm, ".zip") ||
        ds_ends_ci(nm, ".exe") || ds_ends_ci(nm, ".elf") || ds_ends_ci(nm, ".bin") ||
        ds_ends_ci(nm, ".sh"))
        return 1;
    return 0;
}

static void ds_add_local_pkg(const char *dir, const char *name, uint32_t size, int from_posix) {
    if (g_local_pkg_count >= DS_MAX_LOCAL_PKGS || !dir || !name || !name[0]) return;
    char full[160];
    dcpy(full, sizeof(full), dir);
    int dl = dlen(full);
    if (dl > 0 && full[dl - 1] != '/') dcat(full, sizeof(full), "/");
    dcat(full, sizeof(full), name);
    for (int i = 0; i < g_local_pkg_count; i++) {
        if (deq(g_local_pkgs[i].path, full)) return;
    }
    ds_local_pkg_t *lp = &g_local_pkgs[g_local_pkg_count++];
    dcpy(lp->path, sizeof(lp->path), full);
    dcpy(lp->name, sizeof(lp->name), name);
    lp->size = size;
    lp->is_wlf = ds_ends_ci(name, ".wlf") ? 1 : 0;
    lp->from_posix = (uint8_t)(from_posix ? 1 : 0);
}

static void ds_scan_local_pkgs(void) {
    g_local_pkg_count = 0;
    static const char *const k_dirs[] = {
        "/userdata/Downloads", "/userdata", "C:/indirilenler", "C:/Downloads"
    };

#if defined(__ANDROID__) || defined(__linux__)
    for (int d = 0; d < 2; d++) {
        DIR *dp = opendir(k_dirs[d]);
        if (!dp) continue;
        struct dirent *de;
        while ((de = readdir(dp)) != 0 && g_local_pkg_count < DS_MAX_LOCAL_PKGS) {
            if (!de->d_name[0] || !ds_local_pkg_wanted(de->d_name)) continue;
            char full[160];
            dcpy(full, sizeof(full), k_dirs[d]);
            dcat(full, sizeof(full), "/");
            dcat(full, sizeof(full), de->d_name);
            struct stat st;
            if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
                ds_add_local_pkg(k_dirs[d], de->d_name, (uint32_t)st.st_size, 1);
            }
        }
        closedir(dp);
    }
#endif

    if (s_asi && s_asi->fs && s_asi->fs->count_dir && s_asi->fs->list_dir) {
        for (int d = 0; d < 4; d++) {
            int n = s_asi->fs->count_dir(k_dirs[d]);
            for (int i = 0; i < n && g_local_pkg_count < DS_MAX_LOCAL_PKGS; i++) {
                char nm[64];
                int is_dir = 0;
                nm[0] = 0;
                if (s_asi->fs->list_dir(k_dirs[d], i, nm, sizeof(nm), &is_dir) == 0 &&
                    !is_dir && ds_local_pkg_wanted(nm)) {
                    uint32_t sz = 0;
                    if (s_asi->fs->stat) {
                        char full[160];
                        dcpy(full, sizeof(full), k_dirs[d]);
                        dcat(full, sizeof(full), "/");
                        dcat(full, sizeof(full), nm);
                        asi_stat_t st;
                        if (s_asi->fs->stat(full, &st) == 0) sz = st.size;
                    }
                    ds_add_local_pkg(k_dirs[d], nm, sz, 0);
                }
            }
        }
    }
}

static void ds_install_local_pkg(int idx) {
    if (idx < 0 || idx >= g_local_pkg_count) return;
    ds_local_pkg_t *lp = &g_local_pkgs[idx];
    uint32_t cap = (lp->size > 0 && lp->size <= WLF_MAX_PACKAGE) ? lp->size : (2u * 1024u * 1024u);
    if (cap < 64u) cap = 64u;
    if (!s_asi || !s_asi->mem || !s_asi->mem->alloc) {
        ds_status("Bellek servisi yok", ADL_DANGER);
        ds_render_now();
        return;
    }
    uint8_t *buf = (uint8_t *)s_asi->mem->alloc(cap);
    if (!buf) {
        ds_status("Paket okumak için bellek yetmedi", ADL_DANGER);
        ds_render_now();
        return;
    }

    uint32_t got = 0;
#if defined(__ANDROID__) || defined(__linux__)
    if (lp->from_posix) {
        FILE *fp = fopen(lp->path, "rb");
        if (fp) {
            size_t n = fread(buf, 1, cap, fp);
            got = (uint32_t)n;
            fclose(fp);
        }
    }
#endif
    if (got == 0 && s_asi->fs && s_asi->fs->read_path) {
        got = s_asi->fs->read_path(lp->path, buf, cap);
    }
#if defined(__ANDROID__) || defined(__linux__)
    if (got == 0 && !lp->from_posix) {
        FILE *fp = fopen(lp->path, "rb");
        if (fp) {
            size_t n = fread(buf, 1, cap, fp);
            got = (uint32_t)n;
            fclose(fp);
        }
    }
#endif

    if (got == 0) {
        if (s_asi->mem->free) s_asi->mem->free(buf);
        ds_status("Paket dosyası okunamadı", ADL_DANGER);
        ds_render_now();
        return;
    }

    char fallback_id[64];
    dcpy(fallback_id, sizeof(fallback_id), lp->name);
    int fl = dlen(fallback_id);
    if (fl > 4 && ds_ends_ci(fallback_id, ".wlf")) fallback_id[fl - 4] = 0;

    dcpy(s_mob_installing_id, sizeof(s_mob_installing_id), fallback_id);
    s_mob_install_pct = 55;
    (void)ds_install_wlf_bytes(fallback_id, buf, got);

    if (s_asi->mem->free) s_asi->mem->free(buf);
}

static void ds_local_install_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    ds_install_local_pkg(idx);
}

static const char *ds_mob_tab_svg(int tab, int active) {
    static const char *const k_act[5] = {
        /* 0: Bugun (newspaper) */
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#0A84FF\" stroke-width=\"1.9\"><path d=\"M4 22h16a2 2 0 0 0 2-2V4a2 2 0 0 0-2-2H8a2 2 0 0 0-2 2v16a2 2 0 0 1-2 2Zm0 0a2 2 0 0 1-2-2v-9c0-1.1.9-2 2-2h2\"/><path d=\"M18 14h-8M15 18h-5M10 6h8v4h-8V6Z\"/></svg>",
        /* 1: Oyunlar (gamepad) */
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#0A84FF\" stroke-width=\"1.9\"><line x1=\"6\" x2=\"10\" y1=\"11\" y2=\"11\"/><line x1=\"8\" x2=\"8\" y1=\"9\" y2=\"13\"/><line x1=\"15\" x2=\"15.01\" y1=\"12\" y2=\"12\"/><line x1=\"18\" x2=\"18.01\" y1=\"10\" y2=\"10\"/><path d=\"M17.32 5H6.68a4 4 0 0 0-3.978 3.59c-.006.052-.01.101-.017.152C2.604 9.416 2 14.456 2 16a3 3 0 0 0 3 3c1 0 1.5-.5 2-1l1.414-1.414A2 2 0 0 1 9.828 16h4.344a2 2 0 0 1 1.414.586L17 18c.5.5 1 1 2 1a3 3 0 0 0 3-3c0-1.545-.604-6.584-.685-7.258-.007-.05-.011-.1-.017-.151A4 4 0 0 0 17.32 5z\"/></svg>",
        /* 2: Uygulamalar (layout-grid) */
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#0A84FF\" stroke-width=\"1.9\"><rect width=\"7\" height=\"7\" x=\"3\" y=\"3\" rx=\"1.5\"/><rect width=\"7\" height=\"7\" x=\"14\" y=\"3\" rx=\"1.5\"/><rect width=\"7\" height=\"7\" x=\"14\" y=\"14\" rx=\"1.5\"/><rect width=\"7\" height=\"7\" x=\"3\" y=\"14\" rx=\"1.5\"/></svg>",
        /* 3: Kutuphane (arrow-down-circle) */
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#0A84FF\" stroke-width=\"1.9\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 8v8M8 12l4 4 4-4\"/></svg>",
        /* 4: Ara (search) */
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#0A84FF\" stroke-width=\"1.9\"><circle cx=\"11\" cy=\"11\" r=\"7.5\"/><path d=\"M20.5 20.5l-4.2-4.2\"/></svg>"
    };
    static const char *const k_dim[5] = {
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#8E8E93\" stroke-width=\"1.9\"><path d=\"M4 22h16a2 2 0 0 0 2-2V4a2 2 0 0 0-2-2H8a2 2 0 0 0-2 2v16a2 2 0 0 1-2 2Zm0 0a2 2 0 0 1-2-2v-9c0-1.1.9-2 2-2h2\"/><path d=\"M18 14h-8M15 18h-5M10 6h8v4h-8V6Z\"/></svg>",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#8E8E93\" stroke-width=\"1.9\"><line x1=\"6\" x2=\"10\" y1=\"11\" y2=\"11\"/><line x1=\"8\" x2=\"8\" y1=\"9\" y2=\"13\"/><line x1=\"15\" x2=\"15.01\" y1=\"12\" y2=\"12\"/><line x1=\"18\" x2=\"18.01\" y1=\"10\" y2=\"10\"/><path d=\"M17.32 5H6.68a4 4 0 0 0-3.978 3.59c-.006.052-.01.101-.017.152C2.604 9.416 2 14.456 2 16a3 3 0 0 0 3 3c1 0 1.5-.5 2-1l1.414-1.414A2 2 0 0 1 9.828 16h4.344a2 2 0 0 1 1.414.586L17 18c.5.5 1 1 2 1a3 3 0 0 0 3-3c0-1.545-.604-6.584-.685-7.258-.007-.05-.011-.1-.017-.151A4 4 0 0 0 17.32 5z\"/></svg>",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#8E8E93\" stroke-width=\"1.9\"><rect width=\"7\" height=\"7\" x=\"3\" y=\"3\" rx=\"1.5\"/><rect width=\"7\" height=\"7\" x=\"14\" y=\"3\" rx=\"1.5\"/><rect width=\"7\" height=\"7\" x=\"14\" y=\"14\" rx=\"1.5\"/><rect width=\"7\" height=\"7\" x=\"3\" y=\"14\" rx=\"1.5\"/></svg>",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#8E8E93\" stroke-width=\"1.9\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 8v8M8 12l4 4 4-4\"/></svg>",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#8E8E93\" stroke-width=\"1.9\"><circle cx=\"11\" cy=\"11\" r=\"7.5\"/><path d=\"M20.5 20.5l-4.2-4.2\"/></svg>"
    };
    if (tab < 0 || tab >= 5) tab = 0;
    return active ? k_act[tab] : k_dim[tab];
}

static lv_obj_t *ds_mob_self_logo(lv_obj_t *parent, int size) {
    for (int i = 0; i < arctian_app_count; i++) {
        if (deq_ci(arctian_apps[i].name, "duckstore") &&
            arctian_apps[i].icon_png && arctian_apps[i].icon_png_len > 0) {
            lv_obj_t *c = make_icon_png(parent, arctian_apps[i].icon_png,
                                        arctian_apps[i].icon_png_len, size);
            if (c) return c;
        }
    }
    return ds_tile(parent, "DS", 0x2563EB, size, size / 4);
}

static void ds_mob_pill_update(void) {
    static const char *const k_titles[5] = {
        "Bugün", "Oyunlar", "Uygulamalar", "Kütüphane", "Ara"
    };
    if (g_mob_header_title) {
        const char *ht = k_titles[s_mob_tab >= 0 && s_mob_tab < 5 ? s_mob_tab : 0];
        if (s_mob_info_open) ht = "DuckStore";
        else if (g_page == PAGE_DETAIL) ht = "Uygulama";
        lv_label_set_text(g_mob_header_title, ht);
    }
    if (g_mob_header_brand) {
        int show_brand = (s_mob_tab == DS_MOB_TAB_TODAY && g_page != PAGE_DETAIL && !s_mob_info_open) ? 1 : 0;
        lv_obj_set_hidden(g_mob_header_brand, !show_brand);
    }
    if (g_mob_search_bar) {
        int show_search = (s_mob_tab == DS_MOB_TAB_SEARCH && g_page != PAGE_DETAIL && !s_mob_info_open) ? 1 : 0;
        lv_obj_set_hidden(g_mob_search_bar, !show_search);
    }
    if (g_mob_search_clr) {
        lv_obj_set_hidden(g_mob_search_clr, g_query[0] == 0);
    }

    for (int i = 0; i < 5; i++) {
        int active = (!s_mob_info_open && g_page != PAGE_DETAIL && s_mob_tab == i);
        if (g_mob_tab_icons[i]) {
            lv_obj_clean(g_mob_tab_icons[i]);
            lv_obj_t *ic = ds_icon(g_mob_tab_icons[i], ds_mob_tab_svg(i, active), ds_u(20));
            if (ic) {
                lv_obj_set_clickable(ic, false);
                lv_obj_center(ic);
            }
        }
        if (g_mob_tab_lbls[i]) {
            lv_obj_set_style_text_color(g_mob_tab_lbls[i],
                lv_color_hex(active ? ds_mob_accent() : ds_mob_txt_sec()), 0);
        }
    }

    if (g_mob_lib_badge && g_mob_lib_badge_lbl) {
        ds_scan_local_pkgs();
        if (g_local_pkg_count > 0) {
            lv_label_set_text_fmt(g_mob_lib_badge_lbl, "%d", g_local_pkg_count);
            lv_obj_set_hidden(g_mob_lib_badge, false);
        } else {
            lv_obj_set_hidden(g_mob_lib_badge, true);
        }
    }
}

static void ds_mob_tab_cb(lv_event_t *e) {
    int tab = (int)(intptr_t)lv_event_get_user_data(e);
    if (tab < 0 || tab >= 5) return;
    s_mob_tab = tab;
    s_mob_info_open = 0;
    g_page = PAGE_HOME;
    g_detail_idx = -1;
    g_confirm_idx = -1;
    ds_rebuild();
}

static void ds_mob_info_toggle_cb(lv_event_t *e) {
    (void)e;
    s_mob_info_open = !s_mob_info_open;
    ds_rebuild();
}

static void ds_mob_info_close_cb(lv_event_t *e) {
    (void)e;
    s_mob_info_open = 0;
    ds_rebuild();
}

static void ds_mob_info_lib_cb(lv_event_t *e) {
    (void)e;
    s_mob_info_open = 0;
    s_mob_tab = DS_MOB_TAB_LIBRARY;
    s_mob_lib_filter = 0;
    g_page = PAGE_HOME;
    g_detail_idx = -1;
    ds_rebuild();
}

static void ds_mob_games_cat_cb(lv_event_t *e) {
    const char *cat = (const char *)lv_event_get_user_data(e);
    dcpy(s_mob_games_cat, sizeof(s_mob_games_cat), cat ? cat : "");
    ds_rebuild();
}

static void ds_mob_apps_cat_cb(lv_event_t *e) {
    const char *cat = (const char *)lv_event_get_user_data(e);
    dcpy(s_mob_apps_cat, sizeof(s_mob_apps_cat), cat ? cat : "");
    ds_rebuild();
}

static void ds_mob_lib_filter_cb(lv_event_t *e) {
    s_mob_lib_filter = (int)(intptr_t)lv_event_get_user_data(e);
    ds_rebuild();
}

static void ds_mob_quick_search_cb(lv_event_t *e) {
    const char *term = (const char *)lv_event_get_user_data(e);
    dcpy(g_query, sizeof(g_query), term ? term : "");
    if (g_search_ta) lv_textarea_set_text(g_search_ta, g_query);
    ds_rebuild();
}

static void ds_mob_search_focus_cb(lv_event_t *e) {
    (void)e;
    if (!g_search_ta) return;
    if (mobile_shell_is_active()) mobile_shell_kb_attach(g_search_ta);
}

static void ds_mob_search_clear_cb(lv_event_t *e) {
    (void)e;
    g_query[0] = 0;
    if (g_search_ta) lv_textarea_set_text(g_search_ta, "");
    ds_rebuild();
}

static void ds_mob_search_changed_cb(lv_event_t *e) {
    (void)e;
    const char *q = g_search_ta ? lv_textarea_get_text(g_search_ta) : "";
    dcpy(g_query, sizeof(g_query), q);
    if (g_page == PAGE_DETAIL) {
        g_page = PAGE_HOME;
        g_detail_idx = -1;
    }
    ds_rebuild();
}

static lv_obj_t *ds_mob_icon_badge(lv_obj_t *parent, const ds_app_t *a,
                                   const char *fallback_name, uint32_t col, int box_dp) {
    int sz = ds_u(box_dp);
    int rad = (box_dp * 23) / 100;
    if (rad < 10) rad = 10;
    lv_obj_t *ibox = lv_obj_create(parent);
    lv_obj_remove_style_all(ibox);
    lv_obj_set_size(ibox, sz, sz);
    lv_obj_set_style_radius(ibox, ds_u(rad), 0);
    lv_obj_set_style_bg_color(ibox, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(ibox, ds_dark_glass() ? 56 : 36, 0);
    lv_obj_set_style_border_width(ibox, 1, 0);
    lv_obj_set_style_border_color(ibox, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(ibox, ds_dark_glass() ? 42 : 90, 0);
    lv_obj_set_scrollable(ibox, false);
    lv_obj_set_clickable(ibox, false);
    int icon_sz = ds_u((box_dp * 54) / 100);
    lv_obj_t *ic = (a && a->icon[0])
                   ? ds_svg_icon(ibox, a->icon, icon_sz)
                   : 0;
    if (!ic) {
        const char *nm = (a && a->title[0]) ? a->title : (a && a->id[0] ? a->id : fallback_name);
        ic = ds_tile(ibox, nm, col, ds_u(box_dp - 12), ds_u(rad - 3));
    }
    if (ic) {
        lv_obj_set_clickable(ic, false);
        lv_obj_center(ic);
    }
    return ibox;
}

static lv_obj_t *ds_mob_action_pill(lv_obj_t *parent, int idx, int solid_style) {
    ds_app_t *a = &g_apps[idx];
    int inst = 0, sys = 0;
    ds_pkg_state(a->id, &inst, &sys);
    int installing = (s_mob_installing_id[0] && deq_ci(s_mob_installing_id, a->id));

    if (installing) {
        lv_obj_t *b = ds_button(parent, "Yükleniyor", ADL_WARN, 0x111827u, ds_u(92), ds_u(30));
        if (s_font_mob_small) lv_obj_set_style_text_font(b, s_font_mob_small, 0);
        lv_obj_set_clickable(b, false);
        return b;
    }
    if (inst) {
        lv_obj_t *ob = ds_button(parent, "AÇ",
            solid_style ? ds_mob_accent() : ds_mob_elev2(),
            solid_style ? 0xFFFFFFu : ds_mob_accent(),
            ds_u(68), ds_u(30));
        if (s_font_mob_small) lv_obj_set_style_text_font(ob, s_font_mob_small, 0);
        lv_obj_add_event_cb(ob, ds_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
        return ob;
    }
    if (!ds_app_platform_ok(a)) {
        return ds_badge_pill(parent, "Uyumsuz", ds_dark_glass() ? 0x2B1B24u : ADL_SURFACE_2, ADL_DANGER);
    }
    lv_obj_t *ib = ds_button(parent, "YÜKLE",
        solid_style ? ds_mob_accent() : ds_mob_elev2(),
        solid_style ? 0xFFFFFFu : ds_mob_accent(),
        ds_u(72), ds_u(30));
    if (s_font_mob_small) lv_obj_set_style_text_font(ib, s_font_mob_small, 0);
    lv_obj_add_event_cb(ib, ds_install_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return ib;
}

static lv_obj_t *ds_mob_cat_pill(lv_obj_t *parent, const char *txt, int active) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, LV_SIZE_CONTENT, ds_u(30));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(active ? ds_mob_txt() : ds_mob_elev1()), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, active ? 0 : 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(b, active ? 0 : ds_mob_brd_opa(), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, ds_u(14), 0);
    lv_obj_set_style_pad_ver(b, ds_u(4), 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(active ? ds_mob_bg() : 0xA1A1AAu), 0);
    if (s_font_mob_desc) lv_obj_set_style_text_font(l, s_font_mob_desc, 0);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *ds_mob_hero_banner(lv_obj_t *parent, int idx) {
    ds_app_t *a = &g_apps[idx];
    uint32_t col = ds_color_for(a->id);

    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(card, ds_mob_radius(24), 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(ds_mob_elev1()), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(card, ds_mob_brd_opa(), 0);
    lv_obj_set_style_clip_corner(card, true, 0);
    lv_obj_set_style_pad_all(card, 0, 0);
    lv_obj_set_style_pad_row(card, 0, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(card, false);
    lv_obj_set_clickable(card, true);

    /* Ust editoryal gorsel bolumu (koyu gradient + rozet + buyuk baslik) */
    lv_obj_t *hero_top = lv_obj_create(card);
    lv_obj_remove_style_all(hero_top);
    lv_obj_set_size(hero_top, LV_PCT(100), ds_u(168));
    lv_obj_set_style_bg_color(hero_top, lv_color_hex(ds_dark_glass() ? 0x0F172Au : 0xDBEAFEu), 0);
    lv_obj_set_style_bg_grad_color(hero_top, lv_color_hex(ds_dark_glass() ? 0x1E1B4Bu : 0xEFF6FFu), 0);
    lv_obj_set_style_bg_grad_dir(hero_top, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(hero_top, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(hero_top, ds_u(16), 0);
    lv_obj_set_flex_flow(hero_top, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(hero_top, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(hero_top, false);
    lv_obj_set_clickable(hero_top, false);

    /* Sag alt tarafta dekoratif uygulama ikonu silueti */
    if (a->icon[0]) {
        lv_obj_t *wm = ds_svg_icon(hero_top, a->icon, ds_u(64));
        if (wm) {
            lv_obj_add_flag(wm, LV_OBJ_FLAG_IGNORE_LAYOUT);
            lv_obj_set_style_opa(wm, 70, 0);
            lv_obj_align(wm, LV_ALIGN_TOP_RIGHT, -ds_u(4), ds_u(4));
            lv_obj_set_clickable(wm, false);
        }
    }

    lv_obj_t *pill = lv_obj_create(hero_top);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(0x000000u), 0);
    lv_obj_set_style_bg_opa(pill, 140, 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(pill, 40, 0);
    lv_obj_set_style_pad_hor(pill, ds_u(10), 0);
    lv_obj_set_style_pad_ver(pill, ds_u(4), 0);
    lv_obj_set_scrollable(pill, false);
    lv_obj_set_clickable(pill, false);

    lv_obj_t *eyebrow = lv_label_create(pill);
    lv_label_set_text(eyebrow, "EDİTÖRÜN SEÇİMİ · .WLF");
    lv_obj_set_style_text_color(eyebrow, lv_color_hex(0xFFFFFFu), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(eyebrow, s_font_mob_small, 0);
    lv_obj_set_style_text_letter_space(eyebrow, 1, 0);

    lv_obj_t *headline_box = lv_obj_create(hero_top);
    lv_obj_remove_style_all(headline_box);
    lv_obj_set_size(headline_box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(headline_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(headline_box, ds_u(4), 0);
    lv_obj_set_scrollable(headline_box, false);
    lv_obj_set_clickable(headline_box, false);

    lv_obj_t *ttl = lv_label_create(headline_box);
    lv_label_set_text(ttl, a->title[0] ? a->title : a->id);
    lv_obj_set_width(ttl, LV_PCT(85));
    lv_label_set_long_mode(ttl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(ttl, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_big) lv_obj_set_style_text_font(ttl, s_font_mob_big, 0);

    lv_obj_t *tag = lv_label_create(headline_box);
    lv_label_set_text(tag, a->desc[0] ? a->desc : "Arctian OS Mobile için hızlı .wlf paketi");
    lv_obj_set_width(tag, LV_PCT(100));
    lv_label_set_long_mode(tag, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(tag, lv_color_hex(ds_dark_glass() ? 0xD4D4D8u : ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(tag, s_font_mob_small, 0);

    /* Alt cam serit (ikon + ozet + solid mavi buton) */
    lv_obj_t *bot = lv_obj_create(card);
    lv_obj_remove_style_all(bot);
    lv_obj_set_size(bot, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(bot, lv_color_hex(ds_mob_footer_bg()), 0);
    lv_obj_set_style_bg_opa(bot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bot, 1, 0);
    lv_obj_set_style_border_side(bot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(bot, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(bot, ds_mob_brd_opa(), 0);
    lv_obj_set_style_pad_hor(bot, ds_u(14), 0);
    lv_obj_set_style_pad_ver(bot, ds_u(11), 0);
    lv_obj_set_flex_flow(bot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bot, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bot, ds_u(11), 0);
    lv_obj_set_scrollable(bot, false);
    lv_obj_set_clickable(bot, false);

    ds_mob_icon_badge(bot, a, a->id, col, 44);

    lv_obj_t *mid = lv_obj_create(bot);
    lv_obj_remove_style_all(mid);
    lv_obj_set_flex_grow(mid, 1);
    lv_obj_set_height(mid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(mid, ds_u(2), 0);
    lv_obj_set_scrollable(mid, false);
    lv_obj_set_clickable(mid, false);

    lv_obj_t *ft = lv_label_create(mid);
    lv_label_set_text(ft, a->title[0] ? a->title : a->id);
    lv_obj_set_width(ft, LV_PCT(100));
    lv_label_set_long_mode(ft, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(ft, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(ft, s_font_mob_title, 0);

    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *meta = lv_label_create(mid);
    lv_label_set_text_fmt(meta, "%s · %s · v%s",
                          a->category[0] ? a->category : "Uygulama",
                          sbuf,
                          a->version[0] ? a->version : "1.0");
    lv_obj_set_width(meta, LV_PCT(100));
    lv_label_set_long_mode(meta, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(meta, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(meta, s_font_mob_small, 0);

    (void)ds_mob_action_pill(bot, idx, 1);

    lv_obj_add_event_cb(card, ds_detail_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return card;
}

static lv_obj_t *ds_mob_showcase_banner(lv_obj_t *parent, int idx, const char *eyebrow_txt) {
    ds_app_t *a = &g_apps[idx];
    uint32_t col = ds_color_for(a->id);

    lv_obj_t *wrap = lv_obj_create(parent);
    lv_obj_remove_style_all(wrap);
    lv_obj_set_size(wrap, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(wrap, ds_u(3), 0);
    lv_obj_set_scrollable(wrap, false);
    lv_obj_set_clickable(wrap, true);

    lv_obj_t *eb = lv_label_create(wrap);
    lv_label_set_text(eb, eyebrow_txt);
    lv_obj_set_style_text_color(eb, lv_color_hex(ds_mob_accent()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(eb, s_font_mob_small, 0);
    lv_obj_set_style_text_letter_space(eb, 1, 0);

    lv_obj_t *tt = lv_label_create(wrap);
    lv_label_set_text(tt, a->title[0] ? a->title : a->id);
    lv_obj_set_width(tt, LV_PCT(100));
    lv_label_set_long_mode(tt, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(tt, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_hero) lv_obj_set_style_text_font(tt, s_font_mob_hero, 0);

    lv_obj_t *sub = lv_label_create(wrap);
    lv_label_set_text(sub, a->desc[0] ? a->desc : "Arctian OS Mobile paketi");
    lv_obj_set_width(sub, LV_PCT(100));
    lv_label_set_long_mode(sub, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(sub, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_desc) lv_obj_set_style_text_font(sub, s_font_mob_desc, 0);

    lv_obj_t *box = lv_obj_create(wrap);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), ds_u(132));
    lv_obj_set_style_margin_top(box, ds_u(5), 0);
    lv_obj_set_style_radius(box, ds_mob_radius(20), 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(ds_dark_glass() ? 0x101828u : 0xEFF6FFu), 0);
    lv_obj_set_style_bg_grad_color(box, lv_color_hex(ds_dark_glass() ? 0x1E293Bu : 0xDBEAFEu), 0);
    lv_obj_set_style_bg_grad_dir(box, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(box, ds_mob_brd_opa(), 0);
    lv_obj_set_style_pad_all(box, ds_u(14), 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_clickable(box, false);

    lv_obj_t *top_row = lv_obj_create(box);
    lv_obj_remove_style_all(top_row);
    lv_obj_set_size(top_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top_row, ds_u(12), 0);
    lv_obj_set_scrollable(top_row, false);
    lv_obj_set_clickable(top_row, false);

    ds_mob_icon_badge(top_row, a, a->id, col, 48);

    lv_obj_t *pub = lv_label_create(top_row);
    lv_label_set_text(pub, a->publisher[0] ? a->publisher : "Arctian");
    lv_obj_set_style_text_color(pub, lv_color_hex(ds_mob_txt_body()), 0);
    if (s_font_mob_desc) lv_obj_set_style_text_font(pub, s_font_mob_desc, 0);

    lv_obj_t *bot_row = lv_obj_create(box);
    lv_obj_remove_style_all(bot_row);
    lv_obj_set_size(bot_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bot_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bot_row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(bot_row, false);
    lv_obj_set_clickable(bot_row, false);

    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *mp = lv_label_create(bot_row);
    lv_label_set_text_fmt(mp, "%s · %s", a->category[0] ? a->category : "Uygulama", sbuf);
    lv_obj_set_style_text_color(mp, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(mp, s_font_mob_small, 0);

    (void)ds_mob_action_pill(bot_row, idx, 1);

    lv_obj_add_event_cb(wrap, ds_detail_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return wrap;
}

static lv_obj_t *ds_mob_app_row(lv_obj_t *parent, int idx, int rank, int show_divider) {
    ds_app_t *a = &g_apps[idx];
    uint32_t col = ds_color_for(a->id);

    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(c, ds_u(9), 0);
    if (show_divider) {
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_border_side(c, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(ds_mob_brd_col()), 0);
        lv_obj_set_style_border_opa(c, ds_mob_brd_opa(), 0);
    }
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c, ds_u(11), 0);
    lv_obj_set_scrollable(c, false);
    lv_obj_set_clickable(c, true);

    if (rank > 0) {
        lv_obj_t *rk = lv_label_create(c);
        lv_label_set_text_fmt(rk, "%d", rank);
        lv_obj_set_width(rk, ds_u(18));
        lv_obj_set_style_text_align(rk, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(rk, lv_color_hex(ds_mob_txt_sec()), 0);
        if (s_font_mob_title) lv_obj_set_style_text_font(rk, s_font_mob_title, 0);
    }

    ds_mob_icon_badge(c, a, a->id, col, 52);

    lv_obj_t *mid = lv_obj_create(c);
    lv_obj_remove_style_all(mid);
    lv_obj_set_flex_grow(mid, 1);
    lv_obj_set_height(mid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(mid, ds_u(2), 0);
    lv_obj_set_scrollable(mid, false);
    lv_obj_set_clickable(mid, false);

    lv_obj_t *ttl = lv_label_create(mid);
    lv_label_set_text(ttl, a->title[0] ? a->title : a->id);
    lv_obj_set_width(ttl, LV_PCT(100));
    lv_label_set_long_mode(ttl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(ttl, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(ttl, s_font_mob_title, 0);

    lv_obj_t *sub = lv_label_create(mid);
    lv_label_set_text(sub, a->desc[0] ? a->desc : (a->publisher[0] ? a->publisher : "Arctian"));
    lv_obj_set_width(sub, LV_PCT(100));
    lv_label_set_long_mode(sub, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(sub, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(sub, s_font_mob_small, 0);

    char sbuf[24];
    ds_size_fmt(sbuf, sizeof(sbuf), a->size);
    lv_obj_t *meta = lv_label_create(mid);
    lv_label_set_text_fmt(meta, "%s · %s",
        a->category[0] ? a->category : "Uygulama", sbuf);
    lv_obj_set_width(meta, LV_PCT(100));
    lv_label_set_long_mode(meta, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(meta, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(meta, s_font_mob_small, 0);

    (void)ds_mob_action_pill(c, idx, 0);
    lv_obj_add_event_cb(c, ds_detail_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return c;
}

static void ds_mob_local_row(lv_obj_t *parent, int idx, int show_divider) {
    ds_local_pkg_t *lp = &g_local_pkgs[idx];
    uint32_t col = lp->is_wlf ? ds_color_for(lp->name) : ADL_DANGER;

    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(c, ds_u(9), 0);
    if (show_divider) {
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_border_side(c, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(ds_mob_brd_col()), 0);
        lv_obj_set_style_border_opa(c, ds_mob_brd_opa(), 0);
    }
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c, ds_u(11), 0);
    lv_obj_set_scrollable(c, false);

    ds_mob_icon_badge(c, 0, lp->name, col, 46);

    lv_obj_t *mid = lv_obj_create(c);
    lv_obj_remove_style_all(mid);
    lv_obj_set_flex_grow(mid, 1);
    lv_obj_set_height(mid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(mid, ds_u(2), 0);
    lv_obj_set_scrollable(mid, false);

    lv_obj_t *tl = lv_label_create(mid);
    lv_label_set_text(tl, lp->name);
    lv_obj_set_width(tl, LV_PCT(100));
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(tl, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(tl, s_font_mob_title, 0);

    char sbuf[24];
    ds_size_bytes_fmt(sbuf, sizeof(sbuf), lp->size);
    lv_obj_t *vl = lv_label_create(mid);
    lv_label_set_text_fmt(vl, "%s · %s", lp->is_wlf ? "Roca .WLF" : "Desteklenmiyor", sbuf);
    lv_obj_set_width(vl, LV_PCT(100));
    lv_label_set_long_mode(vl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(vl, lv_color_hex(lp->is_wlf ? ds_mob_txt_sec() : ADL_DANGER), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(vl, s_font_mob_small, 0);

    lv_obj_t *ib = ds_button(c, lp->is_wlf ? "YÜKLE" : "DENE",
                             lp->is_wlf ? ds_mob_elev2() : ADL_DANGER,
                             lp->is_wlf ? ds_mob_accent() : 0xFFFFFFu,
                             ds_u(72), ds_u(30));
    if (s_font_mob_small) lv_obj_set_style_text_font(ib, s_font_mob_small, 0);
    lv_obj_add_event_cb(ib, ds_local_install_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
}

static void ds_mob_installed_row(lv_obj_t *parent, const char *id,
                                  const char *title, const char *ver,
                                  ds_app_t *fa, int show_divider) {
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(c, ds_u(9), 0);
    if (show_divider) {
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_border_side(c, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(ds_mob_brd_col()), 0);
        lv_obj_set_style_border_opa(c, ds_mob_brd_opa(), 0);
    }
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c, ds_u(11), 0);
    lv_obj_set_scrollable(c, false);

    ds_mob_icon_badge(c, fa, title && title[0] ? title : id, ds_color_for(id), 46);

    lv_obj_t *mid = lv_obj_create(c);
    lv_obj_remove_style_all(mid);
    lv_obj_set_flex_grow(mid, 1);
    lv_obj_set_height(mid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(mid, ds_u(2), 0);
    lv_obj_set_scrollable(mid, false);

    lv_obj_t *tl = lv_label_create(mid);
    lv_label_set_text(tl, title && title[0] ? title : id);
    lv_obj_set_width(tl, LV_PCT(100));
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(tl, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(tl, s_font_mob_title, 0);

    lv_obj_t *vl = lv_label_create(mid);
    lv_label_set_text_fmt(vl, "Sürüm %s", ver && ver[0] ? ver : "-");
    lv_obj_set_style_text_color(vl, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(vl, s_font_mob_small, 0);

    lv_obj_t *acts = lv_obj_create(c);
    lv_obj_remove_style_all(acts);
    lv_obj_set_size(acts, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(acts, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(acts, ds_u(6), 0);
    lv_obj_set_scrollable(acts, false);

    lv_obj_t *ob = ds_button(acts, "AÇ", ds_mob_elev2(), ds_mob_accent(), ds_u(56), ds_u(30));
    if (s_font_mob_small) lv_obj_set_style_text_font(ob, s_font_mob_small, 0);
    lv_obj_add_event_cb(ob, ds_open_id_cb, LV_EVENT_CLICKED, (void *)id);

    if (ds_is_system(id)) {
        ds_badge_pill(acts, "Sistem", ds_mob_elev2(), 0x94A3B8u);
    } else {
        lv_obj_t *db = ds_button(acts, "Kaldır", ds_mob_elev2(), 0xFF453Au, ds_u(64), ds_u(30));
        if (s_font_mob_small) lv_obj_set_style_text_font(db, s_font_mob_small, 0);
        lv_obj_add_event_cb(db, ds_uninstall_id_cb, LV_EVENT_CLICKED, (void *)id);
    }
}

static void ds_mob_empty_card(const char *msg) {
    lv_obj_t *c = lv_obj_create(g_content);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    ds_style_card(c, 22, 18);
    lv_obj_set_scrollable(c, false);
    lv_obj_t *l = lv_label_create(c);
    lv_label_set_text(l, msg);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_desc) lv_obj_set_style_text_font(l, s_font_mob_desc, 0);
}

static void ds_mob_render_info_view(void) {
    int inst_cnt = arctian_store && arctian_store->count_installed
                   ? arctian_store->count_installed() : 0;
    ds_scan_local_pkgs();

    /* Profil / Magaza karti */
    lv_obj_t *pc = lv_obj_create(g_content);
    lv_obj_remove_style_all(pc);
    lv_obj_set_size(pc, LV_PCT(100), LV_SIZE_CONTENT);
    ds_style_card(pc, 22, 14);
    lv_obj_set_flex_flow(pc, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(pc, ds_u(12), 0);
    lv_obj_set_scrollable(pc, false);

    (void)ds_mob_self_logo(pc, ds_u(48));

    lv_obj_t *pm = lv_obj_create(pc);
    lv_obj_remove_style_all(pm);
    lv_obj_set_flex_grow(pm, 1);
    lv_obj_set_height(pm, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pm, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pm, ds_u(2), 0);
    lv_obj_set_scrollable(pm, false);

    lv_obj_t *pt = lv_label_create(pm);
    lv_label_set_text(pt, "DuckStore Mobile");
    lv_obj_set_style_text_color(pt, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(pt, s_font_mob_title, 0);

    lv_obj_t *ps = lv_label_create(pm);
    lv_label_set_text(ps, DS_PLAT_BADGE);
    lv_obj_set_style_text_color(ps, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(ps, s_font_mob_small, 0);

    lv_obj_t *cb = ds_button(pc, "Bitti", ds_mob_elev2(), ds_mob_accent(), ds_u(62), ds_u(30));
    if (s_font_mob_small) lv_obj_set_style_text_font(cb, s_font_mob_small, 0);
    lv_obj_add_event_cb(cb, ds_mob_info_close_cb, LV_EVENT_CLICKED, 0);

    /* 2-sutun istatistik kartlari */
    lv_obj_t *grid = lv_obj_create(g_content);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(grid, ds_u(10), 0);
    lv_obj_set_scrollable(grid, false);

    for (int k = 0; k < 2; k++) {
        lv_obj_t *sc = lv_obj_create(grid);
        lv_obj_remove_style_all(sc);
        lv_obj_set_flex_grow(sc, 1);
        lv_obj_set_height(sc, LV_SIZE_CONTENT);
        ds_style_card(sc, 20, 14);
        lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(sc, ds_u(4), 0);
        lv_obj_set_scrollable(sc, false);

        lv_obj_t *sl = lv_label_create(sc);
        lv_label_set_text(sl, k == 0 ? "YÜKLÜ UYGULAMA" : "YEREL .WLF");
        lv_obj_set_style_text_color(sl, lv_color_hex(ds_mob_txt_sec()), 0);
        if (s_font_mob_small) lv_obj_set_style_text_font(sl, s_font_mob_small, 0);

        lv_obj_t *sv = lv_label_create(sc);
        lv_label_set_text_fmt(sv, "%d", k == 0 ? inst_cnt : g_local_pkg_count);
        lv_obj_set_style_text_color(sv, lv_color_hex(k == 0 ? ds_mob_txt() : ds_mob_accent()), 0);
        if (s_font_mob_big) lv_obj_set_style_text_font(sv, s_font_mob_big, 0);
    }

    /* Sistem ve Roca dogrulama karti */
    lv_obj_t *sys_c = lv_obj_create(g_content);
    lv_obj_remove_style_all(sys_c);
    lv_obj_set_size(sys_c, LV_PCT(100), LV_SIZE_CONTENT);
    ds_style_card(sys_c, 22, 14);
    lv_obj_set_flex_flow(sys_c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sys_c, ds_u(6), 0);
    lv_obj_set_scrollable(sys_c, false);

    lv_obj_t *sh = lv_label_create(sys_c);
    lv_label_set_text(sh, "Güvenlik ve Platform");
    lv_obj_set_style_text_color(sh, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(sh, s_font_mob_title, 0);

    lv_obj_t *sd = lv_label_create(sys_c);
    lv_obj_set_width(sd, LV_PCT(100));
    lv_label_set_long_mode(sd, LV_LABEL_LONG_WRAP);
    lv_label_set_text_fmt(sd,
        "Mimari: %s · Yalnızca Roca .wlf paketleri RSA-2048 ile doğrulanıp kurulur.",
        DS_ARCH_STR);
    lv_obj_set_style_text_color(sd, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_desc) lv_obj_set_style_text_font(sd, s_font_mob_desc, 0);

    lv_obj_t *act_row = lv_obj_create(g_content);
    lv_obj_remove_style_all(act_row);
    lv_obj_set_size(act_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(act_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(act_row, ds_u(10), 0);
    lv_obj_set_scrollable(act_row, false);

    lv_obj_t *rb = ds_button(act_row, "Kataloğu Yenile", ds_mob_accent(), 0xFFFFFFu, ds_u(150), ds_u(36));
    if (s_font_mob_desc) lv_obj_set_style_text_font(rb, s_font_mob_desc, 0);
    lv_obj_add_event_cb(rb, ds_refresh_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *lb = ds_button(act_row, "Kütüphane", ds_mob_elev1(), ds_mob_txt(), ds_u(116), ds_u(36));
    if (s_font_mob_desc) lv_obj_set_style_text_font(lb, s_font_mob_desc, 0);
    lv_obj_add_event_cb(lb, ds_mob_info_lib_cb, LV_EVENT_CLICKED, 0);
}

static void ds_mob_page_main(void) {
    if (!g_feed_ok) ds_load_offline_catalog();
    if (s_mob_info_open) {
        ds_mob_render_info_view();
        return;
    }

    /* 1. BUGUN SEKMESI */
    if (s_mob_tab == DS_MOB_TAB_TODAY) {
        int vis[DS_MAX_APPS];
        int vis_n = 0;
        for (int i = 0; i < g_app_count; i++) {
            ds_app_t *a = &g_apps[i];
            if (!ds_app_platform_ok(a) || a->from_installed) continue;
            vis[vis_n++] = i;
        }
        if (vis_n == 0) {
            ds_mob_empty_card("Bu platform için uyumlu uygulama bulunamadı.");
            return;
        }
        ds_mob_hero_banner(g_content, vis[0]);

        if (vis_n > 1) {
            lv_obj_t *card = lv_obj_create(g_content);
            lv_obj_remove_style_all(card);
            lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
            ds_style_card(card, 24, 16);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(card, ds_u(2), 0);
            lv_obj_set_scrollable(card, false);

            lv_obj_t *eb = lv_label_create(card);
            lv_label_set_text(eb, "EDİTÖRLERDEN");
            lv_obj_set_style_text_color(eb, lv_color_hex(ds_mob_txt_sec()), 0);
            if (s_font_mob_small) lv_obj_set_style_text_font(eb, s_font_mob_small, 0);
            lv_obj_set_style_text_letter_space(eb, 1, 0);

            lv_obj_t *st = lv_label_create(card);
            lv_label_set_text(st, "Günlük Vazgeçilmezler");
            lv_obj_set_style_text_color(st, lv_color_hex(ds_mob_txt()), 0);
            if (s_font_mob_hero) lv_obj_set_style_text_font(st, s_font_mob_hero, 0);
            lv_obj_set_style_pad_bottom(st, ds_u(6), 0);

            for (int i = 1; i < vis_n; i++) {
                ds_mob_app_row(card, vis[i], 0, i < vis_n - 1);
            }
        }
        return;
    }

    /* 2. OYUNLAR / UYGULAMALAR SEKMELERI */
    if (s_mob_tab == DS_MOB_TAB_GAMES || s_mob_tab == DS_MOB_TAB_APPS) {
        int is_games = (s_mob_tab == DS_MOB_TAB_GAMES);
        const char *cur_cat = is_games ? s_mob_games_cat : s_mob_apps_cat;

        /* Yatay kategori haplari */
        lv_obj_t *pills = lv_obj_create(g_content);
        lv_obj_remove_style_all(pills);
        lv_obj_set_size(pills, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(pills, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(pills, ds_u(8), 0);
        lv_obj_set_style_pad_bottom(pills, ds_u(4), 0);
        lv_obj_set_scroll_dir(pills, LV_DIR_HOR);
        lv_obj_set_scrollbar_mode(pills, LV_SCROLLBAR_MODE_OFF);

        lv_obj_t *all_p = ds_mob_cat_pill(pills, "Tümü", cur_cat[0] == 0);
        lv_obj_add_event_cb(all_p, is_games ? ds_mob_games_cat_cb : ds_mob_apps_cat_cb,
                            LV_EVENT_CLICKED, (void *)"");

        for (int i = 0; i < g_app_count; i++) {
            ds_app_t *a = &g_apps[i];
            if (!ds_app_platform_ok(a) || a->from_installed) continue;
            int gmatch = deq_ci(a->category, "Oyunlar");
            if (is_games && !gmatch) continue;
            if (!is_games && (gmatch || deq_ci(a->category, "Yüklü"))) continue;
            const char *cat = a->category[0] ? a->category : "Genel";
            int seen = 0;
            for (int j = 0; j < i; j++) {
                ds_app_t *aj = &g_apps[j];
                if (!ds_app_platform_ok(aj) || aj->from_installed) continue;
                int gmj = deq_ci(aj->category, "Oyunlar");
                if (is_games && !gmj) continue;
                if (!is_games && (gmj || deq_ci(aj->category, "Yüklü"))) continue;
                const char *cj = aj->category[0] ? aj->category : "Genel";
                if (deq_ci(cj, cat)) { seen = 1; break; }
            }
            if (seen) continue;
            lv_obj_t *cp = ds_mob_cat_pill(pills, cat, deq_ci(cur_cat, cat));
            lv_obj_add_event_cb(cp, is_games ? ds_mob_games_cat_cb : ds_mob_apps_cat_cb,
                                LV_EVENT_CLICKED, (void *)cat);
        }

        int vis[DS_MAX_APPS];
        int vis_n = 0;
        for (int i = 0; i < g_app_count; i++) {
            ds_app_t *a = &g_apps[i];
            if (!ds_app_platform_ok(a) || a->from_installed) continue;
            int gmatch = deq_ci(a->category, "Oyunlar");
            if (is_games && !gmatch) continue;
            if (!is_games && (gmatch || deq_ci(a->category, "Yüklü"))) continue;
            if (cur_cat[0] && !deq_ci(a->category[0] ? a->category : "Genel", cur_cat)) continue;
            vis[vis_n++] = i;
        }

        if (vis_n == 0) {
            ds_mob_empty_card("Bu kategoride uyumlu paket bulunamadı.");
            return;
        }

        ds_mob_showcase_banner(g_content, vis[0],
                               is_games ? "ÖNE ÇIKAN OYUN" : "TASARIM VE PERFORMANS");

        lv_obj_t *sec_hdr = lv_obj_create(g_content);
        lv_obj_remove_style_all(sec_hdr);
        lv_obj_set_size(sec_hdr, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_border_width(sec_hdr, 1, 0);
        lv_obj_set_style_border_side(sec_hdr, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_color(sec_hdr, lv_color_hex(ds_mob_brd_col()), 0);
        lv_obj_set_style_border_opa(sec_hdr, ds_mob_brd_opa(), 0);
        lv_obj_set_style_pad_top(sec_hdr, ds_u(12), 0);
        lv_obj_set_style_pad_bottom(sec_hdr, ds_u(2), 0);
        lv_obj_set_flex_flow(sec_hdr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sec_hdr, LV_FLEX_ALIGN_SPACE_BETWEEN,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_scrollable(sec_hdr, false);

        lv_obj_t *sh = lv_label_create(sec_hdr);
        lv_label_set_text(sh, is_games ? "En Popüler Oyunlar" : "En Popüler Uygulamalar");
        lv_obj_set_style_text_color(sh, lv_color_hex(ds_mob_txt()), 0);
        if (s_font_mob_hero) lv_obj_set_style_text_font(sh, s_font_mob_hero, 0);

        lv_obj_t *sc = lv_label_create(sec_hdr);
        lv_label_set_text_fmt(sc, is_games ? "%d oyun" : "%d uygulama", vis_n);
        lv_obj_set_style_text_color(sc, lv_color_hex(ds_mob_accent()), 0);
        if (s_font_mob_desc) lv_obj_set_style_text_font(sc, s_font_mob_desc, 0);

        for (int i = 0; i < vis_n; i++) {
            ds_mob_app_row(g_content, vis[i], i + 1, i < vis_n - 1);
        }
        return;
    }

    /* 3. KUTUPHANE SEKMESI (Yuklu + Yerel .WLF) */
    if (s_mob_tab == DS_MOB_TAB_LIBRARY) {
        static const char *const k_lib_pills[3] = { "Tümü", "Yüklü", "Yerel .WLF" };
        lv_obj_t *pills = lv_obj_create(g_content);
        lv_obj_remove_style_all(pills);
        lv_obj_set_size(pills, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(pills, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(pills, ds_u(8), 0);
        lv_obj_set_style_pad_bottom(pills, ds_u(4), 0);
        lv_obj_set_scrollable(pills, false);

        for (int f = 0; f < 3; f++) {
            lv_obj_t *fp = ds_mob_cat_pill(pills, k_lib_pills[f], s_mob_lib_filter == f);
            lv_obj_add_event_cb(fp, ds_mob_lib_filter_cb, LV_EVENT_CLICKED, (void *)(intptr_t)f);
        }

        if (s_mob_lib_filter == 0 || s_mob_lib_filter == 2) {
            ds_scan_local_pkgs();
            lv_obj_t *lcard = lv_obj_create(g_content);
            lv_obj_remove_style_all(lcard);
            lv_obj_set_size(lcard, LV_PCT(100), LV_SIZE_CONTENT);
            ds_style_card(lcard, 22, 14);
            lv_obj_set_flex_flow(lcard, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(lcard, ds_u(6), 0);
            lv_obj_set_scrollable(lcard, false);

            lv_obj_t *lhdr = lv_obj_create(lcard);
            lv_obj_remove_style_all(lhdr);
            lv_obj_set_size(lhdr, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(lhdr, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(lhdr, LV_FLEX_ALIGN_SPACE_BETWEEN,
                                  LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_scrollable(lhdr, false);

            lv_obj_t *lt_col = lv_obj_create(lhdr);
            lv_obj_remove_style_all(lt_col);
            lv_obj_set_flex_grow(lt_col, 1);
            lv_obj_set_height(lt_col, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(lt_col, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(lt_col, ds_u(2), 0);
            lv_obj_set_scrollable(lt_col, false);

            lv_obj_t *lt = lv_label_create(lt_col);
            lv_label_set_text(lt, "Yerel .WLF Paketleri");
            lv_obj_set_style_text_color(lt, lv_color_hex(ds_mob_txt()), 0);
            if (s_font_mob_title) lv_obj_set_style_text_font(lt, s_font_mob_title, 0);

            lv_obj_t *ls = lv_label_create(lt_col);
            lv_label_set_text(ls, "/userdata/Downloads/ · Yalnızca Roca .wlf");
            lv_obj_set_style_text_color(ls, lv_color_hex(ds_mob_txt_sec()), 0);
            if (s_font_mob_small) lv_obj_set_style_text_font(ls, s_font_mob_small, 0);

            lv_obj_t *scan_b = ds_button(lhdr, "Tara", ds_mob_elev2(), ds_mob_accent(), ds_u(62), ds_u(28));
            if (s_font_mob_small) lv_obj_set_style_text_font(scan_b, s_font_mob_small, 0);
            lv_obj_add_event_cb(scan_b, ds_mob_lib_filter_cb, LV_EVENT_CLICKED, (void *)(intptr_t)s_mob_lib_filter);

            if (g_local_pkg_count == 0) {
                lv_obj_t *em = lv_label_create(lcard);
                lv_label_set_text(em, "/userdata/Downloads/ veya /userdata/ içinde yerel .wlf paketi bulunamadı.");
                lv_obj_set_width(em, LV_PCT(100));
                lv_label_set_long_mode(em, LV_LABEL_LONG_WRAP);
                lv_obj_set_style_text_color(em, lv_color_hex(ds_mob_txt_sec()), 0);
                if (s_font_mob_small) lv_obj_set_style_text_font(em, s_font_mob_small, 0);
            } else {
                for (int i = 0; i < g_local_pkg_count; i++) {
                    ds_mob_local_row(lcard, i, i < g_local_pkg_count - 1);
                }
            }
        }

        if (s_mob_lib_filter == 0 || s_mob_lib_filter == 1) {
            int cnt = arctian_store && arctian_store->count_installed
                      ? arctian_store->count_installed() : 0;

            lv_obj_t *ihdr = lv_obj_create(g_content);
            lv_obj_remove_style_all(ihdr);
            lv_obj_set_size(ihdr, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_style_pad_top(ihdr, ds_u(4), 0);
            lv_obj_set_flex_flow(ihdr, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(ihdr, LV_FLEX_ALIGN_SPACE_BETWEEN,
                                  LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_scrollable(ihdr, false);

            lv_obj_t *ih = lv_label_create(ihdr);
            lv_label_set_text(ih, "Yüklü Uygulamaların");
            lv_obj_set_style_text_color(ih, lv_color_hex(ds_mob_txt()), 0);
            if (s_font_mob_hero) lv_obj_set_style_text_font(ih, s_font_mob_hero, 0);

            lv_obj_t *icnt = lv_label_create(ihdr);
            lv_label_set_text_fmt(icnt, "%d yüklü", cnt);
            lv_obj_set_style_text_color(icnt, lv_color_hex(ds_mob_txt_sec()), 0);
            if (s_font_mob_desc) lv_obj_set_style_text_font(icnt, s_font_mob_desc, 0);

            if (cnt == 0) {
                ds_mob_empty_card("Henüz yüklü uygulaman yok. Keşfetmeye başlamak için Bugün sekmesine göz at.");
            } else {
                lv_obj_t *icard = lv_obj_create(g_content);
                lv_obj_remove_style_all(icard);
                lv_obj_set_size(icard, LV_PCT(100), LV_SIZE_CONTENT);
                ds_style_card(icard, 22, 14);
                lv_obj_set_flex_flow(icard, LV_FLEX_FLOW_COLUMN);
                lv_obj_set_style_pad_row(icard, ds_u(2), 0);
                lv_obj_set_scrollable(icard, false);

                int valid_n = 0;
                for (int i = 0; i < cnt; i++) {
                    const char *id = arctian_store->installed_id(i);
                    if (id && id[0]) valid_n++;
                }
                int idx_k = 0;
                for (int i = 0; i < cnt; i++) {
                    const char *id = arctian_store->installed_id(i);
                    if (!id || !id[0]) continue;
                    const char *title = arctian_store->installed_title(i);
                    const char *ver = arctian_store->installed_version_at(i);
                    ds_app_t *fa = ds_find_feed(id);
                    ds_mob_installed_row(icard, id, title, ver, fa, idx_k < valid_n - 1);
                    idx_k++;
                }
            }
        }
        return;
    }

    /* 4. ARA SEKMESI */
    if (!g_query[0]) {
        static const char *const k_trending[6] = {
            "Firefox", "DOOM", "Notlar", "Medya", "Raycaster", "Arctian"
        };
        lv_obj_t *kh = lv_label_create(g_content);
        lv_label_set_text(kh, "Keşfet");
        lv_obj_set_style_text_color(kh, lv_color_hex(ds_mob_txt()), 0);
        if (s_font_mob_hero) lv_obj_set_style_text_font(kh, s_font_mob_hero, 0);

        lv_obj_t *wrap = lv_obj_create(g_content);
        lv_obj_remove_style_all(wrap);
        lv_obj_set_size(wrap, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(wrap, ds_u(8), 0);
        lv_obj_set_style_pad_row(wrap, ds_u(8), 0);
        lv_obj_set_scrollable(wrap, false);

        for (int i = 0; i < 6; i++) {
            lv_obj_t *tb = lv_button_create(wrap);
            lv_obj_set_size(tb, LV_SIZE_CONTENT, ds_u(32));
            lv_obj_set_style_radius(tb, ds_mob_radius(12), 0);
            lv_obj_set_style_bg_color(tb, lv_color_hex(ds_mob_elev1()), 0);
            lv_obj_set_style_bg_opa(tb, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(tb, 1, 0);
            lv_obj_set_style_border_color(tb, lv_color_hex(ds_mob_brd_col()), 0);
            lv_obj_set_style_border_opa(tb, ds_mob_brd_opa(), 0);
            lv_obj_set_style_shadow_width(tb, 0, 0);
            lv_obj_set_style_pad_hor(tb, ds_u(12), 0);
            lv_obj_t *tl = lv_label_create(tb);
            lv_label_set_text(tl, k_trending[i]);
            lv_obj_set_style_text_color(tl, lv_color_hex(ds_mob_accent()), 0);
            if (s_font_mob_desc) lv_obj_set_style_text_font(tl, s_font_mob_desc, 0);
            lv_obj_center(tl);
            lv_obj_add_event_cb(tb, ds_mob_quick_search_cb, LV_EVENT_CLICKED, (void *)k_trending[i]);
        }

        lv_obj_t *rh = lv_label_create(g_content);
        lv_label_set_text(rh, "Önerilenler");
        lv_obj_set_style_text_color(rh, lv_color_hex(ds_mob_txt()), 0);
        if (s_font_mob_hero) lv_obj_set_style_text_font(rh, s_font_mob_hero, 0);
        lv_obj_set_style_pad_top(rh, ds_u(8), 0);

        int rec[DS_MAX_APPS];
        int rec_n = 0;
        for (int i = 0; i < g_app_count; i++) {
            ds_app_t *a = &g_apps[i];
            if (!ds_app_platform_ok(a) || a->from_installed) continue;
            rec[rec_n++] = i;
        }
        for (int i = 0; i < rec_n; i++) {
            ds_mob_app_row(g_content, rec[i], 0, i < rec_n - 1);
        }
        return;
    }

    int vis[DS_MAX_APPS];
    int vis_n = 0;
    for (int i = 0; i < g_app_count; i++) {
        ds_app_t *a = &g_apps[i];
        if (!ds_app_platform_ok(a)) continue;
        if (dhas_ci(a->title, g_query) ||
            dhas_ci(a->publisher, g_query) ||
            dhas_ci(a->category, g_query) ||
            dhas_ci(a->desc, g_query) ||
            dhas_ci(a->id, g_query)) {
            vis[vis_n++] = i;
        }
    }
    if (vis_n == 0) {
        ds_mob_empty_card("Sonuç bulunamadı. Başka bir anahtar kelime deneyin.");
        return;
    }
    lv_obj_t *cnt_l = lv_label_create(g_content);
    lv_label_set_text_fmt(cnt_l, "%d sonuç bulundu", vis_n);
    lv_obj_set_style_text_color(cnt_l, lv_color_hex(ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(cnt_l, s_font_mob_small, 0);

    for (int i = 0; i < vis_n; i++) {
        ds_mob_app_row(g_content, vis[i], 0, i < vis_n - 1);
    }
}

static void ds_page(void) {
    if (s_mob_mode) {
        if (g_page == PAGE_DETAIL) ds_mob_page_detail();
        else ds_mob_page_main();
        return;
    }
    switch (g_page) {
    case PAGE_HOME: ds_page_home(); break;
    case PAGE_SEARCH: ds_page_search(); break;
    case PAGE_CATS: ds_page_cats(); break;
    case PAGE_LIB: ds_page_lib(); break;
    case PAGE_UPDATES: ds_page_updates(); break;
    case PAGE_WALLS: ds_page_walls(); break;
    case PAGE_DETAIL: ds_page_detail(); break;
    }
}

static void ds_rebuild(void) {
    if (!g_content) return;
    lv_obj_clean(g_content);
    if (s_mob_mode) ds_mob_pill_update();
    else ds_set_nav_active();
    ds_page();
}

/* ---------------- Arayuz kurulumu ---------------- */
/* Spec DuckStore: sol kenar cubugu184 px, ogeler34 px +6 px yaricap,
 *16 px ikon +10 px bosluk, aktif ogede sol3 px vurgu cubugu,
 * bolum basliklari11 px, sayac rozeti mavi daire. */
static const char *g_nav_labels[6] = {
    "Ana Sayfa", "Ara", "Kategoriler", "Kitaplığım", "Güncellemeler", "Arka Planlar"
};

static void ds_build_nav(void) {
    g_nav = lv_obj_create(g_body);
    lv_obj_remove_style_all(g_nav);
    lv_obj_set_size(g_nav, dk_s(188), LV_PCT(100));
    lv_obj_set_style_bg_color(g_nav, lv_color_hex(ds_col_nav_bg()), 0);
    lv_obj_set_style_bg_opa(g_nav, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(g_nav, dk_s(10), 0);
    lv_obj_set_style_pad_row(g_nav, dk_s(3), 0);
    lv_obj_set_flex_flow(g_nav, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(g_nav, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(g_nav, 1, 0);
    lv_obj_set_style_border_side(g_nav, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_color(g_nav, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(g_nav, ds_opa_card_brd(), 0);

    /* Bolum basligi (spec: 11 px, #7d8491) */
    lv_obj_t *sec = lv_label_create(g_nav);
    lv_label_set_text(sec, "MAĞAZA");
    lv_obj_set_style_text_color(sec, lv_color_hex(0x7D8491), 0);
    if (s_font_small) lv_obj_set_style_text_font(sec, s_font_small, 0);
    lv_obj_set_style_pad_top(sec, 2, 0);
    lv_obj_set_style_pad_bottom(sec, 4, 0);

    for (int i = 0; i < 6; i++) {
        g_navctx[i].page = i;
        lv_obj_t *b = lv_obj_create(g_nav);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, LV_PCT(100), dk_s(38));
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(ds_col_nav_bg()), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, dk_s(10), 0);
        lv_obj_set_style_pad_left(b, dk_s(12), 0);
        lv_obj_set_style_pad_right(b, dk_s(10), 0);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, ds_nav_cb, LV_EVENT_CLICKED, &g_navctx[i]);
        adl_focus_ring_attach(b);

        lv_obj_t *rod = lv_obj_create(b);
        lv_obj_remove_style_all(rod);
        lv_obj_set_size(rod, 3, dk_s(16));
        lv_obj_set_style_radius(rod, 2, 0);
        lv_obj_set_style_bg_color(rod, lv_color_hex(0x60A5FA), 0);
        lv_obj_set_style_bg_opa(rod, LV_OPA_COVER, 0);
        lv_obj_add_flag(rod, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_align(rod, LV_ALIGN_LEFT_MID, 1, 0);
        lv_obj_add_flag(rod, LV_OBJ_FLAG_HIDDEN);

        (void)ds_svg_icon(b, DS_NAV_IC[i][0], dk_s(16));

        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, g_nav_labels[i]);
        lv_obj_set_style_text_color(l, lv_color_hex(0xB4BAC5), 0);
        if (i == 5) lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);

        g_nav_btns[i] = b;
        g_nav_rod[i] = rod;
        g_nav_lbl[i] = l;
    }

    g_status = lv_label_create(g_nav);
    lv_obj_set_width(g_status, LV_PCT(100));
    lv_label_set_long_mode(g_status, LV_LABEL_LONG_WRAP);
    lv_label_set_text(g_status, "");
    lv_obj_set_style_text_color(g_status, lv_color_hex(ADL_TEXT_DIM), 0);
    if (s_font_small) lv_obj_set_style_text_font(g_status, s_font_small, 0);
    lv_obj_set_style_pad_top(g_status, dk_s(12), 0);
}

/* Spec: 50 px arac satiri — sol iki 30 px gezinme dugmesi, sagda 300x32
 * arama kutusu ve 30 px daire avatar. */
static lv_obj_t *ds_toolbar_icon_btn(lv_obj_t *parent, const char *svg) {
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, dk_s(34), dk_s(34));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(ds_col_card()), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(b, ds_opa_card_brd(), 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *ic = ds_icon(b, svg, dk_s(16));
    if (ic) lv_obj_center(ic);
    return b;
}

static void ds_build_toolbar(void) {
    g_toolbar = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_toolbar);
    lv_obj_set_size(g_toolbar, LV_PCT(100), dk_s(50));
    lv_obj_set_style_bg_color(g_toolbar, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(g_toolbar, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(g_toolbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_toolbar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(g_toolbar, dk_s(10), 0);
    lv_obj_set_style_pad_left(g_toolbar, dk_s(14), 0);
    lv_obj_set_style_pad_right(g_toolbar, dk_s(14), 0);
    lv_obj_remove_flag(g_toolbar, LV_OBJ_FLAG_SCROLLABLE);

    g_back_btn = ds_toolbar_icon_btn(g_toolbar,
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#C9CED8\" stroke-width=\"2\"><path d=\"M15 18l-6-6 6-6\"/></svg>");
    lv_obj_add_event_cb(g_back_btn, ds_tb_back_cb, LV_EVENT_CLICKED, 0);
    g_fwd_btn = ds_toolbar_icon_btn(g_toolbar,
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#C9CED8\" stroke-width=\"2\"><path d=\"M9 18l6-6-6-6\"/></svg>");
    lv_obj_add_event_cb(g_fwd_btn, ds_tb_fwd_cb, LV_EVENT_CLICKED, 0);

    ds_badge_pill(g_toolbar, DS_PLAT_BADGE,
                  ds_dark_glass() ? 0x1E293Bu : ADL_SURFACE_2, 0x7FA8F0u);

    lv_obj_t *sp = lv_obj_create(g_toolbar);
    lv_obj_remove_style_all(sp);
    lv_obj_set_size(sp, 0, 1);
    lv_obj_set_flex_grow(sp, 1);

    /* Arama kutusu: 300x34 pill */
    g_search_ta = lv_textarea_create(g_toolbar);
    lv_textarea_set_one_line(g_search_ta, true);
    lv_textarea_set_placeholder_text(g_search_ta, "Uygulamalar, oyunlar, daha fazlası");
    lv_obj_set_size(g_search_ta, dk_s(300), dk_s(34));
    lv_obj_set_style_radius(g_search_ta, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_search_ta, lv_color_hex(ds_col_inp()), 0);
    lv_obj_set_style_border_width(g_search_ta, 1, 0);
    lv_obj_set_style_border_color(g_search_ta, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(g_search_ta, ds_opa_card_brd(), 0);
    lv_obj_set_style_pad_hor(g_search_ta, dk_s(14), 0);
    lv_obj_set_style_pad_ver(g_search_ta, dk_s(6), 0);
    lv_obj_set_style_text_color(g_search_ta, lv_color_hex(ADL_TEXT), 0);
    lv_obj_set_style_text_color(g_search_ta, lv_color_hex(ADL_TEXT_DIM), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(g_search_ta, ds_search_cb, LV_EVENT_READY, 0);

    /* Avatar:30 px daire, "K" (spec: #2a3550 / #dbe7ff) */
    lv_obj_t *av = lv_obj_create(g_toolbar);
    lv_obj_remove_style_all(av);
    lv_obj_set_size(av, 30, 30);
    lv_obj_set_style_radius(av, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(av, lv_color_hex(0x2A3550), 0);
    lv_obj_set_style_bg_opa(av, LV_OPA_COVER, 0);
    lv_obj_t *al = lv_label_create(av);
    lv_label_set_text(al, "K");
    lv_obj_set_style_text_color(al, lv_color_hex(0xDBE7FF), 0);
    lv_obj_center(al);
}

static void ds_build_content(void) {
    g_content = lv_obj_create(g_body);
    lv_obj_remove_style_all(g_content);
    lv_obj_set_height(g_content, LV_PCT(100));
    lv_obj_set_flex_grow(g_content, 1);
    lv_obj_set_style_bg_color(g_content, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_bg_opa(g_content, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(g_content, 20, 0);
    lv_obj_set_style_pad_left(g_content, 22, 0);
    lv_obj_set_style_pad_right(g_content, 22, 0);
    lv_obj_set_style_pad_row(g_content, 10, 0);
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scroll_dir(g_content, LV_DIR_VER);
}

static void ds_build_mobile_ui(void) {
    static const char *const k_mob_tabs[5] = {
        "Bugün", "Oyunlar", "Uygulamalar", "Kütüphane", "Ara"
    };
    int st_h  = mobile_shell_is_active() ? mobile_shell_status_h() : 0;
    int nav_h = mobile_shell_is_active() ? mobile_shell_nav_h() : 0;
    s_last_st_h  = st_h;
    s_last_nav_h = nav_h;

    lv_obj_add_flag(g_win, LV_OBJ_FLAG_USER_4);
    lv_obj_set_flex_flow(g_win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_win, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_bg_color(g_win, lv_color_hex(ds_mob_bg()), 0);
    lv_obj_set_style_bg_opa(g_win, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_win, 0, 0);
    lv_obj_set_style_radius(g_win, 0, 0);
    lv_obj_set_style_pad_left(g_win, 0, 0);
    lv_obj_set_style_pad_right(g_win, 0, 0);
    lv_obj_set_style_pad_top(g_win, st_h, 0);
    lv_obj_set_style_pad_bottom(g_win, nav_h, 0);
    lv_obj_set_style_pad_row(g_win, 0, 0);
    lv_obj_set_scrollable(g_win, false);

    /* 1. Ust marka seridi + buyuk baslik + logo avatar dugmesi */
    g_mob_header = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_mob_header);
    lv_obj_set_size(g_mob_header, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g_mob_header, lv_color_hex(ds_mob_bg()), 0);
    lv_obj_set_style_bg_opa(g_mob_header, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(g_mob_header, ds_u(16), 0);
    lv_obj_set_style_pad_top(g_mob_header, ds_u(8), 0);
    lv_obj_set_style_pad_bottom(g_mob_header, ds_u(8), 0);
    lv_obj_set_style_pad_row(g_mob_header, ds_u(6), 0);
    lv_obj_set_flex_flow(g_mob_header, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(g_mob_header, false);

    /* Marka seridi ("Bugun" sekmesinde gosterilir) */
    g_mob_header_brand = lv_obj_create(g_mob_header);
    lv_obj_remove_style_all(g_mob_header_brand);
    lv_obj_set_size(g_mob_header_brand, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g_mob_header_brand, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_mob_header_brand, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(g_mob_header_brand, false);

    lv_obj_t *bl = lv_obj_create(g_mob_header_brand);
    lv_obj_remove_style_all(bl);
    lv_obj_set_size(bl, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bl, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bl, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bl, ds_u(7), 0);
    lv_obj_set_scrollable(bl, false);

    (void)ds_mob_self_logo(bl, ds_u(22));

    lv_obj_t *bn = lv_label_create(bl);
    lv_label_set_text(bn, "DuckStore");
    lv_obj_set_style_text_color(bn, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_title) lv_obj_set_style_text_font(bn, s_font_mob_title, 0);

    ds_badge_pill(g_mob_header_brand, "ROCA .WLF", ds_mob_elev1(), 0x38BDF8u);

    /* Baslik satiri (buyuk baslik + yenile + logo avatar) */
    lv_obj_t *hrow = lv_obj_create(g_mob_header);
    lv_obj_remove_style_all(hrow);
    lv_obj_set_size(hrow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hrow, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(hrow, false);

    g_mob_header_title = lv_label_create(hrow);
    lv_label_set_text(g_mob_header_title, "Bugün");
    lv_obj_set_style_text_color(g_mob_header_title, lv_color_hex(ds_mob_txt()), 0);
    if (s_font_mob_big) lv_obj_set_style_text_font(g_mob_header_title, s_font_mob_big, 0);

    lv_obj_t *hacts = lv_obj_create(hrow);
    lv_obj_remove_style_all(hacts);
    lv_obj_set_size(hacts, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hacts, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hacts, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hacts, ds_u(8), 0);
    lv_obj_set_scrollable(hacts, false);

    lv_obj_t *ref_b = ds_button(hacts, "Yenile", ds_mob_elev1(), ds_mob_accent(), ds_u(66), ds_u(30));
    lv_obj_set_style_border_width(ref_b, 1, 0);
    lv_obj_set_style_border_color(ref_b, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(ref_b, ds_mob_brd_opa(), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(ref_b, s_font_mob_small, 0);
    lv_obj_add_event_cb(ref_b, ds_refresh_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *av_ring = lv_obj_create(hacts);
    lv_obj_remove_style_all(av_ring);
    lv_obj_set_size(av_ring, ds_u(34), ds_u(34));
    lv_obj_set_style_radius(av_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(av_ring, lv_color_hex(0x0A84FFu), 0);
    lv_obj_set_style_bg_grad_color(av_ring, lv_color_hex(0x8B5CF6u), 0);
    lv_obj_set_style_bg_grad_dir(av_ring, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_bg_opa(av_ring, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(av_ring, 2, 0);
    lv_obj_set_scrollable(av_ring, false);
    lv_obj_set_clickable(av_ring, true);
    lv_obj_add_event_cb(av_ring, ds_mob_info_toggle_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *av_in = lv_obj_create(av_ring);
    lv_obj_remove_style_all(av_in);
    lv_obj_set_size(av_in, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_radius(av_in, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(av_in, lv_color_hex(ds_mob_elev1()), 0);
    lv_obj_set_style_bg_opa(av_in, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(av_in, false);
    lv_obj_set_clickable(av_in, false);
    lv_obj_t *av_ic = ds_mob_self_logo(av_in, ds_u(22));
    if (av_ic) {
        lv_obj_set_clickable(av_ic, false);
        lv_obj_center(av_ic);
    }

    /* 2. Arama cubugu (yalnizca Ara sekmesinde gorunur, g_search_ta kalici kalir) */
    g_mob_search_bar = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_mob_search_bar);
    lv_obj_set_size(g_mob_search_bar, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g_mob_search_bar, lv_color_hex(ds_mob_bg()), 0);
    lv_obj_set_style_bg_opa(g_mob_search_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(g_mob_search_bar, ds_u(16), 0);
    lv_obj_set_style_pad_bottom(g_mob_search_bar, ds_u(10), 0);
    lv_obj_set_scrollable(g_mob_search_bar, false);

    lv_obj_t *spill = lv_obj_create(g_mob_search_bar);
    lv_obj_remove_style_all(spill);
    lv_obj_set_size(spill, LV_PCT(100), ds_u(40));
    lv_obj_set_style_radius(spill, ds_mob_radius(12), 0);
    lv_obj_set_style_bg_color(spill, lv_color_hex(ds_mob_elev1()), 0);
    lv_obj_set_style_bg_opa(spill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(spill, 1, 0);
    lv_obj_set_style_border_color(spill, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(spill, ds_mob_brd_opa(), 0);
    lv_obj_set_style_pad_left(spill, ds_u(12), 0);
    lv_obj_set_style_pad_right(spill, ds_u(8), 0);
    lv_obj_set_style_pad_column(spill, ds_u(8), 0);
    lv_obj_set_flex_flow(spill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(spill, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(spill, false);
    lv_obj_add_event_cb(spill, ds_mob_search_focus_cb, LV_EVENT_CLICKED, 0);

    (void)ds_icon(spill, ds_mob_tab_svg(DS_MOB_TAB_SEARCH, 0), ds_u(16));

    g_search_ta = lv_textarea_create(spill);
    lv_obj_remove_style_all(g_search_ta);
    lv_textarea_set_one_line(g_search_ta, true);
    lv_textarea_set_placeholder_text(g_search_ta, "Oyunlar, uygulamalar, geliştiriciler...");
    if (g_query[0]) lv_textarea_set_text(g_search_ta, g_query);
    lv_obj_set_flex_grow(g_search_ta, 1);
    lv_obj_set_height(g_search_ta, ds_u(24));
    lv_obj_set_style_text_color(g_search_ta, lv_color_hex(ds_mob_txt()), 0);
    lv_obj_set_style_text_color(g_search_ta, lv_color_hex(ds_mob_txt_sec()), LV_PART_TEXTAREA_PLACEHOLDER);
    if (s_font_mob_desc) lv_obj_set_style_text_font(g_search_ta, s_font_mob_desc, 0);
    lv_obj_add_event_cb(g_search_ta, ds_mob_search_changed_cb, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(g_search_ta, ds_mob_search_changed_cb, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(g_search_ta, ds_mob_search_focus_cb, LV_EVENT_CLICKED, 0);
    lv_obj_add_event_cb(g_search_ta, ds_mob_search_focus_cb, LV_EVENT_FOCUSED, 0);

    g_mob_search_clr = ds_button(spill, "X", ds_mob_elev3(), ds_mob_txt(), ds_u(24), ds_u(24));
    if (s_font_mob_small) lv_obj_set_style_text_font(g_mob_search_clr, s_font_mob_small, 0);
    lv_obj_add_event_cb(g_mob_search_clr, ds_mob_search_clear_cb, LV_EVENT_CLICKED, 0);
    lv_obj_set_hidden(g_mob_search_clr, g_query[0] == 0);

    /* 3. Durum ve ilerleme seridi */
    g_mob_status_bar = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_mob_status_bar);
    lv_obj_set_size(g_mob_status_bar, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g_mob_status_bar, lv_color_hex(ds_mob_bg()), 0);
    lv_obj_set_style_bg_opa(g_mob_status_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(g_mob_status_bar, ds_u(16), 0);
    lv_obj_set_style_pad_bottom(g_mob_status_bar, ds_u(6), 0);
    lv_obj_set_style_pad_row(g_mob_status_bar, ds_u(4), 0);
    lv_obj_set_flex_flow(g_mob_status_bar, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(g_mob_status_bar, false);

    g_status = lv_label_create(g_mob_status_bar);
    lv_obj_set_width(g_status, LV_PCT(100));
    lv_label_set_long_mode(g_status, LV_LABEL_LONG_WRAP);
    lv_label_set_text(g_status, s_status_msg);
    lv_obj_set_style_text_color(g_status, lv_color_hex(s_status_col ? s_status_col : ds_mob_txt_sec()), 0);
    if (s_font_mob_small) lv_obj_set_style_text_font(g_status, s_font_mob_small, 0);

    g_mob_prog_bar = lv_bar_create(g_mob_status_bar);
    lv_obj_set_size(g_mob_prog_bar, LV_PCT(100), ds_u(4));
    lv_bar_set_range(g_mob_prog_bar, 0, 100);
    lv_bar_set_value(g_mob_prog_bar, s_mob_install_pct, LV_ANIM_OFF);
    lv_obj_set_style_radius(g_mob_prog_bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_mob_prog_bar, lv_color_hex(ds_mob_elev2()), LV_PART_MAIN);
    lv_obj_set_style_radius(g_mob_prog_bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_mob_prog_bar, lv_color_hex(ds_mob_accent()), LV_PART_INDICATOR);
    lv_obj_set_hidden(g_mob_prog_bar, !(s_mob_installing_id[0] && s_mob_install_pct > 0));

    if (!s_status_msg[0] && !s_mob_installing_id[0]) lv_obj_set_hidden(g_mob_status_bar, true);

    /* 4. Tek sutun kaydirilabilir ana icerik alani */
    g_content = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_content);
    lv_obj_set_width(g_content, LV_PCT(100));
    lv_obj_set_flex_grow(g_content, 1);
    lv_obj_set_style_bg_color(g_content, lv_color_hex(ds_mob_bg()), 0);
    lv_obj_set_style_bg_opa(g_content, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(g_content, ds_u(16), 0);
    lv_obj_set_style_pad_top(g_content, ds_u(4), 0);
    lv_obj_set_style_pad_bottom(g_content, ds_u(14), 0);
    lv_obj_set_style_pad_row(g_content, ds_u(14), 0);
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scroll_dir(g_content, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_content, LV_SCROLLBAR_MODE_OFF);

    /* 5. Alt 5 sekmeli navigasyon cubugu */
    g_mob_tabbar = lv_obj_create(g_win);
    lv_obj_remove_style_all(g_mob_tabbar);
    lv_obj_set_size(g_mob_tabbar, LV_PCT(100), ds_u(54));
    lv_obj_set_style_bg_color(g_mob_tabbar, lv_color_hex(ds_mob_bar_bg()), 0);
    lv_obj_set_style_bg_opa(g_mob_tabbar, 238, 0);
    lv_obj_set_style_border_width(g_mob_tabbar, 1, 0);
    lv_obj_set_style_border_side(g_mob_tabbar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(g_mob_tabbar, lv_color_hex(ds_mob_brd_col()), 0);
    lv_obj_set_style_border_opa(g_mob_tabbar, ds_mob_brd_opa(), 0);
    lv_obj_set_style_pad_hor(g_mob_tabbar, ds_u(4), 0);
    lv_obj_set_style_pad_ver(g_mob_tabbar, ds_u(4), 0);
    lv_obj_set_flex_flow(g_mob_tabbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_mob_tabbar, LV_FLEX_ALIGN_SPACE_AROUND,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(g_mob_tabbar, false);

    for (int i = 0; i < 5; i++) {
        lv_obj_t *tb = lv_obj_create(g_mob_tabbar);
        lv_obj_remove_style_all(tb);
        lv_obj_set_flex_grow(tb, 1);
        lv_obj_set_height(tb, LV_PCT(100));
        lv_obj_set_flex_flow(tb, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(tb, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(tb, ds_u(2), 0);
        lv_obj_set_scrollable(tb, false);
        lv_obj_set_clickable(tb, true);
        lv_obj_add_event_cb(tb, ds_mob_tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *ic_wrap = lv_obj_create(tb);
        lv_obj_remove_style_all(ic_wrap);
        lv_obj_set_size(ic_wrap, ds_u(24), ds_u(22));
        lv_obj_set_scrollable(ic_wrap, false);
        lv_obj_set_clickable(ic_wrap, false);

        if (i == DS_MOB_TAB_LIBRARY) {
            g_mob_lib_badge = lv_obj_create(tb);
            lv_obj_remove_style_all(g_mob_lib_badge);
            lv_obj_set_size(g_mob_lib_badge, ds_u(15), ds_u(15));
            lv_obj_set_style_radius(g_mob_lib_badge, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(g_mob_lib_badge, lv_color_hex(0xFF3B30u), 0);
            lv_obj_set_style_bg_opa(g_mob_lib_badge, LV_OPA_COVER, 0);
            lv_obj_add_flag(g_mob_lib_badge, LV_OBJ_FLAG_IGNORE_LAYOUT);
            lv_obj_align(g_mob_lib_badge, LV_ALIGN_TOP_MID, ds_u(10), 0);
            lv_obj_set_clickable(g_mob_lib_badge, false);
            g_mob_lib_badge_lbl = lv_label_create(g_mob_lib_badge);
            lv_label_set_text(g_mob_lib_badge_lbl, "0");
            lv_obj_set_style_text_color(g_mob_lib_badge_lbl, lv_color_hex(0xFFFFFFu), 0);
            if (s_font_mob_small) lv_obj_set_style_text_font(g_mob_lib_badge_lbl, s_font_mob_small, 0);
            lv_obj_center(g_mob_lib_badge_lbl);
            lv_obj_set_hidden(g_mob_lib_badge, true);
        }

        lv_obj_t *lbl = lv_label_create(tb);
        lv_label_set_text(lbl, k_mob_tabs[i]);
        lv_obj_set_style_text_color(lbl, lv_color_hex(ds_mob_txt_sec()), 0);
        if (s_font_mob_small) lv_obj_set_style_text_font(lbl, s_font_mob_small, 0);
        lv_obj_set_clickable(lbl, false);

        g_mob_tab_btns[i] = tb;
        g_mob_tab_icons[i] = ic_wrap;
        g_mob_tab_lbls[i] = lbl;
    }
}

static void ds_build_shell(void) {
    if (!g_win) return;
    s_mob_mode = ds_is_mobile();
    s_last_win_w = lv_obj_get_width(g_win);
    ds_refresh_fonts();

    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, 0);
    lv_obj_clean(g_win);

    g_toolbar = 0; g_body = 0;
    g_nav = 0; g_content = 0; g_status = 0;
    g_search_ta = 0; g_back_btn = 0; g_fwd_btn = 0;
    g_mob_header = 0; g_mob_header_brand = 0; g_mob_header_title = 0;
    g_mob_search_bar = 0; g_mob_search_clr = 0;
    g_mob_pills = 0; g_mob_status_bar = 0; g_mob_prog_bar = 0;
    g_mob_tabbar = 0; g_mob_lib_badge = 0; g_mob_lib_badge_lbl = 0;
    for (int i = 0; i < 5; i++) {
        g_mob_tab_btns[i] = 0; g_mob_tab_icons[i] = 0; g_mob_tab_lbls[i] = 0;
    }
    for (int i = 0; i < 6; i++) {
        g_nav_btns[i] = 0; g_nav_rod[i] = 0; g_nav_lbl[i] = 0;
    }

    if (s_mob_mode) {
        ds_build_mobile_ui();
    } else {
        s_last_st_h = 0;
        s_last_nav_h = 0;
        lv_obj_remove_flag(g_win, LV_OBJ_FLAG_USER_4);
        /* Spec: dikey akis —36 px pencere basligi (iskelet) +50 px arac
         * satiri ustte, altta govde (184 px yan cubuk + ana alan). */
        lv_obj_set_flex_flow(g_win, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(g_win, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_all(g_win, 0, 0);
        lv_obj_set_style_pad_row(g_win, 0, 0);

        ds_build_toolbar();

        g_body = lv_obj_create(g_win);
        lv_obj_remove_style_all(g_body);
        lv_obj_set_size(g_body, LV_PCT(100), LV_PCT(100));
        lv_obj_set_flex_grow(g_body, 1);
        lv_obj_set_flex_flow(g_body, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(g_body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_all(g_body, 0, 0);
        lv_obj_remove_flag(g_body, LV_OBJ_FLAG_SCROLLABLE);

        ds_build_nav();
        ds_build_content();
        if (s_status_msg[0] && g_status) {
            lv_label_set_text(g_status, s_status_msg);
            lv_obj_set_style_text_color(g_status, lv_color_hex(s_status_col), 0);
        }
    }
    ds_rebuild();
}

static void ds_relayout(lv_obj_t *win) {
    if (!win || !g_win) return;
    int mob = ds_is_mobile();
    int st_h = mobile_shell_is_active() ? mobile_shell_status_h() : 0;
    int nav_h = mobile_shell_is_active() ? mobile_shell_nav_h() : 0;
    int w = lv_obj_get_width(win);
    if (mob != s_mob_mode ||
        (mob && (st_h != s_last_st_h || nav_h != s_last_nav_h ||
                 (w > 0 && s_last_win_w > 0 && w != s_last_win_w)))) {
        ds_build_shell();
    } else if (w > 0) {
        s_last_win_w = w;
    }
}

static void ds_resize_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_SIZE_CHANGED)
        ds_relayout(lv_event_get_target(e));
}

/* ---------------- Giris noktasi ---------------- */
void app_entry(lv_obj_t *win, asi_t *asi) {
    s_asi = asi;

    g_win = win;
    g_toolbar = 0; g_body = 0;
    g_nav = 0; g_content = 0; g_status = 0;
    g_search_ta = 0; g_back_btn = 0; g_fwd_btn = 0;
    g_mob_header = 0; g_mob_header_brand = 0; g_mob_header_title = 0;
    g_mob_search_bar = 0; g_mob_search_clr = 0;
    g_mob_pills = 0; g_mob_status_bar = 0; g_mob_prog_bar = 0;
    g_mob_tabbar = 0; g_mob_lib_badge = 0; g_mob_lib_badge_lbl = 0;
    for (int i = 0; i < 5; i++) {
        g_mob_tab_btns[i] = 0; g_mob_tab_icons[i] = 0; g_mob_tab_lbls[i] = 0;
    }
    g_has_back = 0; g_has_fwd = 0;
    for (int i = 0; i < 6; i++) {
        g_nav_btns[i] = 0; g_nav_rod[i] = 0; g_nav_lbl[i] = 0;
    }

    g_app_count = 0;
    g_feed_ok = 0;
    g_query[0] = 0;
    g_filter_cat[0] = 0;
    g_detail_idx = -1;
    g_confirm_idx = -1;
    g_page = PAGE_HOME;
    s_mob_tab = DS_MOB_TAB_TODAY;
    s_mob_search_open = 1;
    s_mob_lib_filter = 0;
    s_mob_info_open = 0;
    s_mob_games_cat[0] = 0;
    s_mob_apps_cat[0] = 0;
    s_last_st_h = -1;
    s_last_nav_h = -1;
    s_last_win_w = 0;
    s_status_msg[0] = 0;
    s_mob_installing_id[0] = 0;
    s_mob_install_pct = 0;

    lv_obj_update_layout(win);

    ds_cfg_load();
    ds_load_offline_catalog();
    ds_sync_disk_apps();
    ds_build_shell();

    arctian_shell_set_relayout(win, ds_relayout);
    lv_obj_add_event_cb(win, ds_resize_cb, LV_EVENT_SIZE_CHANGED, 0);
    lv_obj_add_event_cb(win, ds_win_del_cb, LV_EVENT_DELETE, 0);

    ds_status("Katalog güncelleniyor... — " DS_PLAT_BADGE, ADL_TEXT_DIM);
    ds_render_now();
    ds_feed_fetch();
    if (!dstarts(g_catalog_url, "https://github.com/")) ds_walls_fetch();
}
