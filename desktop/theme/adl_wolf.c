/**
 * ADL-Wolf tema: macOS esintili koyu, canli accent, Beyaz Kurt kimligi.
 * Arayuz fontu gomulu TTF'den (Tiny TTF) olusturulur; Turkce destekler.
 *
 * Erisilebilirlik: yaz olcegi (font boyutu), yuksek kontrast teması
 * (metin/zemin kontrasti artar) ve klavye gezinme odak halkasi buradan
 * yonetilir. Renk token'lari fonksiyon makrosudur; kontrast moduna gore
 * degerleri aninda degisir (yeni olusturulan nesnelere uygulanir).
 */
#include "adl_wolf.h"

extern const unsigned char font_ttf[];
extern const unsigned int  font_ttf_len;

static lv_font_t *s_font = 0;
static uint32_t s_accent = 0x3B82F6;
static uint32_t s_accent2 = 0x8B5CF6;

/* Erisilebilirlik durumu */
static int s_font_pct = 100;     /* yaz olcegi: 100/125/150 (%) */
static int s_contrast = 0;       /* 1 = yuksek kontrast teması */
static int s_light = 0;          /* 1 = acik tema */
static int s_ring_on = 0;        /* 0.9: varsayilan KAPALI (tiklayinca secim kutusu cikmasin) */

/* Odak halkasi + One UI 9 varsayilan yuvarlatilmis widget stilleri */
static lv_style_t s_ring_style;
static lv_style_t s_card_style;
static lv_style_t s_btn_style;
static lv_style_t s_input_style;
static int        s_ring_ready = 0;
static lv_theme_t *s_base_theme = 0;

uint32_t adl_accent(void) { return s_accent; }
uint32_t adl_accent_2(void) { return s_accent2; }

void adl_set_accent(uint32_t accent, uint32_t accent2) {
    s_accent = accent;
    s_accent2 = accent2;
}

/* ---- Renk token'lari (One UI 9 Liquid Frosted Glass / acik / kontrast) ----
 * Koyu palet: govde #0B0F19, cam yuzey #121621, ikincil karo #1C2232,
 * cam kenarlik #383F4E (rgba(255,255,255,0.16) esdegeri), metin #F8FAFC,
 * ikincil metin #9BA6B8. */
uint32_t adl_bg(void) {
    if (s_contrast) return 0x000000;
    return s_light ? 0xEEF2F8 : 0x0B0F19;
}
uint32_t adl_surface(void) {
    if (s_contrast) return 0x0B0B0D;
    return s_light ? 0xFFFFFF : 0x121621;
}
uint32_t adl_surface_2(void) {
    if (s_contrast) return 0x17171A;
    return s_light ? 0xF3F6FA : 0x1C2232;
}
uint32_t adl_border(void) {
    if (s_contrast) return 0xA8A8AE;
    return s_light ? 0xD0D8E4 : 0x383F4E;
}
uint32_t adl_text(void) {
    if (s_contrast) return 0xFFFFFF;
    return s_light ? 0x0F172A : 0xF8FAFC;
}
uint32_t adl_text_dim(void) {
    if (s_contrast) return 0xDCDCE2;
    return s_light ? 0x526074 : 0x9BA6B8;
}
uint32_t adl_danger(void)    { return s_contrast ? 0xFF8A82 : 0xFF5F57; }
uint32_t adl_warn(void)      { return s_contrast ? 0xFFD65E : 0xFEBC2E; }
uint32_t adl_ok(void)        { return s_contrast ? 0x63E37A : 0x28C840; }

void adl_set_light(int on) { s_light = on ? 1 : 0; }
int  adl_light(void)       { return s_light; }

void adl_set_contrast(int on) { s_contrast = on ? 1 : 0; }
int  adl_contrast(void)       { return s_contrast; }
void adl_set_focus_ring(int on) { s_ring_on = on ? 1 : 0; }
int  adl_focus_ring(void)      { return s_ring_on; }

static int        s_styles_ready = 0;

static void adl_styles_ensure(void) {
    if (!s_ring_ready) {
        lv_style_init(&s_ring_style);
        lv_style_set_outline_width(&s_ring_style, 3);
        lv_style_set_outline_pad(&s_ring_style, 2);
        lv_style_set_radius(&s_ring_style, 14);
        s_ring_ready = 1;
    }
    lv_style_set_outline_color(&s_ring_style, lv_color_hex(s_accent));

    if (!s_styles_ready) {
        lv_style_init(&s_card_style);
        lv_style_set_radius(&s_card_style, 18);
        lv_style_set_border_width(&s_card_style, 1);

        lv_style_init(&s_btn_style);
        lv_style_set_radius(&s_btn_style, 16);

        lv_style_init(&s_input_style);
        lv_style_set_radius(&s_input_style, 14);
        lv_style_set_border_width(&s_input_style, 1);
        s_styles_ready = 1;
    }
    lv_style_set_bg_color(&s_card_style, lv_color_hex(adl_surface()));
    lv_style_set_border_color(&s_card_style, lv_color_hex(adl_border()));
    lv_style_set_border_opa(&s_card_style, s_contrast ? 200 : (s_light ? 170 : 180));

    lv_style_set_bg_color(&s_input_style, lv_color_hex(adl_surface_2()));
    lv_style_set_border_color(&s_input_style, lv_color_hex(adl_border()));
}

/* remove_style_all ile silinen odak halkasi stilini geri ekle.
 * Stil nesnesi statik ve tekil; tema yeniden kurulsa da ayni kalir. */
void adl_focus_ring_attach(lv_obj_t *obj) {
    if (!obj || !s_ring_on) return;
    adl_styles_ensure();
    lv_obj_add_style(obj, &s_ring_style, LV_STATE_FOCUSED);
}

/* ---- Font olcegi + merkezi paylasimli font onbellegi ---- */
#define ADL_FONT_CACHE_MAX 16
typedef struct {
    int        px;
    lv_font_t *font;
} adl_font_slot_t;

static adl_font_slot_t s_font_cache[ADL_FONT_CACHE_MAX];
static int             s_font_cache_n = 0;

lv_font_t *adl_font_get(int px) {
#ifdef ARCTIAN_MOBILE_BUILD
    if (px < 14) px = 14;
#else
    if (px < 8) px = 8;
#endif
    if (px > 240) px = 240;
    for (int i = 0; i < s_font_cache_n; i++) {
        if (s_font_cache[i].px == px) return s_font_cache[i].font;
    }
    lv_font_t *f = lv_tiny_ttf_create_data(font_ttf, font_ttf_len, (uint32_t)px);
    if (!f) return s_font;
    if (s_font_cache_n < ADL_FONT_CACHE_MAX) {
        s_font_cache[s_font_cache_n].px = px;
        s_font_cache[s_font_cache_n].font = f;
        s_font_cache_n++;
    }
    return f;
}

void adl_set_font_scale(int percent) {
    if (percent < 80) percent = 80;
    if (percent > 200) percent = 200;
    s_font_pct = percent;
}

int adl_font_scale(void) { return s_font_pct; }

void adl_font_init(void) {
#ifdef ARCTIAN_MOBILE_BUILD
    int px = (17 * s_font_pct + 50) / 100;   /* Mobil varsayilan 17px taban boyut */
    if (px < 16) px = 16;
#else
    int px = (15 * s_font_pct + 50) / 100;   /* 15 taban boyut */
    if (px < 10) px = 10;
#endif
    s_font = adl_font_get(px);
}

lv_font_t *adl_font(void) {
    return s_font;
}

/* Olcek degisince: yeni boyutta font olustur, temayi tazele.
 * Eski font nesnesi bilincli olarak birakilir; acik pencerelerdeki eski
 * nesneler ona isaret etmeye devam eder (gui asmaz). Tum kabugun yeni
 * fontla kurulmasi icin shell_rebuild gerekir. */
void adl_font_apply_scale(void) {
    adl_font_init();
    adl_wolf_theme_init();
}

/* ---- Odak halkasi + One UI 9 varsayilan yaricaplar: klavye ile gezinirken
 * odaktaki ogeler cizgiyle belirir; varsayilan widget'lar One UI 9 cam
 * yaricaplariyla gelir. ---- */
static void ring_apply(lv_theme_t *th, lv_obj_t *obj) {
    (void)th;
    if (!obj) return;
    if (lv_obj_get_parent(obj) != NULL) {
        if (lv_obj_check_type(obj, &lv_obj_class)) {
            lv_obj_add_style(obj, &s_card_style, 0);
        }
#if LV_USE_BUTTON
        else if (lv_obj_check_type(obj, &lv_button_class)) {
            lv_obj_add_style(obj, &s_btn_style, 0);
        }
#endif
#if LV_USE_TEXTAREA
        else if (lv_obj_check_type(obj, &lv_textarea_class)) {
            lv_obj_add_style(obj, &s_input_style, 0);
        }
#endif
#if LV_USE_DROPDOWN
        else if (lv_obj_check_type(obj, &lv_dropdown_class)) {
            lv_obj_add_style(obj, &s_input_style, 0);
        }
#endif
    }
    if (s_ring_on) lv_obj_add_style(obj, &s_ring_style, LV_STATE_FOCUSED);
}

void adl_wolf_theme_init(void) {
    lv_display_t *d = lv_display_get_default();

    adl_styles_ensure();

    /* 0.6 duzeltmesi: burada 'true' SABIT verilmisti; acik tema secildiginde
     * bile LVGL taban bilesenleri (button/textarea/switch) koyu kaliyordu.
     * Artik tema kipini palet belirler. */
    s_base_theme = lv_theme_default_init(
        d,
        lv_color_hex(ADL_ACCENT),
        lv_color_hex(ADL_ACCENT_2),
        s_contrast ? true : !s_light,
        s_font ? s_font : LV_FONT_DEFAULT);

    /* Ustteki (halka) tema: parent'i taban; once parent, sonra bu uygulanir */
    lv_theme_t *ring = lv_theme_create();
    lv_theme_set_apply_cb(ring, ring_apply);
    lv_theme_set_parent(ring, s_base_theme);
    lv_display_set_theme(d, ring);
}
