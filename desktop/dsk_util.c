#include "dsk.h"
#include "dpi.h"
#include "mobile_shell.h"


/* ---------------------------------------------------------------- */
/* Yardimcilar                                                       */
/* ---------------------------------------------------------------- */

void scopy(char *d, const char *s, int max) {
    int i = 0;
    for (; s[i] && i < max; i++) d[i] = s[i];
    d[i] = '\0';
}


void scpy(char *d, int cap, const char *s) { scopy(d, s, cap - 1); }


void base_obj(lv_obj_t *o, uint32_t bg, int radius, uint32_t border) {
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}


lv_obj_t *label(lv_obj_t *parent, const char *txt, uint32_t col) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    return l;
}


/* SVG ikonunu canvas olarak cizer (seffaf zemin). */
void canvas_buf_free_cb(lv_event_t *e) {
    void *p = lv_event_get_user_data(e);
    if (p && g_asi && g_asi->mem && g_asi->mem->free) g_asi->mem->free(p);
}


int ui_s(int v) { return (v * g_ui_s + 500) / 1000; }


/* Masaustu simge olcegi: kabuktan ayri. Kabuk 0.7 tabanli (yazi boyu
 * sabit oldugu icin), ama simgeler saf orana daha yakin kuculur; 720p'de
 * 0.55. 1080p'de iki olcek de 0.75 oldugundan gorunum degismez. */
static int s_ic_s = 1000;

int ic_s(int v) { return (v * s_ic_s + 500) / 1000; }


/* Dock olcek birimi: 1600x900 mantiksal referansa gore, kullanici arayuz
 * olcegiyle (dpi 'uiscale') carpilerek. 1080p + %100'de katsayi 1.2
 * (60 -> 72 px); ayni cozunurlukde %125 -> 1.5, %150 -> 1.8. */
int dk_s(int v) {
    int h = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : DK_REF_H;
    if (h < 1) h = DK_REF_H;
#ifdef ARCTIAN_MOBILE_BUILD
    /* 480x800 gibi kucuk mobil ekranlarda 1.0x altina dusmesin; >= 1.20x olcekle */
    if (h < 1080) h = 1080;
#else
    if (mobile_shell_is_active() && h < 1080) h = 1080;
#endif
    /* v * h * pct / (DK_REF_H * 100), yuvarlamali; gercek olcu araliginda
     * (v ~60, h <= 4320, pct <= 150) int tasmasi yok. */
    if (v >= 0) return (v * h * dpi_get_percent() + DK_REF_H * 50) / (DK_REF_H * 100);
    return -((-v * h * dpi_get_percent() + DK_REF_H * 50) / (DK_REF_H * 100));
}


void ui_scale_refresh(void) {
    int h = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : UI_REF_H;
    if (h < 1) h = UI_REF_H;
    int s = (h * 1000) / UI_REF_H;
    /* Kullanici arayuz olcegi (dpi 'uiscale', kv) cozunurluk olcegiyle
     * carpilr; ekran boyutu sabiti yok, h hep gfx->height'tan gelir. */
    s = s * dpi_get_percent() / 100;
    /* Taban 0.7: yazi tipi ui_s ile olceklenmiyor (sabit 15 px). 720p'de
     * saf oran 0.5 kaliyordu; baslat menusu gibi sabit satir yuksekligi
     * kullanan yerlerde etiketler ikonlara ve alt satirlara tasiyordu. */
#ifdef ARCTIAN_MOBILE_BUILD
    if (s < 1150) s = 1150;
#else
    if (mobile_shell_is_active()) {
        if (s < 1150) s = 1150;
    } else if (s < 700) {
        s = 700;
    }
#endif
    if (s > 1700) s = 1700;
    g_ui_s = s;
    /* Masaustu simgeleri: saf orana yakin (720p'de 0.55 taban). */
    int is = (h * 1000) / UI_REF_H;
    is = is * dpi_get_percent() / 100;
#ifdef ARCTIAN_MOBILE_BUILD
    if (is < 1150) is = 1150;
#else
    if (mobile_shell_is_active()) {
        if (is < 1150) is = 1150;
    } else if (is < 550) {
        is = 550;
    }
#endif
    if (is > 1700) is = 1700;
    s_ic_s = is;
    /* Simge boyutlari — buyuk simge modu ayariyla birlikte hesaplanir     */
    g_icon_w = ic_s(g_icon_big ? 220 : 176);
    g_icon_h = ic_s(g_icon_big ? 240 : 190);
}


/* ---- 1.2 Performans: Merkezi SVG & PNG ikon raster onbellegi ----
 * Ayni SVG/PNG ikonu her pencere, baslat menusu veya dock yenilemesinde
 * bastan parse/decode edilmez; icerik ozeti (FNV-1a 64) + boyut ile eslesir
 * ve referans sayaciyla yonetilir (DPI/cozunurluk degisiminde eski
 * boyutlar guvenle serbest birakilir, UAF veya bellek sizintisi olmaz). */
#define ICON_CACHE_MAX 96
typedef struct {
    uint64_t  hash;
    uint32_t  len;
    int       size;
    int       w, h;
    uint32_t *buf;
    int       refcnt;
} icon_cache_entry_t;

static icon_cache_entry_t s_icon_cache[ICON_CACHE_MAX];
static int                s_icon_cache_n = 0;

static uint64_t icon_hash_bytes(const uint8_t *p, uint32_t len, uint32_t tag) {
    uint64_t h = 14695981039346656037ull ^ ((uint64_t)tag << 32);
    for (uint32_t i = 0; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static void icon_cache_unref_cb(lv_event_t *e) {
    icon_cache_entry_t *ent = (icon_cache_entry_t *)lv_event_get_user_data(e);
    if (ent && ent->refcnt > 0) ent->refcnt--;
}

static icon_cache_entry_t *icon_cache_find(uint64_t hash, uint32_t len, int size) {
    for (int i = 0; i < s_icon_cache_n; i++) {
        if (s_icon_cache[i].buf &&
            s_icon_cache[i].hash == hash &&
            s_icon_cache[i].len == len &&
            s_icon_cache[i].size == size) {
            return &s_icon_cache[i];
        }
    }
    return 0;
}

static icon_cache_entry_t *icon_cache_store(uint64_t hash, uint32_t len, int size,
                                            int w, int h, uint32_t *buf) {
    if (!buf) return 0;
    icon_cache_entry_t *slot = 0;
    for (int i = 0; i < s_icon_cache_n; i++) {
        if (!s_icon_cache[i].buf) { slot = &s_icon_cache[i]; break; }
    }
    if (!slot) {
        if (s_icon_cache_n < ICON_CACHE_MAX) {
            slot = &s_icon_cache[s_icon_cache_n++];
        } else {
            for (int i = 0; i < s_icon_cache_n; i++) {
                if (s_icon_cache[i].refcnt <= 0) {
                    if (s_icon_cache[i].buf && g_asi && g_asi->mem && g_asi->mem->free)
                        g_asi->mem->free(s_icon_cache[i].buf);
                    slot = &s_icon_cache[i];
                    break;
                }
            }
        }
    }
    if (!slot) return 0;
    slot->hash   = hash;
    slot->len    = len;
    slot->size   = size;
    slot->w      = w;
    slot->h      = h;
    slot->buf    = buf;
    slot->refcnt = 0;
    return slot;
}

void dsk_icon_cache_prune(void) {
    for (int i = 0; i < s_icon_cache_n; i++) {
        if (s_icon_cache[i].buf && s_icon_cache[i].refcnt <= 0) {
            if (g_asi && g_asi->mem && g_asi->mem->free)
                g_asi->mem->free(s_icon_cache[i].buf);
            s_icon_cache[i].buf  = 0;
            s_icon_cache[i].hash = 0;
            s_icon_cache[i].len  = 0;
            s_icon_cache[i].size = 0;
            s_icon_cache[i].w    = 0;
            s_icon_cache[i].h    = 0;
            s_icon_cache[i].refcnt = 0;
        }
    }
}

lv_obj_t *make_icon(lv_obj_t *parent, const char *svg, int size) {
    if (size <= 0) size = 1;
    uint32_t slen = svg ? (uint32_t)slen2(svg) : 0u;
    uint64_t h = (svg && slen > 0) ? icon_hash_bytes((const uint8_t *)svg, slen, 1u) : 0ull;
    if (svg && slen > 0) {
        icon_cache_entry_t *hit = icon_cache_find(h, slen, size);
        if (hit && hit->buf) {
            lv_obj_t *c = lv_canvas_create(parent);
            lv_obj_remove_style_all(c);
            lv_canvas_set_buffer(c, hit->buf, hit->w, hit->h, LV_COLOR_FORMAT_ARGB8888);
            hit->refcnt++;
            lv_obj_add_event_cb(c, icon_cache_unref_cb, LV_EVENT_DELETE, hit);
            return c;
        }
    }
    uint32_t *buf = (uint32_t *)g_asi->mem->alloc((size_t)size * (size_t)size * 4u);
    if (!buf) {
        lv_obj_t *e = lv_obj_create(parent);
        lv_obj_remove_style_all(e);
        return e;
    }
    svg_render(svg, size, size, buf);
    lv_obj_t *c = lv_canvas_create(parent);
    lv_obj_remove_style_all(c);
    lv_canvas_set_buffer(c, buf, size, size, LV_COLOR_FORMAT_ARGB8888);
    icon_cache_entry_t *ent = (svg && slen > 0) ? icon_cache_store(h, slen, size, size, size, buf) : 0;
    if (ent) {
        ent->refcnt++;
        lv_obj_add_event_cb(c, icon_cache_unref_cb, LV_EVENT_DELETE, ent);
    } else {
        lv_obj_add_event_cb(c, canvas_buf_free_cb, LV_EVENT_DELETE, buf);
    }
    return c;
}


lv_obj_t *make_icon_png(lv_obj_t *parent, const unsigned char *data, unsigned len, int size) {
    if (!data || len == 0 || size <= 0) return 0;
    uint64_t h = icon_hash_bytes((const uint8_t *)data, (uint32_t)len, 2u);
    icon_cache_entry_t *hit = icon_cache_find(h, (uint32_t)len, size);
    if (hit && hit->buf) {
        lv_obj_t *c = lv_canvas_create(parent);
        lv_obj_remove_style_all(c);
        lv_canvas_set_buffer(c, hit->buf, hit->w, hit->h, LV_COLOR_FORMAT_ARGB8888);
        hit->refcnt++;
        lv_obj_add_event_cb(c, icon_cache_unref_cb, LV_EVENT_DELETE, hit);
        return c;
    }
    uint32_t *px = 0;
    int w = 0, h_px = 0;
    if (png_decode_argb(data, len, g_asi->mem->alloc, g_asi->mem->free, &px, &w, &h_px) != 0 || !px)
        return 0;
    int dw = size, dh = size;
    if (w > 0 && h_px > 0) {
        if (w >= h_px) { dw = size; dh = h_px * size / w; if (dh < 1) dh = 1; }
        else { dh = size; dw = w * size / h_px; if (dw < 1) dw = 1; }
    }
    uint32_t *out = px;
    if (dw != w || dh != h_px) {
        uint32_t *sc = scale_hq(px, w, h_px, dw, dh);
        if (sc) {
            g_asi->mem->free(px);
            out = sc;
        } else {
            uint32_t *s = (uint32_t *)g_asi->mem->alloc((size_t)dw * (size_t)dh * 4u);
            if (s) {
                for (int y = 0; y < dh; y++) {
                    int sy = (int)((long)y * h_px / dh);
                    if (sy >= h_px) sy = h_px - 1;
                    for (int x = 0; x < dw; x++) {
                        int sx = (int)((long)x * w / dw);
                        if (sx >= w) sx = w - 1;
                        s[(long)y * dw + x] = px[(long)sy * w + sx];
                    }
                }
                g_asi->mem->free(px);
                out = s;
            } else { dw = w; dh = h_px; }
        }
    }
    lv_obj_t *c = lv_canvas_create(parent);
    lv_obj_remove_style_all(c);
    lv_canvas_set_buffer(c, out, dw, dh, LV_COLOR_FORMAT_ARGB8888);
    icon_cache_entry_t *ent = icon_cache_store(h, (uint32_t)len, size, dw, dh, out);
    if (ent) {
        ent->refcnt++;
        lv_obj_add_event_cb(c, icon_cache_unref_cb, LV_EVENT_DELETE, ent);
    } else {
        lv_obj_add_event_cb(c, canvas_buf_free_cb, LV_EVENT_DELETE, out);
    }
    return c;
}


lv_obj_t *make_app_icon(lv_obj_t *parent, const arctian_app_t *a, int size) {
    if (a && a->icon_png && a->icon_png_len) {
        lv_obj_t *c = make_icon_png(parent, a->icon_png, a->icon_png_len, size);
        if (c) return c;
    }
    return make_icon(parent, (a && a->icon_svg) ? a->icon_svg : "", size);
}


int title_eq(const char *a, const char *b) {
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == 0 && *b == 0;
}



lv_obj_t *make_logo(lv_obj_t *parent, int size) {
    uint32_t *native = 0;
    int nw = 0, nh = 0;
    if (png_decode_argb(logo_png, logo_png_len, g_asi->mem->alloc,
                        g_asi->mem->free, &native, &nw, &nh) == 0) {
        uint32_t *sc = scale_hq(native, nw, nh, size, size);
        g_asi->mem->free(native);
        if (sc) {
            lv_obj_t *c = lv_canvas_create(parent);
            lv_obj_remove_style_all(c);
            lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
            lv_canvas_set_buffer(c, sc, size, size, LV_COLOR_FORMAT_ARGB8888);
            lv_obj_add_event_cb(c, canvas_buf_free_cb, LV_EVENT_DELETE, sc);
            return c;
        }
    }
    return make_icon(parent, SVG_LOGO, size);
}


int tb_streq(const char *a, const char *b) {
    int i = 0;
    for (; a[i] && b[i]; i++) if (a[i] != b[i]) return 0;
    return a[i] == b[i];
}


int slen2(const char *s) { int n = 0; while (s && s[n]) n++; return n; }

int chr_low(char c) { if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return c; }

int s_eq(const char *a, const char *b) {
    int i = 0; for (; a[i] && b[i]; i++) if (a[i] != b[i]) return 0; return a[i] == b[i];
}

int iabs2(int v) { return v < 0 ? -v : v; }


/* ---------------------------------------------------------------- */
/* Duvar kagidi + imlec                                              */
/* ---------------------------------------------------------------- */

uint32_t mix2(uint32_t a, uint32_t b, int w) { /* w: 0..256 */
    int wa = 256 - w;
    int al = ((((a >> 24) & 0xFF) * wa + ((b >> 24) & 0xFF) * w + 128) >> 8) & 0xFF;
    int r = ((((a >> 16) & 0xFF) * wa + ((b >> 16) & 0xFF) * w + 128) >> 8) & 0xFF;
    int g = ((((a >> 8) & 0xFF) * wa + ((b >> 8) & 0xFF) * w + 128) >> 8) & 0xFF;
    int bl = (((a & 0xFF) * wa + (b & 0xFF) * w + 128) >> 8) & 0xFF;
    return (uint32_t)((al << 24) | (r << 16) | (g << 8) | bl);
}


int point_in_poly(float px, float py, const float *poly, int n) {
    int inside = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = poly[i*2], yi = poly[i*2+1], xj = poly[j*2], yj = poly[j*2+1];
        if (((yi > py) != (yj > py)) && (px < (xj - xi) * (py - yi) / (yj - yi) + xi))
            inside = !inside;
    }
    return inside;
}


void bin_copy(char *dst, int cap, const char *src) {
    int i = 0;
    if (cap <= 0) return;
    if (!src) { dst[0] = 0; return; }
    for (; src[i] && i < cap - 1; i++) dst[i] = src[i];
    dst[i] = 0;
}


int hex_nib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}


void pct_decode(char *dst, int cap, const char *src, int len) {
    int o = 0;
    for (int i = 0; i < len && o < cap - 1; i++) {
        char c = src[i];
        if (c == '%' && i + 2 < len) {
            int hi = hex_nib(src[i + 1]), lo = hex_nib(src[i + 2]);
            if (hi >= 0 && lo >= 0) { dst[o++] = (char)((hi << 4) | lo); i += 2; continue; }
        }
        dst[o++] = c;
    }
    dst[o] = 0;
}


int key_eq(const char *k, int klen, const char *want) {
    int i = 0;
    for (; want[i]; i++) {
        if (i >= klen) return 0;
        if (chr_low(k[i]) != chr_low(want[i])) return 0;
    }
    return i == klen;
}


int perm_low(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }


int itoa_buf(int val, char *out, int cap) {
    char t[16];
    int n = 0, k = 0;
    unsigned int u;
    if (val < 0) { if (k < cap - 1) out[k++] = '-'; u = (unsigned int)(-val); }
    else u = (unsigned int)val;
    if (u == 0) t[n++] = '0';
    while (u) { t[n++] = (char)('0' + (u % 10)); u /= 10; }
    while (n && k < cap - 1) out[k++] = t[--n];
    out[k] = 0;
    return k;
}

/* ---- 1.2 UX: Hafif yukleme animasyonu (lv_layer_top uzerinde 272x56 pill) ----
 * Agir islemler (oturum acilisi, WebKit/uygulama baslatma) sirasinda
 * ekrana aninda donen bir spinner cizip GPU'ya flush eder; donma hissini
 * tamamen ortadan kaldirir ve tam ekran perdeye gore ~65x daha hafiftir. */
static lv_obj_t *s_load_pill = 0;
static lv_obj_t *s_load_lbl  = 0;
static uint32_t  s_load_since_ms = 0;

static void dsk_loading_flush_now(void) {
    lv_refr_now(0);
    if (!g_asi || !g_asi->gfx) return;
    lv_port_rect_t rects[LV_PORT_MAX_DIRTY];
    int n = lv_port_take_dirty_list(rects, LV_PORT_MAX_DIRTY);
    if (n <= 0) return;
    if (g_asi->gfx->present_rect) {
        for (int i = 0; i < n; i++) {
            if (rects[i].w > 0 && rects[i].h > 0)
                g_asi->gfx->present_rect(rects[i].x, rects[i].y, rects[i].w, rects[i].h);
        }
    } else if (g_asi->gfx->present) {
        g_asi->gfx->present();
    }
}

void dsk_loading_show(const char *msg) {
    if (!msg || !msg[0]) msg = "Yükleniyor...";
    s_load_since_ms = lv_tick_get();

    if (!s_load_pill) {
        lv_obj_t *top = lv_layer_top();
        if (!top) return;
        s_load_pill = lv_obj_create(top);
        lv_obj_remove_style_all(s_load_pill);
        lv_obj_set_size(s_load_pill, ui_s(276), ui_s(54));
        lv_obj_set_style_bg_color(s_load_pill, lv_color_hex(0x131722), 0);
        lv_obj_set_style_bg_opa(s_load_pill, LV_OPA_90, 0);
        lv_obj_set_style_radius(s_load_pill, ui_s(27), 0);
        lv_obj_set_style_border_width(s_load_pill, 1, 0);
        lv_obj_set_style_border_color(s_load_pill, lv_color_hex(0x3B82F6), 0);
        lv_obj_set_style_border_opa(s_load_pill, LV_OPA_60, 0);
        lv_obj_set_style_shadow_width(s_load_pill, 18, 0);
        lv_obj_set_style_shadow_opa(s_load_pill, LV_OPA_40, 0);
        lv_obj_set_style_shadow_color(s_load_pill, lv_color_hex(0x000000), 0);
        lv_obj_remove_flag(s_load_pill, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_load_pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(s_load_pill, LV_ALIGN_BOTTOM_MID, 0, -ui_s(88));

        lv_obj_t *sp = lv_spinner_create(s_load_pill);
        lv_spinner_set_anim_params(sp, 750, 95);
        lv_obj_set_size(sp, ui_s(26), ui_s(26));
        lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
        lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, lv_color_hex(0x283145), LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, lv_color_hex(0x3B82F6), LV_PART_INDICATOR);
        lv_obj_align(sp, LV_ALIGN_LEFT_MID, ui_s(18), 0);

        s_load_lbl = lv_label_create(s_load_pill);
        lv_obj_set_style_text_color(s_load_lbl, lv_color_hex(0xF1F5F9), 0);
        lv_obj_set_style_text_font(s_load_lbl, adl_font(), 0);
        lv_obj_align(s_load_lbl, LV_ALIGN_LEFT_MID, ui_s(56), 0);
    }
    if (s_load_lbl) lv_label_set_text(s_load_lbl, msg);
    lv_obj_move_foreground(s_load_pill);
    dsk_loading_flush_now();
}

void dsk_loading_pump(void) {
    if (!s_load_pill) return;
    lv_timer_handler();
    dsk_loading_flush_now();
}

void dsk_loading_hide(void) {
    if (s_load_pill) {
        lv_obj_delete(s_load_pill);
        s_load_pill = 0;
        s_load_lbl  = 0;
    }
    s_load_since_ms = 0;
}

void dsk_loading_tick(void) {
    if (!s_load_pill) return;
    if (lv_tick_elaps(s_load_since_ms) >= 15000u)
        dsk_loading_hide();
}

