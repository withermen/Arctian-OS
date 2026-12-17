#include "dsk.h"


/* ---------------------------------------------------------------- */
/* Baslat menusu - Arctian modern masaustu baslaticisi              */
/* ---------------------------------------------------------------- */

static lv_obj_t   *s_sm_search;
static lv_obj_t   *s_sm_browse;
static lv_obj_t   *s_sm_rec_box;
static lv_obj_t   *s_sm_results;
static lv_obj_t   *s_sm_all;
static lv_obj_t   *s_sm_all_list;
static lv_obj_t   *s_sm_tabs[6];
static lv_obj_t   *s_sm_tab_lbls[6];
static int         s_sm_cat = 0;
static lv_group_t *s_sm_group;
static lv_group_t *s_sm_prev_group;
static int         s_sm_first = -1;
static int         s_sm_from_top = -1;
static int         s_sm_mw = 620;
static int         s_sm_pad_x = 22;
static int         s_sm_rec_w = 576;
static int         s_sm_rec_h = 104;

#define SM_PINNED_COLS 4
#define SM_PINNED_ROWS 2
#define SM_PINNED_MAX  (SM_PINNED_COLS * SM_PINNED_ROWS)
#define SM_REC_MAX     4

static char s_sm_rec_paths[SM_REC_MAX][128];

/* "Tumu" satirlari ile uygulama indekslerinin eslesmesi (sag tik)     */
#define SM_ALL_MAX 64
static int s_sm_all_idx[SM_ALL_MAX];
static int s_sm_all_rown;

static void sm_rebuild_results(const char *q);
static void sm_refresh_recents(void);
static int  sm_line_h(void);
static int  sm_sub_line_h(void);
static int  sm_row_h(int base);
static void sm_open(int from_top);
static void sm_close(void);

static uint32_t sm_col(uint32_t dark_hex, uint32_t theme_val) {
    return (adl_light() || adl_contrast()) ? theme_val : dark_hex;
}

#define SM_BG         sm_col(0x121621u, ADL_SURFACE)
#define SM_BORDER     sm_col(0xFFFFFFu, ADL_BORDER)
#define SM_DIV        sm_col(0xFFFFFFu, ADL_BORDER)
#define SM_SEARCH_BG  sm_col(0x0A0E18u, ADL_SURFACE_2)
#define SM_SEARCH_HOV sm_col(0x141C2Eu, ADL_BORDER)
#define SM_CARD       sm_col(0xFFFFFFu, ADL_SURFACE_2)
#define SM_CARD_HOV   sm_col(0xFFFFFFu, ADL_BORDER)
#define SM_CARD_PRS   sm_col(0xFFFFFFu, ADL_BORDER)
#define SM_FOOTER_BG  sm_col(0x0A0E18u, ADL_BG)
#define SM_FOOTER_TOP sm_col(0xFFFFFFu, ADL_BORDER)
#define SM_TEXT       sm_col(0xF8FAFCu, ADL_TEXT)
#define SM_MUTED      sm_col(0x9BA6B8u, ADL_TEXT_DIM)

static const char SVG_SM_LOCK_DARK[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<rect x=\"5\" y=\"11\" width=\"14\" height=\"9\" rx=\"2.5\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.9\"/>"
    "<path d=\"M8 11 L8 8 Q8 4 12 4 Q16 4 16 8 L16 11\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.9\"/></svg>";

static const char SVG_SM_LOCK_LIGHT[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<rect x=\"5\" y=\"11\" width=\"14\" height=\"9\" rx=\"2.5\" fill=\"none\" stroke=\"#15181D\" stroke-width=\"1.9\"/>"
    "<path d=\"M8 11 L8 8 Q8 4 12 4 Q16 4 16 8 L16 11\" fill=\"none\" stroke=\"#15181D\" stroke-width=\"1.9\"/></svg>";

static const char SVG_SM_GEAR_DARK[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<circle cx=\"12\" cy=\"12\" r=\"3.5\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"1.9\"/>"
    "<path d=\"M12 3 L12 6 M12 18 L12 21 M3 12 L6 12 M18 12 L21 12 M5.6 5.6 L7.8 7.8 M16.2 16.2 L18.4 18.4 M5.6 18.4 L7.8 16.2 M16.2 7.8 L18.4 5.6\" fill=\"none\" stroke=\"#EEF0F6\" stroke-width=\"2\" stroke-linecap=\"round\"/></svg>";

static const char SVG_SM_GEAR_LIGHT[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<circle cx=\"12\" cy=\"12\" r=\"3.5\" fill=\"none\" stroke=\"#15181D\" stroke-width=\"1.9\"/>"
    "<path d=\"M12 3 L12 6 M12 18 L12 21 M3 12 L6 12 M18 12 L21 12 M5.6 5.6 L7.8 7.8 M16.2 16.2 L18.4 18.4 M5.6 18.4 L7.8 16.2 M16.2 7.8 L18.4 5.6\" fill=\"none\" stroke=\"#15181D\" stroke-width=\"2\" stroke-linecap=\"round\"/></svg>";

static const char SVG_SM_POWER_LIGHT[] =
    "<svg viewBox=\"0 0 24 24\">"
    "<circle cx=\"12\" cy=\"13\" r=\"7\" fill=\"none\" stroke=\"#15181D\" stroke-width=\"2.2\"/>"
    "<line x1=\"12\" y1=\"3\" x2=\"12\" y2=\"12\" stroke=\"#15181D\" stroke-width=\"2.2\"/></svg>";

static int sm_font_px(int base_px, int min_px, int max_px) {
    int px = dk_s(base_px);
    px = (px * adl_font_scale() + 50) / 100;
    if (px < min_px) px = min_px;
    if (px > max_px) px = max_px;
    return px;
}

static lv_font_t *sm_sub_font(void) {
    lv_font_t *f = adl_font_get(sm_font_px(12, 11, 20));
    return f ? f : adl_font();
}

static lv_font_t *sm_tile_font(void) {
    lv_font_t *f = adl_font_get(sm_font_px(13, 11, 22));
    return f ? f : adl_font();
}

static lv_font_t *sm_hdr_font(void) {
    lv_font_t *f = adl_font_get(sm_font_px(15, 13, 24));
    return f ? f : adl_font();
}

static int sm_font_lh(lv_font_t *f, int fallback) {
    int lh = f ? lv_font_get_line_height(f) : fallback;
    return lh < 10 ? 10 : lh;
}

static int sm_line_h(void) {
    return sm_font_lh(adl_font(), 18);
}

static int sm_sub_line_h(void) {
    return sm_font_lh(sm_sub_font(), 15);
}

static int sm_row_h(int base) {
    int need = sm_line_h() + sm_sub_line_h() + dk_s(12);
    int h = dk_s(base);
    return h > need ? h : need;
}

static void sm_calc_pos(int sw, int sh, int mw, int mh, int from_top,
                        int *out_x, int *out_y) {
    int x, y;
    int pad = dk_s(6);
    if (from_top) {
        x = dk_s(12);
        y = tb_topbar_height() + dk_s(6);
    } else {
        x = (sw - mw) / 2;
        y = sh - TB_BH - TB_Y_OFF - mh - dk_s(10);
    }
    if (x + mw > sw - pad) x = sw - mw - pad;
    if (x < pad) x = pad;
    if (y + mh > sh - pad) y = sh - mh - pad;
    if (y < pad) y = pad;
    if (out_x) *out_x = x;
    if (out_y) *out_y = y;
}

static void sm_style_pill_btn(lv_obj_t *b, uint32_t bg, uint32_t hov,
                              uint32_t border, int radius) {
    int light_ui = adl_light() || adl_contrast();
    int solid = light_ui || (bg == ADL_ACCENT);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(b, radius, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, solid ? LV_OPA_COVER : 22, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(hov), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(b, solid ? LV_OPA_COVER : ((hov == bg) ? 40 : 210), LV_STATE_HOVERED);
    lv_obj_set_style_bg_color(b, lv_color_hex(SM_CARD_PRS), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, light_ui ? LV_OPA_COVER : 56, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(border), 0);
    lv_obj_set_style_border_opa(b, (light_ui || border == ADL_ACCENT) ? LV_OPA_60 : 30, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(light_ui ? ADL_ACCENT : 0xFFFFFFu), LV_STATE_HOVERED);
    lv_obj_set_style_border_opa(b, light_ui ? LV_OPA_70 : 62, LV_STATE_HOVERED);
    lv_obj_set_style_border_color(b, lv_color_hex(ADL_ACCENT), LV_STATE_PRESSED);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
}

void start_menu_anim_cb(void *var, int32_t value) {
    lv_obj_set_y((lv_obj_t *)var, value);
}

static void sm_opa_anim_cb(void *var, int32_t value) {
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)value, 0);
}

static void sm_close(void) {
    if (!g_start_menu) return;
    lv_anim_delete(g_start_menu, NULL);
    lv_obj_set_style_opa(g_start_menu, LV_OPA_COVER, 0);
    s_sm_from_top = -1;
    if (s_sm_search) lv_textarea_set_text(s_sm_search, "");
    lv_obj_add_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN);
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp && s_sm_group && lv_indev_get_group(kp) == s_sm_group)
        lv_indev_set_group(kp, s_sm_prev_group);
}

static void sm_open(int from_top) {
    if (!g_start_menu) return;
    from_top = from_top ? 1 : 0;
    s_sm_from_top = from_top;
    lv_anim_delete(g_start_menu, NULL);

    int sw = g_asi->gfx->width();
    int sh = g_asi->gfx->height();
    int mw = lv_obj_get_width(g_start_menu);
    int mh = lv_obj_get_height(g_start_menu);
    int target_x, target_y;
    sm_calc_pos(sw, sh, mw, mh, from_top, &target_x, &target_y);

    lv_obj_remove_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN);
    sm_refresh_recents();
    if (s_sm_search) {
        lv_textarea_set_text(s_sm_search, "");
        sm_rebuild_results("");
        lv_indev_t *kp = lv_port_get_keypad();
        s_sm_prev_group = kp ? lv_indev_get_group(kp) : 0;
        if (kp && s_sm_group) {
            lv_group_remove_all_objs(s_sm_group);
            lv_group_add_obj(s_sm_group, s_sm_search);
            lv_indev_set_group(kp, s_sm_group);
            lv_group_focus_obj(s_sm_search);
        }
    }
    lv_obj_set_x(g_start_menu, target_x);
    lv_obj_move_foreground(g_start_menu); /* pencerelerin ustunde */

    if (g_reduce_motion) {
        lv_obj_set_y(g_start_menu, target_y);
        lv_obj_set_style_opa(g_start_menu, LV_OPA_COVER, 0);
        return;
    }

    int start_y = from_top ? (target_y - dk_s(18)) : (target_y + dk_s(18));
    lv_obj_set_y(g_start_menu, start_y);
    lv_obj_set_style_opa(g_start_menu, LV_OPA_TRANSP, 0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_start_menu);
    lv_anim_set_values(&a, start_y, target_y);
    lv_anim_set_duration(&a, 210);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&a, start_menu_anim_cb);
    lv_anim_start(&a);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, g_start_menu);
    lv_anim_set_values(&ao, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&ao, 140);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ao, sm_opa_anim_cb);
    lv_anim_start(&ao);
}

/* Asistan panelini acar (menuyu kapatir). */
static void assistant_btn_cb(lv_event_t *e) {
    (void)e;
    sm_close();
    assistant_toggle();
}

/* Kilitle dugmesi — oturum kilit ekranini acar. */
static void lock_btn_cb(lv_event_t *e) {
    (void)e;
    sm_close();
    arctian_shell_lock_screen();
}

void toggle_start_menu_at(int from_top) {
    if (!g_start_menu) return;
    from_top = from_top ? 1 : 0;
    if (lv_obj_has_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN) || s_sm_from_top != from_top)
        sm_open(from_top);
    else
        sm_close();
}

void toggle_start_menu(void) {
    int from_top = (tb_topbar_is_visible() && !tb_peek_active()) ? 1 : 0;
    toggle_start_menu_at(from_top);
}

static void sm_launch_idx(int idx);

/* Dock arama kutusu icin — menuyu ACAR ama klavye odagini CALMAZ. */
void startmenu_search_live(const char *q) {
    if (!g_start_menu) return;
    int sw = g_asi->gfx->width();
    int sh = g_asi->gfx->height();
    int mw = lv_obj_get_width(g_start_menu);
    int mh = lv_obj_get_height(g_start_menu);
    int target_x, target_y;
    sm_calc_pos(sw, sh, mw, mh, 0, &target_x, &target_y);

    if (lv_obj_has_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN) || s_sm_from_top != 0) {
        lv_anim_delete(g_start_menu, NULL);
        lv_obj_set_style_opa(g_start_menu, LV_OPA_COVER, 0);
        s_sm_from_top = 0;
        lv_obj_remove_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN);
        sm_refresh_recents();
        lv_obj_set_x(g_start_menu, target_x);
        lv_obj_set_y(g_start_menu, target_y);
        lv_obj_move_foreground(g_start_menu);
    }
    if (!s_sm_search) return;
    if (!s_eq(lv_textarea_get_text(s_sm_search), q ? q : ""))
        lv_textarea_set_text(s_sm_search, q ? q : "");
    sm_rebuild_results(q ? q : "");
}

/* Ilk sonucu ac (dock kutusunda Enter). Sonuc yoksa hicbir sey yapmaz. */
int startmenu_launch_first(void) {
    if (s_sm_first < 0) return 0;
    sm_launch_idx(s_sm_first);
    return 1;
}

/* Menu acik mi? */
int startmenu_is_open(void) {
    return g_start_menu && !lv_obj_has_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN);
}

void start_btn_cb(lv_event_t *e) {
    int from_top = e ? (int)(intptr_t)lv_event_get_user_data(e) : 0;
    toggle_start_menu_at(from_top);
}

static char sm_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int sm_ci_has(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return 0;
    for (const char *p = hay; *p; p++) {
        const char *h = p, *n = needle;
        while (*h && *n && sm_lower(*h) == sm_lower(*n)) { h++; n++; }
        if (!*n) return 1;
    }
    return 0;
}

static void sm_launch_idx(int idx) {
    if (idx < 0) return;
    sm_close();
    open_registry_app(idx);
}

static void sm_result_cb(lv_event_t *e) {
    sm_launch_idx((int)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *sm_result_row(lv_obj_t *parent, int idx, const arctian_app_t *a) {
    int rh = sm_row_h(52);
    int lh = sm_line_h();
    int slh = sm_sub_line_h();
    int text_x = dk_s(56);
    int text_w = s_sm_mw - 2 * s_sm_pad_x - text_x - dk_s(14);
    if (text_w < 80) text_w = 80;

    int light_ui = adl_light() || adl_contrast();
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(r, LV_PCT(100), rh);
    lv_obj_set_style_radius(r, dk_s(18), 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(SM_CARD), 0);
    lv_obj_set_style_bg_opa(r, light_ui ? LV_OPA_COVER : 22, 0);
    lv_obj_set_style_border_width(r, 1, 0);
    lv_obj_set_style_border_color(r, lv_color_hex(SM_BORDER), 0);
    lv_obj_set_style_border_opa(r, light_ui ? LV_OPA_50 : 26, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(SM_CARD_HOV), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(r, light_ui ? LV_OPA_COVER : 40, LV_STATE_HOVERED);
    lv_obj_set_style_border_color(r, lv_color_hex(light_ui ? ADL_ACCENT : 0xFFFFFFu), LV_STATE_HOVERED);
    lv_obj_set_style_border_opa(r, light_ui ? LV_OPA_70 : 62, LV_STATE_HOVERED);
    lv_obj_set_style_bg_color(r, lv_color_hex(SM_CARD_PRS), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, light_ui ? LV_OPA_COVER : 56, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(r, lv_color_hex(ADL_ACCENT), LV_STATE_PRESSED);
    lv_obj_set_style_border_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, sm_result_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);

    int isz = dk_s(30);
    if (isz < 22) isz = 22;
    lv_obj_t *ic = make_app_icon(r, a, isz);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, dk_s(12), 0);

    int block_h = lh + slh + 2;
    int ty = (rh - block_h) / 2;
    if (ty < 2) ty = 2;

    lv_obj_t *t = label(r, a->title, SM_TEXT);
    lv_obj_set_size(t, text_w, lh + 1);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(t, text_x, ty);

    lv_obj_t *c = label(r, a->category[0] ? a->category : "Uygulama", SM_MUTED);
    lv_obj_set_style_text_font(c, sm_sub_font(), 0);
    lv_obj_set_size(c, text_w, slh + 1);
    lv_label_set_long_mode(c, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(c, text_x, ty + lh + 2);
    return r;
}

static void sm_rebuild_results(const char *q) {
    if (!s_sm_results) return;
    lv_obj_clean(s_sm_results);
    s_sm_first = -1;

    if (!q || !*q) {
        lv_obj_add_flag(s_sm_results, LV_OBJ_FLAG_HIDDEN);
        if (s_sm_all) lv_obj_add_flag(s_sm_all, LV_OBJ_FLAG_HIDDEN);
        if (s_sm_browse) lv_obj_remove_flag(s_sm_browse, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (s_sm_browse) lv_obj_add_flag(s_sm_browse, LV_OBJ_FLAG_HIDDEN);
    if (s_sm_all) lv_obj_add_flag(s_sm_all, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_sm_results, LV_OBJ_FLAG_HIDDEN);

    int rows = 0;
    for (int i = 0; i < app_total(); i++) {
        const arctian_app_t *a = app_get(i);
        if (!a || (a->flags & ARCTIAN_APP_NO_DESKTOP)) continue;
        if (!sm_ci_has(a->title, q) && !sm_ci_has(a->name, q) &&
            !sm_ci_has(a->category, q)) continue;
        sm_result_row(s_sm_results, i, a);
        if (s_sm_first < 0) s_sm_first = i;
        rows++;
    }

    if (rows == 0) {
        lv_obj_t *l = label(s_sm_results, "Sonuç bulunamadı", SM_MUTED);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(l, LV_PCT(100));
        lv_obj_set_style_pad_top(l, dk_s(28), 0);
    }
}

static const char *sm_cat_key(int i) {
    static const char *k[6] = { "", "Araclar", "Ag", "Medya", "Sistem", "Mağaza" };
    return (i >= 0 && i < 6) ? k[i] : "";
}

static void sm_all_style_tabs(void) {
    int light_ui = adl_light() || adl_contrast();
    for (int i = 0; i < 6; i++) {
        if (!s_sm_tabs[i]) continue;
        int act = (i == s_sm_cat);
        lv_obj_set_style_bg_color(s_sm_tabs[i],
            lv_color_hex(act ? ADL_ACCENT : SM_CARD), 0);
        lv_obj_set_style_bg_opa(s_sm_tabs[i],
            (act || light_ui) ? LV_OPA_COVER : 22, 0);
        lv_obj_set_style_bg_color(s_sm_tabs[i],
            lv_color_hex(act ? ADL_ACCENT : SM_CARD_HOV), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(s_sm_tabs[i],
            (act || light_ui) ? LV_OPA_COVER : 40, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(s_sm_tabs[i],
            lv_color_hex(act ? ADL_ACCENT : SM_BORDER), 0);
        lv_obj_set_style_border_opa(s_sm_tabs[i],
            act ? LV_OPA_COVER : (light_ui ? LV_OPA_60 : 30), 0);
        if (s_sm_tab_lbls[i]) {
            lv_obj_set_style_text_color(s_sm_tab_lbls[i],
                lv_color_hex(act ? 0xFFFFFFu : SM_MUTED), 0);
        }
    }
}

static void sm_all_rebuild(void) {
    if (!s_sm_all_list) return;
    lv_obj_clean(s_sm_all_list);
    s_sm_all_rown = 0;
    const char *key = sm_cat_key(s_sm_cat);
    for (int i = 0; i < app_total(); i++) {
        const arctian_app_t *a = app_get(i);
        if (!a || (a->flags & ARCTIAN_APP_NO_DESKTOP)) continue;
        if (key[0]) {
            if (s_sm_cat == 5) {
                if (!sm_ci_has(a->category, "Mağaza") &&
                    !sm_ci_has(a->category, "Magaza"))
                    continue;
            } else if (!sm_ci_has(a->category, key)) {
                continue;
            }
        }
        sm_result_row(s_sm_all_list, i, a);
        /* Sag tik menusu icin satir -> uygulama eslesmesi */
        if (s_sm_all_rown < SM_ALL_MAX) s_sm_all_idx[s_sm_all_rown++] = i;
    }
    sm_all_style_tabs();
}

/* "Tumu" listesinde (mx,my) noktasindaki satirin uygulama indeksi. */
int sm_all_hit(int mx, int my) {
    if (!s_sm_all_list || !s_sm_all) return -1;
    if (lv_obj_has_flag(s_sm_all, LV_OBJ_FLAG_HIDDEN)) return -1;
    uint32_t n = lv_obj_get_child_count(s_sm_all_list);
    if (n > (uint32_t)s_sm_all_rown) n = (uint32_t)s_sm_all_rown;
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *r = lv_obj_get_child(s_sm_all_list, (int32_t)i);
        if (!r) continue;
        lv_area_t ar;
        lv_obj_get_coords(r, &ar);
        if (mx < ar.x1 || mx > ar.x2 || my < ar.y1 || my > ar.y2) continue;
        return s_sm_all_idx[i];
    }
    return -1;
}

static void sm_all_cat_cb(lv_event_t *e) {
    s_sm_cat = (int)(intptr_t)lv_event_get_user_data(e);
    sm_all_rebuild();
}

static void sm_all_open_cb(lv_event_t *e) {
    (void)e;
    if (s_sm_browse) lv_obj_add_flag(s_sm_browse, LV_OBJ_FLAG_HIDDEN);
    if (s_sm_results) lv_obj_add_flag(s_sm_results, LV_OBJ_FLAG_HIDDEN);
    if (s_sm_all) lv_obj_remove_flag(s_sm_all, LV_OBJ_FLAG_HIDDEN);
    sm_all_rebuild();
}

static void sm_all_back_cb(lv_event_t *e) {
    (void)e;
    if (s_sm_all) lv_obj_add_flag(s_sm_all, LV_OBJ_FLAG_HIDDEN);
    if (s_sm_results) lv_obj_add_flag(s_sm_results, LV_OBJ_FLAG_HIDDEN);
    if (s_sm_browse) lv_obj_remove_flag(s_sm_browse, LV_OBJ_FLAG_HIDDEN);
}

static void sm_search_cb(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    sm_rebuild_results(lv_textarea_get_text(ta));
}

static void sm_search_ready_cb(lv_event_t *e) {
    (void)e;
    sm_launch_idx(s_sm_first);
}

static void sm_search_key_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CANCEL) {
        sm_close();
        return;
    }
    if (code == LV_EVENT_KEY) {
        uint32_t k = lv_event_get_key(e);
        if (k == LV_KEY_ESC) sm_close();
    }
}

/* Dock arama kutusundan canli arama. */
void startmenu_filter(const char *q) {
    if (!q) q = "";
    if (g_start_menu && lv_obj_has_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN))
        sm_open(0);
    if (!s_sm_search) return;
    lv_textarea_set_text(s_sm_search, q);
    sm_rebuild_results(q);
}

void sm_item_cb(lv_event_t *e) {
    const char *title = (const char *)lv_event_get_user_data(e);
    sm_close();
    open_app(title);
}

lv_obj_t *sm_card(lv_obj_t *parent, int x, int y, int w, int h, int radius) {
    int light_ui = adl_light() || adl_contrast();
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(c, radius, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(SM_CARD), 0);
    lv_obj_set_style_bg_opa(c, light_ui ? LV_OPA_COVER : 22, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(SM_BORDER), 0);
    lv_obj_set_style_border_opa(c, light_ui ? LV_OPA_40 : 26, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(SM_CARD_HOV), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(c, light_ui ? LV_OPA_COVER : 40, LV_STATE_HOVERED);
    lv_obj_set_style_border_color(c, lv_color_hex(light_ui ? ADL_ACCENT : 0xFFFFFFu), LV_STATE_HOVERED);
    lv_obj_set_style_border_opa(c, light_ui ? LV_OPA_70 : 62, LV_STATE_HOVERED);
    lv_obj_set_style_bg_color(c, lv_color_hex(SM_CARD_PRS), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(c, light_ui ? LV_OPA_COVER : 56, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(c, lv_color_hex(ADL_ACCENT), LV_STATE_PRESSED);
    lv_obj_set_style_border_opa(c, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_size(c, w, h);
    lv_obj_set_pos(c, x, y);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    return c;
}

void sm_pinned(lv_obj_t *parent, int x, int y, int w, int h,
               const arctian_app_t *app, const char *svg,
               const char *text, lv_event_cb_t cb, const void *ud) {
    lv_obj_t *t = sm_card(parent, x, y, w, h, dk_s(20));

    int icon_sz = dk_s(32);
    if (icon_sz < 24) icon_sz = 24;
    int icon_y = dk_s(12);

    /* Sabit 32x32 (olcekli) ust ikon konteyneri: etiket asla yukari tasamaz */
    lv_obj_t *ic_box = lv_obj_create(t);
    lv_obj_remove_style_all(ic_box);
    lv_obj_remove_flag(ic_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(ic_box, icon_sz, icon_sz);
    lv_obj_align(ic_box, LV_ALIGN_TOP_MID, 0, icon_y);

    lv_obj_t *ic = app ? make_app_icon(ic_box, app, icon_sz)
                       : make_icon(ic_box, svg ? svg : "", icon_sz);
    if (ic) {
        lv_obj_remove_flag(ic, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(ic);
    }

    lv_font_t *tf = sm_tile_font();
    int tlh = sm_font_lh(tf, 16);
    int lbl_y = icon_y + icon_sz + dk_s(8);
    int lbl_w = w - dk_s(12);
    if (lbl_w < 36) lbl_w = w - 6;
    int max_2lines = 2 * tlh + 2;
    int lbl_h = h - lbl_y - dk_s(4);
    if (lbl_h > max_2lines) lbl_h = max_2lines;
    if (lbl_h < tlh) lbl_h = tlh;

    lv_obj_t *l = label(t, text, SM_TEXT);
    lv_obj_set_style_text_font(l, tf, 0);
    lv_obj_set_size(l, lbl_w, lbl_h);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, lbl_y);

    lv_obj_add_event_cb(t, cb, LV_EVENT_CLICKED, (void *)ud);
    if (app && s_sm_n < SM_TILE_MAX) {
        s_sm_tiles[s_sm_n] = t;
        s_sm_apps[s_sm_n] = app;
        s_sm_n++;
    }
}

void sm_rec(lv_obj_t *parent, int x, int y, int w,
            const char *svg, const char *name, const char *sub) {
    int rh = sm_row_h(48);
    int lh = sm_line_h();
    int slh = sm_sub_line_h();
    int text_x = dk_s(44);
    int text_w = w - text_x - dk_s(10);
    if (text_w < 40) text_w = w - 40;

    lv_obj_t *r = sm_card(parent, x, y, w, rh, dk_s(18));
    int isz = dk_s(22);
    if (isz < 18) isz = 18;
    lv_obj_t *ic = make_icon(r, svg, isz);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, dk_s(12), 0);

    int block_h = lh + slh + 2;
    int ty = (rh - block_h) / 2;
    if (ty < 2) ty = 2;

    lv_obj_t *l = label(r, name, SM_TEXT);
    lv_obj_set_size(l, text_w, lh + 1);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(l, text_x, ty);

    lv_obj_t *s = label(r, sub, SM_MUTED);
    lv_obj_set_style_text_font(s, sm_sub_font(), 0);
    lv_obj_set_size(s, text_w, slh + 1);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(s, text_x, ty + lh + 2);
}

lv_obj_t *sm_header(lv_obj_t *parent, int x, int y, const char *text) {
    lv_obj_t *l = label(parent, text, SM_TEXT);
    lv_obj_set_style_text_font(l, sm_hdr_font(), 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

static void sm_search_focus_cb(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    lv_obj_t *pill = lv_obj_get_parent(ta);
    lv_event_code_t c = lv_event_get_code(e);
    int foc = (c == LV_EVENT_FOCUSED);
    int light_ui = adl_light() || adl_contrast();
    lv_obj_set_style_border_color(pill,
        lv_color_hex(foc ? ADL_ACCENT : SM_BORDER), 0);
    lv_obj_set_style_border_opa(pill, foc ? LV_OPA_COVER : (light_ui ? LV_OPA_80 : 41), 0);
}

void sm_search_bar(lv_obj_t *parent, int mw) {
    int pad_x = s_sm_pad_x;
    int sh = dk_s(40);
    int min_sh = sm_line_h() + 10;
    if (sh < min_sh) sh = min_sh;
    int light_ui = adl_light() || adl_contrast();

    lv_obj_t *search = lv_obj_create(parent);
    lv_obj_remove_style_all(search);
    lv_obj_set_style_bg_color(search, lv_color_hex(SM_SEARCH_BG), 0);
    lv_obj_set_style_bg_opa(search, light_ui ? LV_OPA_COVER : 148, 0);
    lv_obj_set_style_bg_color(search, lv_color_hex(SM_SEARCH_HOV), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(search, light_ui ? LV_OPA_COVER : 185, LV_STATE_HOVERED);
    lv_obj_set_style_radius(search, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(search, 1, 0);
    lv_obj_set_style_border_color(search, lv_color_hex(SM_BORDER), 0);
    lv_obj_set_style_border_opa(search, light_ui ? LV_OPA_80 : 41, 0);
    lv_obj_set_size(search, mw - 2 * pad_x, sh);
    lv_obj_set_pos(search, pad_x, dk_s(16));
    lv_obj_remove_flag(search, LV_OBJ_FLAG_SCROLLABLE);

    int isz = dk_s(18);
    if (isz < 14) isz = 14;
    lv_obj_t *sic = make_icon(search, SVG_DK_SEARCH, isz);
    lv_obj_align(sic, LV_ALIGN_LEFT_MID, dk_s(14), 0);

    lv_obj_t *ta = lv_textarea_create(search);
    lv_obj_remove_style_all(ta);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, 32);
    lv_textarea_set_placeholder_text(ta, "Uygulama veya kategori ara...");
    lv_obj_set_style_bg_opa(ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(SM_TEXT), 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(SM_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_font(ta, adl_font(), 0);
    lv_obj_set_style_pad_all(ta, 0, 0);
    lv_obj_set_height(ta, LV_SIZE_CONTENT);
    lv_obj_set_width(ta, mw - 2 * pad_x - dk_s(52));
    lv_obj_align(ta, LV_ALIGN_LEFT_MID, dk_s(40), 0);
    lv_obj_add_event_cb(ta, sm_search_cb, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(ta, sm_search_ready_cb, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(ta, sm_search_focus_cb, LV_EVENT_FOCUSED, 0);
    lv_obj_add_event_cb(ta, sm_search_focus_cb, LV_EVENT_DEFOCUSED, 0);
    lv_obj_add_event_cb(ta, sm_search_key_cb, LV_EVENT_KEY, 0);
    lv_obj_add_event_cb(ta, sm_search_key_cb, LV_EVENT_CANCEL, 0);
    s_sm_search = ta;
}

static int sm_rec_skip_name(const char *nm) {
    if (!nm || !nm[0] || nm[0] == '.') return 1;
    if (has_suffix_ci(nm, ".cfg") || has_suffix_ci(nm, ".log") ||
        has_suffix_ci(nm, ".dpk") || has_suffix_ci(nm, ".wp") ||
        has_suffix_ci(nm, ".elf") || has_suffix_ci(nm, ".ttf") ||
        has_suffix_ci(nm, ".pem") || has_suffix_ci(nm, ".wlf"))
        return 1;
    return 0;
}

static void sm_rec_click_cb(lv_event_t *e) {
    int slot = (int)(intptr_t)lv_event_get_user_data(e);
    if (slot < 0 || slot >= SM_REC_MAX || !s_sm_rec_paths[slot][0]) return;
    sm_close();
    arctian_shell_open_file(s_sm_rec_paths[slot]);
}

static void sm_refresh_recents(void) {
    if (!s_sm_rec_box) return;
    lv_obj_clean(s_sm_rec_box);
    for (int i = 0; i < SM_REC_MAX; i++) s_sm_rec_paths[i][0] = 0;

    int box_w = lv_obj_get_width(s_sm_rec_box);
    int box_h = lv_obj_get_height(s_sm_rec_box);
    if (box_w <= 0) box_w = s_sm_rec_w;
    if (box_h <= 0) box_h = s_sm_rec_h;
    int rh = sm_row_h(48);
    int cgap = dk_s(10);
    int rgap = dk_s(8);
    int col_w = (box_w - cgap) / 2;
    int max_rows = (box_h >= 2 * rh + rgap) ? 2 : 1;
    int max_items = max_rows * 2;
    if (max_items > SM_REC_MAX) max_items = SM_REC_MAX;

    static const char *const dirs[4] = {
        "C:/belgeler", "C:/indirilenler", "C:/masaustu", "C:"
    };
    static const char *const dlabels[4] = {
        "Belgeler", "İndirilenler", "Masaüstü", "C:/"
    };

    int found = 0;
    if (g_asi && g_asi->fs && g_asi->fs->count_dir && g_asi->fs->list_dir) {
        for (int d = 0; d < 4 && found < max_items; d++) {
            int n = g_asi->fs->count_dir(dirs[d]);
            for (int i = 0; i < n && found < max_items; i++) {
                char nm[64];
                int isd = 0;
                if (g_asi->fs->list_dir(dirs[d], i, nm, sizeof(nm), &isd) != 0) continue;
                if (isd || sm_rec_skip_name(nm)) continue;

                int p = 0;
                for (int k = 0; dirs[d][k] && p < 125; k++) s_sm_rec_paths[found][p++] = dirs[d][k];
                if (p > 0 && s_sm_rec_paths[found][p - 1] != '/') s_sm_rec_paths[found][p++] = '/';
                for (int k = 0; nm[k] && p < 127; k++) s_sm_rec_paths[found][p++] = nm[k];
                s_sm_rec_paths[found][p] = 0;

                int col = found % 2;
                int row = found / 2;
                int rx = col * (col_w + cgap);
                int ry = row * (rh + rgap);
                sm_rec(s_sm_rec_box, rx, ry, col_w, SVG_FILE, nm, dlabels[d]);
                lv_obj_t *card = lv_obj_get_child(s_sm_rec_box,
                    (int32_t)(lv_obj_get_child_count(s_sm_rec_box) - 1u));
                if (card) lv_obj_add_event_cb(card, sm_rec_click_cb, LV_EVENT_CLICKED,
                                              (void *)(intptr_t)found);
                found++;
            }
        }
    }

    if (found == 0) {
        sm_rec(s_sm_rec_box, 0, 0, box_w, SVG_FILE,
               "Henüz belge yok", "Belgeler veya İndirilenler boş");
    }
}

/* ---------------- Baslat menusu ---------------- */
void build_start_menu(lv_obj_t *scr) {
    int sw = g_asi->gfx->width();
    int sh = g_asi->gfx->height();

    int pad_x = dk_s(22);
    if (pad_x < 14) pad_x = 14;
    s_sm_pad_x = pad_x;

    int lh = sm_line_h();
    int slh = sm_sub_line_h();
    int hdr_lh = sm_font_lh(sm_hdr_font(), 20);

    int search_y = dk_s(16);
    int search_h = dk_s(40);
    if (search_h < lh + 10) search_h = lh + 10;
    int by = search_y + search_h + dk_s(14);

    int footer_h = dk_s(60);
    int min_footer_h = lh + slh + dk_s(16);
    if (footer_h < min_footer_h) footer_h = min_footer_h;

    int hdr_h = dk_s(26);
    if (hdr_h < hdr_lh + 4) hdr_h = hdr_lh + 4;
    int grid_y = hdr_h + dk_s(8);

    /* 4x2 sabitlenmis karo geometrisi: ikon ile 2 satirlik etiket asla cakismaz */
    int icon_sz = dk_s(32);
    if (icon_sz < 24) icon_sz = 24;
    int icon_y = dk_s(12);
    int tlh = sm_font_lh(sm_tile_font(), 16);
    int lbl_y = icon_y + icon_sz + dk_s(8);
    int min_th = lbl_y + 2 * tlh + 2 + dk_s(4);
    int th = dk_s(88);
    if (th < min_th) th = min_th;

    int tgap_x = dk_s(10);
    int tgap_y = dk_s(10);
    int rec_rh = sm_row_h(48);
    int min_bh = grid_y + SM_PINNED_ROWS * th + tgap_y +
                 dk_s(10) + 1 + dk_s(10) + hdr_h + dk_s(6) + rec_rh + dk_s(6);

    int mw = dk_s(620);
    int mh = dk_s(520);
    if (mh < by + min_bh + footer_h) mh = by + min_bh + footer_h;

    int max_w = sw - 40;
    int max_h = sh - 120;
    if (max_w < 280) max_w = sw;
    if (max_h < 280) max_h = sh;
    if (mw > max_w) mw = max_w;
    if (mh > max_h) mh = max_h;
    s_sm_mw = mw;

    for (int i = 0; i < SM_TILE_MAX; i++) { s_sm_tiles[i] = 0; s_sm_apps[i] = 0; }
    for (int i = 0; i < 6; i++) { s_sm_tabs[i] = 0; s_sm_tab_lbls[i] = 0; }
    s_sm_n = 0;

    int light_ui_shell = adl_light() || adl_contrast();
    g_start_menu = lv_obj_create(scr);
    base_obj(g_start_menu, SM_BG, dk_s(28), SM_BORDER);
    lv_obj_set_style_bg_opa(g_start_menu, adl_contrast() ? 255 : (light_ui_shell ? 236 : 212), 0);
    lv_obj_set_style_border_width(g_start_menu, 1, 0);
    lv_obj_set_style_border_opa(g_start_menu, light_ui_shell ? 160 : 41, 0);
    lv_obj_set_style_clip_corner(g_start_menu, true, 0);
    lv_obj_set_style_shadow_width(g_start_menu, dk_s(28), 0);
    lv_obj_set_style_shadow_color(g_start_menu, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(g_start_menu, 112, 0);
    lv_obj_set_style_shadow_ofs_y(g_start_menu, dk_s(8), 0);
    lv_obj_set_size(g_start_menu, mw, mh);
    s_sm_from_top = -1;
    {
        int init_x, init_y;
        sm_calc_pos(sw, sh, mw, mh, 0, &init_x, &init_y);
        lv_obj_set_pos(g_start_menu, init_x, init_y);
    }
    lv_obj_set_style_pad_all(g_start_menu, 0, 0);

    sm_search_bar(g_start_menu, mw);

    int bh = mh - by - footer_h;

    s_sm_browse = lv_obj_create(g_start_menu);
    lv_obj_remove_style_all(s_sm_browse);
    lv_obj_remove_flag(s_sm_browse, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_sm_browse, mw, bh);
    lv_obj_set_pos(s_sm_browse, 0, by);

    s_sm_results = lv_obj_create(g_start_menu);
    lv_obj_remove_style_all(s_sm_results);
    lv_obj_set_size(s_sm_results, mw, bh);
    lv_obj_set_pos(s_sm_results, 0, by);
    lv_obj_set_flex_flow(s_sm_results, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(s_sm_results, dk_s(4), 0);
    lv_obj_set_style_pad_bottom(s_sm_results, dk_s(8), 0);
    lv_obj_set_style_pad_left(s_sm_results, pad_x, 0);
    lv_obj_set_style_pad_right(s_sm_results, pad_x, 0);
    lv_obj_set_style_pad_row(s_sm_results, dk_s(8), 0);
    lv_obj_add_flag(s_sm_results, LV_OBJ_FLAG_HIDDEN);

    s_sm_all = lv_obj_create(g_start_menu);
    lv_obj_remove_style_all(s_sm_all);
    lv_obj_remove_flag(s_sm_all, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_sm_all, mw, bh);
    lv_obj_set_pos(s_sm_all, 0, by);
    lv_obj_add_flag(s_sm_all, LV_OBJ_FLAG_HIDDEN);

    sm_header(s_sm_all, pad_x, 0, "Tüm Uygulamalar");
    int pill_h = slh + dk_s(8);
    if (pill_h < dk_s(26)) pill_h = dk_s(26);
    lv_obj_t *backb = lv_obj_create(s_sm_all);
    sm_style_pill_btn(backb, SM_CARD, SM_CARD_HOV, SM_BORDER, LV_RADIUS_CIRCLE);
    lv_obj_set_size(backb, LV_SIZE_CONTENT, pill_h);
    lv_obj_set_style_pad_left(backb, dk_s(12), 0);
    lv_obj_set_style_pad_right(backb, dk_s(12), 0);
    lv_obj_align(backb, LV_ALIGN_TOP_RIGHT, -pad_x, 0);
    lv_obj_t *backl = label(backb, "< Geri", SM_TEXT);
    lv_obj_set_style_text_font(backl, sm_sub_font(), 0);
    lv_obj_center(backl);
    lv_obj_add_event_cb(backb, sm_all_back_cb, LV_EVENT_CLICKED, 0);

    static const char *tabn[6] = { "Tümü", "Araçlar", "Ağ", "Medya", "Sistem", "Mağaza" };
    int tab_y = pill_h + dk_s(8);
    int tab_h = slh + dk_s(10);
    int tab_gap = dk_s(6);
    int tabw = (mw - 2 * pad_x - tab_gap * 5) / 6;
    for (int i = 0; i < 6; i++) {
        lv_obj_t *b = lv_obj_create(s_sm_all);
        sm_style_pill_btn(b, i == 0 ? ADL_ACCENT : SM_CARD,
                          i == 0 ? ADL_ACCENT : SM_CARD_HOV,
                          i == 0 ? ADL_ACCENT : SM_BORDER, LV_RADIUS_CIRCLE);
        lv_obj_set_size(b, tabw, tab_h);
        lv_obj_set_pos(b, pad_x + i * (tabw + tab_gap), tab_y);
        lv_obj_t *l = label(b, tabn[i], i == 0 ? 0xFFFFFFu : SM_MUTED);
        lv_obj_set_style_text_font(l, sm_sub_font(), 0);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, sm_all_cat_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_sm_tabs[i] = b;
        s_sm_tab_lbls[i] = l;
    }

    int list_y = tab_y + tab_h + dk_s(10);
    s_sm_all_list = lv_obj_create(s_sm_all);
    lv_obj_remove_style_all(s_sm_all_list);
    lv_obj_set_size(s_sm_all_list, mw, bh - list_y);
    lv_obj_set_pos(s_sm_all_list, 0, list_y);
    lv_obj_set_flex_flow(s_sm_all_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(s_sm_all_list, pad_x, 0);
    lv_obj_set_style_pad_right(s_sm_all_list, pad_x, 0);
    lv_obj_set_style_pad_bottom(s_sm_all_list, dk_s(8), 0);
    lv_obj_set_style_pad_row(s_sm_all_list, dk_s(8), 0);
    s_sm_cat = 0;

    /* Sabitlenmis baslik + "Tum uygulamalar  >" hap dugmesi */
    sm_header(s_sm_browse, pad_x, dk_s(2), "Sabitlenmiş");

    lv_obj_t *allb = lv_obj_create(s_sm_browse);
    sm_style_pill_btn(allb, SM_CARD, SM_CARD_HOV, SM_BORDER, LV_RADIUS_CIRCLE);
    lv_obj_set_size(allb, LV_SIZE_CONTENT, pill_h);
    lv_obj_set_style_pad_left(allb, dk_s(12), 0);
    lv_obj_set_style_pad_right(allb, dk_s(12), 0);
    lv_obj_align(allb, LV_ALIGN_TOP_RIGHT, -pad_x, 0);
    lv_obj_t *alll = label(allb, "Tüm uygulamalar  >", SM_TEXT);
    lv_obj_set_style_text_font(alll, sm_sub_font(), 0);
    lv_obj_center(alll);
    lv_obj_add_event_cb(allb, sm_all_open_cb, LV_EVENT_CLICKED, 0);

    /* 4x2 Sabitlenmis uygulamalar izgarasi */
    int tw = (mw - 2 * pad_x - (SM_PINNED_COLS - 1) * tgap_x) / SM_PINNED_COLS;
    if (app_total() > 0) {
        tb_pins_load();
        int shown_idx[SM_PINNED_MAX];
        int n = 0;
        for (int p = 0; p < g_tb_pin_n && n < SM_PINNED_MAX; p++) {
            int ai = app_idx_by_name(g_tb_pins[p]);
            if (ai < 0) continue;
            const arctian_app_t *pa = app_get(ai);
            if (!pa || (pa->flags & ARCTIAN_APP_NO_DESKTOP)) continue;
            int dup = 0;
            for (int k = 0; k < n; k++) if (shown_idx[k] == ai) { dup = 1; break; }
            if (dup) continue;
            shown_idx[n++] = ai;
        }
        for (int i = 0; i < app_total() && n < SM_PINNED_MAX; i++) {
            const arctian_app_t *a = app_get(i);
            if (!a || (a->flags & ARCTIAN_APP_NO_DESKTOP)) continue;
            int dup = 0;
            for (int k = 0; k < n; k++) if (shown_idx[k] == i) { dup = 1; break; }
            if (!dup) shown_idx[n++] = i;
        }
        for (int i = 0; i < n; i++) {
            int ai = shown_idx[i];
            const arctian_app_t *a = app_get(ai);
            if (!a) continue;
            int col = i % SM_PINNED_COLS, row = i / SM_PINNED_COLS;
            sm_pinned(s_sm_browse, pad_x + col * (tw + tgap_x),
                      grid_y + row * (th + tgap_y),
                      tw, th, a, 0, a->title, reg_tile_cb, (void *)(intptr_t)ai);
        }
    } else {
        static const char *pinned_svg[SM_PINNED_MAX] = {
            SVG_TERMINAL, SVG_FOLDER, SVG_GLOBE, SVG_SETTINGS,
            SVG_MEDIA, SVG_NOTES, SVG_FILE, SVG_LOGO
        };
        static const char *pinned_label[SM_PINNED_MAX] = {
            "Terminal", "Dosya Yöneticisi", "Tarayıcı", "Ayarlar",
            "Medya Oynatıcı", "Not Defteri", "Belgeler", "Hakkında"
        };
        static const char *pinned_full[SM_PINNED_MAX] = {
            "Terminal", "Dosya Yöneticisi", "Tarayici", "Ayarlar",
            "Medya Oynatıcı", "Not Defteri", "Dosya Yöneticisi", "Ayarlar"
        };
        for (int i = 0; i < SM_PINNED_MAX; i++) {
            int col = i % SM_PINNED_COLS, row = i / SM_PINNED_COLS;
            sm_pinned(s_sm_browse, pad_x + col * (tw + tgap_x),
                      grid_y + row * (th + tgap_y),
                      tw, th, 0, pinned_svg[i], pinned_label[i],
                      sm_item_cb, pinned_full[i]);
        }
    }

    /* Bolum ayirici cizgisi */
    int div_y = grid_y + SM_PINNED_ROWS * th + tgap_y + dk_s(10);
    lv_obj_t *mdiv = lv_obj_create(s_sm_browse);
    lv_obj_remove_style_all(mdiv);
    lv_obj_set_style_bg_color(mdiv, lv_color_hex(SM_DIV), 0);
    lv_obj_set_style_bg_opa(mdiv, light_ui_shell ? 120 : 20, 0);
    lv_obj_set_size(mdiv, mw - 2 * pad_x, 1);
    lv_obj_set_pos(mdiv, pad_x, div_y);

    /* "Onerilen" (2 sutunlu son kullanilanlar) */
    int rec_hy = div_y + 1 + dk_s(10);
    sm_header(s_sm_browse, pad_x, rec_hy, "Önerilen");
    int rec_y = rec_hy + hdr_h + dk_s(4);
    int rec_bh = bh - rec_y - dk_s(4);
    if (rec_bh < rec_rh) rec_bh = rec_rh;

    s_sm_rec_w = mw - 2 * pad_x;
    s_sm_rec_h = rec_bh;
    s_sm_rec_box = lv_obj_create(s_sm_browse);
    lv_obj_remove_style_all(s_sm_rec_box);
    lv_obj_remove_flag(s_sm_rec_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_sm_rec_box, s_sm_rec_w, s_sm_rec_h);
    lv_obj_set_pos(s_sm_rec_box, pad_x, rec_y);
    sm_refresh_recents();

    /* Alt cubuk seridi + 1px ust cam cizgisi */
    lv_obj_t *footer = lv_obj_create(g_start_menu);
    lv_obj_remove_style_all(footer);
    lv_obj_remove_flag(footer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(footer, lv_color_hex(SM_FOOTER_BG), 0);
    lv_obj_set_style_bg_opa(footer, light_ui_shell ? 225 : 128, 0);
    lv_obj_set_style_border_side(footer, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(footer, 1, 0);
    lv_obj_set_style_border_color(footer, lv_color_hex(SM_FOOTER_TOP), 0);
    lv_obj_set_style_border_opa(footer, light_ui_shell ? 120 : 31, 0);
    lv_obj_set_size(footer, mw, footer_h);
    lv_obj_set_pos(footer, 0, mh - footer_h);

    /* Sol: kullanici profili rozeti + kullanici adi + "Yerel hesap" */
    int av_sz = dk_s(34);
    if (av_sz < 26) av_sz = 26;
    lv_obj_t *av = lv_obj_create(footer);
    lv_obj_remove_style_all(av);
    lv_obj_set_style_bg_color(av, lv_color_hex(ADL_ACCENT), 0);
    lv_obj_set_style_bg_opa(av, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(av, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(av, av_sz, av_sz);
    lv_obj_align(av, LV_ALIGN_LEFT_MID, pad_x, 0);
    lv_obj_add_flag(av, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(av, switch_user_cb, LV_EVENT_CLICKED, 0);

    const char *g_un = arctian_auth_current();
    const char *uname = (g_un && g_un[0]) ? g_un : "test";
    char g_ini = uname[0];
    if (g_ini >= 'a' && g_ini <= 'z') g_ini = (char)(g_ini - 32);
    char g_ini_s[2] = { g_ini, 0 };
    lv_obj_t *ai = label(av, g_ini_s, 0xFFFFFF);
    lv_obj_center(ai);

    int u_x = pad_x + av_sz + dk_s(10);
    int u_block = lh + slh + 1;
    int uy = (footer_h - u_block) / 2;
    if (uy < 2) uy = 2;

    lv_obj_t *ul = label(footer, uname, SM_TEXT);
    lv_obj_set_pos(ul, u_x, uy);
    lv_obj_t *us = label(footer, "Yerel hesap", SM_MUTED);
    lv_obj_set_style_text_font(us, sm_sub_font(), 0);
    lv_obj_set_pos(us, u_x, uy + lh + 1);

    /* Sag: Asistan (AI), Ayarlar, Kilitle, Guc hap dugmeleri */
    int bsz = dk_s(36);
    if (bsz < 28) bsz = 28;
    int bgap = dk_s(8);
    int br = LV_RADIUS_CIRCLE;
    int isz_f = dk_s(18);
    if (isz_f < 14) isz_f = 14;

    int light_ui = adl_light();
    const char *gear_svg  = light_ui ? SVG_SM_GEAR_LIGHT  : SVG_SM_GEAR_DARK;
    const char *lock_svg  = light_ui ? SVG_SM_LOCK_LIGHT  : SVG_SM_LOCK_DARK;
    const char *power_svg = light_ui ? SVG_SM_POWER_LIGHT : SVG_POWER;

    lv_obj_t *ap = lv_obj_create(footer);
    sm_style_pill_btn(ap, ADL_ACCENT, ADL_ACCENT_2, ADL_ACCENT, br);
    lv_obj_set_size(ap, bsz, bsz);
    lv_obj_align(ap, LV_ALIGN_RIGHT_MID, -(pad_x + 3 * (bsz + bgap)), 0);
    lv_obj_t *ail = label(ap, "AI", 0xFFFFFF);
    lv_obj_set_style_text_font(ail, sm_sub_font(), 0);
    lv_obj_center(ail);
    lv_obj_add_event_cb(ap, assistant_btn_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *sb = lv_obj_create(footer);
    sm_style_pill_btn(sb, SM_CARD, SM_CARD_HOV, SM_BORDER, br);
    lv_obj_set_size(sb, bsz, bsz);
    lv_obj_align(sb, LV_ALIGN_RIGHT_MID, -(pad_x + 2 * (bsz + bgap)), 0);
    lv_obj_t *si = make_icon(sb, gear_svg, isz_f);
    if (si) { lv_obj_remove_flag(si, LV_OBJ_FLAG_CLICKABLE); lv_obj_center(si); }
    lv_obj_add_event_cb(sb, settings_btn_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *lk = lv_obj_create(footer);
    sm_style_pill_btn(lk, SM_CARD, SM_CARD_HOV, SM_BORDER, br);
    lv_obj_set_size(lk, bsz, bsz);
    lv_obj_align(lk, LV_ALIGN_RIGHT_MID, -(pad_x + (bsz + bgap)), 0);
    lv_obj_t *lki = make_icon(lk, lock_svg, isz_f);
    if (lki) { lv_obj_remove_flag(lki, LV_OBJ_FLAG_CLICKABLE); lv_obj_center(lki); }
    lv_obj_add_event_cb(lk, lock_btn_cb, LV_EVENT_CLICKED, 0);

    lv_obj_t *pw = lv_obj_create(footer);
    sm_style_pill_btn(pw, SM_CARD, sm_col(0x3B1A24u, ADL_DANGER), SM_BORDER, br);
    lv_obj_set_style_border_color(pw, lv_color_hex(ADL_DANGER), LV_STATE_HOVERED);
    lv_obj_set_style_border_opa(pw, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_size(pw, bsz, bsz);
    lv_obj_align(pw, LV_ALIGN_RIGHT_MID, -pad_x, 0);
    lv_obj_t *pi = make_icon(pw, power_svg, isz_f);
    if (pi) { lv_obj_remove_flag(pi, LV_OBJ_FLAG_CLICKABLE); lv_obj_center(pi); }
    lv_obj_add_event_cb(pw, power_btn_cb, LV_EVENT_CLICKED, 0);

    if (!s_sm_group) s_sm_group = lv_group_create();
    else lv_group_remove_all_objs(s_sm_group);
    s_sm_prev_group = 0;
    s_sm_first = -1;
    if (s_sm_search) lv_group_add_obj(s_sm_group, s_sm_search);

    lv_obj_add_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN);
}
