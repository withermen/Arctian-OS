/* ==================================================================
 * Fotoğraf Görüntüleyici (PNG, JPEG, GIF, BMP)
 *
 * Özellikler:
 *   - Çoklu biçim çözme (lib/imgdec.h): PNG, JPEG, GIF, BMP
 *   - 16 MB'a kadar dinamik bellek ayırma (asi->mem->alloc)
 *   - Yakınlaştırma (+ / - / %100 / Sığdır), 90° Döndür, Slayt Gösterisi
 *   - Mobil (480x800): 2 sütunlu galeri ızgarası + tam ekran tekil görüntüleyici
 *   - relayout desteği ile yeniden boyutlandırma uyumu
 * ================================================================== */
#include "app.h"
#include "adl_wolf.h"
#include "lv_port.h"
#include "imgdec.h"
#include "svg.h"
#include "mobile_shell.h"
#include <stdint.h>

#define FT_MAX       48
#define FT_THUMB_MAX 24
#define FT_PATH      200
#define FT_NAME      64
#define FT_MAXBYTES  (16u * 1024u * 1024u)

#define C_VIEW   0x0B0C0F
#define C_BODY   0x10131A
#define C_CARD   0x171B26
#define C_BAR    0x141822
#define C_BTN    0x232938
#define C_LINE   0x2D3548
#define C_PH     0x1A2233
#define C_TXT    0xF1F5F9
#define C_DIM    0x94A3B8
#define C_ACC    0x3B82F6
#define C_BTNBG  0x141822

static asi_t      *A;
static lv_obj_t   *g_win;
static lv_obj_t   *g_view_wrap;
static lv_obj_t   *g_view;
static lv_obj_t   *g_ph;
static lv_obj_t   *g_img;
static lv_obj_t   *g_err_lbl;
static lv_obj_t   *g_d_name, *g_d_fmt, *g_d_size, *g_d_res;
static lv_obj_t   *g_d_date, *g_d_zoom, *g_d_rot, *g_status;
static lv_obj_t   *g_zoom_lbl, *g_slide_lbl, *g_slide_btn;
static lv_group_t *g_grp;
static lv_timer_t *g_slide_timer;

/* Mobil galeri ve tekil goruntuleyici ogeleri */
static int         g_mob_mode = 0;
static int         g_mob_view = 0; /* 0 = galeri izgarasi, 1 = tekil goruntuleyici */
static int         g_last_w   = 0;
static int         g_last_h   = 0;
static lv_obj_t   *g_mob_gallery;
static lv_obj_t   *g_mob_viewer;
static lv_obj_t   *g_mob_title_lbl;
static lv_obj_t   *g_mob_sub_lbl;
static lv_obj_t   *g_mob_info_ov;
static lv_obj_t   *g_prev_btn;
static lv_obj_t   *g_next_btn;

static char        g_path[FT_MAX][FT_PATH];
static char        g_name[FT_MAX][FT_NAME];
static int         g_n, g_sel;

/* Galeri kucuk resim onbellegi */
typedef struct {
    int            tried;
    int            ok;
    int            orig_w;
    int            orig_h;
    uint32_t       fsize;
    uint32_t      *px;
    int            tw;
    int            th;
    lv_image_dsc_t dsc;
} ft_thumb_t;

static ft_thumb_t  g_thumbs[FT_THUMB_MAX];

/* Orijinal çözülen piksel tamponu + dönüşmüş/ölçeklenmiş görüntü tamponu */
static uint32_t   *g_orig_px;
static int         g_orig_w, g_orig_h;
static const char *g_orig_fmt;
static uint32_t   *g_px;
static int         g_pw, g_ph_w;
static lv_image_dsc_t g_dsc;

static int         g_zoom_pct = 100;
static int         g_fit_mode = 1;    /* 1 = pencereye sığdır, 0 = g_zoom_pct */
static int         g_rot_q    = 0;    /* 0..3 -> 0/90/180/270 derece */
static int         g_slide_on = 0;

static lv_font_t *f_title, *f13, *f12;

static int ft_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int ft_is_mobile(void) {
    if (mobile_shell_is_active()) return 1;
    int w = g_win ? lv_obj_get_width(g_win) : 0;
    if (w <= 0 && A && A->gfx && A->gfx->width) w = A->gfx->width();
    return (w > 0 && w <= 560) ? 1 : 0;
}

static int ft_dp(int dp) {
    return mobile_shell_is_active() ? ms_dp(dp) : dp;
}

static void ft_apply_fonts(int mob) {
    if (mob) {
        f_title = adl_font_get(ft_clamp(ft_dp(19), 18, 48));
        f13     = adl_font_get(ft_clamp(ft_dp(14), 14, 38));
        f12     = adl_font_get(ft_clamp(ft_dp(12), 13, 32));
    } else {
        f_title = adl_font_get(16);
        f13     = adl_font_get(13);
        f12     = adl_font_get(12);
    }
    if (!f_title) f_title = adl_font();
    if (!f13)     f13     = adl_font();
    if (!f12)     f12     = adl_font();
}

static int slen(const char *s) { int n = 0; if (s) while (s[n]) n++; return n; }

static void scpy(char *d, int cap, const char *s) {
    int i = 0;
    if (cap <= 0) return;
    if (!s) { d[0] = 0; return; }
    for (; s[i] && i < cap - 1; i++) d[i] = s[i];
    d[i] = 0;
}

static void scat(char *d, int cap, const char *s) {
    int i = slen(d), j = 0;
    for (; s && s[j] && i < cap - 1; i++, j++) d[i] = s[j];
    d[i] = 0;
}

static void u2s(unsigned int v, char *out, int cap) {
    char t[12];
    int n = 0, k = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < (int)sizeof(t)) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n && k < cap - 1) out[k++] = t[--n];
    out[k] = 0;
}

static void fmt_size(uint32_t fsize, char *sb, int cap) {
    if (fsize >= 1024u * 1024u) {
        u2s(fsize / (1024u * 1024u), sb, cap);
        scat(sb, cap, " MB");
    } else if (fsize >= 1024u) {
        u2s(fsize / 1024u, sb, cap);
        scat(sb, cap, " KB");
    } else {
        u2s(fsize, sb, cap);
        scat(sb, cap, " B");
    }
}

static int ext_eq(const char *name, const char *ext) {
    int nl = slen(name), el = slen(ext);
    if (nl < el + 1) return 0;
    const char *p = name + nl - el;
    if (p[-1] != '.') return 0;
    for (int i = 0; i < el; i++) {
        char c = p[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != ext[i]) return 0;
    }
    return 1;
}

static int is_image_file(const char *name) {
    return ext_eq(name, "png") || ext_eq(name, "jpg") ||
           ext_eq(name, "jpeg") || ext_eq(name, "bmp") || ext_eq(name, "gif");
}

static const char *fmt_from_name(const char *name) {
    if (ext_eq(name, "png")) return "PNG";
    if (ext_eq(name, "jpg") || ext_eq(name, "jpeg")) return "JPEG";
    if (ext_eq(name, "bmp")) return "BMP";
    if (ext_eq(name, "gif")) return "GIF";
    return "-";
}

static void join_path(char *out, int cap, const char *dir, const char *name) {
    scpy(out, cap, dir);
    int L = slen(out);
    if (L == 0) { scpy(out, cap, name); return; }
    if (out[L - 1] != '/' && out[L - 1] != ':') scat(out, cap, "/");
    scat(out, cap, name);
}

static const char *norm_skip_root(const char *p) {
    if (!p) return "";
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') {
        p += 2;
    }
    while (*p == '/') p++;
    return p;
}

static int path_eq_norm(const char *a, const char *b) {
    const char *pa = norm_skip_root(a);
    const char *pb = norm_skip_root(b);
    while (*pa && *pb) {
        if (*pa != *pb) return 0;
        pa++;
        pb++;
    }
    return *pa == 0 && *pb == 0;
}

static const char *base_name(const char *p) {
    const char *nm = p ? p : "";
    for (const char *q = nm; *q; q++) {
        if (*q == '/' || *q == ':') nm = q + 1;
    }
    return nm;
}

static void add_image_entry(const char *full, const char *nm) {
    if (!full || !full[0] || !nm || !nm[0] || g_n >= FT_MAX) return;
    if (!is_image_file(nm)) return;
    for (int k = 0; k < g_n; k++) {
        if (path_eq_norm(g_path[k], full)) return;
    }
    scpy(g_path[g_n], FT_PATH, full);
    scpy(g_name[g_n], FT_NAME, nm);
    g_n++;
}

static void scan_dir(const char *dir) {
    if (!A || !A->fs || !A->fs->count_dir || !A->fs->list_dir) return;
    int n = A->fs->count_dir(dir);
    if (n <= 0) return;
    for (int i = 0; i < n && g_n < FT_MAX; i++) {
        char nm[FT_NAME];
        int isd = 0;
        if (A->fs->list_dir(dir, i, nm, sizeof(nm), &isd) != 0) continue;
        if (isd || !is_image_file(nm)) continue;
        char full[FT_PATH];
        join_path(full, FT_PATH, dir, nm);
        add_image_entry(full, nm);
    }
}

static void scan_all_images(void) {
    g_n = 0;
    scan_dir("/userdata");
    scan_dir("/userdata/resimler");
    scan_dir("/userdata/Pictures");
    scan_dir("/userdata/DCIM");
    scan_dir("/userdata/Download");
    scan_dir("/system");
    scan_dir("/system/media");
    scan_dir("/system/resimler");
    scan_dir("C:");
    scan_dir("C:/resimler");
    scan_dir("C:/masaustu");
    scan_dir("C:/indirilenler");
    scan_dir("C:/belgeler");

    if (A && A->fs && A->fs->count && A->fs->name) {
        int tot = A->fs->count();
        for (int i = 0; i < tot && g_n < FT_MAX; i++) {
            const char *p = A->fs->name(i);
            if (!p || !p[0] || !is_image_file(p)) continue;
            char full[FT_PATH];
            if (p[0] != '/' && !(p[1] == ':')) {
                join_path(full, FT_PATH, "C:", p);
            } else {
                scpy(full, FT_PATH, p);
            }
            add_image_entry(full, base_name(full));
        }
    }
}

static void svg_icon_del_cb(lv_event_t *e) {
    uint32_t *buf = (uint32_t *)lv_event_get_user_data(e);
    if (buf && A && A->mem && A->mem->free) A->mem->free(buf);
}

static lv_obj_t *svg_icon(lv_obj_t *parent, const char *svg, int size) {
    if (!svg || !svg[0] || !A || !A->mem) return 0;
    uint32_t *buf = (uint32_t *)A->mem->alloc((size_t)size * (size_t)size * 4u);
    if (!buf) return 0;
    if (svg_render(svg, size, size, buf) != 0) { A->mem->free(buf); return 0; }
    lv_obj_t *c = lv_canvas_create(parent);
    if (!c) { A->mem->free(buf); return 0; }
    lv_obj_remove_style_all(c);
    lv_canvas_set_buffer(c, buf, size, size, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_set_clickable(c, false);
    lv_obj_add_event_cb(c, svg_icon_del_cb, LV_EVENT_DELETE, buf);
    return c;
}

static void free_thumbs(void) {
    for (int i = 0; i < FT_THUMB_MAX; i++) {
        if (g_thumbs[i].px && A && A->mem) A->mem->free(g_thumbs[i].px);
        g_thumbs[i].px = 0;
        g_thumbs[i].tried = 0;
        g_thumbs[i].ok = 0;
        g_thumbs[i].orig_w = 0;
        g_thumbs[i].orig_h = 0;
        g_thumbs[i].fsize = 0;
        g_thumbs[i].tw = 0;
        g_thumbs[i].th = 0;
    }
}

static void free_disp_px(void) {
    if (g_px && A && A->mem) A->mem->free(g_px);
    g_px = 0;
    g_pw = g_ph_w = 0;
}

static void free_orig_px(void) {
    free_disp_px();
    if (g_orig_px && A && A->mem) A->mem->free(g_orig_px);
    g_orig_px = 0;
    g_orig_w = g_orig_h = 0;
    g_orig_fmt = 0;
}

/* Dönüş + ölçekleme tek geçişte yapılır */
static uint32_t *transform_image(const uint32_t *src, int sw, int sh,
                                 int rot_q, int tw, int th) {
    if (!src || sw <= 0 || sh <= 0 || tw <= 0 || th <= 0 || !A || !A->mem) return 0;
    uint32_t *dst = (uint32_t *)A->mem->alloc((size_t)tw * (size_t)th * 4u);
    if (!dst) return 0;
    int rw = (rot_q & 1) ? sh : sw;
    int rh = (rot_q & 1) ? sw : sh;
    for (int y = 0; y < th; y++) {
        int ry = (int)((int64_t)y * rh / th);
        if (ry >= rh) ry = rh - 1;
        uint32_t *dr = dst + (size_t)y * (size_t)tw;
        for (int x = 0; x < tw; x++) {
            int rx = (int)((int64_t)x * rw / tw);
            if (rx >= rw) rx = rw - 1;
            int sx, sy;
            if (rot_q == 0)      { sx = rx;          sy = ry; }
            else if (rot_q == 1) { sx = ry;          sy = sh - 1 - rx; }
            else if (rot_q == 2) { sx = sw - 1 - rx; sy = sh - 1 - ry; }
            else                 { sx = sw - 1 - ry; sy = rx; }
            dr[x] = src[(size_t)sy * (size_t)sw + (size_t)sx];
        }
    }
    return dst;
}

static void ensure_thumb(int idx, int box_w, int box_h) {
    if (idx < 0 || idx >= g_n || idx >= FT_THUMB_MAX) return;
    ft_thumb_t *t = &g_thumbs[idx];
    if (t->tried) return;
    t->tried = 1;

    uint32_t fsize = 0;
    asi_stat_t st;
    if (A && A->fs && A->fs->stat && A->fs->stat(g_path[idx], &st) == 0) fsize = st.size;
    t->fsize = fsize;
    if (fsize == 0 || fsize > FT_MAXBYTES || !A || !A->fs || !A->fs->read_path || !A->mem) return;

    uint8_t *raw = (uint8_t *)A->mem->alloc(fsize);
    if (!raw) return;
    uint32_t rd = A->fs->read_path(g_path[idx], raw, fsize);
    int w = 0, h = 0;
    uint32_t *full = 0;
    const char *dfmt = 0;
    int dec_ok = (rd && imgdec_decode(raw, rd, A->mem->alloc, A->mem->free,
                                      &full, &w, &h, &dfmt) == 0
                  && full && w > 0 && h > 0);
    A->mem->free(raw);
    if (!dec_ok) {
        if (full) A->mem->free(full);
        return;
    }

    t->orig_w = w;
    t->orig_h = h;

    int tw = box_w, th = box_h;
    if ((int64_t)box_w * h <= (int64_t)box_h * w) {
        tw = box_w;
        th = (int)((int64_t)h * box_w / w);
    } else {
        th = box_h;
        tw = (int)((int64_t)w * box_h / h);
    }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;

    uint32_t *tpx = transform_image(full, w, h, 0, tw, th);
    A->mem->free(full);
    if (!tpx) return;

    t->px = tpx;
    t->tw = tw;
    t->th = th;
    t->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    t->dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    t->dsc.header.flags = 0;
    t->dsc.header.w = (uint32_t)tw;
    t->dsc.header.h = (uint32_t)th;
    t->dsc.header.stride = (uint32_t)(tw * 4);
    t->dsc.data_size = (uint32_t)((size_t)tw * (size_t)th * 4u);
    t->dsc.data = (const uint8_t *)tpx;
    t->dsc.reserved = 0;
    t->dsc.reserved_2 = 0;
    t->ok = 1;
}

static void update_zoom_labels(int eff_pct) {
    char zb[16];
    zb[0] = '%';
    u2s((unsigned int)eff_pct, zb + 1, sizeof(zb) - 1);
    if (g_zoom_lbl) lv_label_set_text(g_zoom_lbl, g_fit_mode ? "Sığdır" : zb);
    if (g_d_zoom) {
        if (g_fit_mode) {
            char fb[28];
            scpy(fb, sizeof(fb), "Sığdır (");
            scat(fb, sizeof(fb), zb);
            scat(fb, sizeof(fb), ")");
            lv_label_set_text(g_d_zoom, fb);
        } else {
            lv_label_set_text(g_d_zoom, zb);
        }
    }
    if (g_d_rot) {
        static const char *const RTXT[4] = { "0°", "90°", "180°", "270°" };
        lv_label_set_text(g_d_rot, RTXT[g_rot_q & 3]);
    }
    if (g_mob_sub_lbl) {
        char sub[48], nb[8];
        scpy(sub, sizeof(sub), "");
        if (g_n > 0 && g_sel >= 0) {
            u2s((unsigned int)(g_sel + 1), nb, sizeof(nb)); scat(sub, sizeof(sub), nb);
            scat(sub, sizeof(sub), " / ");
            u2s((unsigned int)g_n, nb, sizeof(nb)); scat(sub, sizeof(sub), nb);
            scat(sub, sizeof(sub), "  ·  ");
        }
        scat(sub, sizeof(sub), zb);
        lv_label_set_text(g_mob_sub_lbl, sub);
    }
}

static void render_view(void) {
    free_disp_px();
    if (g_img) { lv_obj_delete(g_img); g_img = 0; }
    if (!g_orig_px || g_orig_w <= 0 || g_orig_h <= 0) {
        if (g_ph) lv_obj_set_hidden(g_ph, false);
        update_zoom_labels(100);
        return;
    }

    int rw = (g_rot_q & 1) ? g_orig_h : g_orig_w;
    int rh = (g_rot_q & 1) ? g_orig_w : g_orig_h;

    if (g_win) lv_obj_update_layout(g_win);
    int vw = g_view ? lv_obj_get_width(g_view) : (g_mob_mode ? 460 : 560);
    int vh = g_view ? lv_obj_get_height(g_view) : (g_mob_mode ? 540 : 380);
    if (vw < 120) vw = g_mob_mode ? 460 : 560;
    if (vh < 120) vh = g_mob_mode ? 540 : 380;
    int maxw = g_mob_mode ? (vw - 16) : (vw - 88);
    int maxh = g_mob_mode ? (vh - 16) : (vh - 24);
    if (maxw < 100) maxw = 100;
    if (maxh < 100) maxh = 100;

    int tw = rw, th = rh;
    int eff_pct = g_zoom_pct;
    if (g_fit_mode) {
        if (tw > maxw || th > maxh) {
            if ((int64_t)maxw * rh <= (int64_t)maxh * rw) {
                tw = maxw;
                th = (int)((int64_t)rh * maxw / rw);
            } else {
                th = maxh;
                tw = (int)((int64_t)rw * maxh / rh);
            }
        }
        eff_pct = (rw > 0) ? (tw * 100 / rw) : 100;
        if (eff_pct < 1) eff_pct = 1;
        g_zoom_pct = eff_pct;
    } else {
        tw = (int)((int64_t)rw * g_zoom_pct / 100);
        th = (int)((int64_t)rh * g_zoom_pct / 100);
    }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    /* Çok büyük yakınlaştırmalarda bellek taşmasını önle */
    while ((int64_t)tw * (int64_t)th > 3200LL * 2400LL) {
        tw = tw * 3 / 4;
        th = th * 3 / 4;
    }

    uint32_t *out = transform_image(g_orig_px, g_orig_w, g_orig_h, g_rot_q, tw, th);
    if (!out) {
        if (g_ph) lv_obj_set_hidden(g_ph, false);
        return;
    }

    g_px = out;
    g_pw = tw;
    g_ph_w = th;
    g_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    g_dsc.header.flags = 0;
    g_dsc.header.w = (uint32_t)tw;
    g_dsc.header.h = (uint32_t)th;
    g_dsc.header.stride = (uint32_t)(tw * 4);
    g_dsc.data_size = (uint32_t)((size_t)tw * (size_t)th * 4u);
    g_dsc.data = (const uint8_t *)out;
    g_dsc.reserved = 0;
    g_dsc.reserved_2 = 0;

    if (g_ph) lv_obj_set_hidden(g_ph, true);
    if (g_err_lbl) lv_obj_set_hidden(g_err_lbl, true);
    if (g_view) {
        g_img = lv_image_create(g_view);
        lv_image_set_src(g_img, &g_dsc);
        if (tw <= vw && th <= vh) lv_obj_center(g_img);
        else {
            int px = (vw > tw) ? (vw - tw) / 2 : 8;
            int py = (vh > th) ? (vh - th) / 2 : 8;
            lv_obj_set_pos(g_img, px, py);
        }
    }
    update_zoom_labels(eff_pct);
}

static void show_sel(void);
static void rebuild_ui(void);

static void prev_cb(lv_event_t *e) {
    (void)e;
    if (g_n <= 0) return;
    g_sel = (g_sel <= 0) ? g_n - 1 : g_sel - 1;
    show_sel();
}

static void next_cb(lv_event_t *e) {
    (void)e;
    if (g_n <= 0) return;
    g_sel = (g_sel + 1 >= g_n) ? 0 : g_sel + 1;
    show_sel();
}

static void zoom_in_cb(lv_event_t *e) {
    (void)e;
    g_fit_mode = 0;
    g_zoom_pct += 25;
    if (g_zoom_pct > 400) g_zoom_pct = 400;
    render_view();
}

static void zoom_out_cb(lv_event_t *e) {
    (void)e;
    g_fit_mode = 0;
    g_zoom_pct -= 25;
    if (g_zoom_pct < 25) g_zoom_pct = 25;
    render_view();
}

static void zoom_100_cb(lv_event_t *e) {
    (void)e;
    g_fit_mode = 0;
    g_zoom_pct = 100;
    render_view();
}

static void zoom_fit_cb(lv_event_t *e) {
    (void)e;
    g_fit_mode = 1;
    render_view();
}

static void zoom_toggle_mob_cb(lv_event_t *e) {
    (void)e;
    if (g_fit_mode) {
        g_fit_mode = 0;
        g_zoom_pct = 100;
    } else {
        g_fit_mode = 1;
    }
    render_view();
}

static void rotate_cb(lv_event_t *e) {
    (void)e;
    g_rot_q = (g_rot_q + 1) & 3;
    render_view();
}

static void sync_slide_ui(void) {
    if (g_slide_lbl) lv_label_set_text(g_slide_lbl, g_slide_on ? "Durdur" : "Slayt");
    if (g_slide_btn) {
        lv_obj_set_style_bg_color(g_slide_btn, lv_color_hex(g_slide_on ? C_ACC : C_BTN), 0);
    }
}

static void slide_stop(void) {
    g_slide_on = 0;
    if (g_slide_timer) {
        lv_timer_delete(g_slide_timer);
        g_slide_timer = 0;
    }
    sync_slide_ui();
}

static void slide_tick_cb(lv_timer_t *t) {
    (void)t;
    if (!g_slide_on || g_n <= 1) return;
    g_sel = (g_sel + 1 >= g_n) ? 0 : g_sel + 1;
    show_sel();
}

static void slide_toggle_cb(lv_event_t *e) {
    (void)e;
    g_slide_on = !g_slide_on;
    sync_slide_ui();
    if (g_slide_on) {
        if (!g_slide_timer) g_slide_timer = lv_timer_create(slide_tick_cb, 3000, 0);
        else lv_timer_reset(g_slide_timer);
    } else if (g_slide_timer) {
        lv_timer_delete(g_slide_timer);
        g_slide_timer = 0;
    }
}

static void mob_set_view(int view) {
    g_mob_view = view ? 1 : 0;
    if (g_mob_info_ov) lv_obj_set_hidden(g_mob_info_ov, true);
    if (g_mob_gallery) lv_obj_set_hidden(g_mob_gallery, g_mob_view != 0);
    if (g_mob_viewer)  lv_obj_set_hidden(g_mob_viewer, g_mob_view == 0);
    if (g_mob_view == 1) {
        show_sel();
    } else {
        slide_stop();
    }
}

static void mob_open_photo_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_n) return;
    g_sel = idx;
    mob_set_view(1);
}

static void mob_back_cb(lv_event_t *e) {
    (void)e;
    mob_set_view(0);
}

static void mob_start_slide_cb(lv_event_t *e) {
    (void)e;
    if (g_n <= 0) return;
    if (g_sel < 0 || g_sel >= g_n) g_sel = 0;
    mob_set_view(1);
    if (!g_slide_on) slide_toggle_cb(0);
}

static void mob_refresh_cb(lv_event_t *e) {
    (void)e;
    free_thumbs();
    scan_all_images();
    if (g_n == 0) g_sel = -1;
    else if (g_sel < 0 || g_sel >= g_n) g_sel = 0;
    rebuild_ui();
}

static void mob_info_toggle_cb(lv_event_t *e) {
    (void)e;
    if (!g_mob_info_ov) return;
    bool hid = lv_obj_is_hidden(g_mob_info_ov);
    lv_obj_set_hidden(g_mob_info_ov, !hid);
    if (hid) lv_obj_move_foreground(g_mob_info_ov);
}

static void mob_info_close_cb(lv_event_t *e) {
    lv_obj_t *tgt = lv_event_get_target(e);
    if (g_mob_info_ov && (tgt == g_mob_info_ov || lv_event_get_user_data(e) != 0)) {
        lv_obj_set_hidden(g_mob_info_ov, true);
    }
}

static lv_obj_t *detail_row(lv_obj_t *panel, const char *label, lv_obj_t **val_out) {
    lv_obj_t *l = lv_label_create(panel);
    lv_label_set_text(l, label);
    lv_obj_set_style_text_color(l, lv_color_hex(C_DIM), 0);
    if (f12) lv_obj_set_style_text_font(l, f12, 0);
    lv_obj_t *v = lv_label_create(panel);
    lv_label_set_text(v, "-");
    lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
    lv_obj_set_width(v, LV_PCT(100));
    lv_obj_set_style_text_color(v, lv_color_hex(C_TXT), 0);
    if (f13) lv_obj_set_style_text_font(v, f13, 0);
    if (val_out) *val_out = v;
    return v;
}

static void show_sel(void) {
    free_orig_px();
    if (g_img) { lv_obj_delete(g_img); g_img = 0; }
    g_rot_q = 0;
    g_fit_mode = 1;

    if (g_prev_btn) lv_obj_set_hidden(g_prev_btn, g_n <= 1);
    if (g_next_btn) lv_obj_set_hidden(g_next_btn, g_n <= 1);

    if (g_sel < 0 || g_sel >= g_n) {
        if (g_ph) lv_obj_set_hidden(g_ph, true);
        if (g_err_lbl) {
            lv_label_set_text(g_err_lbl, "Görsel bulunamadı");
            lv_obj_set_hidden(g_err_lbl, false);
        }
        if (g_mob_title_lbl) lv_label_set_text(g_mob_title_lbl, "Fotoğraf");
        if (g_d_name) lv_label_set_text(g_d_name, "-");
        if (g_d_fmt)  lv_label_set_text(g_d_fmt, "-");
        if (g_d_size) lv_label_set_text(g_d_size, "-");
        if (g_d_res)  lv_label_set_text(g_d_res, "-");
        if (g_d_date) lv_label_set_text(g_d_date, "-");
        if (g_status) lv_label_set_text(g_status, "0 / 0");
        update_zoom_labels(100);
        return;
    }

    uint32_t fsize = 0;
    asi_stat_t st;
    if (A && A->fs && A->fs->stat && A->fs->stat(g_path[g_sel], &st) == 0) fsize = st.size;
    char sb[24];
    fmt_size(fsize, sb, sizeof(sb));

    char dt[24];
    scpy(dt, sizeof(dt), "-");
    if (A && A->time && A->time->now) {
        asi_datetime_t d;
        if (A->time->now(&d) && d.year > 2000) {
            char nb[8];
            scpy(dt, sizeof(dt), "");
            u2s((unsigned int)d.year, nb, sizeof(nb)); scat(dt, sizeof(dt), nb);
            scat(dt, sizeof(dt), "-");
            if (d.month < 10) scat(dt, sizeof(dt), "0");
            u2s((unsigned int)d.month, nb, sizeof(nb)); scat(dt, sizeof(dt), nb);
            scat(dt, sizeof(dt), "-");
            if (d.day < 10) scat(dt, sizeof(dt), "0");
            u2s((unsigned int)d.day, nb, sizeof(nb)); scat(dt, sizeof(dt), nb);
        }
    }

    if (g_mob_title_lbl) lv_label_set_text(g_mob_title_lbl, g_name[g_sel]);
    if (g_d_name) lv_label_set_text(g_d_name, g_name[g_sel]);
    if (g_d_fmt)  lv_label_set_text(g_d_fmt, fmt_from_name(g_name[g_sel]));
    if (g_d_size) lv_label_set_text(g_d_size, sb);
    if (g_d_date) lv_label_set_text(g_d_date, dt);
    if (g_status) {
        char idx[24], nb[8];
        scpy(idx, sizeof(idx), "");
        u2s((unsigned int)(g_sel + 1), nb, sizeof(nb)); scat(idx, sizeof(idx), nb);
        scat(idx, sizeof(idx), " / ");
        u2s((unsigned int)g_n, nb, sizeof(nb)); scat(idx, sizeof(idx), nb);
        lv_label_set_text(g_status, idx);
    }

    int ok = 0;
    if (fsize > 0 && fsize <= FT_MAXBYTES && A && A->fs && A->fs->read_path && A->mem) {
        uint8_t *raw = (uint8_t *)A->mem->alloc(fsize);
        if (raw) {
            uint32_t rd = A->fs->read_path(g_path[g_sel], raw, fsize);
            int w = 0, h = 0;
            uint32_t *out = 0;
            const char *dfmt = 0;
            if (rd && imgdec_decode(raw, rd, A->mem->alloc, A->mem->free,
                                    &out, &w, &h, &dfmt) == 0
                && out && w > 0 && h > 0) {
                g_orig_px = out;
                g_orig_w = w;
                g_orig_h = h;
                g_orig_fmt = dfmt;
                ok = 1;
            }
            A->mem->free(raw);
        }
    }

    if (ok) {
        if (g_orig_fmt && g_d_fmt) lv_label_set_text(g_d_fmt, g_orig_fmt);
        char rb[28], nb[8];
        scpy(rb, sizeof(rb), "");
        u2s((unsigned int)g_orig_w, nb, sizeof(nb)); scat(rb, sizeof(rb), nb);
        scat(rb, sizeof(rb), " × ");
        u2s((unsigned int)g_orig_h, nb, sizeof(nb)); scat(rb, sizeof(rb), nb);
        if (g_d_res) lv_label_set_text(g_d_res, rb);
        render_view();
    } else {
        if (g_ph) lv_obj_set_hidden(g_ph, false);
        if (g_err_lbl) {
            lv_label_set_text(g_err_lbl, fsize > FT_MAXBYTES ? "Dosya 16 MB sınırını aşıyor" : "Görsel çözülemedi");
            lv_obj_set_hidden(g_err_lbl, false);
        }
        if (g_d_res) lv_label_set_text(g_d_res, "Çözülemedi");
        update_zoom_labels(100);
    }
}

static void key_cb(lv_event_t *e) {
    uint32_t k = lv_event_get_key(e);
    if (k == LV_KEY_LEFT) prev_cb(0);
    else if (k == LV_KEY_RIGHT) next_cb(0);
    else if (k == '+' || k == '=') zoom_in_cb(0);
    else if (k == '-') zoom_out_cb(0);
    else if (k == '0') zoom_100_cb(0);
    else if (k == 'r' || k == 'R') rotate_cb(0);
    else if (k == ' ') slide_toggle_cb(0);
}

static void view_click_cb(lv_event_t *e) {
    (void)e;
    if (g_grp && g_view_wrap) {
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, g_grp);
        lv_group_focus_obj(g_view_wrap);
    }
}

static lv_obj_t *tb_btn(lv_obj_t *p, const char *txt, lv_event_cb_t cb, lv_obj_t **lbl_out) {
    lv_obj_t *b = lv_button_create(p);
    lv_obj_set_height(b, g_mob_mode ? ft_dp(42) : 26);
    lv_obj_set_width(b, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(b, g_mob_mode ? ft_dp(12) : 6, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_BTN), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_ACC), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, g_mob_mode ? ft_dp(10) : 10, 0);
    lv_obj_set_style_pad_ver(b, 0, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(C_TXT), 0);
    if (f12) lv_obj_set_style_text_font(l, f12, 0);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, 0);
    return b;
}

static lv_obj_t *arrow_btn(int left) {
    int sz = g_mob_mode ? ft_dp(44) : 32;
    lv_obj_t *b = lv_button_create(g_view_wrap);
    lv_obj_set_size(b, sz, sz);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_BTNBG), 0);
    lv_obj_set_style_bg_opa(b, 215, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_t *ic = svg_icon(b, left
        ? "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"2.2\"><path d=\"M15 18l-6-6 6-6\"/></svg>"
        : "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"2.2\"><path d=\"M9 18l6-6-6-6\"/></svg>",
        g_mob_mode ? ft_dp(20) : 16);
    if (ic) lv_obj_center(ic);
    if (left) lv_obj_align(b, LV_ALIGN_LEFT_MID, g_mob_mode ? ft_dp(10) : 12, 0);
    else      lv_obj_align(b, LV_ALIGN_RIGHT_MID, g_mob_mode ? -ft_dp(10) : -12, 0);
    lv_obj_add_event_cb(b, left ? prev_cb : next_cb, LV_EVENT_CLICKED, 0);
    return b;
}

static void build_viewer_area(lv_obj_t *parent) {
    g_view_wrap = lv_obj_create(parent);
    lv_obj_remove_style_all(g_view_wrap);
    lv_obj_set_height(g_view_wrap, LV_PCT(100));
    if (g_mob_mode) lv_obj_set_width(g_view_wrap, LV_PCT(100));
    lv_obj_set_flex_grow(g_view_wrap, 1);
    lv_obj_set_style_bg_color(g_view_wrap, lv_color_hex(C_VIEW), 0);
    lv_obj_set_style_bg_opa(g_view_wrap, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(g_view_wrap, false);
    lv_obj_set_clickable(g_view_wrap, true);
    lv_obj_add_event_cb(g_view_wrap, view_click_cb, LV_EVENT_CLICKED, 0);
    lv_obj_add_event_cb(g_view_wrap, key_cb, LV_EVENT_KEY, 0);

    g_view = lv_obj_create(g_view_wrap);
    lv_obj_remove_style_all(g_view);
    lv_obj_set_size(g_view, LV_PCT(100), LV_PCT(100));
    lv_obj_set_scroll_dir(g_view, LV_DIR_ALL);
    lv_obj_set_scrollbar_mode(g_view, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_clickable(g_view, true);
    lv_obj_add_event_cb(g_view, view_click_cb, LV_EVENT_CLICKED, 0);

    g_ph = lv_obj_create(g_view);
    lv_obj_remove_style_all(g_ph);
    lv_obj_set_size(g_ph, g_mob_mode ? ft_dp(220) : 360, g_mob_mode ? ft_dp(150) : 220);
    lv_obj_set_style_radius(g_ph, g_mob_mode ? ft_dp(16) : 6, 0);
    lv_obj_set_style_bg_color(g_ph, lv_color_hex(C_PH), 0);
    lv_obj_set_style_bg_opa(g_ph, LV_OPA_COVER, 0);
    lv_obj_center(g_ph);

    g_err_lbl = lv_label_create(g_view);
    lv_label_set_text(g_err_lbl, "Görsel bulunamadı");
    lv_obj_set_style_text_color(g_err_lbl, lv_color_hex(C_DIM), 0);
    if (f13) lv_obj_set_style_text_font(g_err_lbl, f13, 0);
    lv_obj_center(g_err_lbl);
    lv_obj_set_hidden(g_err_lbl, true);

    g_prev_btn = arrow_btn(1);
    g_next_btn = arrow_btn(0);
}

static void build_mobile_ui(lv_obj_t *win, int W) {
    int st_h  = mobile_shell_is_active() ? mobile_shell_status_h() : 0;
    int nav_h = mobile_shell_is_active() ? mobile_shell_nav_h() : 0;
    if (mobile_shell_is_active()) {
        lv_obj_set_user_flag(win, 4, true);
    }

    lv_obj_set_flex_flow(win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(win, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(win, 0, 0);
    lv_obj_set_style_pad_row(win, 0, 0);
    lv_obj_set_style_bg_color(win, lv_color_hex(C_BODY), 0);
    lv_obj_set_style_bg_opa(win, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(win, false);

    /* ---- Gorunum 0: Tam Genislik Mobil Galeri Izgarasi ---- */
    g_mob_gallery = lv_obj_create(win);
    lv_obj_remove_style_all(g_mob_gallery);
    lv_obj_set_width(g_mob_gallery, LV_PCT(100));
    lv_obj_set_flex_grow(g_mob_gallery, 1);
    lv_obj_set_style_bg_color(g_mob_gallery, lv_color_hex(C_BODY), 0);
    lv_obj_set_style_bg_opa(g_mob_gallery, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(g_mob_gallery, st_h + ft_dp(8), 0);
    lv_obj_set_style_pad_bottom(g_mob_gallery, nav_h + ft_dp(8), 0);
    lv_obj_set_style_pad_hor(g_mob_gallery, ft_dp(12), 0);
    lv_obj_set_style_pad_row(g_mob_gallery, ft_dp(10), 0);
    lv_obj_set_flex_flow(g_mob_gallery, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(g_mob_gallery, false);

    lv_obj_t *hdr = lv_obj_create(g_mob_gallery);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), ft_dp(48));
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(hdr, false);

    lv_obj_t *hleft = lv_obj_create(hdr);
    lv_obj_remove_style_all(hleft);
    lv_obj_set_size(hleft, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hleft, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hleft, ft_dp(2), 0);
    lv_obj_set_scrollable(hleft, false);

    lv_obj_t *htitle = lv_label_create(hleft);
    lv_label_set_text(htitle, "Fotoğraflar");
    lv_obj_set_style_text_color(htitle, lv_color_hex(C_TXT), 0);
    if (f_title) lv_obj_set_style_text_font(htitle, f_title, 0);

    {
        char cnt_txt[28], nb[8];
        u2s((unsigned int)g_n, nb, sizeof(nb));
        scpy(cnt_txt, sizeof(cnt_txt), nb);
        scat(cnt_txt, sizeof(cnt_txt), " görsel");
        lv_obj_t *hcnt = lv_label_create(hleft);
        lv_label_set_text(hcnt, cnt_txt);
        lv_obj_set_style_text_color(hcnt, lv_color_hex(C_DIM), 0);
        if (f12) lv_obj_set_style_text_font(hcnt, f12, 0);
    }

    lv_obj_t *hacts = lv_obj_create(hdr);
    lv_obj_remove_style_all(hacts);
    lv_obj_set_size(hacts, LV_SIZE_CONTENT, ft_dp(44));
    lv_obj_set_flex_flow(hacts, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hacts, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hacts, ft_dp(8), 0);
    lv_obj_set_scrollable(hacts, false);

    if (g_n > 1) {
        lv_obj_t *sbtn = lv_button_create(hacts);
        lv_obj_set_size(sbtn, LV_SIZE_CONTENT, ft_dp(42));
        lv_obj_set_style_radius(sbtn, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(sbtn, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_bg_color(sbtn, lv_color_hex(C_ACC), LV_STATE_PRESSED);
        lv_obj_set_style_border_width(sbtn, 1, 0);
        lv_obj_set_style_border_color(sbtn, lv_color_hex(C_LINE), 0);
        lv_obj_set_style_shadow_width(sbtn, 0, 0);
        lv_obj_set_style_pad_hor(sbtn, ft_dp(14), 0);
        lv_obj_t *sl = lv_label_create(sbtn);
        lv_label_set_text(sl, "Slayt");
        lv_obj_set_style_text_color(sl, lv_color_hex(C_TXT), 0);
        if (f13) lv_obj_set_style_text_font(sl, f13, 0);
        lv_obj_center(sl);
        lv_obj_add_event_cb(sbtn, mob_start_slide_cb, LV_EVENT_CLICKED, 0);
    }

    lv_obj_t *rbtn = lv_button_create(hacts);
    lv_obj_set_size(rbtn, ft_dp(42), ft_dp(42));
    lv_obj_set_style_radius(rbtn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(rbtn, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_color(rbtn, lv_color_hex(C_ACC), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(rbtn, 1, 0);
    lv_obj_set_style_border_color(rbtn, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_shadow_width(rbtn, 0, 0);
    lv_obj_set_style_pad_all(rbtn, 0, 0);
    lv_obj_t *ric = svg_icon(rbtn,
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#F1F5F9\" stroke-width=\"2\">"
        "<path d=\"M20 12a8 8 0 1 1-2.3-5.6\"/><path d=\"M20 4v5h-5\"/></svg>", ft_dp(18));
    if (ric) lv_obj_center(ric);
    lv_obj_add_event_cb(rbtn, mob_refresh_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *grid = lv_obj_create(g_mob_gallery);
    lv_obj_remove_style_all(grid);
    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_flex_grow(grid, 1);
    lv_obj_set_scroll_dir(grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    int gap = ft_dp(10);
    lv_obj_set_style_pad_column(grid, gap, 0);
    lv_obj_set_style_pad_row(grid, gap, 0);
    lv_obj_set_style_pad_bottom(grid, ft_dp(6), 0);

    if (g_n == 0) {
        lv_obj_t *ecard = lv_obj_create(grid);
        lv_obj_remove_style_all(ecard);
        lv_obj_set_width(ecard, LV_PCT(100));
        lv_obj_set_height(ecard, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(ecard, ft_dp(20), 0);
        lv_obj_set_style_bg_color(ecard, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_bg_opa(ecard, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(ecard, 1, 0);
        lv_obj_set_style_border_color(ecard, lv_color_hex(C_LINE), 0);
        lv_obj_set_style_pad_all(ecard, ft_dp(22), 0);
        lv_obj_set_style_pad_row(ecard, ft_dp(10), 0);
        lv_obj_set_flex_flow(ecard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(ecard, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_scrollable(ecard, false);

        svg_icon(ecard,
            "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#3B82F6\" stroke-width=\"1.6\">"
            "<rect x=\"3\" y=\"4\" width=\"18\" height=\"16\" rx=\"3\"/>"
            "<circle cx=\"8.5\" cy=\"9.5\" r=\"1.6\"/><path d=\"M4 17l5-5 4 4 3-3 4 4\"/></svg>",
            ft_dp(44));

        lv_obj_t *et = lv_label_create(ecard);
        lv_label_set_text(et, "Henüz görsel bulunamadı");
        lv_obj_set_style_text_color(et, lv_color_hex(C_TXT), 0);
        if (f_title) lv_obj_set_style_text_font(et, f_title, 0);

        lv_obj_t *es = lv_label_create(ecard);
        lv_label_set_text(es, "/userdata, /system veya C:/resimler klasörüne .png, .jpg, .bmp ya da .gif dosyası ekleyin.");
        lv_label_set_long_mode(es, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(es, LV_PCT(100));
        lv_obj_set_style_text_align(es, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(es, lv_color_hex(C_DIM), 0);
        if (f12) lv_obj_set_style_text_font(es, f12, 0);

        lv_obj_t *eb = lv_button_create(ecard);
        lv_obj_set_size(eb, ft_dp(136), ft_dp(44));
        lv_obj_set_style_radius(eb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(eb, lv_color_hex(C_ACC), 0);
        lv_obj_set_style_border_width(eb, 0, 0);
        lv_obj_set_style_shadow_width(eb, 0, 0);
        lv_obj_t *ebl = lv_label_create(eb);
        lv_label_set_text(ebl, "Yenile");
        lv_obj_set_style_text_color(ebl, lv_color_hex(0xFFFFFF), 0);
        if (f13) lv_obj_set_style_text_font(ebl, f13, 0);
        lv_obj_center(ebl);
        lv_obj_add_event_cb(eb, mob_refresh_cb, LV_EVENT_CLICKED, 0);
    } else {
        int pad_h = ft_dp(12);
        int inner_w = W - 2 * pad_h;
        if (inner_w < 240) inner_w = 456;
        int cols = (W >= 620) ? 3 : 2;
        int card_w = (inner_w - (cols - 1) * gap) / cols;
        int thumb_w = card_w - ft_dp(16);
        int thumb_h = ft_dp(116);
        if (thumb_w < 80) thumb_w = 80;

        for (int i = 0; i < g_n; i++) {
            lv_obj_t *card = lv_button_create(grid);
            lv_obj_set_size(card, card_w, LV_SIZE_CONTENT);
            lv_obj_set_style_radius(card, ft_dp(18), 0);
            lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD), 0);
            lv_obj_set_style_bg_color(card, lv_color_hex(0x22293A), LV_STATE_PRESSED);
            lv_obj_set_style_border_width(card, 1, 0);
            lv_obj_set_style_border_color(card, lv_color_hex(C_LINE), 0);
            lv_obj_set_style_shadow_width(card, 0, 0);
            lv_obj_set_style_pad_all(card, ft_dp(8), 0);
            lv_obj_set_style_pad_row(card, ft_dp(6), 0);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
            lv_obj_add_event_cb(card, mob_open_photo_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

            lv_obj_t *tbox = lv_obj_create(card);
            lv_obj_remove_style_all(tbox);
            lv_obj_set_size(tbox, LV_PCT(100), thumb_h);
            lv_obj_set_style_radius(tbox, ft_dp(12), 0);
            lv_obj_set_style_bg_color(tbox, lv_color_hex(C_VIEW), 0);
            lv_obj_set_style_bg_opa(tbox, LV_OPA_COVER, 0);
            lv_obj_set_style_clip_corner(tbox, true, 0);
            lv_obj_set_scrollable(tbox, false);
            lv_obj_set_clickable(tbox, false);

            if (i < FT_THUMB_MAX) ensure_thumb(i, thumb_w, thumb_h);
            if (i < FT_THUMB_MAX && g_thumbs[i].ok) {
                lv_obj_t *im = lv_image_create(tbox);
                lv_image_set_src(im, &g_thumbs[i].dsc);
                lv_obj_set_clickable(im, false);
                lv_obj_center(im);
            } else {
                lv_obj_t *phic = svg_icon(tbox,
                    "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#64748B\" stroke-width=\"1.6\">"
                    "<rect x=\"3\" y=\"4\" width=\"18\" height=\"16\" rx=\"3\"/>"
                    "<circle cx=\"8.5\" cy=\"9.5\" r=\"1.6\"/><path d=\"M4 17l5-5 4 4 3-3 4 4\"/></svg>",
                    ft_dp(34));
                if (phic) lv_obj_center(phic);
            }

            lv_obj_t *badge = lv_obj_create(tbox);
            lv_obj_remove_style_all(badge);
            lv_obj_set_size(badge, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_style_radius(badge, ft_dp(8), 0);
            lv_obj_set_style_bg_color(badge, lv_color_hex(0x0B0F19), 0);
            lv_obj_set_style_bg_opa(badge, 205, 0);
            lv_obj_set_style_pad_hor(badge, ft_dp(6), 0);
            lv_obj_set_style_pad_ver(badge, ft_dp(2), 0);
            lv_obj_set_ignore_layout(badge, true);
            lv_obj_set_clickable(badge, false);
            lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, -ft_dp(6), ft_dp(6));
            lv_obj_t *bl = lv_label_create(badge);
            lv_label_set_text(bl, fmt_from_name(g_name[i]));
            lv_obj_set_style_text_color(bl, lv_color_hex(C_TXT), 0);
            if (f12) lv_obj_set_style_text_font(bl, f12, 0);

            lv_obj_t *nm = lv_label_create(card);
            lv_label_set_text(nm, g_name[i]);
            lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
            lv_obj_set_width(nm, LV_PCT(100));
            lv_obj_set_style_text_color(nm, lv_color_hex(C_TXT), 0);
            if (f13) lv_obj_set_style_text_font(nm, f13, 0);

            char meta[36], nb[8];
            if (i < FT_THUMB_MAX && g_thumbs[i].ok && g_thumbs[i].orig_w > 0) {
                u2s((unsigned int)g_thumbs[i].orig_w, nb, sizeof(nb));
                scpy(meta, sizeof(meta), nb);
                scat(meta, sizeof(meta), "×");
                u2s((unsigned int)g_thumbs[i].orig_h, nb, sizeof(nb));
                scat(meta, sizeof(meta), nb);
            } else {
                uint32_t sz = (i < FT_THUMB_MAX) ? g_thumbs[i].fsize : 0;
                if (sz == 0 && A && A->fs && A->fs->stat) {
                    asi_stat_t st;
                    if (A->fs->stat(g_path[i], &st) == 0) sz = st.size;
                }
                fmt_size(sz, meta, sizeof(meta));
            }
            lv_obj_t *ml = lv_label_create(card);
            lv_label_set_text(ml, meta);
            lv_label_set_long_mode(ml, LV_LABEL_LONG_DOT);
            lv_obj_set_width(ml, LV_PCT(100));
            lv_obj_set_style_text_color(ml, lv_color_hex(C_DIM), 0);
            if (f12) lv_obj_set_style_text_font(ml, f12, 0);
        }
    }

    /* ---- Gorunum 1: Tam Ekran Tekil Goruntuleyici ---- */
    g_mob_viewer = lv_obj_create(win);
    lv_obj_remove_style_all(g_mob_viewer);
    lv_obj_set_width(g_mob_viewer, LV_PCT(100));
    lv_obj_set_flex_grow(g_mob_viewer, 1);
    lv_obj_set_style_bg_color(g_mob_viewer, lv_color_hex(C_VIEW), 0);
    lv_obj_set_style_bg_opa(g_mob_viewer, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(g_mob_viewer, st_h, 0);
    lv_obj_set_style_pad_bottom(g_mob_viewer, nav_h, 0);
    lv_obj_set_style_pad_row(g_mob_viewer, 0, 0);
    lv_obj_set_flex_flow(g_mob_viewer, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(g_mob_viewer, false);

    /* Ust Bar: Geri + Baslik + Bilgi */
    lv_obj_t *vtop = lv_obj_create(g_mob_viewer);
    lv_obj_remove_style_all(vtop);
    lv_obj_set_size(vtop, LV_PCT(100), ft_dp(54));
    lv_obj_set_style_bg_color(vtop, lv_color_hex(C_BAR), 0);
    lv_obj_set_style_bg_opa(vtop, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(vtop, 1, 0);
    lv_obj_set_style_border_side(vtop, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(vtop, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_pad_hor(vtop, ft_dp(10), 0);
    lv_obj_set_style_pad_column(vtop, ft_dp(8), 0);
    lv_obj_set_flex_flow(vtop, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vtop, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(vtop, false);

    lv_obj_t *bk = lv_button_create(vtop);
    lv_obj_set_size(bk, LV_SIZE_CONTENT, ft_dp(42));
    lv_obj_set_style_radius(bk, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(bk, lv_color_hex(C_BTN), 0);
    lv_obj_set_style_bg_color(bk, lv_color_hex(C_ACC), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(bk, 1, 0);
    lv_obj_set_style_border_color(bk, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_shadow_width(bk, 0, 0);
    lv_obj_set_style_pad_hor(bk, ft_dp(12), 0);
    lv_obj_set_flex_flow(bk, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bk, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bk, ft_dp(4), 0);
    svg_icon(bk, "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"#F1F5F9\" stroke-width=\"2.2\"><path d=\"M15 18l-6-6 6-6\"/></svg>", ft_dp(16));
    lv_obj_t *bkl = lv_label_create(bk);
    lv_label_set_text(bkl, "Galeri");
    lv_obj_set_style_text_color(bkl, lv_color_hex(C_TXT), 0);
    if (f13) lv_obj_set_style_text_font(bkl, f13, 0);
    lv_obj_add_event_cb(bk, mob_back_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *tcol = lv_obj_create(vtop);
    lv_obj_remove_style_all(tcol);
    lv_obj_set_height(tcol, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(tcol, 1);
    lv_obj_set_flex_flow(tcol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tcol, ft_dp(1), 0);
    lv_obj_set_scrollable(tcol, false);

    g_mob_title_lbl = lv_label_create(tcol);
    lv_label_set_text(g_mob_title_lbl, "Fotoğraf");
    lv_label_set_long_mode(g_mob_title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(g_mob_title_lbl, LV_PCT(100));
    lv_obj_set_style_text_color(g_mob_title_lbl, lv_color_hex(C_TXT), 0);
    if (f13) lv_obj_set_style_text_font(g_mob_title_lbl, f13, 0);

    g_mob_sub_lbl = lv_label_create(tcol);
    lv_label_set_text(g_mob_sub_lbl, "0 / 0");
    lv_label_set_long_mode(g_mob_sub_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(g_mob_sub_lbl, LV_PCT(100));
    lv_obj_set_style_text_color(g_mob_sub_lbl, lv_color_hex(C_DIM), 0);
    if (f12) lv_obj_set_style_text_font(g_mob_sub_lbl, f12, 0);

    lv_obj_t *ibtn = lv_button_create(vtop);
    lv_obj_set_size(ibtn, LV_SIZE_CONTENT, ft_dp(42));
    lv_obj_set_style_radius(ibtn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ibtn, lv_color_hex(C_BTN), 0);
    lv_obj_set_style_bg_color(ibtn, lv_color_hex(C_ACC), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(ibtn, 1, 0);
    lv_obj_set_style_border_color(ibtn, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_shadow_width(ibtn, 0, 0);
    lv_obj_set_style_pad_hor(ibtn, ft_dp(12), 0);
    lv_obj_t *ilbl = lv_label_create(ibtn);
    lv_label_set_text(ilbl, "Bilgi");
    lv_obj_set_style_text_color(ilbl, lv_color_hex(C_TXT), 0);
    if (f12) lv_obj_set_style_text_font(ilbl, f12, 0);
    lv_obj_center(ilbl);
    lv_obj_add_event_cb(ibtn, mob_info_toggle_cb, LV_EVENT_CLICKED, 0);

    /* Orta Tam Genislik Goruntu Alani */
    build_viewer_area(g_mob_viewer);

    /* Alt Dokunmatik Kontrol Cubugu (>= 42px dokunma hedefleri) */
    lv_obj_t *vbot = lv_obj_create(g_mob_viewer);
    lv_obj_remove_style_all(vbot);
    lv_obj_set_size(vbot, LV_PCT(100), ft_dp(58));
    lv_obj_set_style_bg_color(vbot, lv_color_hex(C_BAR), 0);
    lv_obj_set_style_bg_opa(vbot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(vbot, 1, 0);
    lv_obj_set_style_border_side(vbot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(vbot, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_pad_hor(vbot, ft_dp(10), 0);
    lv_obj_set_style_pad_column(vbot, ft_dp(6), 0);
    lv_obj_set_flex_flow(vbot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vbot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(vbot, false);

    lv_obj_t *b_zo = tb_btn(vbot, "−", zoom_out_cb, 0);
    lv_obj_set_flex_grow(b_zo, 1);
    lv_obj_t *b_zf = tb_btn(vbot, "Sığdır", zoom_toggle_mob_cb, &g_zoom_lbl);
    lv_obj_set_flex_grow(b_zf, 2);
    lv_obj_t *b_zi = tb_btn(vbot, "+", zoom_in_cb, 0);
    lv_obj_set_flex_grow(b_zi, 1);
    lv_obj_t *b_rt = tb_btn(vbot, "90°", rotate_cb, 0);
    lv_obj_set_flex_grow(b_rt, 1);
    g_slide_btn = tb_btn(vbot, g_slide_on ? "Durdur" : "Slayt", slide_toggle_cb, &g_slide_lbl);
    lv_obj_set_flex_grow(g_slide_btn, 2);
    sync_slide_ui();

    /* Bilgi Katmani (Acilir Kart) */
    g_mob_info_ov = lv_obj_create(win);
    lv_obj_remove_style_all(g_mob_info_ov);
    lv_obj_set_ignore_layout(g_mob_info_ov, true);
    lv_obj_set_size(g_mob_info_ov, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(g_mob_info_ov, 0, 0);
    lv_obj_set_style_bg_color(g_mob_info_ov, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_mob_info_ov, 145, 0);
    lv_obj_set_scrollable(g_mob_info_ov, false);
    lv_obj_set_clickable(g_mob_info_ov, true);
    lv_obj_add_event_cb(g_mob_info_ov, mob_info_close_cb, LV_EVENT_CLICKED, 0);
    lv_obj_set_hidden(g_mob_info_ov, true);

    lv_obj_t *icard = lv_obj_create(g_mob_info_ov);
    lv_obj_remove_style_all(icard);
    lv_obj_set_width(icard, ft_clamp(W - ft_dp(32), 260, 440));
    lv_obj_set_height(icard, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(icard, ft_dp(20), 0);
    lv_obj_set_style_bg_color(icard, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(icard, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(icard, 1, 0);
    lv_obj_set_style_border_color(icard, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_pad_all(icard, ft_dp(18), 0);
    lv_obj_set_style_pad_row(icard, ft_dp(4), 0);
    lv_obj_set_flex_flow(icard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(icard, false);
    lv_obj_center(icard);

    lv_obj_t *ih = lv_label_create(icard);
    lv_label_set_text(ih, "Görsel Ayrıntıları");
    lv_obj_set_style_text_color(ih, lv_color_hex(C_TXT), 0);
    if (f_title) lv_obj_set_style_text_font(ih, f_title, 0);
    lv_obj_set_style_pad_bottom(ih, ft_dp(6), 0);

    detail_row(icard, "Dosya adı", &g_d_name);
    detail_row(icard, "Tür", &g_d_fmt);
    detail_row(icard, "Boyut", &g_d_size);
    detail_row(icard, "Çözünürlük", &g_d_res);
    detail_row(icard, "Tarih", &g_d_date);
    detail_row(icard, "Yakınlaştırma", &g_d_zoom);
    detail_row(icard, "Döndürme", &g_d_rot);

    lv_obj_t *icl = lv_button_create(icard);
    lv_obj_set_size(icl, LV_PCT(100), ft_dp(44));
    lv_obj_set_style_radius(icl, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(icl, lv_color_hex(C_BTN), 0);
    lv_obj_set_style_border_width(icl, 1, 0);
    lv_obj_set_style_border_color(icl, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_shadow_width(icl, 0, 0);
    lv_obj_set_style_pad_top(icl, 0, 0);
    lv_obj_t *icll = lv_label_create(icl);
    lv_label_set_text(icll, "Kapat");
    lv_obj_set_style_text_color(icll, lv_color_hex(C_TXT), 0);
    if (f13) lv_obj_set_style_text_font(icll, f13, 0);
    lv_obj_center(icll);
    lv_obj_add_event_cb(icl, mob_info_close_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);

    lv_obj_set_hidden(g_mob_gallery, g_mob_view != 0);
    lv_obj_set_hidden(g_mob_viewer,  g_mob_view == 0);
}

static void build_desktop_ui(lv_obj_t *win) {
    if (mobile_shell_is_active()) {
        lv_obj_set_user_flag(win, 4, true);
        lv_obj_set_style_pad_top(win, mobile_shell_status_h() + ms_dp(6), 0);
        lv_obj_set_style_pad_bottom(win, mobile_shell_nav_h() + ms_dp(6), 0);
    } else {
        lv_obj_set_style_pad_all(win, 0, 0);
    }

    lv_obj_set_flex_flow(win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(win, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(win, 0, 0);
    lv_obj_set_style_bg_color(win, lv_color_hex(C_BODY), 0);
    lv_obj_set_style_bg_opa(win, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(win, false);

    /* Üst araç çubuğu (38 px) */
    lv_obj_t *tb = lv_obj_create(win);
    lv_obj_remove_style_all(tb);
    lv_obj_set_size(tb, LV_PCT(100), 38);
    lv_obj_set_style_bg_color(tb, lv_color_hex(C_BAR), 0);
    lv_obj_set_style_bg_opa(tb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tb, 1, 0);
    lv_obj_set_style_border_side(tb, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(tb, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_pad_hor(tb, 12, 0);
    lv_obj_set_style_pad_column(tb, 6, 0);
    lv_obj_set_flex_flow(tb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tb, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(tb, false);

    tb_btn(tb, "−", zoom_out_cb, 0);
    tb_btn(tb, "%100", zoom_100_cb, 0);
    tb_btn(tb, "+", zoom_in_cb, 0);
    tb_btn(tb, "Sığdır", zoom_fit_cb, &g_zoom_lbl);
    tb_btn(tb, "90° Döndür", rotate_cb, 0);
    g_slide_btn = tb_btn(tb, "Slayt", slide_toggle_cb, &g_slide_lbl);

    /* Orta alan: sol görsel + sağ ayrıntılar */
    lv_obj_t *mid = lv_obj_create(win);
    lv_obj_remove_style_all(mid);
    lv_obj_set_width(mid, LV_PCT(100));
    lv_obj_set_flex_grow(mid, 1);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(mid, 0, 0);
    lv_obj_set_scrollable(mid, false);

    build_viewer_area(mid);

    /* Sağ ayrıntılar paneli 240 px */
    lv_obj_t *det = lv_obj_create(mid);
    lv_obj_remove_style_all(det);
    lv_obj_set_size(det, 240, LV_PCT(100));
    lv_obj_set_style_bg_color(det, lv_color_hex(C_BODY), 0);
    lv_obj_set_style_bg_opa(det, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(det, 1, 0);
    lv_obj_set_style_border_side(det, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_color(det, lv_color_hex(C_LINE), 0);
    lv_obj_set_scroll_dir(det, LV_DIR_VER);
    lv_obj_set_style_pad_all(det, 16, 0);
    lv_obj_set_style_pad_row(det, 4, 0);
    lv_obj_set_flex_flow(det, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *h = lv_label_create(det);
    lv_label_set_text(h, "Ayrıntılar");
    lv_obj_set_style_text_color(h, lv_color_hex(C_TXT), 0);
    if (f13) lv_obj_set_style_text_font(h, f13, 0);
    lv_obj_set_style_pad_bottom(h, 6, 0);

    detail_row(det, "Dosya adı", &g_d_name);
    detail_row(det, "Tür", &g_d_fmt);
    detail_row(det, "Boyut", &g_d_size);
    detail_row(det, "Çözünürlük", &g_d_res);
    detail_row(det, "Tarih", &g_d_date);
    detail_row(det, "Yakınlaştırma", &g_d_zoom);
    detail_row(det, "Döndürme", &g_d_rot);

    if (g_n == 0) {
        lv_obj_t *e2 = lv_label_create(det);
        lv_label_set_text(e2, "Görsel bulunamadı (.png, .jpg, .bmp, .gif).");
        lv_label_set_long_mode(e2, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(e2, LV_PCT(100));
        lv_obj_set_style_text_color(e2, lv_color_hex(C_DIM), 0);
        if (f12) lv_obj_set_style_text_font(e2, f12, 0);
        lv_obj_set_style_pad_top(e2, 10, 0);
    }

    /* Alt durum çubuğu 28 px */
    lv_obj_t *sb = lv_obj_create(win);
    lv_obj_remove_style_all(sb);
    lv_obj_set_size(sb, LV_PCT(100), 28);
    lv_obj_set_style_border_width(sb, 1, 0);
    lv_obj_set_style_border_side(sb, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(sb, lv_color_hex(C_LINE), 0);
    lv_obj_set_scrollable(sb, false);
    lv_obj_set_style_pad_hor(sb, 16, 0);
    lv_obj_set_flex_flow(sb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sb, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    g_status = lv_label_create(sb);
    lv_label_set_text(g_status, "0 / 0");
    lv_obj_set_style_text_color(g_status, lv_color_hex(C_DIM), 0);
    if (f12) lv_obj_set_style_text_font(g_status, f12, 0);

    lv_obj_t *hint = lv_label_create(sb);
    lv_label_set_text(hint, "Sol/Sağ ok: Geçiş · +/-: Yakınlaştır · R: Döndür");
    lv_obj_set_style_text_color(hint, lv_color_hex(C_DIM), 0);
    if (f12) lv_obj_set_style_text_font(hint, f12, 0);
}

static void rebuild_ui(void) {
    if (!g_win) return;
    free_disp_px();
    g_img = 0;
    g_view_wrap = 0; g_view = 0; g_ph = 0; g_err_lbl = 0;
    g_d_name = 0; g_d_fmt = 0; g_d_size = 0; g_d_res = 0;
    g_d_date = 0; g_d_zoom = 0; g_d_rot = 0; g_status = 0;
    g_zoom_lbl = 0; g_slide_lbl = 0; g_slide_btn = 0;
    g_mob_gallery = 0; g_mob_viewer = 0;
    g_mob_title_lbl = 0; g_mob_sub_lbl = 0; g_mob_info_ov = 0;
    g_prev_btn = 0; g_next_btn = 0;

    if (g_grp) {
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp && lv_indev_get_group(kp) == g_grp) lv_indev_set_group(kp, 0);
        lv_group_delete(g_grp);
        g_grp = 0;
    }

    lv_obj_clean(g_win);
    lv_obj_update_layout(g_win);

    int W = lv_obj_get_width(g_win);
    int H = lv_obj_get_height(g_win);
    if (W < 200 && A && A->gfx && A->gfx->width)  W = A->gfx->width();
    if (H < 200 && A && A->gfx && A->gfx->height) H = A->gfx->height();
    if (W < 200) W = 480;
    if (H < 200) H = 800;

    g_mob_mode = ft_is_mobile();
    g_last_w = W;
    g_last_h = H;
    ft_apply_fonts(g_mob_mode);

    if (g_mob_mode) {
        build_mobile_ui(g_win, W);
    } else {
        build_desktop_ui(g_win);
    }

    g_grp = lv_group_create();
    if (g_grp && g_view_wrap) {
        lv_group_add_obj(g_grp, g_view_wrap);
        lv_group_focus_obj(g_view_wrap);
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, g_grp);
    }

    if (!g_mob_mode || g_mob_view == 1) {
        show_sel();
    }
}

static void ft_relayout(lv_obj_t *win) {
    if (!win || !g_win) return;
    lv_obj_update_layout(g_win);
    int W = lv_obj_get_width(g_win);
    int H = lv_obj_get_height(g_win);
    int mob = ft_is_mobile();
    if (mob != g_mob_mode || (mob && (W != g_last_w || H != g_last_h))) {
        rebuild_ui();
        return;
    }
    if (g_orig_px) render_view();
}

static void app_del_cb(lv_event_t *e) {
    (void)e;
    if (g_slide_timer) { lv_timer_delete(g_slide_timer); g_slide_timer = 0; }
    g_slide_on = 0;
    free_orig_px();
    free_thumbs();
    if (g_grp) {
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp && lv_indev_get_group(kp) == g_grp) lv_indev_set_group(kp, 0);
        lv_group_delete(g_grp);
        g_grp = 0;
    }
    g_win = 0; g_view_wrap = 0; g_view = 0; g_ph = 0; g_img = 0; g_err_lbl = 0;
    g_d_name = 0; g_d_fmt = 0; g_d_size = 0; g_d_res = 0;
    g_d_date = 0; g_d_zoom = 0; g_d_rot = 0; g_status = 0;
    g_zoom_lbl = 0; g_slide_lbl = 0; g_slide_btn = 0;
    g_mob_gallery = 0; g_mob_viewer = 0;
    g_mob_title_lbl = 0; g_mob_sub_lbl = 0; g_mob_info_ov = 0;
    g_prev_btn = 0; g_next_btn = 0;
}

void app_entry(lv_obj_t *win, asi_t *asi) {
    A = asi;
    g_win = win;
    g_n = 0; g_sel = -1;
    g_orig_px = 0; g_px = 0;
    g_zoom_pct = 100; g_fit_mode = 1; g_rot_q = 0; g_slide_on = 0;
    g_slide_timer = 0;
    g_mob_view = 0;
    free_thumbs();

    scan_all_images();

    if (arctian_open_target && arctian_open_target[0] && is_image_file(arctian_open_target)) {
        const char *p = arctian_open_target;
        const char *nm = base_name(p);
        for (int i = 0; i < g_n; i++) {
            if (path_eq_norm(g_path[i], p)) { g_sel = i; break; }
        }
        if (g_sel < 0 && g_n < FT_MAX) {
            scpy(g_path[g_n], FT_PATH, p);
            scpy(g_name[g_n], FT_NAME, nm);
            g_sel = g_n++;
        }
        g_mob_view = 1;
        arctian_open_target = "";
    }
    if (g_sel < 0 && g_n > 0) g_sel = 0;

    rebuild_ui();
    arctian_shell_set_relayout(win, ft_relayout);
    lv_obj_add_event_cb(win, app_del_cb, LV_EVENT_DELETE, 0);
}
