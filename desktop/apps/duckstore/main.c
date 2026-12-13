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
#include "svg.h"
#include <stdint.h>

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
    char arch[16];
    char icon[DS_ICON_MAX];
    char perm[64];
    int  is_system;
    uint8_t from_feed;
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

/* Spec basliklari icin ek tiny-TTF boyutlari (tema fontu15 px'tir) */
extern const unsigned char font_ttf[];
extern const unsigned int  font_ttf_len;
static lv_font_t *s_font_big = 0;     /*22 px — hero basligi */
static lv_font_t *s_font_small = 0;   /*11 px — etiket / rozet */
static lv_font_t *s_font_sec = 0;     /*15 px — bolum basligi */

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

#if defined(__aarch64__)
static int ds_ends_ci(const char *s, const char *sfx) {
    int sl = dlen(s), xl = dlen(sfx);
    if (sl < xl) return 0;
    return deq_ci(s + (sl - xl), sfx);
}
#endif

static int ds_arch_ok(const char *arch) {
    if (!arch || !arch[0]) return 1;
    if (deq_ci(arch, "any")) return 1;
    if (deq_ci(arch, ARCTIAN_ARCH_NAME)) return 1;
#if defined(__aarch64__)
    if (deq_ci(arch, "arm64")) return 1;
#else
    if (deq_ci(arch, "amd64")) return 1;
#endif
    return 0;
}

static void ds_pick_pkg(const ds_app_t *a, char *out, int cap) {
    if (!a || !out || cap <= 0) return;
    out[0] = 0;
#if defined(__aarch64__)
    if (a->pkg_arm64[0]) {
        dcpy(out, cap, a->pkg_arm64);
        return;
    }
    if (a->pkg[0]) {
        if (deq_ci(a->arch, "any") ||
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

/* ---------------- Liquid Glass tema & yardimci widget'lar ---------------- */
static int ds_dark_glass(void) { return !adl_light() && !adl_contrast(); }
static uint32_t ds_col_card(void)     { return ds_dark_glass() ? 0x151B28u : ADL_SURFACE; }
static uint32_t ds_col_card_brd(void) { return ds_dark_glass() ? 0xFFFFFFu : ADL_BORDER; }
static lv_opa_t ds_opa_card_brd(void) { return ds_dark_glass() ? 22 : (adl_contrast() ? 160 : 210); }
static uint32_t ds_col_nav_bg(void)   { return ds_dark_glass() ? 0x111520u : ADL_SURFACE; }
static uint32_t ds_col_nav_on(void)   { return ds_dark_glass() ? 0x1C2436u : ADL_SURFACE_2; }
static uint32_t ds_col_inp(void)      { return ds_dark_glass() ? 0x0D111Au : ADL_SURFACE_2; }

static void ds_style_card(lv_obj_t *c, int radius_dp, int pad_dp) {
    lv_obj_set_style_radius(c, dk_s(radius_dp), 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(ds_col_card()), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(c, ds_opa_card_brd(), 0);
    lv_obj_set_style_pad_all(c, dk_s(pad_dp), 0);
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

/* Spec: ana dugme 30-32 px, 6 px yaricap, vurgu zemin, beyaz; ikincil
 * dugme koyu zemin + kenarlik. */
static lv_obj_t *ds_button(lv_obj_t *parent, const char *txt, uint32_t bg,
                           uint32_t fg, int w, int h) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, dk_s(8), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    lv_obj_center(l);
    return b;
}

/* Ikincil dugme: koyu zemin + 1 px kenarlik */
static lv_obj_t *ds_button_ol(lv_obj_t *parent, const char *txt, int w, int h) {
    lv_obj_t *b = ds_button(parent, txt, ds_dark_glass() ? 0x1D2536u : ADL_SURFACE_2, ADL_TEXT, w, h);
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
    if (!g_status) return;
    lv_label_set_text(g_status, msg);
    lv_obj_set_style_text_color(g_status, lv_color_hex(col), 0);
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

static int ds_installed(const char *id) {
    int inst = 0;
    ds_pkg_state(id, &inst, 0);
    return inst;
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
    if (dhas_ci(g_base_url, ".txt") || dhas_ci(g_base_url, "/v1/")) {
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
} ds_builtin_t;

static const ds_builtin_t g_builtin_apps[] = {
    {
        "firefox", "Mozilla Firefox 161", "İnternet", "161.0.1", "Mozilla / Arctian", "169 MB",
        "Tam masaüstü Firefox (Wayland, Gecko, DevTools, Türkçe).",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/firefox.wlf",
        "net,fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FF7139\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M3.6 9h16.8M3.6 15h16.8M12 3a13 13 0 0 1 0 18M12 3a13 13 0 0 0 0 18\"/></svg>",
        0, 0, 0
    },
    {
        "doom", "DOOM", "Oyunlar", "1.10", "id Software / Arctian", "513 KB",
        "Klasik id Software birinci şahıs nişancı oyunu — Ring-3 motoru ve DOOM1.WAD desteği.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/doom.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#EF4444\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 3v4M12 17v4M3 12h4M17 12h4\"/><circle cx=\"12\" cy=\"12\" r=\"2.5\"/></svg>",
        0, 0, 0
    },
    {
        "raycaster", "3D Raycaster", "Oyunlar", "1.0", "Arctian", "86 KB",
        "Gerçek zamanlı 3B ışın izlemeli labirent motoru — yüksek hızlı Ring-3 framebuffer çizimi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/raycaster.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#A855F7\" stroke-width=\"1.8\"><path d=\"M12 3l8 4.5v9L12 21l-8-4.5v-9L12 3z\"/><path d=\"M12 12l8-4.5M12 12v9M12 12L4 7.5\"/></svg>",
        0, 0, 0
    },
    {
        "medya", "Medya Oynatıcı", "Medya", "1.0", "Arctian", "207 KB",
        "WAV, MP3, OGG ve FLAC ses/medya oynatıcı — spektrum görselleştirici ve çalma listesi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/medya.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#EC4899\" stroke-width=\"1.8\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M10 8l6 4-6 4V8z\"/></svg>",
        1, 0, 0
    },
    {
        "safak", "Şafak", "Ofis", "0.8.4", "Arctian", "39 KB",
        "Arctian Ofis başlangıç ekranı — son belgeler, arama ve tek tıkla uygulama başlatıcı.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/safak.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#93C5FD\" stroke-width=\"1.8\"><rect x=\"3\" y=\"3\" width=\"8\" height=\"8\" rx=\"1.5\"/><rect x=\"13\" y=\"3\" width=\"8\" height=\"8\" rx=\"1.5\"/><rect x=\"3\" y=\"13\" width=\"8\" height=\"8\" rx=\"1.5\"/><rect x=\"13\" y=\"13\" width=\"8\" height=\"8\" rx=\"1.5\"/></svg>",
        0, 0, 0
    },
    {
        "murekkep", "Mürekkep", "Ofis", "0.8.5", "Arctian", "55 KB",
        "Markdown ve düz metin belge editörü. Aç / Farklı Kaydet penceresi ile tüm klasörlerde çalışır.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/murekkep.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.8\"><path d=\"M14 3H6a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V9z\"/><path d=\"M14 3v6h6M8 13h8M8 17h6\"/></svg>",
        0, 0, 0
    },
    {
        "abakus", "Abaküs", "Ofis", "0.8.4", "Arctian", "66 KB",
        "Hücreli hesap tablosu — TOPLA/ORT formülleri, iki sayfa ve CSV Aç / Farklı Kaydet desteği.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/abakus.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#34D399\" stroke-width=\"1.8\"><rect x=\"3\" y=\"3\" width=\"18\" height=\"18\" rx=\"2\"/><path d=\"M3 9h18M3 15h18M9 3v18M15 3v18\"/></svg>",
        0, 0, 0
    },
    {
        "sahne", "Sahne", "Ofis", "0.8.4", "Arctian", "61 KB",
        "Slayt sunum editörü — yerinde metin düzenleme, tema seçimi ve .sln Aç / Farklı Kaydet.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/sahne.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FB923C\" stroke-width=\"1.8\"><rect x=\"2\" y=\"4\" width=\"20\" height=\"13\" rx=\"2\"/><path d=\"M8 21h8M12 17v4M7 10h10\"/></svg>",
        0, 0, 0
    },
    {
        "mercek", "Mercek", "Ofis", "0.8.6", "Arctian", "50 KB",
        "PDF ve PNG belge görüntüleyici — sayfa gezintisi, yakınlaştırma ve FlateDecode desteği.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/mercek.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#F87171\" stroke-width=\"1.8\"><circle cx=\"11\" cy=\"11\" r=\"7\"/><path d=\"M20 20l-4-4\"/></svg>",
        0, 0, 0
    },
    {
        "python", "Python", "Geliştirici", "1.0", "Arctian", "615 KB",
        "MicroPython yorumlayıcısı ve etkileşimli REPL — .py betiklerini doğrudan çalıştırır.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/python.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#3B82F6\" stroke-width=\"1.8\"><path d=\"M8 7l-4 5 4 5M16 7l4 5-4 5M13 5l-2 14\"/></svg>",
        1, 0, 0
    },
    {
        "lua", "Lua 5.4", "Geliştirici", "5.4.7", "Arctian", "351 KB",
        "Resmi Lua 5.4.7 betik dili yorumlayıcısı ve etkileşimli kabuk ortamı.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/lua.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#60A5FA\" stroke-width=\"1.8\"><circle cx=\"11\" cy=\"13\" r=\"7\"/><circle cx=\"18\" cy=\"6\" r=\"2\"/></svg>",
        1, 0, 0
    },
    {
        "sqlite3", "SQLite 3", "Geliştirici", "3.54.1", "Arctian", "1.5 MB",
        "SQLite 3 gömülü ilişkisel veritabanı motoru ve komut satırı SQL istemcisi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/sqlite3.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#06B6D4\" stroke-width=\"1.8\"><ellipse cx=\"12\" cy=\"6\" rx=\"7\" ry=\"3\"/><path d=\"M5 6v12c0 1.66 3.13 3 7 3s7-1.34 7-3V6M5 12c0 1.66 3.13 3 7 3s7-1.34 7-3\"/></svg>",
        1, 0, 0
    },
    {
        "make", "GNU Make", "Geliştirici", "4.4.1", "GNU / Arctian", "341 KB",
        "GNU Make 4.4.1 derleme otomasyon aracı — Makefile projelerini yerel olarak derler.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/make.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#F59E0B\" stroke-width=\"1.8\"><path d=\"M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.77-3.77a6 6 0 0 1-7.94 7.94l-6.91 6.91a2.12 2.12 0 0 1-3-3l6.91-6.91a6 6 0 0 1 7.94-7.94l-3.76 3.76z\"/></svg>",
        1, 0, 0
    },
    {
        "nano", "Nano", "Geliştirici", "1.0", "GNU / Arctian", "67 KB",
        "Terminal tabanlı hafif ve hızlı metin düzenleyici — kod ve yapılandırma dosyaları için.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/nano.wlf",
        "fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#10B981\" stroke-width=\"1.8\"><path d=\"M12 20h9M16.5 3.5a2.12 2.12 0 0 1 3 3L7 19l-4 1 1-4L16.5 3.5z\"/></svg>",
        1, 0, 0
    },
    {
        "fetch", "Fetch", "Geliştirici", "1.0", "Arctian", "543 KB",
        "TLS 1.3 destekli HTTPS komut satırı indiricisi ve REST API istemcisi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/fetch.wlf",
        "net,fs",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#38BDF8\" stroke-width=\"1.8\"><path d=\"M12 3v12m0 0l-4-4m4 4l4-4M4 17v2a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-2\"/></svg>",
        1, 0, 0
    },
    {
        "tcc", "TCC", "Geliştirici", "0.9.27", "Bellard / Arctian", "367 KB",
        "Tiny C Compiler 0.9.27 — Arctian OS üzerinde doğrudan hızlı C derleyicisi.",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/tcc.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#818CF8\" stroke-width=\"1.8\"><rect x=\"4\" y=\"4\" width=\"16\" height=\"16\" rx=\"2\"/><path d=\"M9 9h6v6H9zM9 1v3M15 1v3M9 20v3M15 20v3M1 9h3M1 15h3M20 9h3M20 15h3\"/></svg>",
        1, 0, 0
    },
    {
        "busybox", "BusyBox", "Geliştirici", "1.0", "Arctian", "383 KB",
        "POSIX kabuk ve temel UNIX araç takımı (sh, ls, grep, sed, awk, cat ve daha fazlası).",
        "https://github.com/withermen/Arctian-OS/releases/download/apps-v1/busybox.wlf",
        "fs,exec",
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#94A3B8\" stroke-width=\"1.8\"><rect x=\"3\" y=\"4\" width=\"18\" height=\"16\" rx=\"2\"/><path d=\"M7 10l3 3-3 3M13 16h4\"/></svg>",
        1, 0, 0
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
            if (!a->arch[0] && b->arch && b->arch[0])
                dcpy(a->arch, sizeof(a->arch), b->arch);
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
        ds_app_t *a = &g_apps[g_app_count++];
        for (unsigned k = 0; k < sizeof(*a); k++) ((char *)a)[k] = 0;
        dcpy(a->id, sizeof(a->id), g_builtin_apps[i].id);
        ds_enrich_app(a);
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

/* ---------------- Feed ayristirma (DSF @app + catalog.txt ad=url) ---------------- */
static void ds_merge_entry(const ds_app_t *src) {
    if (!src || !src->id[0]) return;
    int idx = ds_find_ci(src->id);
    ds_app_t *dst = 0;
    if (idx >= 0) {
        dst = &g_apps[idx];
        if (dst->from_feed && ds_arch_ok(dst->arch) && !ds_arch_ok(src->arch))
            return;
    } else {
        if (g_app_count >= DS_MAX_APPS) return;
        dst = &g_apps[g_app_count++];
        for (unsigned k = 0; k < sizeof(*dst); k++) ((char *)dst)[k] = 0;
        dcpy(dst->id, sizeof(dst->id), src->id);
    }
    if (src->from_feed)    dst->from_feed = 1;
    if (src->title[0])     dcpy(dst->title, sizeof(dst->title), src->title);
    if (src->category[0])  dcpy(dst->category, sizeof(dst->category), src->category);
    if (src->version[0])   dcpy(dst->version, sizeof(dst->version), src->version);
    if (src->publisher[0]) dcpy(dst->publisher, sizeof(dst->publisher), src->publisher);
    if (src->size[0])      dcpy(dst->size, sizeof(dst->size), src->size);
    if (src->desc[0])      dcpy(dst->desc, sizeof(dst->desc), src->desc);
    if (src->pkg[0])       dcpy(dst->pkg, sizeof(dst->pkg), src->pkg);
    if (src->pkg_arm64[0]) dcpy(dst->pkg_arm64, sizeof(dst->pkg_arm64), src->pkg_arm64);
    if (src->pkg_x64[0])   dcpy(dst->pkg_x64, sizeof(dst->pkg_x64), src->pkg_x64);
    if (src->arch[0])      dcpy(dst->arch, sizeof(dst->arch), src->arch);
    if (src->icon[0])      dcpy(dst->icon, sizeof(dst->icon), src->icon);
    if (src->perm[0])      dcpy(dst->perm, sizeof(dst->perm), src->perm);
    ds_enrich_app(dst);
}

static void ds_feed_parse(const char *t, uint32_t n, int merge_builtins) {
    g_app_count = 0;
    g_is_dsf = 0;
    if (merge_builtins) ds_seed_builtins();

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
            else if (key_is(key, klen, "arch")) dcpy(tmp.arch, sizeof(tmp.arch), val);
            else if (key_is(key, klen, "icon")) dcpy(tmp.icon, sizeof(tmp.icon), val);
            else if (key_is(key, klen, "permissions")) dcpy(tmp.perm, sizeof(tmp.perm), val);
        } else {
            /* Satir bazli katalog: ad=url (veya ad.arch=, ad.pkg_aarch64=) */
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
                else if (key_is(sub, slen, "pkg_aarch64") || key_is(sub, slen, "pkg_arm64"))
                    dcpy(tmp.pkg_arm64, sizeof(tmp.pkg_arm64), val);
                else if (key_is(sub, slen, "pkg_x86_64"))
                    dcpy(tmp.pkg_x64, sizeof(tmp.pkg_x64), val);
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
    if (!dhas_ci(url, ".txt") && !dhas_ci(url, "/v1/")) {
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
    if (g_feed_rc == 0) ds_status("Katalog hazır (" ARCTIAN_ARCH_NAME ")", ADL_OK);
    else if (g_offline_fallback) ds_status("Çevrimdışı katalog (" ARCTIAN_ARCH_NAME ")", ADL_TEXT_DIM);
    else ds_status("Sunucuya ulaşılamadı (" ARCTIAN_ARCH_NAME ")", ADL_DANGER);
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

static void ds_install_done(void *u) {
    (void)u;
    if (!g_inst_body || g_inst_len == 0 || g_inst_len > WLF_MAX_PACKAGE) {
        if (g_inst_alloc && s_asi && s_asi->mem && s_asi->mem->free) {
            s_asi->mem->free(g_inst_alloc);
        }
        g_inst_alloc = 0; g_inst_body = 0; g_inst_len = 0;
        ds_status("İndirilemedi (ağ/sunucu)", ADL_DANGER);
        ds_render_now();
        ds_rebuild();
        return;
    }
    char err[110];
    err[0] = 0;
    int r = arctian_store->install(g_inst_body, g_inst_len, err, sizeof(err));
    if (g_inst_alloc && s_asi && s_asi->mem && s_asi->mem->free) {
        s_asi->mem->free(g_inst_alloc);
    }
    g_inst_alloc = 0; g_inst_body = 0; g_inst_len = 0;
    if (r == 0) {
        if (arctian_store->refresh) arctian_store->refresh();
        ds_status("Kuruldu ve Başlat Menüsüne eklendi", ADL_OK);
    } else {
        ds_status(err[0] ? err : "Kurulamadı", ADL_DANGER);
    }
    ds_render_now();
    ds_rebuild();
}

static void ds_do_install(int idx) {
    if (idx < 0 || idx >= g_app_count) return;
    ds_app_t *a = &g_apps[idx];
    if (!ds_arch_ok(a->arch)) {
        ds_status("Paket mimarisi uyumsuz", ADL_DANGER);
        ds_render_now();
        return;
    }
    if (a->perm[0] && g_confirm_idx != idx) {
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
    ds_make_url(g_inst_url, sizeof(g_inst_url), pkg_url);
    ds_status("İndiriliyor ve doğrulanıyor...", ADL_WARN);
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
        if (g_nav_rod[i]) {
            if (active) lv_obj_remove_flag(g_nav_rod[i], LV_OBJ_FLAG_HIDDEN);
            else        lv_obj_add_flag(g_nav_rod[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (g_nav_lbl[i]) lv_obj_set_style_text_color(g_nav_lbl[i],
            lv_color_hex(active ? 0xFFFFFF : 0xB4BAC5), 0);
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
    g_win = 0; g_toolbar = 0; g_body = 0;
    g_nav = 0; g_content = 0; g_status = 0;
    g_search_ta = 0; g_back_btn = 0; g_fwd_btn = 0;
    g_has_back = 0; g_has_fwd = 0;
    for (int i = 0; i < 6; i++) {
        g_nav_btns[i] = 0; g_nav_rod[i] = 0; g_nav_lbl[i] = 0;
    }
    if (s_font_big)   { lv_tiny_ttf_destroy(s_font_big);   s_font_big = 0; }
    if (s_font_small) { lv_tiny_ttf_destroy(s_font_small); s_font_small = 0; }
    if (s_font_sec)   { lv_tiny_ttf_destroy(s_font_sec);   s_font_sec = 0; }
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
    if (!ds_arch_ok(a->arch)) return 0;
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

    lv_obj_t *br = lv_obj_create(parent);
    lv_obj_remove_style_all(br);
    lv_obj_set_size(br, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(br, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(br, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(br, dk_s(6), 0);
    lv_obj_remove_flag(br, LV_OBJ_FLAG_SCROLLABLE);

    if (inst && sys) {
        lv_obj_t *ob = ds_button(br, "Aç", ADL_OK, 0xFFFFFF, dk_s(54), dk_s(h_dp));
        if (s_font_small) lv_obj_set_style_text_font(ob, s_font_small, 0);
        lv_obj_add_event_cb(ob, ds_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
        ds_badge_pill(br, "Sistem (Korumalı)",
                      ds_dark_glass() ? 0x1E293Bu : ADL_SURFACE_2, 0x94A3B8u);
    } else if (inst) {
        lv_obj_t *ob = ds_button(br, "Aç", ADL_OK, 0xFFFFFF, dk_s(60), dk_s(h_dp));
        if (s_font_small) lv_obj_set_style_text_font(ob, s_font_small, 0);
        lv_obj_add_event_cb(ob, ds_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);

        lv_obj_t *db = ds_button_ol(br, "Kaldır", dk_s(70), dk_s(h_dp));
        if (s_font_small) lv_obj_set_style_text_font(db, s_font_small, 0);
        lv_obj_add_event_cb(db, ds_uninstall_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    } else if (!ds_arch_ok(a->arch)) {
        ds_badge_pill(br, "Mimari uyumsuz",
                      ds_dark_glass() ? 0x2B1B24u : ADL_SURFACE_2, ADL_DANGER);
    } else {
        lv_obj_t *ib = ds_button(br, "Kur", ADL_ACCENT, 0xFFFFFF, dk_s(76), dk_s(h_dp));
        if (s_font_small) lv_obj_set_style_text_font(ib, s_font_small, 0);
        lv_obj_add_event_cb(ib, ds_install_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    }
    return br;
}

/* Liquid Glass uygulama karti: radius = dk_s(14), #151B28 / ADL_SURFACE,
 * 1 px #FFFFFF kenarlik (opa 22). */
static lv_obj_t *ds_card(lv_obj_t *parent, int idx) {
    ds_app_t *a = &g_apps[idx];
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, dk_s(244), LV_SIZE_CONTENT);
    ds_style_card(c, 14, 14);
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

/* One cikan uygulama (Liquid Glass hero karti) */
static lv_obj_t *ds_hero(lv_obj_t *parent, int idx) {
    ds_app_t *a = &g_apps[idx];
    lv_obj_t *hero = lv_obj_create(parent);
    lv_obj_remove_style_all(hero);
    lv_obj_set_size(hero, LV_PCT(100), LV_SIZE_CONTENT);
    ds_style_card(hero, 14, 16);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hero, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hero, dk_s(18), 0);
    lv_obj_remove_flag(hero, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ibox = lv_obj_create(hero);
    lv_obj_remove_style_all(ibox);
    lv_obj_set_size(ibox, dk_s(64), dk_s(64));
    lv_obj_set_style_radius(ibox, dk_s(14), 0);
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

/* "Onerilenler" Liquid Glass karti */
static lv_obj_t *ds_rec_card(lv_obj_t *parent, int idx) {
    ds_app_t *a = &g_apps[idx];
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    ds_style_card(c, 14, 14);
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
        if (ds_arch_ok(g_apps[i].arch)) vis[vis_n++] = i;
    }

    if (vis_n == 0) {
        ds_section(g_content, "MAĞAZA");
        lv_obj_t *m = lv_label_create(g_content);
        lv_label_set_text(m, "Bu mimari için uyumlu uygulama yok.");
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
        ds_style_card(col, 14, 10);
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

    /* Kategorileri katalogdan topla (tekil, yalniz uyumlu mimari). */
    for (int i = 0; i < g_app_count; i++) {
        if (!ds_arch_ok(g_apps[i].arch)) continue;
        const char *cat = g_apps[i].category[0] ? g_apps[i].category : "Genel";
        int seen = 0;
        for (int j = 0; j < i; j++) {
            if (!ds_arch_ok(g_apps[j].arch)) continue;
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
    ds_style_card(list, 14, 10);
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
        if (!fa) continue;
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
    lv_obj_t *def = ds_button(bar, "Varsayilan", ADL_SURFACE_2, 0xFFFFFF, 140, 38);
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
            lv_obj_set_size(row, LV_PCT(100), 56);
            lv_obj_set_style_radius(row, 10, 0);
            lv_obj_set_style_bg_color(row, lv_color_hex(ADL_SURFACE_2), 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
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
        lv_obj_set_size(row, LV_PCT(100), 64);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(ADL_SURFACE_2), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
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

static void ds_page_detail(void) {
    int idx = g_detail_idx;
    if (idx < 0 || idx >= g_app_count) { g_page = PAGE_HOME; ds_page_home(); return; }
    ds_app_t *a = &g_apps[idx];

    lv_obj_t *back = ds_button_ol(g_content, "< Geri", dk_s(82), dk_s(30));
    if (s_font_small) lv_obj_set_style_text_font(back, s_font_small, 0);
    lv_obj_add_event_cb(back, ds_back_cb, LV_EVENT_CLICKED, 0);

    /* Baslik paneli (Liquid Glass hero karti) */
    lv_obj_t *head = lv_obj_create(g_content);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    ds_style_card(head, 14, 18);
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
        ds_style_card(cbox, 14, 14);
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

static void ds_page(void) {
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
    ds_set_nav_active();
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
        lv_obj_set_size(b, LV_PCT(100), dk_s(34));
        lv_obj_set_style_radius(b, dk_s(8), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(ds_col_nav_bg()), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, dk_s(10), 0);
        lv_obj_set_style_pad_left(b, dk_s(10), 0);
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
    lv_obj_set_size(b, dk_s(30), dk_s(30));
    lv_obj_set_style_radius(b, dk_s(8), 0);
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

    lv_obj_t *sp = lv_obj_create(g_toolbar);
    lv_obj_remove_style_all(sp);
    lv_obj_set_size(sp, 0, 1);
    lv_obj_set_flex_grow(sp, 1);

    /* Arama kutusu: 300x32, #0D111A zemin */
    g_search_ta = lv_textarea_create(g_toolbar);
    lv_textarea_set_one_line(g_search_ta, true);
    lv_textarea_set_placeholder_text(g_search_ta, "Uygulamalar, oyunlar, daha fazlası");
    lv_obj_set_size(g_search_ta, dk_s(300), dk_s(32));
    lv_obj_set_style_radius(g_search_ta, dk_s(8), 0);
    lv_obj_set_style_bg_color(g_search_ta, lv_color_hex(ds_col_inp()), 0);
    lv_obj_set_style_border_width(g_search_ta, 1, 0);
    lv_obj_set_style_border_color(g_search_ta, lv_color_hex(ds_col_card_brd()), 0);
    lv_obj_set_style_border_opa(g_search_ta, ds_opa_card_brd(), 0);
    lv_obj_set_style_pad_all(g_search_ta, dk_s(6), 0);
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
    lv_obj_set_style_pad_all(g_content, 16, 0);
    lv_obj_set_style_pad_left(g_content, 20, 0);
    lv_obj_set_style_pad_right(g_content, 20, 0);
    lv_obj_set_style_pad_row(g_content, 6, 0);
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scroll_dir(g_content, LV_DIR_VER);
}

/* ---------------- Giris noktasi ---------------- */
void app_entry(lv_obj_t *win, asi_t *asi) {
    s_asi = asi;

    g_win = win;
    g_toolbar = 0; g_body = 0;
    g_nav = 0; g_content = 0; g_status = 0;
    g_search_ta = 0; g_back_btn = 0; g_fwd_btn = 0;
    g_has_back = 0; g_has_fwd = 0;
    for (int i = 0; i < 6; i++) {
        g_nav_btns[i] = 0; g_nav_rod[i] = 0; g_nav_lbl[i] = 0;
    }

    g_app_count = 0;
    g_feed_ok = 0;
    g_query[0] = 0;
    g_filter_cat[0] = 0;
    g_detail_idx = -1;
    g_page = PAGE_HOME;

    /* Spec: dikey akis —36 px pencere basligi (iskelet) +50 px arac
     * satiri ustte, altta govde (184 px yan cubuk + ana alan). */
    lv_obj_set_flex_flow(win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(win, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(win, 0, 0);
    lv_obj_set_style_pad_row(win, 0, 0);

    /* Spec basliklari icin yerel fontlar (tema fontu15 px'tir) */
    if (!s_font_big)   s_font_big   = lv_tiny_ttf_create_data(font_ttf, font_ttf_len, 22);
    if (!s_font_small) s_font_small = lv_tiny_ttf_create_data(font_ttf, font_ttf_len, 11);
    if (!s_font_sec)   s_font_sec   = lv_tiny_ttf_create_data(font_ttf, font_ttf_len, 15);

    ds_cfg_load();
    ds_load_offline_catalog();
    ds_sync_disk_apps();
    ds_build_toolbar();

    g_body = lv_obj_create(win);
    lv_obj_remove_style_all(g_body);
    lv_obj_set_size(g_body, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_grow(g_body, 1);
    lv_obj_set_flex_flow(g_body, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(g_body, 0, 0);
    lv_obj_remove_flag(g_body, LV_OBJ_FLAG_SCROLLABLE);

    ds_build_nav();
    ds_build_content();
    lv_obj_add_event_cb(win, ds_win_del_cb, LV_EVENT_DELETE, 0);

    ds_set_nav_active();
    ds_page_home();

    ds_status("Katalog güncelleniyor... (" ARCTIAN_ARCH_NAME ")", ADL_TEXT_DIM);
    ds_render_now();
    ds_feed_fetch();
    if (!dstarts(g_catalog_url, "https://github.com/")) ds_walls_fetch();

    ds_rebuild();
}
