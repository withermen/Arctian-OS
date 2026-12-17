/**
 * quickctl.c - Hizli Ayarlar + OSD + bildirim merkezi + perdeler
 *
 * Gorev cubugundaki zil (bildirim) ve ayarlar (hizli ayarlar) dugmelerine
 * baglidir.  - Hizli Ayarlar: ses, parlaklik, Wi-Fi, ucak modu, gece modu,
 * ekran goruntusu  - Ses/parlaklik degisince 1.5 sn OSD gostergesi  -
 * Bildirim merkezi: arctian_notify ile gelen son 10 bildirim + Temizle  -
 * Yazilimsal parlaklik karartmasi ve gece (amber) perdesi: tiklanamaz,
 * en ustte; pencere/gorev cubugu uzerinde gorunur.
 * Kalicilik: settings.cfg kv — bright, night, airplane, wifi_on.
 */
#include "dsk.h"
#include "mobile_shell.h"

extern void lv_image_cache_drop(const void *src);

#define QC_N      10        /* bildirim yiginı kapasitesi */
#define QC_ROW_MAX 4        /* satir basina kopya siniri */

/* ---- Bildirim yiginı (en yeni 0. sira) ---- */
static char s_nt[QC_N][24];
static char s_nm[QC_N][80];
static int  s_n = 0;
static int  s_unread = 0;

/* ---- Nesneler ---- */
static lv_obj_t *s_qs;          /* hizli ayarlar paneli */
static lv_obj_t *s_qs_backdrop; /* mobil tam ekran karartma/bulaniklastirma perdesi */
static lv_obj_t *s_qs_blur_img; /* yazilimsal bulanik arka plan goruntusu */
static uint32_t *s_qs_blur_buf; /* kucultulmus XRGB8888 bulanik tampon */
static lv_image_dsc_t s_qs_blur_dsc;
static lv_obj_t *s_nc;          /* bildirim merkezi */
static lv_obj_t *s_nc_list;     /* bildirim listesi govdesi */
static lv_obj_t *s_nc_badge;    /* bildirim sayisi rozeti */
static lv_obj_t *s_osd;         /* OSD kutusu */
static lv_obj_t *s_osd_lbl;
static lv_obj_t *s_osd_bar;
static lv_timer_t *s_osd_t;
static lv_obj_t *s_dim;         /* parlaklik karartma perdesi */
static lv_obj_t *s_night;       /* gece (amber) perdesi */

/* Panel ici etiketler ve One UI 9 dugme/kapsul referanslari */
static lv_obj_t *s_wifi_card, *s_wifi_ico_box, *s_wifi_ico, *s_wifi_title, *s_wifi_lbl;
static lv_obj_t *s_wifi_chev_btn, *s_wifi_chev_ico;
static lv_obj_t *s_bt_card, *s_bt_ico_box, *s_bt_ico, *s_bt_title, *s_bt_lbl;
static lv_obj_t *s_air_tile, *s_air_ico, *s_air_lbl;
static lv_obj_t *s_night_tile, *s_night_ico, *s_night_lbl;
static lv_obj_t *s_mute_tile, *s_mute_ico, *s_mute_lbl;
static lv_obj_t *s_ses_lbl, *s_par_lbl;
static lv_obj_t *s_ses_sl, *s_par_sl;
static int       s_pre_mute_vol = 70;
static int       s_qs_from_top = -1;
static int       s_nc_from_top = -1;
static int       s_wifi_long_handled = 0;

/* Wi-Fi baglanti sayfasi (s_wifi_sheet) */
static lv_obj_t *s_wifi_sheet;
static lv_obj_t *s_ws_status_card, *s_ws_status_lbl, *s_ws_disc_btn;
static lv_obj_t *s_ws_refresh_btn, *s_ws_refresh_lbl;
static lv_obj_t *s_ws_list;
static lv_obj_t *s_ws_pw_box, *s_ws_pw_title, *s_ws_pw_ta, *s_ws_pw_btn, *s_ws_kb;
static lv_timer_t *s_ws_op_timer;
static asi_wifi_net_t s_ws_nets[16];
static int       s_ws_net_n = 0;
static int       s_ws_scanning = 0;
static int       s_ws_connecting = 0;
static int       s_ws_pw_open = 0;
static int       s_ws_scan_rc = 0;
static int       s_ws_conn_rc = 0;
static uint32_t  s_ws_gen = 0;
static char      s_ws_sel_ssid[33];
static char      s_ws_conn_ssid[33];
static char      s_ws_conn_pass[64];
static char      s_ws_pass[64];
static char      s_ws_err[96];

static uint32_t qc_col(uint32_t dark_hex, uint32_t theme_val) {
    return (adl_light() || adl_contrast()) ? theme_val : dark_hex;
}

#define QC_PANEL_BG   qc_col(0x121621u, ADL_SURFACE)
#define QC_CARD_BG    qc_col(0xFFFFFFu, ADL_SURFACE_2)
#define QC_CARD_HOV   qc_col(0xFFFFFFu, ADL_BORDER)
#define QC_CARD_PRS   qc_col(0xFFFFFFu, ADL_BORDER)
#define QC_BORDER     qc_col(0xFFFFFFu, ADL_BORDER)
#define QC_BORDER_HOV qc_col(0xFFFFFFu, ADL_ACCENT)
#define QC_TEXT       qc_col(0xF8FAFCu, ADL_TEXT)
#define QC_MUTED      qc_col(0x9BA6B8u, ADL_TEXT_DIM)
#define QC_PILL_OFF   qc_col(0x2A3244u, ADL_BORDER)

static const char SVG_QC_BT[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<g fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M6.5 7L17.5 17L12 22L12 2L17.5 7L6.5 17\"/>"
    "</g></svg>";

static const char SVG_QC_VOL[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<g fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.7\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M4 9L8 9L13 5L13 19L8 15L4 15Z\"/>"
    "<path d=\"M16.5 8.8Q19 12 16.5 15.2\"/>"
    "<path d=\"M19 6.2Q22.5 12 19 17.8\"/>"
    "</g></svg>";

static const char SVG_QC_SUN[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<g fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.7\" stroke-linecap=\"round\">"
    "<circle cx=\"12\" cy=\"12\" r=\"4.2\"/>"
    "<path d=\"M12 2.5L12 5M12 19L12 21.5M2.5 12L5 12M19 12L21.5 12\"/>"
    "<path d=\"M5.3 5.3L7.1 7.1M16.9 16.9L18.7 18.7M18.7 5.3L16.9 7.1M7.1 16.9L5.3 18.7\"/>"
    "</g></svg>";

static const char SVG_QC_AIR[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<g fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.7\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<path d=\"M12 3L14.2 9.5L21 12.5L21 14.5L14.2 13L14 18.2L16.8 20L16.8 21.5L12 20.2L7.2 21.5L7.2 20L10 18.2L9.8 13L3 14.5L3 12.5L9.8 9.5Z\"/>"
    "</g></svg>";

static const char SVG_QC_MOON[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<path d=\"M19.5 14.5Q16 16.2 12.6 13.4Q9.4 10.6 10.6 5.2Q5.4 6.2 4.5 11.4Q3.8 16.8 8.8 19.4Q14.8 21.6 19.5 14.5Z\" "
    "fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.7\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>"
    "</svg>";

static const char SVG_QC_CAM[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<g fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.7\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<rect x=\"3\" y=\"6.5\" width=\"18\" height=\"13\" rx=\"3\"/>"
    "<path d=\"M8 6.5L9.5 4L14.5 4L16 6.5\"/>"
    "<circle cx=\"12\" cy=\"13\" r=\"3.2\"/>"
    "</g></svg>";

static const char SVG_QC_CHEVRON[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<path d=\"M9 6L15 12L9 18\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"2.1\" "
    "stroke-linecap=\"round\" stroke-linejoin=\"round\"/>"
    "</svg>";

static const char SVG_QC_CLOSE[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<path d=\"M6.5 6.5L17.5 17.5M17.5 6.5L6.5 17.5\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"2.1\" "
    "stroke-linecap=\"round\"/>"
    "</svg>";

static const char SVG_QC_LOCK[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<g fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<rect x=\"5\" y=\"11\" width=\"14\" height=\"10\" rx=\"2.5\"/>"
    "<path d=\"M8.5 11V8Q8.5 4 12 4Q15.5 4 15.5 8V11\"/>"
    "</g></svg>";

static int qc_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int qc_is_mobile_mode(void) {
    int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
    int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
    if (mobile_shell_is_active()) return 1;
    if (sw < sh || sw <= 800) return 1;
    return 0;
}

static lv_font_t *qc_title_font(void) {
    if (qc_is_mobile_mode()) {
        lv_font_t *f = adl_font_get(qc_clamp(ms_dp(15), 14, 58));
        if (f) return f;
    }
    return adl_font();
}

static lv_font_t *qc_sub_font(void) {
    if (qc_is_mobile_mode()) {
        lv_font_t *f = adl_font_get(qc_clamp(ms_dp(12), 11, 46));
        if (f) return f;
    }
    lv_font_t *f = adl_font_get(12);
    return f ? f : adl_font();
}

static void scpy24(char *d, int cap, const char *s) {
    int i = 0;
    if (!s) { d[0] = 0; return; }
    for (; s[i] && i < cap - 1; i++) d[i] = s[i];
    d[i] = 0;
}

static void qc_nc_fill(void);   /* ileri bildirim (liste doldurma) */
static void qc_wifi_sheet_open(void);
static void qc_wifi_sheet_refresh_ui(void);
static void qc_wifi_sheet_hide_pw(void);


/* ------------------------------------------------------------------ */
/* Bildirim yiginı                                                     */
/* ------------------------------------------------------------------ */
void qc_notify_add(const char *title, const char *msg) {
    /* kaydir, en yeni 0. sira */
    for (int i = QC_N - 1; i > 0; i--) {
        scpy24(s_nt[i], sizeof(s_nt[i]), s_nt[i - 1]);
        scpy24(s_nm[i], sizeof(s_nm[i]), s_nm[i - 1]);
    }
    scpy24(s_nt[0], sizeof(s_nt[0]), title ? title : "Bildirim");
    scpy24(s_nm[0], sizeof(s_nm[0]), msg ? msg : "");
    if (s_n < QC_N) s_n++;
    /* Okunmamis sayaci: zil uzerinde rozet gosterilir.      */
    s_unread++;
    tb_refresh_bell_badge();

    /* merkez aciksa listeyi tazele */
    if (s_nc && !lv_obj_has_flag(s_nc, LV_OBJ_FLAG_HIDDEN)) qc_nc_fill();
}

int qc_unread_count(void) { return s_unread; }
void qc_unread_clear(void) { s_unread = 0; tb_refresh_bell_badge(); }


/* ------------------------------------------------------------------ */
/* Perdeler: parlaklik karartmasi + gece modu                          */
/* ------------------------------------------------------------------ */
static void qc_apply_overlays_bright(int bright) {
    int night = kv_get_int("night", 0);
    if (bright < 30) bright = 30;
    if (bright > 100) bright = 100;

    int hw_ok = 0;
    if (g_asi && g_asi->power && g_asi->power->brightness_set)
        hw_ok = (g_asi->power->brightness_set(bright) == 0);

    int W = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1920;
    int H = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 1080;

    if (s_dim) {
        lv_obj_set_size(s_dim, W, H);
        lv_obj_set_pos(s_dim, 0, 0);
        /* karartma: donanim parlakligi desteklenmiyorsa yazilimsal perde */
        int opa = hw_ok ? 0 : (((100 - bright) * 255) / 100);
        lv_obj_set_style_bg_opa(s_dim, opa, 0);
        if (opa > 0) lv_obj_clear_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_night) {
        lv_obj_set_size(s_night, W, H);
        lv_obj_set_pos(s_night, 0, 0);
        lv_obj_set_style_bg_opa(s_night, night ? 52 : 0, 0);
        if (night) lv_obj_clear_flag(s_night, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_night, LV_OBJ_FLAG_HIDDEN);
    }

    if (s_night && night) lv_obj_move_foreground(s_night);
    if (s_dim && !hw_ok && bright < 100) lv_obj_move_foreground(s_dim);
    if (s_osd && !lv_obj_has_flag(s_osd, LV_OBJ_FLAG_HIDDEN))
        lv_obj_move_foreground(s_osd);
}

void qc_apply_overlays(void) {
    qc_apply_overlays_bright(kv_get_int("bright", 100));
}


/* ------------------------------------------------------------------ */
/* OSD (1.5 sn)                                                        */
/* ------------------------------------------------------------------ */
static void qc_osd_hide_cb(lv_timer_t *t) {
    if (s_osd) lv_obj_add_flag(s_osd, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(t);            /* gizlenince dur (yeniden kullanilabilir) */
}


void qc_osd(const char *label, int pct) {
    if (!s_osd || !s_osd_lbl || !s_osd_bar) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    char b[48];
    int i = 0;
    const char *s = label ? label : "";
    while (s[i] && i < 30) { b[i] = s[i]; i++; }
    b[i++] = ' ';
    b[i++] = '%';
    int v = pct, k = 0;
    char tmp[4];
    if (v == 0) tmp[k++] = '0';
    while (v > 0 && k < 3) { tmp[k++] = (char)('0' + (v % 10)); v /= 10; }
    while (k > 0 && i < 46) b[i++] = tmp[--k];
    b[i] = 0;
    lv_label_set_text(s_osd_lbl, b);
    lv_slider_set_value(s_osd_bar, pct, LV_ANIM_OFF);
    lv_obj_clear_flag(s_osd, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_osd);
    if (!s_osd_t) {
        s_osd_t = lv_timer_create(qc_osd_hide_cb, 1500, 0);
        lv_timer_pause(s_osd_t);        /* gosterilince tekrar calisir */
    }
    lv_timer_reset(s_osd_t);            /* sayaci sifirla */
    lv_timer_resume(s_osd_t);
}


/* ------------------------------------------------------------------ */
/* Ekran goruntusu (PNG -> C:/ekran_XX.png, foto ile uyumlu)          */
/* ------------------------------------------------------------------ */
typedef struct {
    void     *fh;
    uint32_t *snap;          /* w*h piksellik framebuffer kopyasi */
    int       w, h;
    int       ok;
    char      name[24];
} qc_shot_t;
static qc_shot_t s_shot;
static int       s_shot_busy;

static void png_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v);
}

static uint32_t png_crc32(const uint8_t *buf, uint32_t len) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        c ^= buf[i];
        for (int b = 0; b < 8; b++)
            c = (c & 1u) ? ((c >> 1) ^ 0xEDB88320u) : (c >> 1);
    }
    return c ^ 0xFFFFFFFFu;
}

static void qc_shot_work(void *u) {
    qc_shot_t *s = (qc_shot_t *)u;
    s->ok = 0;
    if (!g_asi || !g_asi->mem || !g_asi->mem->alloc || !g_asi->fs || !g_asi->fs->write) return;

    uint32_t w = (uint32_t)s->w;
    uint32_t h = (uint32_t)s->h;
    uint32_t row_bytes = 1u + w * 3u;
    uint32_t raw_size = h * row_bytes;
    uint32_t nblocks = (raw_size + 65534u) / 65535u;
    if (nblocks == 0) nblocks = 1;
    uint32_t zlib_size = 2u + nblocks * 5u + raw_size + 4u;
    uint32_t total_size = 8u + 25u + (12u + zlib_size) + 12u;

    uint8_t *png = (uint8_t *)g_asi->mem->alloc(total_size);
    if (!png) return;

    uint8_t *p = png;
    /* PNG imza */
    static const uint8_t sig[8] = { 137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u };
    for (int i = 0; i < 8; i++) *p++ = sig[i];

    /* IHDR (13 bayt, 8-bit RGB non-interlaced) */
    png_be32(p, 13u); p += 4;
    uint8_t *ihdr_type = p;
    *p++ = 'I'; *p++ = 'H'; *p++ = 'D'; *p++ = 'R';
    png_be32(p, w); p += 4;
    png_be32(p, h); p += 4;
    *p++ = 8u; /* bit depth */
    *p++ = 2u; /* color type: RGB */
    *p++ = 0u; /* compression */
    *p++ = 0u; /* filter */
    *p++ = 0u; /* interlace */
    png_be32(p, png_crc32(ihdr_type, 17u)); p += 4;

    /* IDAT (zlib + DEFLATE stored bloklar) */
    png_be32(p, zlib_size); p += 4;
    uint8_t *idat_type = p;
    *p++ = 'I'; *p++ = 'D'; *p++ = 'A'; *p++ = 'T';
    *p++ = 0x78u; /* CMF: deflate, 32K pencere */
    *p++ = 0x01u; /* FLG: 0x7801 % 31 == 0 */

    uint32_t raw_rem = raw_size;
    uint32_t blk_rem = 0;
    uint32_t s1 = 1u, s2 = 0u;

    for (uint32_t y = 0; y < h; y++) {
        const uint32_t *src = s->snap + y * w;
        for (uint32_t col = 0; col <= w; col++) {
            uint8_t bytes[3];
            uint32_t cnt;
            if (col == 0) {
                bytes[0] = 0u; /* filter: None */
                cnt = 1u;
            } else {
                uint32_t px = src[col - 1u];
                bytes[0] = (uint8_t)((px >> 16) & 0xFFu);
                bytes[1] = (uint8_t)((px >> 8) & 0xFFu);
                bytes[2] = (uint8_t)(px & 0xFFu);
                cnt = 3u;
            }
            for (uint32_t bi = 0; bi < cnt; bi++) {
                if (blk_rem == 0) {
                    uint32_t chunk = (raw_rem > 65535u) ? 65535u : raw_rem;
                    uint16_t nlen = (uint16_t)(chunk ^ 0xFFFFu);
                    *p++ = (chunk == raw_rem) ? 0x01u : 0x00u;
                    *p++ = (uint8_t)(chunk & 0xFFu);
                    *p++ = (uint8_t)((chunk >> 8) & 0xFFu);
                    *p++ = (uint8_t)(nlen & 0xFFu);
                    *p++ = (uint8_t)((nlen >> 8) & 0xFFu);
                    blk_rem = chunk;
                }
                uint8_t b = bytes[bi];
                *p++ = b;
                s1 += b; if (s1 >= 65521u) s1 -= 65521u;
                s2 += s1; if (s2 >= 65521u) s2 -= 65521u;
                blk_rem--;
                raw_rem--;
            }
        }
    }
    png_be32(p, (s2 << 16) | s1); p += 4;
    png_be32(p, png_crc32(idat_type, 4u + zlib_size)); p += 4;

    /* IEND */
    png_be32(p, 0u); p += 4;
    *p++ = 'I'; *p++ = 'E'; *p++ = 'N'; *p++ = 'D';
    png_be32(p, 0xAE426082u); p += 4;

    if (g_asi->fs->write(s->fh, png, total_size) == 0) s->ok = 1;
    if (g_asi->mem->free) g_asi->mem->free(png);
}

static void qc_shot_done(int status, void *u) {
    (void)status;
    qc_shot_t *s = (qc_shot_t *)u;
    if (s->snap && g_asi->mem && g_asi->mem->free) g_asi->mem->free(s->snap);
    s->snap = 0;
    s_shot_busy = 0;
    if (s->ok) {
        qc_osd("Ekran görüntüsü", 100);
        arctian_notify("Ekran görüntüsü", s->name);
    } else {
        qc_osd("Ekran görüntüsü", 0);
    }
}

static void qc_screenshot(void) {
    if (!g_asi || !g_asi->gfx || !g_asi->fs || !g_asi->fs->create) return;
    if (s_shot_busy) { qc_osd("Görüntü hazırlanıyor", 0); return; }
    uint32_t *fb = g_asi->gfx->framebuffer();
    int w = g_asi->gfx->width(), h = g_asi->gfx->height();
    if (!fb || w < 1 || h < 1 || w > 3840 || h > 2160) return;

    char name[24];
    void *fh = 0;
    for (int i = 1; i < 100 && !fh; i++) {
        int k = 0;
        const char *pre = "C:/ekran_";
        while (*pre) name[k++] = *pre++;
        name[k++] = (char)('0' + (i / 10));
        name[k++] = (char)('0' + (i % 10));
        name[k++] = '.'; name[k++] = 'p'; name[k++] = 'n'; name[k++] = 'g';
        name[k] = 0;
        int exists = 0;
        if (g_asi->fs->find && g_asi->fs->find(0, name) != 0) exists = 1;
        else if (g_asi->fs->stat) {
            asi_stat_t st;
            if (g_asi->fs->stat(name, &st) == 0) exists = 1;
        }
        if (!exists) fh = g_asi->fs->create(0, name, 0);
    }
    if (!fh) { qc_osd("Ekran görüntüsü", 0); return; }

    uint32_t npix = (uint32_t)w * (uint32_t)h;
    uint32_t *snap = 0;
    if (g_asi->mem && g_asi->mem->alloc)
        snap = (uint32_t *)g_asi->mem->alloc(npix * 4u);
    if (!snap) { qc_osd("Ekran görüntüsü", 0); return; }
    for (uint32_t i = 0; i < npix; i++) snap[i] = fb[i];

    s_shot.fh = fh;
    s_shot.snap = snap;
    s_shot.w = w;
    s_shot.h = h;
    s_shot.ok = 0;
    int l = 0;
    while (name[l] && l < (int)sizeof(s_shot.name) - 1) { s_shot.name[l] = name[l]; l++; }
    s_shot.name[l] = 0;

    if (g_asi->net && g_asi->net->submit &&
        !(g_asi->net->busy && g_asi->net->busy()) &&
        g_asi->net->submit(qc_shot_work, qc_shot_done, &s_shot) == 0) {
        s_shot_busy = 1;
        return;
    }
    qc_shot_work(&s_shot);
    qc_shot_done(0, &s_shot);
}


/* ------------------------------------------------------------------ */
/* Hizli Ayarlar paneli                                                */
/* ------------------------------------------------------------------ */
static void qc_qs_refresh(void);   /* ileri bildirim */

static void qc_set_pct_label(lv_obj_t *lbl, int v) {
    if (!lbl) return;
    char b[8]; int k = 0, t = v;
    if (t == 0) b[k++] = '0';
    while (t > 0 && k < 4) { b[k++] = (char)('0' + (t % 10)); t /= 10; }
    char r[8]; int m = 0; r[m++] = '%';
    while (k > 0 && m < 7) r[m++] = b[--k];
    r[m] = 0;
    lv_label_set_text(lbl, r);
}

static void ses_cb(lv_event_t *e) {
    lv_obj_t *sl = lv_event_get_target(e);
    int v = lv_slider_get_value(sl);
    if (v > 0) s_pre_mute_vol = v;
    if (g_asi && g_asi->audio && g_asi->audio->set_volume) g_asi->audio->set_volume(v);
    qc_set_pct_label(s_ses_lbl, v);
    qc_osd("Ses", v);
}


static void ses_end_cb(lv_event_t *e) {
    (void)e;
    /* surme bitince kaliciga yaz (her adimda yazma yapmamak icin) */
    int v = s_ses_sl ? lv_slider_get_value(s_ses_sl) : 50;
    if (v > 0) s_pre_mute_vol = v;
    if (g_asi && g_asi->audio && g_asi->audio->set_volume) g_asi->audio->set_volume(v);
    char b[8]; itoa_buf(v, b, sizeof(b));
    kv_set("volume", b);
    if (kv_find("vol") >= 0) kv_set("vol", b);
    qc_qs_refresh();
}


static void parlak_cb(lv_event_t *e) {
    lv_obj_t *sl = lv_event_get_target(e);
    int v = lv_slider_get_value(sl);
    qc_set_pct_label(s_par_lbl, v);
    qc_apply_overlays_bright(v);       /* aninda karart */
    qc_osd("Parlaklık", v);
}


static void parlak_end_cb(lv_event_t *e) {
    (void)e;
    int v = s_par_sl ? lv_slider_get_value(s_par_sl) : 100;
    char b[8]; itoa_buf(v, b, sizeof(b));
    kv_set("bright", b);
    qc_apply_overlays();
}


static void wifi_press_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s_wifi_long_handled = 0;
    } else if (code == LV_EVENT_LONG_PRESSED) {
        s_wifi_long_handled = 1;
        qc_wifi_sheet_open();
    }
}

static void wifi_chev_cb(lv_event_t *e) {
    (void)e;
    s_wifi_long_handled = 0;
    qc_wifi_sheet_open();
}

static void wifi_cb(lv_event_t *e) {
    (void)e;
    if (s_wifi_long_handled) {
        s_wifi_long_handled = 0;
        return;
    }
    if (kv_get_int("airplane", 0)) {
        qc_osd("Uçak modu açık", 0);
        return;
    }
    int on = kv_get_int("wifi_on", 1) ? 0 : 1;      /* tersine cevir */
    kv_set("wifi_on", on ? "1" : "0");
    if (!on && g_asi && g_asi->net && g_asi->net->wifi_disconnect)
        g_asi->net->wifi_disconnect();
    qc_qs_refresh();
}


static void air_cb(lv_event_t *e) {
    (void)e;
    int on = kv_get_int("airplane", 0) ? 0 : 1;
    kv_set("airplane", on ? "1" : "0");
    if (on) {
        kv_set("wifi_on", "0");
        if (g_asi && g_asi->net && g_asi->net->wifi_disconnect)
            g_asi->net->wifi_disconnect();
    }
    qc_qs_refresh();
}


static void night_cb(lv_event_t *e) {
    (void)e;
    int on = kv_get_int("night", 0) ? 0 : 1;
    kv_set("night", on ? "1" : "0");
    qc_apply_overlays();
    qc_qs_refresh();
}


static void bt_cb(lv_event_t *e) {
    (void)e;
    if (kv_get_int("airplane", 0)) {
        qc_osd("Uçak modu açık", 0);
        return;
    }
    int on = kv_get_int("bt_on", 1) ? 0 : 1;
    kv_set("bt_on", on ? "1" : "0");
    qc_qs_refresh();
}


static void mute_cb(lv_event_t *e) {
    (void)e;
    int cur = (g_asi && g_asi->audio && g_asi->audio->volume)
              ? g_asi->audio->volume() : kv_get_int("volume", kv_get_int("vol", 70));
    int nv;
    if (cur > 0) {
        s_pre_mute_vol = cur;
        nv = 0;
    } else {
        nv = (s_pre_mute_vol > 0) ? s_pre_mute_vol : 70;
    }
    if (g_asi && g_asi->audio && g_asi->audio->set_volume) g_asi->audio->set_volume(nv);
    char b[8]; itoa_buf(nv, b, sizeof(b));
    kv_set("volume", b);
    if (kv_find("vol") >= 0) kv_set("vol", b);
    qc_osd("Ses", nv);
    qc_qs_refresh();
}


void qc_vol_step(int delta) {
    int cur = (g_asi && g_asi->audio && g_asi->audio->volume)
              ? g_asi->audio->volume() : kv_get_int("volume", kv_get_int("vol", 70));
    int nv = cur + delta;
    if (nv < 0) nv = 0;
    if (nv > 100) nv = 100;
    if (nv > 0) s_pre_mute_vol = nv;
    if (g_asi && g_asi->audio && g_asi->audio->set_volume) {
        g_asi->audio->set_volume(nv);
    }
    char b[8];
    itoa_buf(nv, b, sizeof(b));
    kv_set("volume", b);
    if (kv_find("vol") >= 0) kv_set("vol", b);
    qc_osd("Ses", nv);
    qc_qs_refresh();
}


static void shot_cb(lv_event_t *e) { (void)e; qc_screenshot(); }

static lv_obj_t *qc_make_card(lv_obj_t *p, int h, int radius, int clickable) {
    int light_ui = adl_light() || adl_contrast();
    lv_obj_t *c = lv_obj_create(p);
    lv_obj_remove_style_all(c);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(c, LV_PCT(100), h);
    lv_obj_set_style_radius(c, radius, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(QC_CARD_BG), 0);
    lv_obj_set_style_bg_opa(c, light_ui ? LV_OPA_COVER : 22, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(QC_BORDER), 0);
    lv_obj_set_style_border_opa(c, light_ui ? 120 : 28, 0);
    if (clickable) {
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(c, lv_color_hex(QC_CARD_HOV), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(c, light_ui ? LV_OPA_COVER : 40, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(c, lv_color_hex(QC_BORDER_HOV), LV_STATE_HOVERED);
        lv_obj_set_style_border_opa(c, light_ui ? LV_OPA_COVER : 62, LV_STATE_HOVERED);
        lv_obj_set_style_bg_color(c, lv_color_hex(QC_CARD_PRS), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(c, light_ui ? LV_OPA_COVER : 56, LV_STATE_PRESSED);
        lv_obj_set_style_border_color(c, lv_color_hex(ADL_ACCENT), LV_STATE_PRESSED);
        lv_obj_set_style_border_opa(c, LV_OPA_COVER, LV_STATE_PRESSED);
    }
    return c;
}

static void qc_icon_tint(lv_obj_t *ic, int active) {
    if (!ic) return;
    int light_ui = adl_light() && !active;
    lv_obj_set_style_image_recolor(ic, lv_color_hex(light_ui ? ADL_TEXT : 0xFFFFFFu), 0);
    lv_obj_set_style_image_recolor_opa(ic, light_ui ? LV_OPA_COVER : 0, 0);
}

static void qc_style_slider(lv_obj_t *sl) {
    int light_ui = adl_light() || adl_contrast();
    lv_obj_set_style_bg_color(sl, lv_color_hex(light_ui ? QC_PILL_OFF : 0xFFFFFFu), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, light_ui ? LV_OPA_COVER : 31, LV_PART_MAIN);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(ADL_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0xFFFFFFu), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_border_width(sl, 0, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, -2, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(sl, 6, LV_PART_KNOB);
    lv_obj_set_style_shadow_color(sl, lv_color_hex(0x000000), LV_PART_KNOB);
    lv_obj_set_style_shadow_opa(sl, 72, LV_PART_KNOB);
}

static lv_obj_t *qc_slider_row(lv_obj_t *group, const char *svg,
                               int minv, int maxv, lv_obj_t **lbl_out,
                               lv_event_cb_t chg_cb, lv_event_cb_t end_cb) {
    int mob = qc_is_mobile_mode();
    int sh = mob ? qc_clamp(ms_dp(28), 26, 96) : dk_s(24);
    if (!mob) {
        if (sh < 22) sh = 22;
        if (sh > 26) sh = 26;
    }

    lv_obj_t *row = lv_obj_create(group);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, LV_PCT(100), sh + (mob ? ms_dp(6) : 4));
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, mob ? ms_dp(12) : dk_s(10), 0);

    lv_obj_t *ic = make_icon(row, svg, mob ? qc_clamp(ms_dp(20), 18, 64) : dk_s(16));
    if (ic) {
        lv_obj_remove_flag(ic, LV_OBJ_FLAG_CLICKABLE);
        qc_icon_tint(ic, 0);
    }

    lv_obj_t *sl = lv_slider_create(row);
    lv_obj_set_height(sl, sh);
    lv_obj_set_flex_grow(sl, 1);
    lv_slider_set_range(sl, minv, maxv);
    qc_style_slider(sl);
    lv_obj_add_event_cb(sl, chg_cb, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(sl, end_cb, LV_EVENT_RELEASED, 0);

    lv_obj_t *val = lv_label_create(row);
    lv_label_set_text(val, "%100");
    lv_obj_set_style_text_color(val, lv_color_hex(QC_MUTED), 0);
    lv_obj_set_style_text_font(val, qc_sub_font(), 0);
    lv_obj_set_width(val, LV_SIZE_CONTENT);
    lv_obj_set_style_min_width(val, mob ? qc_clamp(ms_dp(48), 42, 160) : dk_s(44), 0);
    lv_label_set_long_mode(val, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_RIGHT, 0);
    if (lbl_out) *lbl_out = val;
    return sl;
}

static lv_obj_t *qc_big_capsule(lv_obj_t *row, const char *svg, const char *title,
                                lv_obj_t **ico_box_out, lv_obj_t **ico_out,
                                lv_obj_t **title_out, lv_obj_t **sub_out,
                                lv_event_cb_t cb) {
    int mob = qc_is_mobile_mode();
    int ch = mob ? qc_clamp(ms_dp(68), 58, 220) : dk_s(58);
    if (!mob && ch < 52) ch = 52;
    lv_obj_t *c = qc_make_card(row, ch, mob ? ms_dp(24) : dk_s(22), 1);
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(c, mob ? ms_dp(14) : dk_s(12), 0);
    lv_obj_set_style_pad_column(c, mob ? ms_dp(12) : dk_s(10), 0);
    lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, 0);

    int bsz = mob ? qc_clamp(ms_dp(38), 32, 128) : dk_s(32);
    if (!mob && bsz < 28) bsz = 28;
    lv_obj_t *ibox = lv_obj_create(c);
    lv_obj_remove_style_all(ibox);
    lv_obj_remove_flag(ibox, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(ibox, bsz, bsz);
    lv_obj_set_style_radius(ibox, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ibox, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_bg_opa(ibox, 46, 0);

    lv_obj_t *ic = make_icon(ibox, svg, mob ? qc_clamp(ms_dp(19), 16, 64) : dk_s(16));
    if (ic) {
        lv_obj_remove_flag(ic, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(ic);
    }

    lv_obj_t *tcol = lv_obj_create(c);
    lv_obj_remove_style_all(tcol);
    lv_obj_remove_flag(tcol, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(tcol, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(tcol, 1);
    lv_obj_set_flex_flow(tcol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tcol, mob ? ms_dp(2) : 1, 0);

    lv_obj_t *tl = lv_label_create(tcol);
    lv_label_set_text(tl, title);
    lv_obj_set_style_text_color(tl, lv_color_hex(QC_TEXT), 0);
    lv_obj_set_style_text_font(tl, qc_title_font(), 0);
    lv_obj_set_width(tl, LV_PCT(100));
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);

    lv_obj_t *sl = lv_label_create(tcol);
    lv_label_set_text(sl, "");
    lv_obj_set_style_text_color(sl, lv_color_hex(QC_MUTED), 0);
    lv_obj_set_style_text_font(sl, qc_sub_font(), 0);
    lv_obj_set_width(sl, LV_PCT(100));
    lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);

    if (ico_box_out) *ico_box_out = ibox;
    if (ico_out) *ico_out = ic;
    if (title_out) *title_out = tl;
    if (sub_out) *sub_out = sl;
    return c;
}

static lv_obj_t *qc_tile_btn(lv_obj_t *row, const char *svg, const char *title,
                             lv_obj_t **ico_out, lv_obj_t **lbl_out,
                             lv_event_cb_t cb) {
    int mob = qc_is_mobile_mode();
    int th = mob ? qc_clamp(ms_dp(74), 64, 240) : dk_s(64);
    if (!mob && th < 56) th = 56;
    lv_obj_t *tile = qc_make_card(row, th, mob ? ms_dp(22) : dk_s(20), 1);
    lv_obj_set_flex_grow(tile, 1);
    lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(tile, mob ? ms_dp(6) : dk_s(5), 0);
    lv_obj_set_style_pad_hor(tile, mob ? ms_dp(6) : dk_s(4), 0);
    lv_obj_add_event_cb(tile, cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *ic = make_icon(tile, svg, mob ? qc_clamp(ms_dp(22), 18, 72) : dk_s(18));
    if (ic) lv_obj_remove_flag(ic, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *tl = lv_label_create(tile);
    lv_label_set_text(tl, title);
    lv_obj_set_style_text_color(tl, lv_color_hex(QC_TEXT), 0);
    lv_obj_set_style_text_font(tl, qc_sub_font(), 0);
    lv_obj_set_width(tl, LV_PCT(100));
    lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);

    if (ico_out) *ico_out = ic;
    if (lbl_out) *lbl_out = tl;
    return tile;
}

static void qc_style_capsule_state(lv_obj_t *card, lv_obj_t *ibox, lv_obj_t *ico,
                                   lv_obj_t *tl, lv_obj_t *sl, int on) {
    int light_ui = adl_light() || adl_contrast();
    if (!card) return;
    if (on) {
        lv_obj_set_style_bg_color(card, lv_color_hex(ADL_ACCENT), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(ADL_ACCENT), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(card, 235, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(card, lv_color_hex(0xFFFFFFu), 0);
        lv_obj_set_style_border_opa(card, 56, 0);
        lv_obj_set_style_shadow_width(card, dk_s(14), 0);
        lv_obj_set_style_shadow_color(card, lv_color_hex(ADL_ACCENT), 0);
        lv_obj_set_style_shadow_opa(card, 88, 0);
        if (ibox) {
            lv_obj_set_style_bg_color(ibox, lv_color_hex(0xFFFFFFu), 0);
            lv_obj_set_style_bg_opa(ibox, 48, 0);
        }
        if (tl) lv_obj_set_style_text_color(tl, lv_color_hex(0xFFFFFFu), 0);
        if (sl) lv_obj_set_style_text_color(sl, lv_color_hex(0xE2E8F0u), 0);
    } else {
        lv_obj_set_style_bg_color(card, lv_color_hex(QC_CARD_BG), 0);
        lv_obj_set_style_bg_opa(card, light_ui ? LV_OPA_COVER : 22, 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(QC_CARD_HOV), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(card, light_ui ? LV_OPA_COVER : 40, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(card, lv_color_hex(QC_BORDER), 0);
        lv_obj_set_style_border_opa(card, light_ui ? 120 : 30, 0);
        lv_obj_set_style_shadow_width(card, 0, 0);
        if (ibox) {
            lv_obj_set_style_bg_color(ibox, lv_color_hex(light_ui ? ADL_BORDER : 0xFFFFFFu), 0);
            lv_obj_set_style_bg_opa(ibox, light_ui ? 96 : 24, 0);
        }
        if (tl) lv_obj_set_style_text_color(tl, lv_color_hex(QC_TEXT), 0);
        if (sl) lv_obj_set_style_text_color(sl, lv_color_hex(QC_MUTED), 0);
    }
    qc_icon_tint(ico, on);
}

static void qc_style_tile_state(lv_obj_t *tile, lv_obj_t *ico, lv_obj_t *lbl, int on) {
    int light_ui = adl_light() || adl_contrast();
    if (!tile) return;
    if (on) {
        lv_obj_set_style_bg_color(tile, lv_color_hex(ADL_ACCENT), 0);
        lv_obj_set_style_bg_opa(tile, 226, 0);
        lv_obj_set_style_bg_color(tile, lv_color_hex(ADL_ACCENT), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(tile, lv_color_hex(0xFFFFFFu), 0);
        lv_obj_set_style_border_opa(tile, 56, 0);
        if (lbl) lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFFu), 0);
    } else {
        lv_obj_set_style_bg_color(tile, lv_color_hex(QC_CARD_BG), 0);
        lv_obj_set_style_bg_opa(tile, light_ui ? LV_OPA_COVER : 22, 0);
        lv_obj_set_style_bg_color(tile, lv_color_hex(QC_CARD_HOV), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(tile, light_ui ? LV_OPA_COVER : 40, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(tile, lv_color_hex(QC_BORDER), 0);
        lv_obj_set_style_border_opa(tile, light_ui ? 120 : 26, 0);
        if (lbl) lv_obj_set_style_text_color(lbl, lv_color_hex(QC_TEXT), 0);
    }
    qc_icon_tint(ico, on);
}


static void qc_qs_refresh(void) {
    if (!s_qs) return;
    int wifi = kv_get_int("wifi_on", 1);
    int bt = kv_get_int("bt_on", 1);
    int air = kv_get_int("airplane", 0);
    int night = kv_get_int("night", 0);
    if (air) { wifi = 0; bt = 0; }

    int vol = (g_asi && g_asi->audio && g_asi->audio->volume)
              ? g_asi->audio->volume() : kv_get_int("volume", kv_get_int("vol", 50));
    if (vol > 0) s_pre_mute_vol = vol;

    if (s_wifi_lbl) {
        if (air) {
            lv_label_set_text(s_wifi_lbl, "Uçak modu");
        } else if (!wifi) {
            lv_label_set_text(s_wifi_lbl, "Kapalı");
        } else {
            asi_net_t *n = g_asi ? g_asi->net : 0;
            int ws = (n && n->wifi_state) ? n->wifi_state() : ASI_WIFI_OFF;
            const char *ssid = (n && n->wifi_ssid) ? n->wifi_ssid() : 0;
            if (ws == ASI_WIFI_CONNECTED && ssid && ssid[0]) {
                lv_label_set_text(s_wifi_lbl, ssid);
            } else if (ws == ASI_WIFI_CONNECTING) {
                lv_label_set_text(s_wifi_lbl, "Bağlanıyor...");
            } else {
                lv_label_set_text(s_wifi_lbl, "Açık");
            }
        }
    }
    if (s_bt_lbl)
        lv_label_set_text(s_bt_lbl, air ? "Uçak modu" : (bt ? "Açık" : "Kapalı"));

    qc_style_capsule_state(s_wifi_card, s_wifi_ico_box, s_wifi_ico, s_wifi_title, s_wifi_lbl, wifi);
    if (s_wifi_chev_btn) {
        int light_ui = adl_light() || adl_contrast();
        lv_obj_set_style_bg_color(s_wifi_chev_btn,
            lv_color_hex(wifi ? 0xFFFFFFu : (light_ui ? ADL_BORDER : 0xFFFFFFu)), 0);
        lv_obj_set_style_bg_opa(s_wifi_chev_btn, wifi ? 38 : (light_ui ? 96 : 22), 0);
        qc_icon_tint(s_wifi_chev_ico, wifi);
    }
    qc_style_capsule_state(s_bt_card, s_bt_ico_box, s_bt_ico, s_bt_title, s_bt_lbl, bt);

    qc_style_tile_state(s_air_tile, s_air_ico, s_air_lbl, air);
    qc_style_tile_state(s_night_tile, s_night_ico, s_night_lbl, night);
    qc_style_tile_state(s_mute_tile, s_mute_ico, s_mute_lbl, vol > 0);

    if (s_ses_sl) {
        lv_slider_set_value(s_ses_sl, vol, LV_ANIM_OFF);
        qc_set_pct_label(s_ses_lbl, vol);
    }
    if (s_par_sl) {
        int v = kv_get_int("bright", 100);
        lv_slider_set_value(s_par_sl, v, LV_ANIM_OFF);
        qc_set_pct_label(s_par_lbl, v);
    }
}

static void qc_anim_y_cb(void *var, int32_t v) {
    lv_obj_set_y((lv_obj_t *)var, v);
}

static void qc_anim_opa_cb(void *var, int32_t v) {
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void qc_anim_bg_opa_cb(void *var, int32_t v) {
    lv_obj_set_style_bg_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void qc_backdrop_cb(lv_event_t *e) {
    (void)e;
    qc_close_panels();
}

static void qc_animate_open(lv_obj_t *panel, int from_top, int target_y) {
    if (!panel) return;
    lv_anim_delete(panel, NULL);
    if (g_reduce_motion) {
        lv_obj_set_y(panel, target_y);
        lv_obj_set_style_opa(panel, LV_OPA_COVER, 0);
        return;
    }
    int dy = qc_is_mobile_mode() ? ms_dp(24) : dk_s(18);
    int start_y = from_top ? (target_y - dy) : (target_y + dy);
    lv_obj_set_y(panel, start_y);
    lv_obj_set_style_opa(panel, LV_OPA_TRANSP, 0);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, panel);
    lv_anim_set_values(&ay, start_y, target_y);
    lv_anim_set_duration(&ay, 210);
    lv_anim_set_path_cb(&ay, lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&ay, qc_anim_y_cb);
    lv_anim_start(&ay);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, panel);
    lv_anim_set_values(&ao, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&ao, 140);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ao, qc_anim_opa_cb);
    lv_anim_start(&ao);
}

static void qc_hide_panel(lv_obj_t *panel) {
    if (!panel) return;
    lv_anim_delete(panel, NULL);
    lv_obj_set_style_opa(panel, LV_OPA_COVER, 0);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
}

static int qc_anchor_panel(lv_obj_t *panel, int from_top) {
    if (!panel) return dk_s(6);
    int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
    int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
    if (qc_is_mobile_mode()) {
        int pw = sw - dk_s(24);
        if (pw < 220) pw = sw - 12;
        if (pw < 180) pw = 180;
        lv_obj_set_width(panel, pw);
        lv_obj_update_layout(panel);
        int x = (sw - pw) / 2;
        int st_h = mobile_shell_status_h();
        int y = (st_h > 0) ? (st_h + dk_s(8)) : dk_s(44);
        if (x < 4) x = 4;
        if (y < 6) y = 6;
        lv_obj_set_align(panel, LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(panel, x, y);
        return y;
    }
    lv_obj_update_layout(panel);
    int pw = lv_obj_get_width(panel);
    int ph = lv_obj_get_height(panel);
    if (pw <= 0) pw = 320;
    if (ph <= 0) ph = 360;
    int x = sw - pw - 14;
    int y = from_top ? (tb_topbar_height() + dk_s(6)) : (sh - TB_BH - TB_Y_OFF - ph - dk_s(10));
    if (x < 6) x = 6;
    if (y < 6) y = 6;
    lv_obj_set_align(panel, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(panel, x, y);
    return y;
}

static void qc_style_panel_shell(lv_obj_t *p, int w, int h, int pad, int row_gap) {
    int light_ui = adl_light() || adl_contrast();
    int mob = qc_is_mobile_mode();
    lv_obj_remove_style_all(p);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(p, w, h);
    lv_obj_set_style_radius(p, mob ? ms_dp(28) : dk_s(28), 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(QC_PANEL_BG), 0);
    lv_obj_set_style_bg_opa(p, adl_contrast() ? 255 : (light_ui ? 236 : (mob ? 232 : 212)), 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(QC_BORDER), 0);
    lv_obj_set_style_border_opa(p, light_ui ? 160 : 41, 0);
    lv_obj_set_style_shadow_width(p, dk_s(28), 0);
    lv_obj_set_style_shadow_color(p, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(p, 112, 0);
    lv_obj_set_style_shadow_ofs_y(p, dk_s(8), 0);
    lv_obj_set_style_pad_all(p, pad, 0);
    lv_obj_set_style_pad_row(p, row_gap, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
}


static void qc_build_qs(void) {
    int mob = qc_is_mobile_mode();
    int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
    int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
    int W;
    if (mob) {
        W = sw - dk_s(24);
        if (W < 220) W = sw - 12;
        if (W < 180) W = 180;
    } else {
        W = dk_s(356);
        if (W < 300) W = 300;
        if (W > sw - 16) W = sw - 16;
    }

    if (!s_qs_backdrop) {
        s_qs_backdrop = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(s_qs_backdrop);
        lv_obj_remove_flag(s_qs_backdrop, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_qs_backdrop, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_qs_backdrop, sw, sh);
        lv_obj_set_pos(s_qs_backdrop, 0, 0);
        lv_obj_set_style_bg_color(s_qs_backdrop, lv_color_hex(0x000000u), 0);
        lv_obj_set_style_bg_opa(s_qs_backdrop, 148, 0);
        lv_obj_add_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(s_qs_backdrop, qc_backdrop_cb, LV_EVENT_CLICKED, 0);
    }

    s_qs = lv_obj_create(lv_screen_active());
    qc_style_panel_shell(s_qs, W, LV_SIZE_CONTENT,
                         mob ? ms_dp(16) : dk_s(16),
                         mob ? ms_dp(12) : dk_s(10));

    /* 1) Ust sira: 2 genis kapsul (Wi-Fi + Bluetooth) */
    lv_obj_t *big_row = lv_obj_create(s_qs);
    lv_obj_remove_style_all(big_row);
    lv_obj_remove_flag(big_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(big_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(big_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(big_row, mob ? ms_dp(10) : dk_s(10), 0);

    s_wifi_card = qc_big_capsule(big_row, SVG_DK_WIFI, "Wi-Fi",
                                 &s_wifi_ico_box, &s_wifi_ico, &s_wifi_title, &s_wifi_lbl,
                                 wifi_cb);
    lv_obj_add_event_cb(s_wifi_card, wifi_press_cb, LV_EVENT_PRESSED, 0);
    lv_obj_add_event_cb(s_wifi_card, wifi_press_cb, LV_EVENT_LONG_PRESSED, 0);
    {
        int csz = mob ? qc_clamp(ms_dp(28), 24, 92) : dk_s(24);
        if (!mob && csz < 22) csz = 22;
        s_wifi_chev_btn = lv_obj_create(s_wifi_card);
        lv_obj_remove_style_all(s_wifi_chev_btn);
        lv_obj_remove_flag(s_wifi_chev_btn, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_flag(s_wifi_chev_btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_wifi_chev_btn, csz, csz);
        lv_obj_set_style_radius(s_wifi_chev_btn, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_wifi_chev_btn, lv_color_hex(0xFFFFFFu), 0);
        lv_obj_set_style_bg_opa(s_wifi_chev_btn, 34, 0);
        lv_obj_set_style_bg_opa(s_wifi_chev_btn, 72, LV_STATE_PRESSED);
        lv_obj_add_event_cb(s_wifi_chev_btn, wifi_chev_cb, LV_EVENT_CLICKED, 0);
        s_wifi_chev_ico = make_icon(s_wifi_chev_btn, SVG_QC_CHEVRON, mob ? qc_clamp(ms_dp(14), 12, 48) : dk_s(12));
        if (s_wifi_chev_ico) {
            lv_obj_remove_flag(s_wifi_chev_ico, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_center(s_wifi_chev_ico);
        }
    }
    s_bt_card = qc_big_capsule(big_row, SVG_QC_BT, "Bluetooth",
                               &s_bt_ico_box, &s_bt_ico, &s_bt_title, &s_bt_lbl,
                               bt_cb);

    /* 2) Orta sira: 4 bagimsiz yuvarlatilmis hizli buton */
    lv_obj_t *tog_row = lv_obj_create(s_qs);
    lv_obj_remove_style_all(tog_row);
    lv_obj_remove_flag(tog_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(tog_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(tog_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tog_row, mob ? ms_dp(10) : dk_s(8), 0);

    s_air_tile   = qc_tile_btn(tog_row, SVG_QC_AIR,  "Uçak",  &s_air_ico,   &s_air_lbl,   air_cb);
    s_night_tile = qc_tile_btn(tog_row, SVG_QC_MOON, "Gece",  &s_night_ico, &s_night_lbl, night_cb);
    s_mute_tile  = qc_tile_btn(tog_row, SVG_QC_VOL,  "Ses",   &s_mute_ico,  &s_mute_lbl,  mute_cb);
    {
        lv_obj_t *shot_ico = 0, *shot_lbl = 0;
        lv_obj_t *shot_tile = qc_tile_btn(tog_row, SVG_QC_CAM, "Ekran", &shot_ico, &shot_lbl, shot_cb);
        qc_style_tile_state(shot_tile, shot_ico, shot_lbl, 0);
    }

    /* 3) Kalin ergonomik parlaklik & ses kaydirici grubu */
    lv_obj_t *sl_group = qc_make_card(s_qs, LV_SIZE_CONTENT, mob ? ms_dp(24) : dk_s(22), 0);
    lv_obj_set_flex_flow(sl_group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(sl_group, mob ? ms_dp(14) : dk_s(12), 0);
    lv_obj_set_style_pad_row(sl_group, mob ? ms_dp(12) : dk_s(10), 0);

    s_par_sl = qc_slider_row(sl_group, SVG_QC_SUN, 30, 100, &s_par_lbl, parlak_cb, parlak_end_cb);
    s_ses_sl = qc_slider_row(sl_group, SVG_QC_VOL, 0,  100, &s_ses_lbl, ses_cb,    ses_end_cb);

    /* 4) Kompakt medya seridi + dalga formu */
    {
        int light_ui = adl_light() || adl_contrast();
        lv_obj_t *mc = lv_obj_create(s_qs);
        lv_obj_remove_style_all(mc);
        lv_obj_remove_flag(mc, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(mc, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_radius(mc, mob ? ms_dp(24) : dk_s(22), 0);
        lv_obj_set_style_bg_color(mc, lv_color_hex(0x3B82F6u), 0);
        lv_obj_set_style_bg_grad_color(mc, lv_color_hex(0x8B5CF6u), 0);
        lv_obj_set_style_bg_grad_dir(mc, LV_GRAD_DIR_HOR, 0);
        lv_obj_set_style_bg_opa(mc, light_ui ? 42 : 58, 0);
        lv_obj_set_style_border_width(mc, 1, 0);
        lv_obj_set_style_border_color(mc, lv_color_hex(light_ui ? ADL_BORDER : 0xFFFFFFu), 0);
        lv_obj_set_style_border_opa(mc, light_ui ? 140 : 36, 0);
        lv_obj_set_style_pad_hor(mc, mob ? ms_dp(16) : dk_s(14), 0);
        lv_obj_set_style_pad_ver(mc, mob ? ms_dp(14) : dk_s(11), 0);
        lv_obj_set_flex_flow(mc, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(mc, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *mtxt = lv_obj_create(mc);
        lv_obj_remove_style_all(mtxt);
        lv_obj_remove_flag(mtxt, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(mtxt, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(mtxt, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(mtxt, mob ? ms_dp(3) : 2, 0);

        lv_obj_t *mt = lv_label_create(mtxt);
        lv_label_set_text(mt, "Arctian Ambient");
        lv_obj_set_style_text_color(mt, lv_color_hex(QC_TEXT), 0);
        lv_obj_set_style_text_font(mt, qc_title_font(), 0);

        lv_obj_t *ms = lv_label_create(mtxt);
        lv_label_set_text(ms, "Sistem Ses Motoru");
        lv_obj_set_style_text_color(ms, lv_color_hex(QC_MUTED), 0);
        lv_obj_set_style_text_font(ms, qc_sub_font(), 0);

        lv_obj_t *wave = lv_obj_create(mc);
        lv_obj_remove_style_all(wave);
        lv_obj_remove_flag(wave, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(wave, LV_SIZE_CONTENT, mob ? ms_dp(24) : dk_s(20));
        lv_obj_set_flex_flow(wave, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(wave, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(wave, mob ? ms_dp(4) : dk_s(3), 0);

        static const int wh[4] = { 9, 18, 12, 16 };
        static const lv_opa_t wo[4] = { 170, 245, 200, 230 };
        int bw = mob ? qc_clamp(ms_dp(4), 3, 12) : (dk_s(3) < 3 ? 3 : dk_s(3));
        for (int i = 0; i < 4; i++) {
            lv_obj_t *bar = lv_obj_create(wave);
            lv_obj_remove_style_all(bar);
            lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(bar, bw, mob ? ms_dp(wh[i] + 4) : dk_s(wh[i]));
            lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(bar, lv_color_hex(light_ui ? ADL_ACCENT : 0xFFFFFFu), 0);
            lv_obj_set_style_bg_opa(bar, wo[i], 0);
        }
    }

    qc_anchor_panel(s_qs, 0);
    lv_obj_add_flag(s_qs, LV_OBJ_FLAG_HIDDEN);
    qc_qs_refresh();
}


/* ------------------------------------------------------------------ */
/* Bildirim merkezi                                                    */
/* ------------------------------------------------------------------ */
void qc_nc_fill(void) {
    if (!s_nc_list) return;
    lv_obj_clean(s_nc_list);
    if (s_nc_badge) {
        if (s_n > 0) {
            char nb[8]; itoa_buf(s_n, nb, sizeof(nb));
            lv_label_set_text(s_nc_badge, nb);
            lv_obj_clear_flag(lv_obj_get_parent(s_nc_badge), LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(lv_obj_get_parent(s_nc_badge), LV_OBJ_FLAG_HIDDEN);
        }
    }
    int mob = qc_is_mobile_mode();
    if (s_n == 0) {
        lv_obj_t *empty = lv_obj_create(s_nc_list);
        lv_obj_remove_style_all(empty);
        lv_obj_remove_flag(empty, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(empty, LV_PCT(100), mob ? ms_dp(200) : 180);
        lv_obj_t *bi = make_icon(empty, SVG_DK_BELL, mob ? qc_clamp(ms_dp(28), 24, 64) : 26);
        if (bi) lv_obj_align(bi, LV_ALIGN_CENTER, 0, mob ? -ms_dp(16) : -14);
        lv_obj_t *e = lv_label_create(empty);
        lv_label_set_text(e, "Yeni bildirim yok");
        lv_obj_set_style_text_color(e, lv_color_hex(QC_MUTED), 0);
        if (mob) lv_obj_set_style_text_font(e, qc_sub_font(), 0);
        lv_obj_align(e, LV_ALIGN_CENTER, 0, mob ? ms_dp(18) : 18);
        return;
    }
    int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
    int tw = mob ? (sw - dk_s(24) - ms_dp(64)) : 256;
    if (tw < 120) tw = 120;
    int ch = mob ? qc_clamp(ms_dp(62), 54, 140) : 56;
    for (int i = 0; i < s_n; i++) {
        lv_obj_t *c = qc_make_card(s_nc_list, ch, mob ? ms_dp(18) : dk_s(18), 0);

        lv_obj_t *bar = lv_obj_create(c);
        lv_obj_remove_style_all(bar);
        lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(bar, mob ? ms_dp(3) : 3, mob ? ms_dp(34) : 32);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(ADL_ACCENT), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_align(bar, LV_ALIGN_LEFT_MID, mob ? ms_dp(10) : 10, 0);

        lv_obj_t *t = lv_label_create(c);
        lv_label_set_text(t, s_nt[i]);
        lv_obj_set_style_text_color(t, lv_color_hex(QC_TEXT), 0);
        if (mob) lv_obj_set_style_text_font(t, qc_title_font(), 0);
        lv_obj_set_pos(t, mob ? ms_dp(22) : 22, mob ? ms_dp(8) : 8);
        lv_obj_set_width(t, tw);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);

        lv_obj_t *m = lv_label_create(c);
        lv_label_set_text(m, s_nm[i]);
        lv_obj_set_style_text_color(m, lv_color_hex(QC_MUTED), 0);
        lv_obj_set_style_text_font(m, qc_sub_font(), 0);
        lv_obj_set_pos(m, mob ? ms_dp(22) : 22, mob ? ms_dp(32) : 31);
        lv_obj_set_width(m, tw);
        lv_label_set_long_mode(m, LV_LABEL_LONG_DOT);
    }
}


static void qc_nc_clear_cb(lv_event_t *e) {
    (void)e;
    s_n = 0;
    qc_nc_fill();
}


static void qc_build_nc(void) {
    int mob = qc_is_mobile_mode();
    int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
    int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
    int W, H;
    if (mob) {
        W = sw - dk_s(24);
        if (W < 220) W = sw - 12;
        if (W < 180) W = 180;
        int st_h = mobile_shell_status_h();
        int top_y = (st_h > 0) ? (st_h + dk_s(8)) : dk_s(44);
        int max_h = sh - top_y - ms_dp(28);
        if (max_h < 240) max_h = 240;
        H = qc_clamp(ms_dp(380), 240, max_h);
    } else {
        W = 320;
        H = 340;
    }

    s_nc = lv_obj_create(lv_screen_active());
    qc_style_panel_shell(s_nc, W, H,
                         mob ? ms_dp(16) : 14,
                         mob ? ms_dp(12) : 8);
    qc_anchor_panel(s_nc, mob ? 1 : 0);
    lv_obj_add_flag(s_nc, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *hdr = lv_obj_create(s_nc);
    lv_obj_remove_style_all(hdr);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(hdr, LV_PCT(100), mob ? qc_clamp(ms_dp(28), 24, 64) : 24);
    lv_obj_t *hd = lv_label_create(hdr);
    lv_label_set_text(hd, "Bildirimler");
    lv_obj_set_style_text_color(hd, lv_color_hex(QC_TEXT), 0);
    if (mob) lv_obj_set_style_text_font(hd, qc_title_font(), 0);
    lv_obj_align(hd, LV_ALIGN_LEFT_MID, 2, 0);

    lv_obj_t *bpill = lv_obj_create(hdr);
    lv_obj_remove_style_all(bpill);
    lv_obj_remove_flag(bpill, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(bpill, mob ? ms_dp(26) : 24, mob ? ms_dp(20) : 18);
    lv_obj_set_style_radius(bpill, mob ? ms_dp(10) : 9, 0);
    lv_obj_set_style_bg_color(bpill, lv_color_hex(ADL_ACCENT), 0);
    lv_obj_set_style_bg_opa(bpill, LV_OPA_COVER, 0);
    lv_obj_align(bpill, LV_ALIGN_RIGHT_MID, -2, 0);
    s_nc_badge = lv_label_create(bpill);
    lv_label_set_text(s_nc_badge, "0");
    lv_obj_set_style_text_color(s_nc_badge, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(s_nc_badge, qc_sub_font(), 0);
    lv_obj_center(s_nc_badge);

    s_nc_list = lv_obj_create(s_nc);
    lv_obj_remove_style_all(s_nc_list);
    if (mob) {
        lv_obj_set_width(s_nc_list, LV_PCT(100));
        lv_obj_set_flex_grow(s_nc_list, 1);
    } else {
        lv_obj_set_size(s_nc_list, LV_PCT(100), 236);
    }
    lv_obj_remove_flag(s_nc_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_row(s_nc_list, mob ? ms_dp(8) : 6, 0);
    lv_obj_set_flex_flow(s_nc_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_nc_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_nc_list, LV_SCROLLBAR_MODE_AUTO);

    lv_obj_t *clr = qc_make_card(s_nc, mob ? qc_clamp(ms_dp(40), 34, 96) : 36, LV_RADIUS_CIRCLE, 1);
    lv_obj_t *cl = lv_label_create(clr);
    lv_label_set_text(cl, "Tümünü temizle");
    lv_obj_set_style_text_color(cl, lv_color_hex(QC_TEXT), 0);
    if (mob) lv_obj_set_style_text_font(cl, qc_sub_font(), 0);
    lv_obj_center(cl);
    lv_obj_add_event_cb(clr, qc_nc_clear_cb, LV_EVENT_CLICKED, 0);

    qc_nc_fill();
}


/* ------------------------------------------------------------------ */
/* Ac/kapa                                                             */
/* ------------------------------------------------------------------ */
static void qc_blur_free(void) {
    if (s_qs_blur_img && lv_obj_is_valid(s_qs_blur_img)) {
        lv_anim_delete(s_qs_blur_img, NULL);
        lv_obj_delete(s_qs_blur_img);
    }
    s_qs_blur_img = 0;
    lv_image_cache_drop(&s_qs_blur_dsc);
    if (s_qs_blur_buf && g_asi && g_asi->mem && g_asi->mem->free) {
        g_asi->mem->free(s_qs_blur_buf);
    }
    s_qs_blur_buf = 0;
    s_qs_blur_dsc.data = 0;
    s_qs_blur_dsc.data_size = 0;
}

static int qc_blur_build(int sw, int sh) {
    qc_blur_free();
    if (!s_qs_backdrop || !lv_obj_is_valid(s_qs_backdrop)) return 0;
    if (!g_asi || !g_asi->gfx || !g_asi->gfx->framebuffer ||
        !g_asi->mem || !g_asi->mem->alloc || !g_asi->mem->free) return 0;

    lv_display_t *disp = lv_display_get_default();
    if (!disp || lv_display_get_color_format(disp) != LV_COLOR_FORMAT_XRGB8888) return 0;

    uint32_t *fb = g_asi->gfx->framebuffer();
    int fbw = g_asi->gfx->width ? g_asi->gfx->width() : sw;
    int fbh = g_asi->gfx->height ? g_asi->gfx->height() : sh;
    if (!fb || sw < 32 || sh < 32 || fbw != sw || fbh != sh) return 0;

    int bw = sw / 4;
    int bh = sh / 4;
    if (bw < 64) bw = 64;
    if (bw > 240) bw = 240;
    if (bh < 64) bh = 64;
    if (bh > 360) bh = 360;

    uint32_t *buf = (uint32_t *)g_asi->mem->alloc((size_t)bw * (size_t)bh * 4u);
    if (!buf) return 0;

    /* 1) Framebuffer'i 4x kucult (kutu ortalamasi ile on-suzme) */
    for (int y = 0; y < bh; y++) {
        int sy0 = (y * sh) / bh;
        int sy1 = ((y + 1) * sh) / bh;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < bw; x++) {
            int sx0 = (x * sw) / bw;
            int sx1 = ((x + 1) * sw) / bw;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            uint32_t sr = 0, sg = 0, sb = 0, cnt = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                const uint32_t *row = fb + (size_t)sy * (size_t)sw;
                for (int sx = sx0; sx < sx1; sx++) {
                    uint32_t px = row[sx];
                    sr += (px >> 16) & 0xFFu;
                    sg += (px >> 8) & 0xFFu;
                    sb += px & 0xFFu;
                    cnt++;
                }
            }
            if (!cnt) cnt = 1;
            buf[(size_t)y * (size_t)bw + (size_t)x] =
                ((sr / cnt) << 16) | ((sg / cnt) << 8) | (sb / cnt);
        }
    }

    /* 2) 2 gecisli ayrilabilir kutu bulaniklastirma + buzlu cam renk tonu */
    const int R = 5;
    const uint32_t win = (uint32_t)(2 * R + 1);
    uint32_t line[360];
    int light_ui = adl_light() || adl_contrast();

    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < bh; y++) {
            uint32_t *row = buf + (size_t)y * (size_t)bw;
            uint32_t sr = 0, sg = 0, sb = 0;
            for (int k = -R; k <= R; k++) {
                int kx = (k < 0) ? 0 : ((k >= bw) ? (bw - 1) : k);
                uint32_t p = row[kx];
                sr += (p >> 16) & 0xFFu;
                sg += (p >> 8) & 0xFFu;
                sb += p & 0xFFu;
            }
            for (int x = 0; x < bw; x++) {
                line[x] = ((sr / win) << 16) | ((sg / win) << 8) | (sb / win);
                int ax = x + R + 1; if (ax >= bw) ax = bw - 1;
                int sx = x - R;     if (sx < 0) sx = 0;
                uint32_t pa = row[ax], ps = row[sx];
                sr += ((pa >> 16) & 0xFFu) - ((ps >> 16) & 0xFFu);
                sg += ((pa >> 8) & 0xFFu) - ((ps >> 8) & 0xFFu);
                sb += (pa & 0xFFu) - (ps & 0xFFu);
            }
            for (int x = 0; x < bw; x++) row[x] = line[x];
        }

        int final_pass = (pass == 1);
        for (int x = 0; x < bw; x++) {
            uint32_t sr = 0, sg = 0, sb = 0;
            for (int k = -R; k <= R; k++) {
                int ky = (k < 0) ? 0 : ((k >= bh) ? (bh - 1) : k);
                uint32_t p = buf[(size_t)ky * (size_t)bw + (size_t)x];
                sr += (p >> 16) & 0xFFu;
                sg += (p >> 8) & 0xFFu;
                sb += p & 0xFFu;
            }
            for (int y = 0; y < bh; y++) {
                uint32_t r = sr / win;
                uint32_t g = sg / win;
                uint32_t b = sb / win;
                if (final_pass) {
                    if (light_ui) {
                        r = (r * 168u + 245u * 88u) >> 8;
                        g = (g * 168u + 248u * 88u) >> 8;
                        b = (b * 168u + 252u * 88u) >> 8;
                    } else {
                        r = ((r * 136u) >> 8) + 6u;
                        g = ((g * 138u) >> 8) + 9u;
                        b = ((b * 148u) >> 8) + 16u;
                    }
                    if (r > 255u) r = 255u;
                    if (g > 255u) g = 255u;
                    if (b > 255u) b = 255u;
                }
                line[y] = (r << 16) | (g << 8) | b;
                int ay = y + R + 1; if (ay >= bh) ay = bh - 1;
                int sy = y - R;     if (sy < 0) sy = 0;
                uint32_t pa = buf[(size_t)ay * (size_t)bw + (size_t)x];
                uint32_t ps = buf[(size_t)sy * (size_t)bw + (size_t)x];
                sr += ((pa >> 16) & 0xFFu) - ((ps >> 16) & 0xFFu);
                sg += ((pa >> 8) & 0xFFu) - ((ps >> 8) & 0xFFu);
                sb += (pa & 0xFFu) - (ps & 0xFFu);
            }
            for (int y = 0; y < bh; y++) buf[(size_t)y * (size_t)bw + (size_t)x] = line[y];
        }
    }

    s_qs_blur_buf = buf;
    lv_memzero(&s_qs_blur_dsc, sizeof(s_qs_blur_dsc));
    s_qs_blur_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_qs_blur_dsc.header.cf = LV_COLOR_FORMAT_XRGB8888;
    s_qs_blur_dsc.header.w = (uint32_t)bw;
    s_qs_blur_dsc.header.h = (uint32_t)bh;
    s_qs_blur_dsc.header.stride = (uint32_t)(bw * 4);
    s_qs_blur_dsc.data = (const uint8_t *)s_qs_blur_buf;
    s_qs_blur_dsc.data_size = (uint32_t)bw * (uint32_t)bh * 4u;
    lv_image_cache_drop(&s_qs_blur_dsc);

    s_qs_blur_img = lv_image_create(s_qs_backdrop);
    lv_obj_remove_style_all(s_qs_blur_img);
    lv_obj_remove_flag(s_qs_blur_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_qs_blur_img, sw, sh);
    lv_obj_set_pos(s_qs_blur_img, 0, 0);
    lv_image_set_src(s_qs_blur_img, &s_qs_blur_dsc);
    lv_image_set_inner_align(s_qs_blur_img, LV_IMAGE_ALIGN_STRETCH);
    lv_image_set_antialias(s_qs_blur_img, true);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Wi-Fi baglanti sayfasi (s_wifi_sheet — Quick Panel buzlu cam)       */
/* ------------------------------------------------------------------ */
static void qc_wifi_trigger_scan(void);
static void qc_wifi_start_connect(const char *ssid, const char *pass);

static void qc_ws_copy_str(char *dst, int cap, const char *src) {
    int i = 0;
    if (!dst || cap <= 0) return;
    if (src) {
        while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}

static int qc_ws_streq(const char *a, const char *b) {
    if (!a || !b) return 0;
    int i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static void qc_ws_op_timer_clear(void) {
    if (s_ws_op_timer) {
        lv_timer_delete(s_ws_op_timer);
        s_ws_op_timer = 0;
    }
}

static void qc_wifi_sheet_hide_pw(void) {
    s_ws_pw_open = 0;
    s_ws_pass[0] = 0;
    if (s_ws_pw_ta && lv_obj_is_valid(s_ws_pw_ta)) {
        lv_textarea_set_text(s_ws_pw_ta, "");
    }
    if (s_ws_pw_box && lv_obj_is_valid(s_ws_pw_box)) {
        lv_obj_add_flag(s_ws_pw_box, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_ws_kb && lv_obj_is_valid(s_ws_kb)) {
        lv_obj_add_flag(s_ws_kb, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_ws_list && lv_obj_is_valid(s_ws_list)) {
        lv_obj_clear_flag(s_ws_list, LV_OBJ_FLAG_HIDDEN);
    }
}

static void qc_wifi_sheet_show_pw(const char *ssid) {
    qc_ws_copy_str(s_ws_sel_ssid, sizeof(s_ws_sel_ssid), ssid);
    s_ws_pw_open = 1;
    s_ws_pass[0] = 0;
    s_ws_err[0] = 0;
    if (s_ws_pw_title && lv_obj_is_valid(s_ws_pw_title)) {
        lv_label_set_text_fmt(s_ws_pw_title, "%s ağına bağlan", s_ws_sel_ssid);
    }
    if (s_ws_pw_ta && lv_obj_is_valid(s_ws_pw_ta)) {
        lv_textarea_set_text(s_ws_pw_ta, "");
    }
    if (s_ws_pw_box && lv_obj_is_valid(s_ws_pw_box)) {
        lv_obj_clear_flag(s_ws_pw_box, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_ws_kb && lv_obj_is_valid(s_ws_kb)) {
        if (s_ws_pw_ta) lv_keyboard_set_textarea(s_ws_kb, s_ws_pw_ta);
        lv_keyboard_set_mode(s_ws_kb, LV_KEYBOARD_MODE_TEXT_LOWER);
        lv_obj_clear_flag(s_ws_kb, LV_OBJ_FLAG_HIDDEN);
    }
    int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
    if (s_ws_list && lv_obj_is_valid(s_ws_list) && sh < 560) {
        lv_obj_add_flag(s_ws_list, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_ws_pw_ta && lv_obj_is_valid(s_ws_pw_ta)) {
        lv_obj_add_state(s_ws_pw_ta, LV_STATE_FOCUSED);
    }
}

static void qc_ws_fill_list(void);

static void qc_wifi_sheet_refresh_ui(void) {
    if (!s_wifi_sheet || !lv_obj_is_valid(s_wifi_sheet)) return;
    asi_net_t *n = g_asi ? g_asi->net : 0;
    int air = kv_get_int("airplane", 0);
    int wifi_on = kv_get_int("wifi_on", 1);
    int ws = (n && n->wifi_state) ? n->wifi_state() : ASI_WIFI_OFF;
    const char *ssid = (n && n->wifi_ssid) ? n->wifi_ssid() : "";
    uint8_t ip[4] = {0, 0, 0, 0};
    if (n && n->ip) n->ip(ip);

    if (s_ws_refresh_lbl && lv_obj_is_valid(s_ws_refresh_lbl)) {
        lv_label_set_text(s_ws_refresh_lbl, s_ws_scanning ? "Taranıyor..." : "Yenile");
    }

    if (s_ws_status_lbl && lv_obj_is_valid(s_ws_status_lbl)) {
        if (s_ws_connecting) {
            lv_label_set_text_fmt(s_ws_status_lbl, "Bağlanıyor: %s...", s_ws_conn_ssid);
            lv_obj_set_style_text_color(s_ws_status_lbl, lv_color_hex(ADL_ACCENT), 0);
        } else if (s_ws_err[0]) {
            lv_label_set_text(s_ws_status_lbl, s_ws_err);
            lv_obj_set_style_text_color(s_ws_status_lbl, lv_color_hex(ADL_DANGER), 0);
        } else if (air) {
            lv_label_set_text(s_ws_status_lbl, "Uçak modu açık");
            lv_obj_set_style_text_color(s_ws_status_lbl, lv_color_hex(ADL_WARN), 0);
        } else if (!wifi_on) {
            lv_label_set_text(s_ws_status_lbl, "Wi-Fi kapalı");
            lv_obj_set_style_text_color(s_ws_status_lbl, lv_color_hex(QC_MUTED), 0);
        } else if (ws == ASI_WIFI_CONNECTED && ssid && ssid[0]) {
            if (ip[0] || ip[1] || ip[2] || ip[3]) {
                lv_label_set_text_fmt(s_ws_status_lbl, "Bağlı: %s  (%d.%d.%d.%d)",
                                      ssid, ip[0], ip[1], ip[2], ip[3]);
            } else {
                lv_label_set_text_fmt(s_ws_status_lbl, "Bağlı: %s", ssid);
            }
            lv_obj_set_style_text_color(s_ws_status_lbl, lv_color_hex(ADL_OK), 0);
        } else if (ws == ASI_WIFI_CONNECTING) {
            lv_label_set_text(s_ws_status_lbl, "Bağlanıyor...");
            lv_obj_set_style_text_color(s_ws_status_lbl, lv_color_hex(ADL_ACCENT), 0);
        } else {
            lv_label_set_text(s_ws_status_lbl, "Bağlı değil");
            lv_obj_set_style_text_color(s_ws_status_lbl, lv_color_hex(QC_MUTED), 0);
        }
    }

    if (s_ws_disc_btn && lv_obj_is_valid(s_ws_disc_btn)) {
        if (!s_ws_connecting && ws == ASI_WIFI_CONNECTED && ssid && ssid[0]) {
            lv_obj_clear_flag(s_ws_disc_btn, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_ws_disc_btn, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (s_ws_pw_btn && lv_obj_is_valid(s_ws_pw_btn)) {
        if (s_ws_connecting) lv_obj_add_state(s_ws_pw_btn, LV_STATE_DISABLED);
        else lv_obj_remove_state(s_ws_pw_btn, LV_STATE_DISABLED);
    }

    qc_ws_fill_list();
}

static void qc_ws_row_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= s_ws_net_n) return;
    if (s_ws_connecting || s_ws_scanning) return;
    if (kv_get_int("airplane", 0)) {
        qc_osd("Uçak modu açık", 0);
        return;
    }
    if (!kv_get_int("wifi_on", 1)) {
        kv_set("wifi_on", "1");
        qc_qs_refresh();
    }
    if (!s_ws_nets[idx].secure) {
        qc_wifi_sheet_hide_pw();
        qc_wifi_start_connect(s_ws_nets[idx].ssid, "");
    } else {
        qc_wifi_sheet_show_pw(s_ws_nets[idx].ssid);
    }
}

static void qc_ws_fill_list(void) {
    if (!s_ws_list || !lv_obj_is_valid(s_ws_list)) return;
    lv_obj_clean(s_ws_list);

    int mob = qc_is_mobile_mode();
    int light_ui = adl_light() || adl_contrast();
    asi_net_t *n = g_asi ? g_asi->net : 0;
    int air = kv_get_int("airplane", 0);
    int wifi_on = kv_get_int("wifi_on", 1);
    const char *cur_ssid = (n && n->wifi_ssid && n->wifi_state && n->wifi_state() == ASI_WIFI_CONNECTED)
                           ? n->wifi_ssid() : "";

    if (!n) {
        lv_obj_t *m = lv_label_create(s_ws_list);
        lv_label_set_text(m, "Ağ servisi kullanılamıyor");
        lv_obj_set_style_text_color(m, lv_color_hex(QC_MUTED), 0);
        lv_obj_set_style_text_font(m, qc_sub_font(), 0);
        return;
    }
    if (air || !wifi_on) {
        lv_obj_t *m = lv_label_create(s_ws_list);
        lv_label_set_text(m, air ? "Ağları görmek için uçak modunu kapatın"
                                 : "Ağları taramak için Yenile'ye dokunun");
        lv_obj_set_style_text_color(m, lv_color_hex(QC_MUTED), 0);
        lv_obj_set_style_text_font(m, qc_sub_font(), 0);
        lv_obj_set_width(m, LV_PCT(100));
        return;
    }
    if (s_ws_net_n <= 0) {
        int hw = (n->wifi_hw) ? n->wifi_hw() : 0;
        const char *msg = s_ws_scanning ? "Yakındaki Wi-Fi ağları taranıyor..."
                          : (!hw ? "Wi-Fi donanımı bulunamadı"
                                 : "Ağ bulunamadı — Yenile'ye dokunun");
        lv_obj_t *m = lv_label_create(s_ws_list);
        lv_label_set_text(m, msg);
        lv_obj_set_style_text_color(m, lv_color_hex(QC_MUTED), 0);
        lv_obj_set_style_text_font(m, qc_sub_font(), 0);
        lv_obj_set_width(m, LV_PCT(100));
        return;
    }

    int row_h = mob ? qc_clamp(ms_dp(52), 44, 150) : dk_s(46);
    if (!mob && row_h < 42) row_h = 42;
    int rad = mob ? ms_dp(18) : dk_s(16);

    for (int i = 0; i < s_ws_net_n; i++) {
        int is_cur = (cur_ssid[0] && qc_ws_streq(cur_ssid, s_ws_nets[i].ssid));
        lv_obj_t *row = qc_make_card(s_ws_list, row_h, rad, 1);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(row, mob ? ms_dp(14) : dk_s(12), 0);
        lv_obj_set_style_pad_column(row, mob ? ms_dp(8) : dk_s(8), 0);
        if (is_cur) {
            lv_obj_set_style_border_color(row, lv_color_hex(ADL_ACCENT), 0);
            lv_obj_set_style_border_opa(row, 190, 0);
            if (!light_ui) lv_obj_set_style_bg_opa(row, 38, 0);
        }
        lv_obj_add_event_cb(row, qc_ws_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *tcol = lv_obj_create(row);
        lv_obj_remove_style_all(tcol);
        lv_obj_remove_flag(tcol, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(tcol, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(tcol, 1);
        lv_obj_set_flex_flow(tcol, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(tcol, mob ? ms_dp(1) : 1, 0);

        lv_obj_t *nl = lv_label_create(tcol);
        lv_label_set_text(nl, s_ws_nets[i].ssid);
        lv_obj_set_style_text_color(nl, lv_color_hex(is_cur ? ADL_ACCENT : QC_TEXT), 0);
        lv_obj_set_style_text_font(nl, qc_title_font(), 0);
        lv_obj_set_width(nl, LV_PCT(100));
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);

        lv_obj_t *sl = lv_label_create(tcol);
        if (is_cur) {
            lv_label_set_text(sl, "Bağlı");
            lv_obj_set_style_text_color(sl, lv_color_hex(ADL_OK), 0);
        } else {
            lv_label_set_text(sl, s_ws_nets[i].secure ? "WPA/WPA2 Şifreli" : "Açık ağ");
            lv_obj_set_style_text_color(sl, lv_color_hex(QC_MUTED), 0);
        }
        lv_obj_set_style_text_font(sl, qc_sub_font(), 0);

        lv_obj_t *meta = lv_obj_create(row);
        lv_obj_remove_style_all(meta);
        lv_obj_remove_flag(meta, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(meta, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(meta, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(meta, mob ? ms_dp(8) : dk_s(6), 0);

        if (s_ws_nets[i].secure) {
            lv_obj_t *lk = make_icon(meta, SVG_QC_LOCK, mob ? qc_clamp(ms_dp(15), 13, 44) : dk_s(14));
            if (lk) {
                lv_obj_remove_flag(lk, LV_OBJ_FLAG_CLICKABLE);
                qc_icon_tint(lk, 0);
            }
        }

        int bars = (s_ws_nets[i].rssi > -55) ? 4 :
                   (s_ws_nets[i].rssi > -67) ? 3 :
                   (s_ws_nets[i].rssi > -78) ? 2 : 1;
        lv_obj_t *sbox = lv_obj_create(meta);
        lv_obj_remove_style_all(sbox);
        lv_obj_remove_flag(sbox, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(sbox, LV_SIZE_CONTENT, mob ? ms_dp(16) : dk_s(14));
        lv_obj_set_flex_flow(sbox, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sbox, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_set_style_pad_column(sbox, mob ? ms_dp(2) : 2, 0);

        int bw = mob ? qc_clamp(ms_dp(3), 2, 9) : 3;
        for (int b = 0; b < 4; b++) {
            int bh = mob ? ms_dp(4 + b * 3) : dk_s(4 + b * 3);
            if (bh < 3) bh = 3;
            lv_obj_t *bar = lv_obj_create(sbox);
            lv_obj_remove_style_all(bar);
            lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(bar, bw, bh);
            lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, 0);
            if (b < bars) {
                lv_obj_set_style_bg_color(bar, lv_color_hex(is_cur ? ADL_OK : ADL_ACCENT), 0);
                lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
            } else {
                lv_obj_set_style_bg_color(bar, lv_color_hex(QC_MUTED), 0);
                lv_obj_set_style_bg_opa(bar, 72, 0);
            }
        }
    }
}

static void qc_wifi_scan_work(void *u) {
    (void)u;
    asi_net_t *n = g_asi ? g_asi->net : 0;
    if (n && n->wifi_scan) {
        s_ws_scan_rc = n->wifi_scan(s_ws_nets, 16);
        if (s_ws_scan_rc < 0) s_ws_scan_rc = 0;
    } else {
        s_ws_scan_rc = 0;
    }
}

static void qc_wifi_scan_done(int status, void *u) {
    (void)status;
    uint32_t gen = (uint32_t)(uintptr_t)u;
    s_ws_scanning = 0;
    if (gen != s_ws_gen) return;
    s_ws_net_n = s_ws_scan_rc;
    qc_wifi_sheet_refresh_ui();
}

static void qc_wifi_scan_timer_cb(lv_timer_t *t) {
    uint32_t gen = (uint32_t)(uintptr_t)lv_timer_get_user_data(t);
    qc_ws_op_timer_clear();
    if (gen != s_ws_gen) { s_ws_scanning = 0; return; }
    qc_wifi_scan_work(0);
    qc_wifi_scan_done(0, (void *)(uintptr_t)gen);
}

static void qc_wifi_trigger_scan(void) {
    if (s_ws_scanning || s_ws_connecting) return;
    if (kv_get_int("airplane", 0)) {
        qc_osd("Uçak modu açık", 0);
        qc_wifi_sheet_refresh_ui();
        return;
    }
    if (!kv_get_int("wifi_on", 1)) {
        kv_set("wifi_on", "1");
        qc_qs_refresh();
    }
    s_ws_scanning = 1;
    s_ws_err[0] = 0;
    qc_wifi_sheet_refresh_ui();

    uint32_t gen = s_ws_gen;
    if (g_asi && g_asi->net && g_asi->net->submit &&
        !(g_asi->net->busy && g_asi->net->busy()) &&
        g_asi->net->submit(qc_wifi_scan_work, qc_wifi_scan_done, (void *)(uintptr_t)gen) == 0) {
        return;
    }
    qc_ws_op_timer_clear();
    s_ws_op_timer = lv_timer_create(qc_wifi_scan_timer_cb, 30, (void *)(uintptr_t)gen);
}

static void qc_wifi_conn_work(void *u) {
    (void)u;
    asi_net_t *n = g_asi ? g_asi->net : 0;
    if (n && n->wifi_connect) {
        s_ws_conn_rc = n->wifi_connect(s_ws_conn_ssid, s_ws_conn_pass);
    } else {
        s_ws_conn_rc = -1;
    }
}

static void qc_wifi_conn_done(int status, void *u) {
    (void)status;
    uint32_t gen = (uint32_t)(uintptr_t)u;
    s_ws_connecting = 0;
    qc_qs_refresh();
    if (gen != s_ws_gen) return;

    asi_net_t *n = g_asi ? g_asi->net : 0;
    int ws = (n && n->wifi_state) ? n->wifi_state() : ASI_WIFI_OFF;
    if (s_ws_conn_rc == 0 && ws == ASI_WIFI_CONNECTED) {
        s_ws_err[0] = 0;
        qc_wifi_sheet_hide_pw();
        qc_osd("Wi-Fi bağlandı", 100);
    } else {
        qc_ws_copy_str(s_ws_err, sizeof(s_ws_err),
                       "Bağlanılamadı — şifreyi veya ağı kontrol edin");
        qc_osd("Wi-Fi bağlantısı başarısız", 0);
    }
    qc_wifi_sheet_refresh_ui();
}

static void qc_wifi_conn_timer_cb(lv_timer_t *t) {
    uint32_t gen = (uint32_t)(uintptr_t)lv_timer_get_user_data(t);
    qc_ws_op_timer_clear();
    if (gen != s_ws_gen) { s_ws_connecting = 0; return; }
    qc_wifi_conn_work(0);
    qc_wifi_conn_done(0, (void *)(uintptr_t)gen);
}

static void qc_wifi_start_connect(const char *ssid, const char *pass) {
    if (s_ws_connecting || s_ws_scanning) return;
    if (!ssid || !ssid[0]) return;

    qc_ws_copy_str(s_ws_conn_ssid, sizeof(s_ws_conn_ssid), ssid);
    qc_ws_copy_str(s_ws_conn_pass, sizeof(s_ws_conn_pass), pass ? pass : "");
    s_ws_connecting = 1;
    s_ws_conn_rc = -1;
    s_ws_err[0] = 0;
    qc_wifi_sheet_refresh_ui();
    qc_qs_refresh();

    uint32_t gen = s_ws_gen;
    if (g_asi && g_asi->net && g_asi->net->submit &&
        !(g_asi->net->busy && g_asi->net->busy()) &&
        g_asi->net->submit(qc_wifi_conn_work, qc_wifi_conn_done, (void *)(uintptr_t)gen) == 0) {
        return;
    }
    qc_ws_op_timer_clear();
    s_ws_op_timer = lv_timer_create(qc_wifi_conn_timer_cb, 30, (void *)(uintptr_t)gen);
}

static void qc_ws_refresh_cb(lv_event_t *e) {
    (void)e;
    qc_wifi_trigger_scan();
}

static void qc_ws_close_cb(lv_event_t *e) {
    (void)e;
    qc_close_panels();
}

static void qc_ws_disc_cb(lv_event_t *e) {
    (void)e;
    if (s_ws_connecting) return;
    if (g_asi && g_asi->net && g_asi->net->wifi_disconnect) {
        g_asi->net->wifi_disconnect();
    }
    s_ws_err[0] = 0;
    qc_qs_refresh();
    qc_wifi_sheet_refresh_ui();
}

static void qc_ws_pw_ta_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *ta = lv_event_get_target(e);
    if (code == LV_EVENT_VALUE_CHANGED) {
        qc_ws_copy_str(s_ws_pass, sizeof(s_ws_pass), lv_textarea_get_text(ta));
    } else if (code == LV_EVENT_FOCUSED) {
        if (s_ws_kb && lv_obj_is_valid(s_ws_kb)) {
            lv_keyboard_set_textarea(s_ws_kb, ta);
            lv_obj_clear_flag(s_ws_kb, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (code == LV_EVENT_READY) {
        qc_ws_copy_str(s_ws_pass, sizeof(s_ws_pass), lv_textarea_get_text(ta));
        qc_wifi_start_connect(s_ws_sel_ssid, s_ws_pass);
    }
}

static void qc_ws_pw_connect_cb(lv_event_t *e) {
    (void)e;
    if (s_ws_pw_ta && lv_obj_is_valid(s_ws_pw_ta)) {
        qc_ws_copy_str(s_ws_pass, sizeof(s_ws_pass), lv_textarea_get_text(s_ws_pw_ta));
    }
    qc_wifi_start_connect(s_ws_sel_ssid, s_ws_pass);
}

static void qc_ws_pw_cancel_cb(lv_event_t *e) {
    (void)e;
    qc_wifi_sheet_hide_pw();
}

static void qc_ws_kb_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        if (s_ws_pw_ta && lv_obj_is_valid(s_ws_pw_ta)) {
            qc_ws_copy_str(s_ws_pass, sizeof(s_ws_pass), lv_textarea_get_text(s_ws_pw_ta));
        }
        qc_wifi_start_connect(s_ws_sel_ssid, s_ws_pass);
    } else if (code == LV_EVENT_CANCEL) {
        qc_wifi_sheet_hide_pw();
    }
}

static lv_obj_t *qc_ws_pill_btn(lv_obj_t *parent, const char *txt, int accent,
                                int h, lv_event_cb_t cb) {
    int light_ui = adl_light() || adl_contrast();
    int mob = qc_is_mobile_mode();
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(b, LV_SIZE_CONTENT, h);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(b, mob ? ms_dp(14) : dk_s(12), 0);
    if (accent) {
        lv_obj_set_style_bg_color(b, lv_color_hex(ADL_ACCENT), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(b, 225, LV_STATE_PRESSED);
    } else {
        lv_obj_set_style_bg_color(b, lv_color_hex(QC_CARD_BG), 0);
        lv_obj_set_style_bg_opa(b, light_ui ? LV_OPA_COVER : 28, 0);
        lv_obj_set_style_bg_opa(b, light_ui ? LV_OPA_COVER : 56, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(QC_BORDER), 0);
        lv_obj_set_style_border_opa(b, light_ui ? 130 : 36, 0);
    }
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(accent ? 0xFFFFFFu : QC_TEXT), 0);
    lv_obj_set_style_text_font(l, qc_sub_font(), 0);
    lv_obj_center(l);
    return b;
}

static void qc_build_wifi_sheet(void) {
    int mob = qc_is_mobile_mode();
    int light_ui = adl_light() || adl_contrast();
    int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
    int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;

    int W, H;
    if (mob) {
        W = sw - dk_s(24);
        if (W < 220) W = sw - 12;
        if (W < 180) W = 180;
        int st_h = mobile_shell_status_h();
        int nav_h = mobile_shell_nav_h();
        int top_y = (st_h > 0) ? (st_h + dk_s(8)) : dk_s(44);
        H = sh - top_y - nav_h - ms_dp(14);
        int max_h = ms_dp(590);
        if (H > max_h) H = max_h;
        if (H > sh - 24) H = sh - 24;
        if (H < 260) H = 260;
    } else {
        W = dk_s(380);
        if (W < 320) W = 320;
        if (W > sw - 16) W = sw - 16;
        H = dk_s(460);
        if (H < 340) H = 340;
        if (H > sh - 48) H = sh - 48;
    }

    s_wifi_sheet = lv_obj_create(lv_screen_active());
    qc_style_panel_shell(s_wifi_sheet, W, H,
                         mob ? ms_dp(16) : dk_s(16),
                         mob ? ms_dp(10) : dk_s(10));

    /* 1) Baslik satiri: "Wi-Fi" + "Yenile" hap + "Kapat" dairesel dugme */
    lv_obj_t *hdr = lv_obj_create(s_wifi_sheet);
    lv_obj_remove_style_all(hdr);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(hdr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *title = lv_label_create(hdr);
    lv_label_set_text(title, "Wi-Fi");
    lv_obj_set_style_text_color(title, lv_color_hex(QC_TEXT), 0);
    lv_obj_set_style_text_font(title, qc_title_font(), 0);

    lv_obj_t *acts = lv_obj_create(hdr);
    lv_obj_remove_style_all(acts);
    lv_obj_remove_flag(acts, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(acts, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(acts, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(acts, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(acts, mob ? ms_dp(8) : dk_s(8), 0);

    int pill_h = mob ? qc_clamp(ms_dp(32), 28, 96) : dk_s(28);
    if (!mob && pill_h < 26) pill_h = 26;
    s_ws_refresh_btn = qc_ws_pill_btn(acts, "Yenile", 0, pill_h, qc_ws_refresh_cb);
    s_ws_refresh_lbl = lv_obj_get_child(s_ws_refresh_btn, 0);

    lv_obj_t *close_btn = lv_obj_create(acts);
    lv_obj_remove_style_all(close_btn);
    lv_obj_remove_flag(close_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(close_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(close_btn, pill_h, pill_h);
    lv_obj_set_style_radius(close_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(close_btn, lv_color_hex(QC_CARD_BG), 0);
    lv_obj_set_style_bg_opa(close_btn, light_ui ? LV_OPA_COVER : 28, 0);
    lv_obj_set_style_bg_opa(close_btn, light_ui ? LV_OPA_COVER : 58, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(close_btn, 1, 0);
    lv_obj_set_style_border_color(close_btn, lv_color_hex(QC_BORDER), 0);
    lv_obj_set_style_border_opa(close_btn, light_ui ? 130 : 36, 0);
    lv_obj_add_event_cb(close_btn, qc_ws_close_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *cic = make_icon(close_btn, SVG_QC_CLOSE, mob ? qc_clamp(ms_dp(14), 12, 46) : dk_s(13));
    if (cic) {
        lv_obj_remove_flag(cic, LV_OBJ_FLAG_CLICKABLE);
        qc_icon_tint(cic, 0);
        lv_obj_center(cic);
    }

    /* 2) Durum seridi */
    s_ws_status_card = qc_make_card(s_wifi_sheet, LV_SIZE_CONTENT, mob ? ms_dp(18) : dk_s(16), 0);
    lv_obj_set_flex_flow(s_ws_status_card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_ws_status_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(s_ws_status_card, mob ? ms_dp(14) : dk_s(12), 0);
    lv_obj_set_style_pad_ver(s_ws_status_card, mob ? ms_dp(10) : dk_s(8), 0);
    lv_obj_set_style_pad_column(s_ws_status_card, mob ? ms_dp(8) : dk_s(8), 0);

    s_ws_status_lbl = lv_label_create(s_ws_status_card);
    lv_label_set_text(s_ws_status_lbl, "Bağlı değil");
    lv_obj_set_style_text_color(s_ws_status_lbl, lv_color_hex(QC_MUTED), 0);
    lv_obj_set_style_text_font(s_ws_status_lbl, qc_sub_font(), 0);
    lv_obj_set_flex_grow(s_ws_status_lbl, 1);
    lv_label_set_long_mode(s_ws_status_lbl, LV_LABEL_LONG_DOT);

    s_ws_disc_btn = qc_ws_pill_btn(s_ws_status_card, "Kes", 0,
                                   mob ? qc_clamp(ms_dp(26), 24, 80) : dk_s(24),
                                   qc_ws_disc_cb);
    lv_obj_add_flag(s_ws_disc_btn, LV_OBJ_FLAG_HIDDEN);

    /* 3) Kaydirilabilir Wi-Fi ag listesi */
    s_ws_list = lv_obj_create(s_wifi_sheet);
    lv_obj_remove_style_all(s_ws_list);
    lv_obj_set_width(s_ws_list, LV_PCT(100));
    lv_obj_set_flex_grow(s_ws_list, 1);
    lv_obj_set_style_min_height(s_ws_list, 0, 0);
    lv_obj_set_flex_flow(s_ws_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_ws_list, mob ? ms_dp(8) : dk_s(6), 0);
    lv_obj_set_scroll_dir(s_ws_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_ws_list, LV_SCROLLBAR_MODE_AUTO);

    /* 4) Satir ici sifre kutusu + Baglan hapi (baslangicta gizli) */
    s_ws_pw_box = qc_make_card(s_wifi_sheet, LV_SIZE_CONTENT, mob ? ms_dp(18) : dk_s(16), 0);
    lv_obj_set_flex_flow(s_ws_pw_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(s_ws_pw_box, mob ? ms_dp(12) : dk_s(10), 0);
    lv_obj_set_style_pad_row(s_ws_pw_box, mob ? ms_dp(8) : dk_s(8), 0);
    lv_obj_add_flag(s_ws_pw_box, LV_OBJ_FLAG_HIDDEN);

    s_ws_pw_title = lv_label_create(s_ws_pw_box);
    lv_label_set_text(s_ws_pw_title, "Ağa bağlan");
    lv_obj_set_style_text_color(s_ws_pw_title, lv_color_hex(QC_TEXT), 0);
    lv_obj_set_style_text_font(s_ws_pw_title, qc_sub_font(), 0);
    lv_obj_set_width(s_ws_pw_title, LV_PCT(100));
    lv_label_set_long_mode(s_ws_pw_title, LV_LABEL_LONG_DOT);

    s_ws_pw_ta = lv_textarea_create(s_ws_pw_box);
    lv_textarea_set_one_line(s_ws_pw_ta, true);
    lv_textarea_set_password_mode(s_ws_pw_ta, true);
    lv_textarea_set_max_length(s_ws_pw_ta, 63);
    lv_textarea_set_placeholder_text(s_ws_pw_ta, "Wi-Fi şifresi");
    lv_obj_set_width(s_ws_pw_ta, LV_PCT(100));
    lv_obj_set_style_radius(s_ws_pw_ta, mob ? ms_dp(12) : dk_s(10), 0);
    lv_obj_set_style_bg_color(s_ws_pw_ta, lv_color_hex(light_ui ? ADL_SURFACE : 0x0B101Bu), 0);
    lv_obj_set_style_bg_opa(s_ws_pw_ta, light_ui ? LV_OPA_COVER : 210, 0);
    lv_obj_set_style_text_color(s_ws_pw_ta, lv_color_hex(QC_TEXT), 0);
    lv_obj_set_style_text_color(s_ws_pw_ta, lv_color_hex(QC_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_font(s_ws_pw_ta, qc_sub_font(), 0);
    lv_obj_set_style_border_width(s_ws_pw_ta, 1, 0);
    lv_obj_set_style_border_color(s_ws_pw_ta, lv_color_hex(QC_BORDER), 0);
    lv_obj_set_style_border_opa(s_ws_pw_ta, light_ui ? 140 : 48, 0);
    lv_obj_set_style_border_color(s_ws_pw_ta, lv_color_hex(ADL_ACCENT), LV_STATE_FOCUSED);
    lv_obj_set_style_border_opa(s_ws_pw_ta, LV_OPA_COVER, LV_STATE_FOCUSED);
    lv_obj_add_event_cb(s_ws_pw_ta, qc_ws_pw_ta_cb, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(s_ws_pw_ta, qc_ws_pw_ta_cb, LV_EVENT_FOCUSED, 0);
    lv_obj_add_event_cb(s_ws_pw_ta, qc_ws_pw_ta_cb, LV_EVENT_READY, 0);

    lv_obj_t *pw_btns = lv_obj_create(s_ws_pw_box);
    lv_obj_remove_style_all(pw_btns);
    lv_obj_remove_flag(pw_btns, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(pw_btns, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pw_btns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pw_btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(pw_btns, mob ? ms_dp(8) : dk_s(8), 0);

    int b_h = mob ? qc_clamp(ms_dp(34), 30, 96) : dk_s(30);
    if (!mob && b_h < 28) b_h = 28;
    qc_ws_pill_btn(pw_btns, "İptal", 0, b_h, qc_ws_pw_cancel_cb);
    s_ws_pw_btn = qc_ws_pill_btn(pw_btns, "Bağlan", 1, b_h, qc_ws_pw_connect_cb);

    /* 5) Ekran klavyesi (mobil/dokunmatik icin s_wifi_sheet icinde) */
    s_ws_kb = lv_keyboard_create(s_wifi_sheet);
    lv_obj_set_width(s_ws_kb, LV_PCT(100));
    lv_obj_set_height(s_ws_kb, mob ? qc_clamp(ms_dp(186), 150, 320) : dk_s(156));
    lv_obj_set_style_radius(s_ws_kb, mob ? ms_dp(16) : dk_s(14), 0);
    lv_obj_set_style_bg_color(s_ws_kb, lv_color_hex(light_ui ? ADL_SURFACE_2 : 0x0D121Eu), 0);
    lv_obj_set_style_bg_opa(s_ws_kb, 230, 0);
    lv_obj_set_style_border_width(s_ws_kb, 0, 0);
    lv_obj_set_style_pad_all(s_ws_kb, mob ? ms_dp(4) : 4, 0);
    lv_keyboard_set_textarea(s_ws_kb, s_ws_pw_ta);
    lv_keyboard_set_mode(s_ws_kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_add_event_cb(s_ws_kb, qc_ws_kb_cb, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(s_ws_kb, qc_ws_kb_cb, LV_EVENT_CANCEL, 0);
    lv_obj_add_flag(s_ws_kb, LV_OBJ_FLAG_HIDDEN);

    qc_anchor_panel(s_wifi_sheet, mob ? 1 : 0);
    lv_obj_add_flag(s_wifi_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void qc_wifi_sheet_open(void) {
    if (!s_wifi_sheet || !lv_obj_is_valid(s_wifi_sheet)) return;
    int mob = qc_is_mobile_mode();
    int from_top = (mob || s_qs_from_top > 0) ? 1 : 0;

    net_panel_close();
    qc_wifi_sheet_hide_pw();
    s_ws_err[0] = 0;

    if (s_qs_backdrop) {
        if (mob) {
            int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
            int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
            int was_hidden = lv_obj_has_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_size(s_qs_backdrop, sw, sh);
            lv_obj_set_pos(s_qs_backdrop, 0, 0);
            if (was_hidden) {
                int has_blur = qc_blur_build(sw, sh);
                lv_obj_clear_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
                if (has_blur && s_qs_blur_img) {
                    lv_obj_set_style_bg_opa(s_qs_backdrop, LV_OPA_TRANSP, 0);
                    lv_obj_set_style_opa(s_qs_blur_img, LV_OPA_COVER, 0);
                } else {
                    lv_obj_set_style_bg_color(s_qs_backdrop, lv_color_hex(0x000000u), 0);
                    lv_obj_set_style_bg_opa(s_qs_backdrop, 195, 0);
                }
            }
            lv_obj_move_foreground(s_qs_backdrop);
        } else {
            qc_blur_free();
            lv_obj_add_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
        }
    }

    qc_hide_panel(s_qs);
    qc_hide_panel(s_nc);
    s_qs_from_top = -1;
    s_nc_from_top = -1;

    lv_obj_clear_flag(s_wifi_sheet, LV_OBJ_FLAG_HIDDEN);
    int target_y = qc_anchor_panel(s_wifi_sheet, from_top);
    lv_obj_move_foreground(s_wifi_sheet);
    qc_animate_open(s_wifi_sheet, from_top, target_y);
    if (mobile_shell_is_active()) mobile_shell_adapt_now();

    qc_wifi_sheet_refresh_ui();
    if (!kv_get_int("airplane", 0) && kv_get_int("wifi_on", 1) &&
        !s_ws_scanning && !s_ws_connecting) {
        qc_wifi_trigger_scan();
    }
}

static void qc_toggle_panel(lv_obj_t *panel, lv_obj_t *other,
                            int *panel_from_top, int *other_from_top,
                            int from_top, void (*refresh_fn)(void)) {
    if (!panel) return;
    int mob = qc_is_mobile_mode();
    from_top = (mob || from_top) ? 1 : 0;
    if (lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN) || *panel_from_top != from_top) {
        net_panel_close();
        if (refresh_fn) refresh_fn();
        if (s_qs_backdrop) {
            lv_anim_delete(s_qs_backdrop, NULL);
            if (mob) {
                int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
                int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
                int was_hidden = lv_obj_has_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_size(s_qs_backdrop, sw, sh);
                lv_obj_set_pos(s_qs_backdrop, 0, 0);
                int has_blur = (!was_hidden && s_qs_blur_img && lv_obj_is_valid(s_qs_blur_img))
                               ? 1 : qc_blur_build(sw, sh);
                lv_obj_clear_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(s_qs_backdrop);
                if (has_blur && s_qs_blur_img) {
                    lv_obj_set_style_bg_opa(s_qs_backdrop, LV_OPA_TRANSP, 0);
                    if (g_reduce_motion) {
                        lv_obj_set_style_opa(s_qs_blur_img, LV_OPA_COVER, 0);
                    } else if (was_hidden) {
                        lv_obj_set_style_opa(s_qs_blur_img, LV_OPA_TRANSP, 0);
                        lv_anim_t ab;
                        lv_anim_init(&ab);
                        lv_anim_set_var(&ab, s_qs_blur_img);
                        lv_anim_set_values(&ab, LV_OPA_TRANSP, LV_OPA_COVER);
                        lv_anim_set_duration(&ab, 150);
                        lv_anim_set_path_cb(&ab, lv_anim_path_ease_out);
                        lv_anim_set_exec_cb(&ab, qc_anim_opa_cb);
                        lv_anim_start(&ab);
                    }
                } else {
                    lv_obj_set_style_bg_color(s_qs_backdrop, lv_color_hex(0x000000u), 0);
                    if (g_reduce_motion) {
                        lv_obj_set_style_bg_opa(s_qs_backdrop, 195, 0);
                    } else if (was_hidden) {
                        lv_obj_set_style_bg_opa(s_qs_backdrop, 0, 0);
                        lv_anim_t ab;
                        lv_anim_init(&ab);
                        lv_anim_set_var(&ab, s_qs_backdrop);
                        lv_anim_set_values(&ab, 0, 195);
                        lv_anim_set_duration(&ab, 150);
                        lv_anim_set_path_cb(&ab, lv_anim_path_ease_out);
                        lv_anim_set_exec_cb(&ab, qc_anim_bg_opa_cb);
                        lv_anim_start(&ab);
                    }
                }
            } else {
                qc_blur_free();
                lv_obj_add_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
            }
        }
        lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
        int target_y = qc_anchor_panel(panel, from_top);
        *panel_from_top = from_top;
        qc_hide_panel(other);   /* ayni anda tek */
        qc_hide_panel(s_wifi_sheet);
        if (other_from_top) *other_from_top = -1;
        lv_obj_move_foreground(panel);
        qc_animate_open(panel, from_top, target_y);
        if (mobile_shell_is_active()) mobile_shell_adapt_now();
    } else {
        qc_hide_panel(panel);
        if (s_qs_backdrop) {
            lv_anim_delete(s_qs_backdrop, NULL);
            lv_obj_add_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
        }
        qc_blur_free();
        *panel_from_top = -1;
        if (mobile_shell_is_active()) mobile_shell_adapt_now();
    }
}

void qc_show_quick_at(int from_top) {
    qc_toggle_panel(s_qs, s_nc, &s_qs_from_top, &s_nc_from_top, from_top, qc_qs_refresh);
}

void qc_show_quick(void) {
    qc_show_quick_at(0);
}


void qc_show_notif_at(int from_top) {
    qc_toggle_panel(s_nc, s_qs, &s_nc_from_top, &s_qs_from_top, from_top, qc_nc_fill);
}

void qc_show_notif(void) {
    qc_show_notif_at(0);
}


/* ------------------------------------------------------------------ */
/* Kurulum (boot + kabuk yeniden kurulumu)                             */
/* ------------------------------------------------------------------ */
static lv_obj_t *mk_perde(uint32_t color) {
    lv_obj_t *o = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);      /* tiklamalar altina gecer */
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, 0, 0);
    return o;
}


int qc_is_open(void) {
    if (s_qs && !lv_obj_has_flag(s_qs, LV_OBJ_FLAG_HIDDEN)) return 1;
    if (s_nc && !lv_obj_has_flag(s_nc, LV_OBJ_FLAG_HIDDEN)) return 1;
    if (s_wifi_sheet && !lv_obj_has_flag(s_wifi_sheet, LV_OBJ_FLAG_HIDDEN)) return 1;
    return 0;
}

void qc_close_panels(void) {
    qc_hide_panel(s_qs);
    qc_hide_panel(s_nc);
    qc_hide_panel(s_wifi_sheet);
    qc_wifi_sheet_hide_pw();
    if (s_qs_backdrop) {
        lv_anim_delete(s_qs_backdrop, NULL);
        lv_obj_add_flag(s_qs_backdrop, LV_OBJ_FLAG_HIDDEN);
    }
    qc_blur_free();
    s_qs_from_top = -1;
    s_nc_from_top = -1;
    if (mobile_shell_is_active()) mobile_shell_adapt_now();
}

void qc_destroy(void) {
    s_ws_gen++;
    qc_ws_op_timer_clear();
    if (s_osd_t) { lv_timer_delete(s_osd_t); s_osd_t = 0; }
    qc_blur_free();
    if (s_qs_backdrop) { lv_anim_delete(s_qs_backdrop, NULL); lv_obj_delete(s_qs_backdrop); s_qs_backdrop = 0; }
    if (s_qs)    { lv_anim_delete(s_qs, NULL); lv_obj_delete(s_qs); s_qs = 0; }
    if (s_nc)    { lv_anim_delete(s_nc, NULL); lv_obj_delete(s_nc); s_nc = 0; }
    if (s_wifi_sheet) { lv_anim_delete(s_wifi_sheet, NULL); lv_obj_delete(s_wifi_sheet); s_wifi_sheet = 0; }
    if (s_osd)   { lv_obj_delete(s_osd); s_osd = 0; }
    if (s_dim)   { lv_obj_delete(s_dim); s_dim = 0; }
    if (s_night) { lv_obj_delete(s_night); s_night = 0; }
    s_nc_list = 0; s_nc_badge = 0;
    s_osd_lbl = 0; s_osd_bar = 0;
    s_wifi_card = 0; s_wifi_ico_box = 0; s_wifi_ico = 0; s_wifi_title = 0; s_wifi_lbl = 0;
    s_wifi_chev_btn = 0; s_wifi_chev_ico = 0;
    s_ws_status_card = 0; s_ws_status_lbl = 0; s_ws_disc_btn = 0;
    s_ws_refresh_btn = 0; s_ws_refresh_lbl = 0; s_ws_list = 0;
    s_ws_pw_box = 0; s_ws_pw_title = 0; s_ws_pw_ta = 0; s_ws_pw_btn = 0; s_ws_kb = 0;
    s_ws_pw_open = 0;
    s_bt_card = 0; s_bt_ico_box = 0; s_bt_ico = 0; s_bt_title = 0; s_bt_lbl = 0;
    s_air_tile = 0; s_air_ico = 0; s_air_lbl = 0;
    s_night_tile = 0; s_night_ico = 0; s_night_lbl = 0;
    s_mute_tile = 0; s_mute_ico = 0; s_mute_lbl = 0;
    s_ses_lbl = 0; s_par_lbl = 0; s_ses_sl = 0; s_par_sl = 0;
    s_qs_from_top = -1; s_nc_from_top = -1;
}

void qc_reinit(void) {
    /* eski nesneler kabuk yeniden kurulumunda silinmis olabilir; zamanlayici
     * ekranda degil, o yuzden elle temizlenir */
    s_ws_gen++;
    qc_ws_op_timer_clear();
    if (s_osd_t) { lv_timer_delete(s_osd_t); s_osd_t = 0; }
    s_qs_blur_img = 0;
    if (s_qs_blur_buf && g_asi && g_asi->mem && g_asi->mem->free) {
        g_asi->mem->free(s_qs_blur_buf);
    }
    s_qs_blur_buf = 0;
    s_qs_blur_dsc.data = 0;
    s_qs_blur_dsc.data_size = 0;
    s_qs_backdrop = 0; s_qs = 0; s_nc = 0; s_nc_list = 0; s_nc_badge = 0;
    s_wifi_sheet = 0;
    s_ws_status_card = 0; s_ws_status_lbl = 0; s_ws_disc_btn = 0;
    s_ws_refresh_btn = 0; s_ws_refresh_lbl = 0; s_ws_list = 0;
    s_ws_pw_box = 0; s_ws_pw_title = 0; s_ws_pw_ta = 0; s_ws_pw_btn = 0; s_ws_kb = 0;
    s_ws_pw_open = 0;
    s_osd = 0; s_osd_lbl = 0; s_osd_bar = 0;
    s_wifi_card = 0; s_wifi_ico_box = 0; s_wifi_ico = 0; s_wifi_title = 0; s_wifi_lbl = 0;
    s_wifi_chev_btn = 0; s_wifi_chev_ico = 0;
    s_bt_card = 0; s_bt_ico_box = 0; s_bt_ico = 0; s_bt_title = 0; s_bt_lbl = 0;
    s_air_tile = 0; s_air_ico = 0; s_air_lbl = 0;
    s_night_tile = 0; s_night_ico = 0; s_night_lbl = 0;
    s_mute_tile = 0; s_mute_ico = 0; s_mute_lbl = 0;
    s_ses_lbl = 0; s_par_lbl = 0; s_ses_sl = 0; s_par_sl = 0;
    s_qs_from_top = -1; s_nc_from_top = -1;

    lv_obj_t *scr = lv_screen_active();

    /* perdeler en alta (diğer her sey uzerine gelir) */
    s_dim = mk_perde(0x000000);
    s_night = mk_perde(0xFF9A3C);      /* amber — gece modu */
    lv_obj_move_background(s_dim);
    lv_obj_move_background(s_night);
    qc_apply_overlays();

    /* OSD */
    int light_ui = adl_light() || adl_contrast();
    s_osd = lv_obj_create(scr);
    lv_obj_remove_style_all(s_osd);
    lv_obj_set_size(s_osd, 280, 62);
    lv_obj_set_style_radius(s_osd, dk_s(26), 0);
    lv_obj_set_style_bg_color(s_osd, lv_color_hex(QC_PANEL_BG), 0);
    lv_obj_set_style_bg_opa(s_osd, adl_contrast() ? 255 : (light_ui ? 236 : 212), 0);
    lv_obj_set_style_border_width(s_osd, 1, 0);
    lv_obj_set_style_border_color(s_osd, lv_color_hex(QC_BORDER), 0);
    lv_obj_set_style_border_opa(s_osd, light_ui ? 160 : 41, 0);
    lv_obj_set_style_shadow_width(s_osd, dk_s(28), 0);
    lv_obj_set_style_shadow_color(s_osd, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(s_osd, 112, 0);
    lv_obj_set_style_shadow_ofs_y(s_osd, dk_s(8), 0);
    lv_obj_align(s_osd, LV_ALIGN_BOTTOM_MID, 0, -(TB_BH + TB_Y_OFF + 20));
    lv_obj_add_flag(s_osd, LV_OBJ_FLAG_HIDDEN);
    s_osd_lbl = lv_label_create(s_osd);
    lv_label_set_text(s_osd_lbl, "Ses %0");
    lv_obj_set_style_text_color(s_osd_lbl, lv_color_hex(QC_TEXT), 0);
    lv_obj_set_pos(s_osd_lbl, 16, 10);
    s_osd_bar = lv_slider_create(s_osd);
    lv_obj_set_size(s_osd_bar, 248, 12);
    lv_obj_set_pos(s_osd_bar, 16, 36);
    lv_slider_set_range(s_osd_bar, 0, 100);
    qc_style_slider(s_osd_bar);
    lv_obj_set_style_pad_all(s_osd_bar, 0, LV_PART_KNOB);
    lv_obj_set_style_border_width(s_osd_bar, 0, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s_osd_bar, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(s_osd_bar, 0, LV_PART_KNOB);
    lv_obj_clear_flag(s_osd_bar, LV_OBJ_FLAG_CLICKABLE);   /* yalnizca gosterge */

    qc_build_qs();
    qc_build_nc();
    qc_build_wifi_sheet();
}


void qc_init(void) {
    qc_reinit();
}
