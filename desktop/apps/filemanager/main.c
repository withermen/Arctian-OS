#include "app.h"
#include "mobile_shell.h"
#include "adl_wolf.h"
#include "lv_port.h"
#include "imgdec.h"
#include "miniz.h"
#include <stdint.h>

#define FM_CAP_INIT 256
#define FM_MAX_CAP  4096
#define FM_PATH     240
#define FM_NAME     96
#define FM_FLAT     2048
#define FM_NAV      7
#define FM_HISTORY  16
#define FM_CRUMBS   16
#define FM_MENU_W   236
#define FM_TRASH_DIR "C:/Cop"

lv_obj_t *make_icon(lv_obj_t *parent, const char *svg, int size);

static const char FM_SVG_BACK[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.8\">"
    "<path d=\"M10 3.2 L5.2 8 L10 12.8\"/></svg>";
static const char FM_SVG_CRUMB_SEP[] =
    "<svg viewBox=\"0 0 12 12\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<path d=\"M4.2 2.5 L7.8 6 L4.2 9.5\"/></svg>";
static const char FM_SVG_SEARCH[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<circle cx=\"7\" cy=\"7\" r=\"4.3\"/>"
    "<line x1=\"10.2\" y1=\"10.2\" x2=\"13.8\" y2=\"13.8\"/></svg>";
static const char FM_SVG_SUBDIR[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.4\">"
    "<path d=\"M2.5 3.5 L2.5 11.5 L6.5 11.5\"/>"
    "<line x1=\"2.5\" y1=\"6.5\" x2=\"6.5\" y2=\"6.5\"/>"
    "<rect x=\"6.5\" y=\"4.5\" width=\"7\" height=\"4\" rx=\"1.2\"/>"
    "<rect x=\"6.5\" y=\"10\" width=\"7\" height=\"4\" rx=\"1.2\"/></svg>";
static const char FM_SVG_NEWDIR[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.5\">"
    "<path d=\"M2 4.5 L2 12.5 L14 12.5 L14 5.2 L8.2 5.2 L6.8 3.6 L2 3.6 Z\"/>"
    "<line x1=\"8\" y1=\"7.2\" x2=\"8\" y2=\"11\"/>"
    "<line x1=\"6.1\" y1=\"9.1\" x2=\"9.9\" y2=\"9.1\"/></svg>";
static const char FM_SVG_REFRESH[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<path d=\"M13.2 8 A5.2 5.2 0 1 1 11.7 4.3\"/>"
    "<path d=\"M13.5 2.5 L13.5 5.4 L10.6 5.4\"/></svg>";

static const char *const FM_SVG_NAV[FM_NAV] = {
    "<svg viewBox=\"0 0 20 20\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<rect x=\"2.5\" y=\"3.5\" width=\"15\" height=\"10\" rx=\"2\"/>"
    "<line x1=\"10\" y1=\"13.5\" x2=\"10\" y2=\"16.5\"/>"
    "<line x1=\"6.5\" y1=\"16.5\" x2=\"13.5\" y2=\"16.5\"/></svg>",
    "<svg viewBox=\"0 0 20 20\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<rect x=\"3\" y=\"3\" width=\"5.8\" height=\"5.8\" rx=\"1.5\"/>"
    "<rect x=\"11.2\" y=\"3\" width=\"5.8\" height=\"5.8\" rx=\"1.5\"/>"
    "<rect x=\"3\" y=\"11.2\" width=\"5.8\" height=\"5.8\" rx=\"1.5\"/>"
    "<rect x=\"11.2\" y=\"11.2\" width=\"5.8\" height=\"5.8\" rx=\"1.5\"/></svg>",
    "<svg viewBox=\"0 0 20 20\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<line x1=\"10\" y1=\"3\" x2=\"10\" y2=\"12.5\"/>"
    "<path d=\"M6.2 9.2 L10 13 L13.8 9.2\"/>"
    "<path d=\"M3.5 13.5 L3.5 16.5 L16.5 16.5 L16.5 13.5\"/></svg>",
    "<svg viewBox=\"0 0 20 20\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<path d=\"M5 2.8 L12 2.8 L15.5 6.3 L15.5 17.2 L5 17.2 Z\"/>"
    "<line x1=\"7.5\" y1=\"9.5\" x2=\"13\" y2=\"9.5\"/>"
    "<line x1=\"7.5\" y1=\"13\" x2=\"11.5\" y2=\"13\"/></svg>",
    "<svg viewBox=\"0 0 20 20\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<rect x=\"2.5\" y=\"3.5\" width=\"15\" height=\"13\" rx=\"2.2\"/>"
    "<line x1=\"6\" y1=\"13.2\" x2=\"14\" y2=\"13.2\"/>"
    "<line x1=\"2.5\" y1=\"7\" x2=\"17.5\" y2=\"7\"/></svg>",
    "<svg viewBox=\"0 0 20 20\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<rect x=\"3\" y=\"3\" width=\"14\" height=\"14\" rx=\"2.2\"/>"
    "<path d=\"M6.5 7.5 L9 10 L6.5 12.5\"/>"
    "<line x1=\"10.5\" y1=\"12.5\" x2=\"13.8\" y2=\"12.5\"/></svg>",
    "<svg viewBox=\"0 0 20 20\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<rect x=\"6.5\" y=\"7\" width=\"7\" height=\"10\" rx=\"1.8\"/>"
    "<rect x=\"8\" y=\"3\" width=\"4\" height=\"4\"/>"
    "<line x1=\"10\" y1=\"10.5\" x2=\"10\" y2=\"13.5\"/></svg>"
};

static const char FM_SVG_BADGE_DIR[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"$\" stroke=\"none\">"
    "<path d=\"M2 4 L2 12.5 C2 13 2.5 13.5 3 13.5 L13 13.5 C13.5 13.5 14 13 14 12.5 "
    "L14 5.5 C14 5 13.5 4.5 13 4.5 L8 4.5 L6.6 3 L3 3 C2.5 3 2 3.5 2 4 Z\"/></svg>";
static const char FM_SVG_BADGE_APP[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<rect x=\"2.5\" y=\"2.5\" width=\"11\" height=\"11\" rx=\"2.6\"/>"
    "<polygon points=\"6.6,5.3 11,8 6.6,10.7\" fill=\"$\" stroke=\"none\"/></svg>";
static const char FM_SVG_BADGE_IMG[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.5\">"
    "<rect x=\"2.2\" y=\"2.8\" width=\"11.6\" height=\"10.4\" rx=\"2\"/>"
    "<circle cx=\"5.6\" cy=\"6\" r=\"1.1\" fill=\"$\" stroke=\"none\"/>"
    "<path d=\"M3.2 11.5 L6.5 8.2 L9 10.6 L10.8 8.8 L13 11.5\"/></svg>";
static const char FM_SVG_BADGE_ZIP[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.5\">"
    "<rect x=\"2.5\" y=\"2.5\" width=\"11\" height=\"11\" rx=\"2\"/>"
    "<line x1=\"8\" y1=\"2.5\" x2=\"8\" y2=\"13.5\"/>"
    "<line x1=\"6.2\" y1=\"6\" x2=\"9.8\" y2=\"6\"/>"
    "<line x1=\"6.2\" y1=\"9.2\" x2=\"9.8\" y2=\"9.2\"/></svg>";
static const char FM_SVG_BADGE_CODE[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.6\">"
    "<path d=\"M5.8 4.5 L2.5 8 L5.8 11.5\"/>"
    "<path d=\"M10.2 4.5 L13.5 8 L10.2 11.5\"/>"
    "<line x1=\"9\" y1=\"3.8\" x2=\"7\" y2=\"12.2\"/></svg>";
static const char FM_SVG_BADGE_DOC[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.5\">"
    "<path d=\"M3.8 2.2 L10 2.2 L12.8 5 L12.8 13.8 L3.8 13.8 Z\"/>"
    "<line x1=\"5.8\" y1=\"7.5\" x2=\"10.8\" y2=\"7.5\"/>"
    "<line x1=\"5.8\" y1=\"10.5\" x2=\"9.5\" y2=\"10.5\"/></svg>";
static const char FM_SVG_BADGE_FILE[] =
    "<svg viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"$\" stroke-width=\"1.5\">"
    "<path d=\"M3.8 2.2 L9.8 2.2 L12.6 5 L12.6 13.8 L3.8 13.8 Z\"/>"
    "<path d=\"M9.5 2.2 L9.5 5.3 L12.6 5.3\"/></svg>";

static int fm_dark_glass(void) { return !adl_light() && !adl_contrast(); }
static uint32_t fm_col_bg(void)      { return ADL_BG; }
static uint32_t fm_col_card(void)    { return ADL_SURFACE_2; }
static uint32_t fm_col_surface(void) { return ADL_SURFACE; }
static uint32_t fm_col_brd(void)     { return ADL_BORDER; }
static lv_opa_t fm_opa_brd(void)     { return fm_dark_glass() ? 36 : 160; }
static uint32_t fm_col_hover(void)   { return fm_dark_glass() ? 0x262E42u : 0xE2E8F0u; }
static uint32_t fm_col_nav_hov(void) { return fm_dark_glass() ? 0x1B2233u : 0xF1F5F9u; }
static uint32_t fm_col_pill(void)    { return fm_dark_glass() ? 0x1A2030u : 0xE2E8F0u; }
static uint32_t fm_col_sel(void)     { return fm_dark_glass() ? 0x233452u : 0xDBEAFEu; }
static uint32_t fm_col_menu_hi(void) { return fm_dark_glass() ? 0x2A3548u : 0xE2E8F0u; }
static uint32_t fm_accent_bright(void) {
    uint32_t c = ADL_ACCENT;
    if (!fm_dark_glass()) return c;
    uint32_t r = (c >> 16) & 0xFFu, g = (c >> 8) & 0xFFu, b = c & 0xFFu;
    r = r + ((255u - r) * 42u) / 100u;
    g = g + ((255u - g) * 42u) / 100u;
    b = b + ((255u - b) * 42u) / 100u;
    return (r << 16) | (g << 8) | b;
}

#define FM_TEXT      ADL_TEXT
#define FM_SECONDARY ADL_TEXT_DIM
#define FM_TERTIARY  ADL_TEXT_DIM
#define FM_ACCENT    ADL_ACCENT
#define FM_DANGER    ADL_DANGER

typedef struct {
    char     name[FM_NAME];
    char     rel[FM_PATH];
    int      is_dir;
    uint32_t size;
    uint32_t child_count;
} fm_ent_t;

static asi_t     *A;
static char       cwd[FM_PATH];
static fm_ent_t  *ents;
static lv_obj_t **rows;
static char      *s_multi;
static int        ent_cap;
static int        ent_n;
static int        sel;
static int        list_w;
static int        s_sort_count;
static int        s_sort_desc;
static int        s_usb_present;
static int        s_usb_ejected;
static int        s_prev_right;
static int        s_prev_left;
static int        s_selected_n;
static unsigned   s_usb_poll_ticks;
static lv_obj_t  *fm_body;
static lv_timer_t *relayout_timer;
static int        s_menu_focused;

static lv_obj_t *path_lbl;
static lv_obj_t *crumb_box;
static lv_obj_t *list_box;
static lv_obj_t *table_head;
static lv_obj_t *ui_tb;
static lv_obj_t *ui_side;
static lv_obj_t *ui_list_card;
static lv_obj_t *ui_det;
static lv_obj_t *ui_st;
static lv_obj_t *status_lbl;
static lv_obj_t *s_det_strip_lbl;
static lv_obj_t *det_name;
static lv_obj_t *det_meta;
static lv_obj_t *det_prev;
static lv_obj_t *det_hint;
static lv_obj_t *det_img;
static lv_obj_t *det_zip_btn;
static uint32_t *det_img_buf;
static lv_obj_t *head_name;
static lv_obj_t *head_count;
static lv_obj_t *back_btn;
static lv_obj_t *s_newdir_btn;
static lv_obj_t *s_refresh_btn;
static lv_obj_t *s_search_wrap;
static lv_obj_t *context_menu;
static lv_obj_t *context_backdrop;
static lv_obj_t *menu_items[16];
static int        menu_item_n;
static lv_group_t *menu_prev_group;
static lv_group_t *menu_group;
static lv_timer_t *input_timer;
static lv_font_t *fm_font;
static lv_font_t *fm_font_small;
static lv_font_t *fm_font_bold;
static lv_font_t *fm_mob_font;
static lv_font_t *fm_mob_font_small;
static lv_font_t *fm_mob_font_bold;
static int        s_mob_mode;
static int        s_mob_search_open;
static int        s_long_pressed;
static lv_obj_t  *s_mob_title_lbl;
static lv_obj_t  *s_mob_search_btn;
static lv_obj_t  *ui_mob_pills;
static lv_obj_t  *mob_pill_btns[FM_NAV];
static lv_obj_t  *mob_pill_lbls[FM_NAV];
static char       s_history[FM_HISTORY][FM_PATH];
static int        s_history_n;
static char       s_crumb_path[FM_CRUMBS][FM_PATH];
static int        s_crumb_n;
static lv_obj_t  *nav_btns[FM_NAV];
static lv_obj_t  *nav_lbls[FM_NAV];
static lv_obj_t  *nav_ico_off[FM_NAV];
static lv_obj_t  *nav_ico_on[FM_NAV];
static lv_obj_t  *s_usb_eject_btn;

static lv_group_t *g_group;
static void      (*g_prompt_ok)(const char *);
static lv_obj_t  *g_prompt_ta;
static lv_obj_t  *g_prompt_ov;

static int   s_last_sel = -1;
static lv_obj_t *s_search;
static lv_obj_t *s_rec_btn;
static lv_obj_t *s_rec_ico_off;
static lv_obj_t *s_rec_ico_on;
static int   s_search_rec;
static char  s_filter[48];
static int   s_drag_i = -1;
static int   s_drag_on;
static int   s_drag_x, s_drag_y;
static int   s_cut;
static lv_obj_t *s_empty_lbl;

#define FM_UNDO_LV   4
#define FM_UNDO_FILES 12
typedef struct {
    int  type;    /* 1 = kopya, 2 = tasi */
    int  n;
    char src[FM_UNDO_FILES][FM_PATH];
    char dst[FM_UNDO_FILES][FM_PATH];
} fm_op_t;
static fm_op_t s_ops[FM_UNDO_LV];
static int     s_op_n;

static void apply_sel(void);
static void push_op(const fm_op_t *op);
static void clip_sel(int cut);
static void do_paste(void);
static void do_undo(void);
static void do_move_to(int i, const char *dst_dir);
static void fm_hotkey(int hk);
static int  fm_drop_cb(const char *src);
static void search_changed_cb(lv_event_t *e);
static void search_click_cb(lv_event_t *e);
static void rec_toggle_cb(lv_event_t *e);
static void row_press_cb(lv_event_t *e);
static void row_pressing_cb(lv_event_t *e);
static void row_release_cb(lv_event_t *e);
static void fm_menu_close(void);
static void fm_menu_show(int x, int y, int empty_space);
static void fm_navigate(const char *path, int remember);
static void fm_sync_usb(void);
static void fm_input_poll_cb(lv_timer_t *t);
static void update_breadcrumb(void);
static void update_detail(void);
static void fm_update_toolbar(void);
static void fm_update_status(void);
static void fm_update_sort_labels(void);
static int  ent_vis(int i);
static void fm_zip_compress_sel(void);
static void fm_zip_extract_sel(void);
static void fm_zip_preview_sel(void);
static void fm_usb_eject_cb(lv_event_t *e);

static const char *const NAV_PATH[FM_NAV] = {
    "C:", "C:/apps", "C:/indirilenler", "C:/belgeler", "C:/masaustu", "C:/logs", "D:"
};
static const char *const NAV_LABEL[FM_NAV] = {
    "Bu Bilgisayar", "Uygulamalar", "İndirilenler", "Belgeler", "Masaüstü", "Günlükler", "USB Bellek"
};

static void refresh(void);
static void row_click_cb(lv_event_t *e);
static void row_dbl_cb(lv_event_t *e);
static void nav_cb(lv_event_t *e);
static void open_cb(lv_event_t *e);
static void refresh_cb(lv_event_t *e);
static void del_cb(lv_event_t *e);
static void newdir_ok(const char *name);
static void newfile_ok(const char *name);
static void rename_ok(const char *name);
static void rename_cb(lv_event_t *e);
static void props_cb(lv_event_t *e);
static void prompt_open(const char *title, const char *def, void (*ok)(const char *));
static void prompt_close(void);
static void prompt_newdir_cb(lv_event_t *e);
static void prompt_newfile_cb(lv_event_t *e);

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

static int seq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == 0 && *b == 0;
}

static int starts_with(const char *s, const char *p) {
    if (!s || !p) return 0;
    for (int i = 0; p[i]; i++) if (s[i] != p[i]) return 0;
    return 1;
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static int ci_eq(const char *a, const char *b) {
    while (*a && *b) { if (lower(*a) != lower(*b)) return 0; a++; b++; }
    return *a == 0 && *b == 0;
}

static const char *ext_of(const char *n) {
    int dot = -1;
    for (int i = 0; n[i]; i++) if (n[i] == '.') dot = i;
    if (dot < 0 || !n[dot + 1]) return "";
    return n + dot + 1;
}

static int is_text(const char *name) {
    const char *e = ext_of(name);
    return ci_eq(e, "txt") || ci_eq(e, "md") || ci_eq(e, "log") || ci_eq(e, "cfg") ||
           ci_eq(e, "json") || ci_eq(e, "c") || ci_eq(e, "h") || ci_eq(e, "py") ||
           ci_eq(e, "sh") || ci_eq(e, "ini") || ci_eq(e, "csv");
}

static int is_img_file(const char *name) {
    const char *e = ext_of(name);
    return ci_eq(e, "png") || ci_eq(e, "jpg") || ci_eq(e, "jpeg") ||
           ci_eq(e, "gif") || ci_eq(e, "bmp");
}

static void fmt_upper_ext(const char *name, char *out, int cap) {
    const char *e = ext_of(name);
    int k = 0;
    for (int i = 0; e[i] && k < cap - 1 && k < 5; i++) {
        char c = e[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        out[k++] = c;
    }
    out[k] = 0;
}

static int fm_ensure_cap(int need) {
    if (need <= ent_cap && ents && rows && s_multi) return 1;
    if (!A || !A->mem || !A->mem->alloc || need > FM_MAX_CAP) return 0;
    int ncap = ent_cap ? ent_cap * 2 : FM_CAP_INIT;
    while (ncap < need && ncap < FM_MAX_CAP) ncap *= 2;
    if (ncap > FM_MAX_CAP) ncap = FM_MAX_CAP;

    fm_ent_t *ne = (fm_ent_t *)A->mem->alloc((size_t)ncap * sizeof(fm_ent_t));
    lv_obj_t **nr = (lv_obj_t **)A->mem->alloc((size_t)ncap * sizeof(lv_obj_t *));
    char *nm = (char *)A->mem->alloc((size_t)ncap);
    if (!ne || !nr || !nm) {
        if (ne) A->mem->free(ne);
        if (nr) A->mem->free(nr);
        if (nm) A->mem->free(nm);
        return 0;
    }
    for (int i = 0; i < ncap; i++) { nr[i] = 0; nm[i] = 0; }
    if (ents && ent_n > 0) {
        for (int i = 0; i < ent_n; i++) {
            ne[i] = ents[i];
            nr[i] = rows ? rows[i] : 0;
            nm[i] = s_multi ? s_multi[i] : 0;
        }
    }
    if (ents) A->mem->free(ents);
    if (rows) A->mem->free(rows);
    if (s_multi) A->mem->free(s_multi);
    ents = ne;
    rows = nr;
    s_multi = nm;
    ent_cap = ncap;
    return 1;
}

static int fm_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int fm_is_mobile(int W) {
    if (mobile_shell_is_active()) return 1;
    return (W > 0 && W < 820) ? 1 : 0;
}

static int fm_mdp(int dp) {
    if (mobile_shell_is_active()) return ms_dp(dp);
    return dp;
}

static lv_font_t *fm_text_font(void) {
    if (s_mob_mode && fm_mob_font) return fm_mob_font;
    lv_font_t *f = adl_font();
    if (f) return f;
    return fm_font ? fm_font : (lv_font_t *)lv_font_get_default();
}
static lv_font_t *fm_small_font(void) {
    if (s_mob_mode && fm_mob_font_small) return fm_mob_font_small;
    return fm_font_small ? fm_font_small : fm_text_font();
}
static lv_font_t *fm_heading_font(void) {
    if (s_mob_mode && fm_mob_font_bold) return fm_mob_font_bold;
    return fm_font_bold ? fm_font_bold : fm_text_font();
}
static void fm_style_font(lv_obj_t *obj, lv_font_t *font) { if (obj && font) lv_obj_set_style_text_font(obj, font, 0); }
static int fm_has_selection(void) { return s_selected_n > 0; }
static int fm_selected(int i) { return i == sel || (s_multi && s_multi[i]); }

static void fm_add_history(const char *path) {
    if (!path || seq(path, cwd)) return;
    if (s_history_n == FM_HISTORY) {
        for (int i = 1; i < FM_HISTORY; i++) scpy(s_history[i - 1], FM_PATH, s_history[i]);
        s_history_n--;
    }
    scpy(s_history[s_history_n++], FM_PATH, path);
    fm_update_toolbar();
}

static int fm_path_is_usb(const char *path) {
    return path && (path[0] == 'D' || path[0] == 'd') && path[1] == ':';
}

static void fm_sync_usb(void) {
    int phys = 0;
    if (A && A->fs && A->fs->stat) {
        asi_stat_t st;
        phys = A->fs->stat("D:/", &st) == 0 && st.is_dir;
    }
    if (s_usb_ejected) {
        if (!phys) s_usb_ejected = 0;
    }
    int present = (phys && !s_usb_ejected) ? 1 : 0;
    s_usb_present = present;
    if (!present && fm_path_is_usb(cwd)) {
        scpy(cwd, FM_PATH, "C:");
        sel = -1;
        s_selected_n = 0;
        s_history_n = 0;
        fm_update_toolbar();
        refresh();
        return;
    }
    if (nav_btns[FM_NAV - 1]) lv_obj_set_hidden(nav_btns[FM_NAV - 1], !present);
    if (mob_pill_btns[FM_NAV - 1]) lv_obj_set_hidden(mob_pill_btns[FM_NAV - 1], !present);
    if (s_usb_eject_btn) lv_obj_set_hidden(s_usb_eject_btn, !present);
}

static void fm_usb_eject_cb(lv_event_t *e) {
    (void)e;
    if (A && A->system && A->system->writeback) A->system->writeback();
    s_usb_ejected = 1;
    s_usb_present = 0;

    int keep = 0;
    for (int i = 0; i < s_history_n; i++) {
        if (!fm_path_is_usb(s_history[i])) {
            if (keep != i) scpy(s_history[keep], FM_PATH, s_history[i]);
            keep++;
        }
    }
    s_history_n = keep;

    if (fm_path_is_usb(cwd)) {
        scpy(cwd, FM_PATH, "C:");
        sel = -1;
        s_selected_n = 0;
    }
    arctian_notify("Dosya Yöneticisi", "USB bellek güvenli bir şekilde çıkarılabilir.");
    refresh();
    if (status_lbl) lv_label_set_text(status_lbl, "USB bellek güvenli çıkarıldı");
}

static int fm_count_children(const char *dir) {
    int count = (A && A->fs && A->fs->count_dir) ? A->fs->count_dir(dir) : 0;
    return count > 0 ? count : 0;
}

static int fm_char_rank(const char *s, int *bytes) {
    const unsigned char *p = (const unsigned char *)s;
    *bytes = 1;
    if (p[0] < 0x80) {
        unsigned char c = p[0];
        if (c == 'I') return 11;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
        if (c >= 'a' && c <= 'z') {
            switch (c) {
                case 'a': return 1; case 'b': return 2; case 'c': return 3;
                case 'd': return 5; case 'e': return 6; case 'f': return 7; case 'g': return 8;
                case 'h': return 10; case 'i': return 12; case 'j': return 13; case 'k': return 14;
                case 'l': return 15; case 'm': return 16; case 'n': return 17; case 'o': return 18;
                case 'p': return 20; case 'q': return 30; case 'r': return 21; case 's': return 22;
                case 't': return 24; case 'u': return 25; case 'v': return 27; case 'w': return 31;
                case 'x': return 32; case 'y': return 28; case 'z': return 29;
            }
        }
        return 0x100 + c;
    }
    if (!p[1]) { *bytes = 1; return 0x100 + p[0]; }
    if ((p[0] & 0xE0) == 0xC0) {
        *bytes = 2;
        if (p[0] == 0xC3 && (p[1] == 0xA7 || p[1] == 0x87)) return 4;
        if (p[0] == 0xC4 && (p[1] == 0x9F || p[1] == 0x9E)) return 9;
        if (p[0] == 0xC4 && p[1] == 0xB1) return 11;
        if (p[0] == 0xC4 && p[1] == 0xB0) return 12;
        if (p[0] == 0xC3 && (p[1] == 0xB6 || p[1] == 0x96)) return 19;
        if (p[0] == 0xC5 && (p[1] == 0x9F || p[1] == 0x9E)) return 23;
        if (p[0] == 0xC3 && (p[1] == 0xBC || p[1] == 0x9C)) return 26;
        return 0x1000 + ((int)p[0] << 8) + p[1];
    }
    if ((p[0] & 0xF0) == 0xE0 && p[2]) {
        *bytes = 3;
        return 0x10000 + ((int)(p[0] & 0x0F) << 12) + ((int)(p[1] & 0x3F) << 6) + (p[2] & 0x3F);
    }
    if ((p[0] & 0xF8) == 0xF0 && p[2] && p[3]) {
        *bytes = 4;
        return 0x20000 + ((int)(p[0] & 0x07) << 18) + ((int)(p[1] & 0x3F) << 12)
             + ((int)(p[2] & 0x3F) << 6) + (p[3] & 0x3F);
    }
    *bytes = 1;
    return 0x100 + p[0];
}

static int fm_tr_compare(const char *a, const char *b) {
    while (*a && *b) {
        int na, nb;
        int ca = fm_char_rank(a, &na), cb = fm_char_rank(b, &nb);
        if (ca != cb) return ca < cb ? -1 : 1;
        a += na;
        b += nb;
    }
    return *a ? 1 : (*b ? -1 : 0);
}

static int fm_contains_ci(const char *name, const char *filter) {
    for (const char *p = name; *p; ) {
        const char *a = p, *b = filter;
        while (*a && *b) {
            int na, nb;
            if (fm_char_rank(a, &na) != fm_char_rank(b, &nb)) break;
            a += na;
            b += nb;
        }
        if (!*b) return 1;
        int bytes;
        (void)fm_char_rank(p, &bytes);
        p += bytes;
    }
    return 0;
}

static void u2s(char *out, int cap, uint32_t v) {
    char t[12];
    int n = 0, k = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n && k < cap - 1) out[k++] = t[--n];
    out[k] = 0;
}

static void human(char *out, int cap, uint32_t v) {
    out[0] = 0;
    if (v < 1024) { u2s(out, cap, v); scat(out, cap, " B"); return; }
    if (v < 1024u * 1024u) {
        uint32_t whole = v / 1024, frac = (v % 1024) * 10 / 1024;
        u2s(out, cap, whole);
        char f[3] = { '.', (char)('0' + frac), 0 };
        scat(out, cap, f);
        scat(out, cap, " KB");
        return;
    }
    uint32_t whole = v / (1024u * 1024u);
    uint32_t frac = ((v % (1024u * 1024u)) * 10u) / (1024u * 1024u);
    u2s(out, cap, whole);
    char f[3] = { '.', (char)('0' + frac), 0 };
    scat(out, cap, f);
    scat(out, cap, " MB");
}

static void path_child(const char *dir, const char *name, int is_dir, char *out, int cap) {
    out[0] = 0;
    scat(out, cap, dir);
    int l = slen(out);
    if (l > 0 && out[l - 1] != '/') scat(out, cap, "/");
    scat(out, cap, name);
    if (is_dir) scat(out, cap, "/");
}

static void trim_name(char *out, int cap, const char *in) {
    int i = 0, o = 0;
    if (!in) { out[0] = 0; return; }
    while (in[i] == ' ') i++;
    for (; in[i] && in[i] != '\n' && o < cap - 1; i++) {
        char c = in[i];
        if (c == '/') c = '_';
        out[o++] = c;
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = 0;
}

static int fm_path_exists(const char *full) {
    if (!A || !A->fs) return 0;
    if (A->fs->stat) {
        asi_stat_t st;
        if (A->fs->stat(full, &st) == 0) return 1;
    }
    if (A->fs->find) {
        if (A->fs->find(0, full)) return 1;
    }
    return 0;
}

static lv_obj_t *fm_make_svg_icon(lv_obj_t *parent, const char *tmpl, uint32_t rgb, int size) {
    char buf[512];
    int o = 0;
    static const char hx[] = "0123456789ABCDEF";
    for (int i = 0; tmpl && tmpl[i] && o < (int)sizeof(buf) - 8; i++) {
        if (tmpl[i] == '$') {
            buf[o++] = '#';
            buf[o++] = hx[(rgb >> 20) & 0xFu];
            buf[o++] = hx[(rgb >> 16) & 0xFu];
            buf[o++] = hx[(rgb >> 12) & 0xFu];
            buf[o++] = hx[(rgb >> 8) & 0xFu];
            buf[o++] = hx[(rgb >> 4) & 0xFu];
            buf[o++] = hx[rgb & 0xFu];
        } else {
            buf[o++] = tmpl[i];
        }
    }
    buf[o] = 0;
    return make_icon(parent, buf, size);
}

static void fm_badge_style(const char *name, int is_dir, uint32_t *bg, uint32_t *fg, const char **svg) {
    int dark = fm_dark_glass();
    if (is_dir) {
        *bg = 0x0EA5E9u;
        *fg = dark ? 0x38BDF8u : 0x0284C7u;
        *svg = FM_SVG_BADGE_DIR;
        return;
    }
    const char *e = ext_of(name);
    if (ci_eq(e, "wlf")) {
        *bg = 0x6366F1u;
        *fg = dark ? 0xA5B4FCu : 0x4F46E5u;
        *svg = FM_SVG_BADGE_APP;
    } else if (ci_eq(e, "png") || ci_eq(e, "jpg") || ci_eq(e, "jpeg") ||
               ci_eq(e, "gif") || ci_eq(e, "bmp")) {
        *bg = 0x06B6D4u;
        *fg = dark ? 0x67E8F9u : 0x0891B2u;
        *svg = FM_SVG_BADGE_IMG;
    } else if (ci_eq(e, "zip") || ci_eq(e, "iso")) {
        *bg = 0x8B5CF6u;
        *fg = dark ? 0xC4B5FDu : 0x7C3AEDu;
        *svg = FM_SVG_BADGE_ZIP;
    } else if (ci_eq(e, "c") || ci_eq(e, "h") || ci_eq(e, "py") ||
               ci_eq(e, "sh") || ci_eq(e, "json") || ci_eq(e, "cfg") || ci_eq(e, "ini")) {
        *bg = 0x10B981u;
        *fg = dark ? 0x6EE7B7u : 0x059669u;
        *svg = FM_SVG_BADGE_CODE;
    } else if (ci_eq(e, "txt") || ci_eq(e, "md") || ci_eq(e, "log") ||
               ci_eq(e, "csv") || ci_eq(e, "pdf") || ci_eq(e, "mp3") ||
               ci_eq(e, "wav") || ci_eq(e, "mp4")) {
        *bg = 0xF59E0Bu;
        *fg = dark ? 0xFCD34Du : 0xD97706u;
        *svg = FM_SVG_BADGE_DOC;
    } else {
        *bg = 0x64748Bu;
        *fg = dark ? 0xCBD5E1u : 0x475569u;
        *svg = FM_SVG_BADGE_FILE;
    }
}

static void row_long_press_cb(lv_event_t *e);

static void row_badge_icon(lv_obj_t *row, const char *name, int is_dir) {
    uint32_t bg = 0, fg = 0;
    const char *svg = FM_SVG_BADGE_FILE;
    fm_badge_style(name, is_dir, &bg, &fg, &svg);

    int bsz = s_mob_mode ? fm_mdp(36) : 30;
    int brad = s_mob_mode ? fm_mdp(12) : 10;
    int isz = s_mob_mode ? fm_mdp(18) : 16;

    lv_obj_t *badge = lv_obj_create(row);
    lv_obj_remove_style_all(badge);
    lv_obj_set_size(badge, bsz, bsz);
    lv_obj_set_style_radius(badge, brad, 0);
    lv_obj_set_style_bg_color(badge, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(badge, fm_dark_glass() ? 48 : 34, 0);
    lv_obj_set_style_border_width(badge, 1, 0);
    lv_obj_set_style_border_color(badge, lv_color_hex(bg), 0);
    lv_obj_set_style_border_opa(badge, fm_dark_glass() ? 65 : 50, 0);
    lv_obj_set_scrollable(badge, false);
    lv_obj_set_clickable(badge, false);
    lv_obj_align(badge, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *ic = fm_make_svg_icon(badge, svg, fg, isz);
    if (ic) {
        lv_obj_set_clickable(ic, false);
        lv_obj_center(ic);
    }
}

static int ent_cmp(const fm_ent_t *a, const fm_ent_t *b) {
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    int cmp = (s_sort_count && a->is_dir)
              ? (a->child_count < b->child_count ? -1 : a->child_count > b->child_count ? 1 : 0)
              : fm_tr_compare(a->name, b->name);
    return s_sort_desc ? -cmp : cmp;
}

static void fm_update_status(void) {
    if (!status_lbl) return;
    int shown = 0;
    for (int i = 0; i < ent_n; i++) if (ent_vis(i)) shown++;
    char text[96], num[12];
    text[0] = 0;
    if (s_filter[0]) {
        u2s(num, sizeof(num), (uint32_t)shown); scat(text, sizeof(text), num);
        scat(text, sizeof(text), " / ");
        u2s(num, sizeof(num), (uint32_t)ent_n); scat(text, sizeof(text), num);
        scat(text, sizeof(text), " öğe");
    } else {
        u2s(num, sizeof(num), (uint32_t)ent_n); scat(text, sizeof(text), num);
        scat(text, sizeof(text), " öğe");
    }
    if (s_selected_n) {
        scat(text, sizeof(text), " · ");
        u2s(num, sizeof(num), (uint32_t)s_selected_n); scat(text, sizeof(text), num);
        scat(text, sizeof(text), " seçili");
    }
    lv_label_set_text(status_lbl, text);
}

static void apply_sel(void) {
    s_selected_n = 0;
    for (int i = 0; i < ent_n; i++) {
        if (fm_selected(i)) s_selected_n++;
        if (rows && rows[i]) {
            int sel_on = fm_selected(i);
            lv_obj_set_style_bg_color(rows[i], lv_color_hex(sel_on ? fm_col_sel() : fm_col_card()), 0);
            lv_obj_set_style_bg_opa(rows[i], sel_on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_style_bg_color(rows[i], lv_color_hex(sel_on ? fm_col_sel() : fm_col_hover()), LV_STATE_HOVERED);
            lv_obj_set_style_bg_opa(rows[i], LV_OPA_COVER, LV_STATE_HOVERED);
            lv_obj_set_style_border_width(rows[i], sel_on ? 1 : 0, 0);
            lv_obj_set_style_border_color(rows[i], lv_color_hex(FM_ACCENT), 0);
            lv_obj_set_style_border_opa(rows[i], sel_on ? 150 : 0, 0);
        }
    }
    fm_update_status();
}

static lv_obj_t *make_row(int i) {
    int rh = s_mob_mode ? fm_mdp(54) : 46;
    int rrad = s_mob_mode ? fm_mdp(16) : 14;
    int pad_l = s_mob_mode ? fm_mdp(10) : 10;
    int pad_r = s_mob_mode ? fm_mdp(12) : 12;
    int nm_x = s_mob_mode ? fm_mdp(48) : 42;
    int cnt_w = s_mob_mode ? fm_mdp(100) : 136;

    lv_obj_t *b = lv_button_create(list_box);
    lv_obj_set_size(b, LV_PCT(100), rh);
    lv_obj_set_style_radius(b, rrad, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_card()), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_hover()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_sel()), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_left(b, pad_l, 0);
    lv_obj_set_style_pad_right(b, pad_r, 0);
    lv_obj_set_style_pad_top(b, 0, 0);
    lv_obj_set_style_pad_bottom(b, 0, 0);
    adl_focus_ring_attach(b);

    row_badge_icon(b, ents[i].name, ents[i].is_dir);

    lv_obj_t *nm = lv_label_create(b);
    lv_label_set_text(nm, (s_search_rec && s_filter[0]) ? ents[i].rel : ents[i].name);
    lv_obj_set_style_text_color(nm, lv_color_hex(FM_TEXT), 0);
    fm_style_font(nm, fm_text_font());
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    int nw = list_w - (nm_x + cnt_w + pad_l + pad_r + (s_mob_mode ? fm_mdp(8) : 18));
    if (nw < 80) nw = 80;
    lv_obj_set_width(nm, nw);
    lv_obj_align(nm, LV_ALIGN_LEFT_MID, nm_x, 0);

    lv_obj_t *count = lv_label_create(b);
    char cnt[40], num[20], extu[8];
    if (ents[i].is_dir) {
        u2s(num, sizeof(num), ents[i].child_count);
        scpy(cnt, sizeof(cnt), num);
        scat(cnt, sizeof(cnt), " öğe");
    } else {
        human(num, sizeof(num), ents[i].size);
        fmt_upper_ext(ents[i].name, extu, sizeof(extu));
        if (extu[0]) {
            scpy(cnt, sizeof(cnt), extu);
            scat(cnt, sizeof(cnt), " · ");
            scat(cnt, sizeof(cnt), num);
        } else {
            scpy(cnt, sizeof(cnt), num);
        }
    }
    lv_label_set_text(count, cnt);
    lv_obj_set_style_text_color(count, lv_color_hex(FM_SECONDARY), 0);
    fm_style_font(count, fm_small_font());
    lv_obj_set_width(count, cnt_w);
    lv_obj_set_style_text_align(count, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(count, LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_add_event_cb(b, row_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(b, row_dbl_cb, LV_EVENT_DOUBLE_CLICKED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(b, row_press_cb, LV_EVENT_PRESSED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(b, row_pressing_cb, LV_EVENT_PRESSING, (void *)(intptr_t)i);
    lv_obj_add_event_cb(b, row_release_cb, LV_EVENT_RELEASED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(b, row_long_press_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
    return b;
}

static void make_row_divider(void) {
    lv_obj_t *wrap = lv_obj_create(list_box);
    lv_obj_remove_style_all(wrap);
    lv_obj_set_size(wrap, LV_PCT(100), 3);
    lv_obj_set_scrollable(wrap, false);
    lv_obj_set_clickable(wrap, false);
    lv_obj_set_style_pad_left(wrap, 12, 0);
    lv_obj_set_style_pad_right(wrap, 12, 0);

    lv_obj_t *line = lv_obj_create(wrap);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(line, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_bg_opa(line, fm_dark_glass() ? 16 : 60, 0);
    lv_obj_set_scrollable(line, false);
    lv_obj_set_clickable(line, false);
    lv_obj_align(line, LV_ALIGN_CENTER, 0, 0);
}

static void row_click_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= ent_n) return;
    if (s_mob_mode && s_long_pressed) {
        s_long_pressed = 0;
        return;
    }
    int ctrl = arctian_shell_ctrl_down();
    int shift = arctian_shell_shift_down();
    if (shift && s_last_sel >= 0 && s_last_sel < ent_n) {
        int a = s_last_sel < i ? s_last_sel : i;
        int b = s_last_sel < i ? i : s_last_sel;
        for (int k = 0; k < ent_n; k++) s_multi[k] = 0;
        for (int k = a; k <= b; k++) s_multi[k] = 1;
        sel = i;
    } else if (ctrl) {
        s_multi[i] = s_multi[i] ? 0 : 1;
        sel = s_multi[i] ? i : -1;
        s_last_sel = i;
        if (sel < 0) {
            for (int k = ent_n - 1; k >= 0; k--) if (s_multi[k]) { sel = k; break; }
        }
    } else {
        for (int k = 0; k < ent_n; k++) s_multi[k] = 0;
        s_multi[i] = 1;
        sel = i;
        s_last_sel = i;
    }
    apply_sel();
    update_detail();
    if (s_mob_mode && !ctrl && !shift) {
        char full[FM_PATH];
        path_child(cwd, ents[i].rel, 0, full, sizeof(full));
        if (!ents[i].is_dir) {
            arctian_shell_open_file(full);
            return;
        }
        if (slen(full) < FM_PATH) fm_navigate(full, 1);
    }
}

static void row_dbl_cb(lv_event_t *e) {
    if (s_mob_mode) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= ent_n) return;
    char full[FM_PATH];
    path_child(cwd, ents[i].rel, 0, full, sizeof(full));
    if (!ents[i].is_dir) {
        arctian_shell_open_file(full);
        return;
    }
    if (slen(full) >= FM_PATH) return;
    fm_navigate(full, 1);
}

static void row_long_press_cb(lv_event_t *e) {
    if (!s_mob_mode) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= ent_n) return;
    s_long_pressed = 1;
    if (s_multi) for (int k = 0; k < ent_n; k++) s_multi[k] = 0;
    if (s_multi) s_multi[i] = 1;
    sel = i;
    s_last_sel = i;
    apply_sel();
    update_detail();
    int mx = 40, my = 140;
    if (A && A->input && A->input->mouse_x && A->input->mouse_y) {
        mx = A->input->mouse_x();
        my = A->input->mouse_y();
    } else if (rows && rows[i]) {
        lv_area_t a;
        lv_obj_get_coords(rows[i], &a);
        mx = (a.x1 + a.x2) / 2;
        my = a.y2;
    }
    fm_menu_show(mx, my, 0);
}

static void row_press_cb(lv_event_t *e) {
    s_drag_i = (int)(intptr_t)lv_event_get_user_data(e);
    s_drag_on = 0;
    s_long_pressed = 0;
    if (A && A->input && A->input->mouse_x) {
        s_drag_x = A->input->mouse_x();
        s_drag_y = A->input->mouse_y();
    }
}

static void row_pressing_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_drag_i != i || !A || !A->input || !A->input->mouse_x) return;
    int dx = A->input->mouse_x() - s_drag_x; if (dx < 0) dx = -dx;
    int dy = A->input->mouse_y() - s_drag_y; if (dy < 0) dy = -dy;
    if (dx > 6 || dy > 6) s_drag_on = 1;
}

static void row_release_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_drag_i != i) return;
    s_drag_i = -1;
    if (!s_drag_on) return;
    s_drag_on = 0;
    if (i < 0 || i >= ent_n || ents[i].is_dir) return;
    int mx = A->input->mouse_x(), my = A->input->mouse_y();
    for (int k = 0; k < FM_NAV; k++) {
        if (!nav_btns[k] || lv_obj_is_hidden(nav_btns[k])) continue;
        lv_area_t a;
        lv_obj_get_coords(nav_btns[k], &a);
        if (mx >= a.x1 && mx <= a.x2 && my >= a.y1 && my <= a.y2) {
            do_move_to(i, NAV_PATH[k]);
            return;
        }
    }
    char full[FM_PATH];
    path_child(cwd, ents[i].rel, 0, full, sizeof(full));
    arctian_shell_drop_at(mx, my, full);
}

static void clear_det_img(void) {
    if (det_img) { lv_obj_delete(det_img); det_img = 0; }
    if (det_img_buf && A && A->mem && A->mem->free) A->mem->free(det_img_buf);
    det_img_buf = 0;
}

static void show_img_thumb(const char *full, uint32_t fsize) {
    if (!A || !A->fs || !A->fs->read_path || !A->mem || !A->mem->alloc) return;
    if (fsize == 0 || fsize > 2u * 1024u * 1024u) {
        lv_label_set_text(det_prev, "Önizleme sınırı aşıldı (>2 MB)");
        return;
    }
    uint8_t *raw = (uint8_t *)A->mem->alloc(fsize);
    if (!raw) return;
    uint32_t got = A->fs->read_path(full, raw, fsize);
    uint32_t *px = 0;
    int pw = 0, ph = 0;
    const char *fmt = 0;
    int rc = (got == fsize) ? imgdec_decode(raw, fsize, A->mem->alloc, A->mem->free, &px, &pw, &ph, &fmt) : -1;
    A->mem->free(raw);
    if (rc != 0 || !px || pw <= 0 || ph <= 0) {
        if (px) A->mem->free(px);
        lv_label_set_text(det_prev, "Görsel çözülemedi");
        return;
    }

    int max_w = 212, max_h = 140;
    int dw = pw, dh = ph;
    if (dw > max_w) { dh = dh * max_w / dw; dw = max_w; }
    if (dh > max_h) { dw = dw * max_h / dh; dh = max_h; }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;

    uint32_t *scaled = (uint32_t *)A->mem->alloc((size_t)dw * (size_t)dh * 4u);
    if (!scaled) { A->mem->free(px); return; }
    for (int y = 0; y < dh; y++) {
        int sy = (int)((int64_t)y * ph / dh);
        if (sy >= ph) sy = ph - 1;
        for (int x = 0; x < dw; x++) {
            int sx = (int)((int64_t)x * pw / dw);
            if (sx >= pw) sx = pw - 1;
            scaled[y * dw + x] = px[sy * pw + sx];
        }
    }
    A->mem->free(px);
    det_img_buf = scaled;
    det_img = lv_canvas_create(ui_det);
    lv_obj_remove_style_all(det_img);
    lv_canvas_set_buffer(det_img, det_img_buf, dw, dh, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_set_style_radius(det_img, 6, 0);
    lv_obj_move_to_index(det_img, 2);

    char res[48], nb[12];
    u2s(nb, sizeof(nb), (uint32_t)pw); scpy(res, sizeof(res), nb);
    scat(res, sizeof(res), " x ");
    u2s(nb, sizeof(nb), (uint32_t)ph); scat(res, sizeof(res), nb);
    scat(res, sizeof(res), " px ");
    scat(res, sizeof(res), fmt ? fmt : "Görsel");
    lv_label_set_text(det_prev, res);
}

static void det_zip_btn_cb(lv_event_t *e) {
    (void)e;
    fm_zip_preview_sel();
}

static void update_detail(void) {
    clear_det_img();
    if (det_zip_btn) lv_obj_set_hidden(det_zip_btn, true);
    int n = s_selected_n;
    int single = sel >= 0 && sel < ent_n && n == 1;

    if (s_det_strip_lbl) {
        if (n > 1) {
            char text[48];
            u2s(text, sizeof(text), (uint32_t)n);
            scat(text, sizeof(text), " öğe seçili");
            lv_label_set_text(s_det_strip_lbl, text);
            lv_obj_set_style_text_color(s_det_strip_lbl, lv_color_hex(FM_TEXT), 0);
        } else if (single) {
            fm_ent_t *en = &ents[sel];
            char strip[160], num[24], extu[8];
            scpy(strip, sizeof(strip), en->name);
            if (en->is_dir) {
                u2s(num, sizeof(num), en->child_count);
                scat(strip, sizeof(strip), " · Klasör · ");
                scat(strip, sizeof(strip), num);
                scat(strip, sizeof(strip), " öğe");
            } else {
                human(num, sizeof(num), en->size);
                fmt_upper_ext(en->name, extu, sizeof(extu));
                if (extu[0]) {
                    scat(strip, sizeof(strip), " · ");
                    scat(strip, sizeof(strip), extu);
                }
                scat(strip, sizeof(strip), " · ");
                scat(strip, sizeof(strip), num);
            }
            lv_label_set_text(s_det_strip_lbl, strip);
            lv_obj_set_style_text_color(s_det_strip_lbl, lv_color_hex(FM_SECONDARY), 0);
        } else {
            lv_label_set_text(s_det_strip_lbl, s_mob_mode ? cwd : "Sağ tık: işlemler");
            lv_obj_set_style_text_color(s_det_strip_lbl, lv_color_hex(FM_TERTIARY), 0);
        }
    }

    if (!det_name || !ui_det || lv_obj_is_hidden(ui_det)) return;
    if (!single) {
        lv_obj_set_style_text_align(det_name, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_text_align(det_meta, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_text_align(det_hint, LV_TEXT_ALIGN_LEFT, 0);
        if (n > 1) {
            char text[48];
            u2s(text, sizeof(text), (uint32_t)n);
            scat(text, sizeof(text), " öğe seçili");
            lv_label_set_text(det_name, text);
            lv_obj_set_style_text_color(det_name, lv_color_hex(FM_TEXT), 0);
            fm_style_font(det_name, fm_heading_font());
            lv_label_set_text(det_meta, "");
            lv_label_set_text(det_prev, "");
            lv_label_set_text(det_hint, "");
        } else {
            lv_label_set_text(det_name, "Bir öğe seçin");
            lv_obj_set_style_text_color(det_name, lv_color_hex(FM_SECONDARY), 0);
            fm_style_font(det_name, fm_text_font());
            lv_label_set_text(det_meta, "");
            lv_label_set_text(det_prev, "");
            lv_label_set_text(det_hint, "Sağ tıklayarak işlemlere ulaşın");
        }
        return;
    }

    fm_ent_t *en = &ents[sel];
    lv_obj_set_style_text_color(det_name, lv_color_hex(FM_TEXT), 0);
    lv_obj_set_style_text_align(det_name, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_align(det_meta, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_align(det_hint, LV_TEXT_ALIGN_LEFT, 0);
    fm_style_font(det_name, fm_heading_font());
    lv_label_set_text(det_name, en->name);
    if (en->is_dir) {
        char meta[56], fullmeta[72];
        u2s(meta, sizeof(meta), en->child_count);
        scat(meta, sizeof(meta), " öğe");
        scpy(fullmeta, sizeof(fullmeta), "Klasör · ");
        scat(fullmeta, sizeof(fullmeta), meta);
        lv_label_set_text(det_meta, fullmeta);
        lv_label_set_text(det_prev, "");
        lv_label_set_text(det_hint, "");
        return;
    }
    char meta[48], hs[24];
    scpy(meta, sizeof(meta), "Dosya · ");
    human(hs, sizeof(hs), en->size);
    scat(meta, sizeof(meta), hs);
    lv_label_set_text(det_meta, meta);
    lv_label_set_text(det_hint, "");

    char full[FM_PATH];
    path_child(cwd, en->rel, 0, full, sizeof(full));
    if (is_img_file(en->name)) {
        show_img_thumb(full, en->size);
        return;
    }
    if (ci_eq(ext_of(en->name), "zip")) {
        lv_label_set_text(det_prev, "ZIP arşivi — içeriği görmek için tıklayın.");
        if (det_zip_btn) lv_obj_set_hidden(det_zip_btn, false);
        return;
    }
    if (!is_text(en->name)) { lv_label_set_text(det_prev, "Önizleme yok"); return; }
    if (!A || !A->fs || !A->fs->read_path) { lv_label_set_text(det_prev, "Önizleme yok"); return; }
    static char pv[1024];
    uint32_t bytes = A->fs->read_path(full, pv, sizeof(pv) - 1);
    if (!bytes) { lv_label_set_text(det_prev, "Boş dosya"); return; }
    pv[bytes] = 0;
    for (uint32_t i = 0; i < bytes; i++) {
        unsigned char c = (unsigned char)pv[i];
        if (c == '\r' || c == '\t') pv[i] = ' ';
        else if (c < 32 && c != '\n') pv[i] = '.';
    }
    lv_label_set_text(det_prev, pv);
}

static int ent_vis(int i) {
    if (!s_filter[0]) return 1;
    return fm_contains_ci(ents[i].name, s_filter) || fm_contains_ci(ents[i].rel, s_filter);
}

static lv_obj_t *make_crumb_sep(lv_obj_t *parent) {
    lv_obj_t *sep = fm_make_svg_icon(parent, FM_SVG_CRUMB_SEP, FM_TERTIARY, 12);
    if (sep) lv_obj_set_clickable(sep, false);
    return sep;
}

static void update_breadcrumb(void) {
    if (!crumb_box) return;
    lv_obj_clean(crumb_box);
    lv_obj_set_style_pad_all(crumb_box, 0, 0);
    lv_obj_set_style_pad_column(crumb_box, 4, 0);
    s_crumb_n = 0;

    lv_obj_t *home = lv_button_create(crumb_box);
    lv_obj_set_size(home, LV_SIZE_CONTENT, 30);
    adl_focus_ring_attach(home);
    lv_obj_set_style_bg_opa(home, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(home, 0, 0);
    lv_obj_set_style_shadow_width(home, 0, 0);
    lv_obj_set_style_pad_hor(home, 10, 0);
    lv_obj_set_style_pad_ver(home, 4, 0);
    lv_obj_set_style_radius(home, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(home, lv_color_hex(fm_col_pill()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(home, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_t *hl = lv_label_create(home);
    lv_label_set_text(hl, "Bu Bilgisayar");
    lv_obj_set_style_text_color(hl, lv_color_hex(FM_SECONDARY), 0);
    fm_style_font(hl, fm_text_font());
    lv_obj_center(hl);
    lv_obj_add_event_cb(home, nav_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)"C:");

    make_crumb_sep(crumb_box);

    char path[FM_PATH];
    char drive[3] = { cwd[0] ? cwd[0] : 'C', ':', 0 };
    scpy(path, sizeof(path), drive);
    scpy(s_crumb_path[s_crumb_n], FM_PATH, path);
    int active = seq(cwd, drive);
    lv_obj_t *root = lv_button_create(crumb_box);
    lv_obj_set_size(root, LV_SIZE_CONTENT, 30);
    adl_focus_ring_attach(root);
    lv_obj_set_style_bg_opa(root, active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    if (active) lv_obj_set_style_bg_color(root, lv_color_hex(fm_col_pill()), 0);
    lv_obj_set_style_border_width(root, active ? 1 : 0, 0);
    lv_obj_set_style_border_color(root, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(root, fm_dark_glass() ? 28 : 90, 0);
    lv_obj_set_style_shadow_width(root, 0, 0);
    lv_obj_set_style_pad_hor(root, 10, 0);
    lv_obj_set_style_pad_ver(root, 4, 0);
    lv_obj_set_style_radius(root, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(fm_col_hover()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_t *rl = lv_label_create(root);
    lv_label_set_text(rl, (drive[0] == 'D' || drive[0] == 'd') ? "USB Bellek" : "C:");
    lv_obj_set_style_text_color(rl, lv_color_hex(active ? FM_TEXT : FM_SECONDARY), 0);
    fm_style_font(rl, fm_text_font());
    lv_obj_center(rl);
    lv_obj_add_event_cb(root, nav_cb, LV_EVENT_CLICKED, s_crumb_path[s_crumb_n++]);

    const char *part = cwd;
    if (part[0] && part[1] == ':') part += 2;
    while (*part == '/') part++;
    while (*part && s_crumb_n < FM_CRUMBS) {
        char name[FM_NAME];
        int n = 0;
        while (part[n] && part[n] != '/' && n < FM_NAME - 1) { name[n] = part[n]; n++; }
        name[n] = 0;
        part += n;
        while (*part == '/') part++;
        scat(path, sizeof(path), "/");
        scat(path, sizeof(path), name);
        scpy(s_crumb_path[s_crumb_n], FM_PATH, path);
        active = !*part;

        make_crumb_sep(crumb_box);
        lv_obj_t *seg = lv_button_create(crumb_box);
        lv_obj_set_size(seg, LV_SIZE_CONTENT, 30);
        adl_focus_ring_attach(seg);
        lv_obj_set_style_bg_opa(seg, active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        if (active) lv_obj_set_style_bg_color(seg, lv_color_hex(fm_col_pill()), 0);
        lv_obj_set_style_border_width(seg, active ? 1 : 0, 0);
        lv_obj_set_style_border_color(seg, lv_color_hex(fm_col_brd()), 0);
        lv_obj_set_style_border_opa(seg, fm_dark_glass() ? 28 : 90, 0);
        lv_obj_set_style_shadow_width(seg, 0, 0);
        lv_obj_set_style_pad_hor(seg, 10, 0);
        lv_obj_set_style_pad_ver(seg, 4, 0);
        lv_obj_set_style_radius(seg, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(seg, lv_color_hex(fm_col_hover()), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, LV_STATE_HOVERED);
        lv_obj_t *label = lv_label_create(seg);
        lv_label_set_text(label, name);
        lv_obj_set_style_text_color(label, lv_color_hex(active ? FM_TEXT : FM_SECONDARY), 0);
        fm_style_font(label, fm_text_font());
        lv_obj_center(label);
        lv_obj_add_event_cb(seg, nav_cb, LV_EVENT_CLICKED, s_crumb_path[s_crumb_n++]);
    }
}

static void fm_scan_recursive(const char *dir, const char *rel_pref, int depth) {
    if (depth > 6 || !A || !A->fs || !A->fs->count_dir || !A->fs->list_dir) return;
    int n = fm_count_children(dir);
    for (int i = 0; i < n && ent_n < FM_MAX_CAP; i++) {
        char name[FM_NAME];
        int is_dir = 0;
        if (A->fs->list_dir(dir, i, name, sizeof(name), &is_dir) != 0 || !name[0]) continue;
        char rel[FM_PATH];
        scpy(rel, sizeof(rel), rel_pref);
        if (rel[0]) scat(rel, sizeof(rel), "/");
        scat(rel, sizeof(rel), name);

        char full[FM_PATH];
        path_child(dir, name, is_dir, full, sizeof(full));

        if (fm_contains_ci(name, s_filter) || fm_contains_ci(rel, s_filter)) {
            if (!fm_ensure_cap(ent_n + 1)) return;
            fm_ent_t *en = &ents[ent_n++];
            scpy(en->name, sizeof(en->name), name);
            scpy(en->rel, sizeof(en->rel), rel);
            en->is_dir = is_dir;
            en->size = 0;
            en->child_count = 0;
            if (is_dir) en->child_count = (uint32_t)fm_count_children(full);
            else if (A->fs->stat) {
                asi_stat_t st;
                if (A->fs->stat(full, &st) == 0) en->size = st.size;
            }
        }
        if (is_dir) {
            char sub[FM_PATH];
            path_child(dir, name, 0, sub, sizeof(sub));
            fm_scan_recursive(sub, rel, depth + 1);
        }
    }
}

static void refresh(void) {
    if (!list_box) return;
    fm_sync_usb();
    if (rows) for (int i = 0; i < ent_cap; i++) rows[i] = 0;
    lv_obj_clean(list_box);
    ent_n = 0;

    if (s_search_rec && s_filter[0]) {
        fm_scan_recursive(cwd, "", 0);
    } else {
        int n = fm_count_children(cwd);
        if (n > FM_MAX_CAP) n = FM_MAX_CAP;
        for (int i = 0; i < n && ent_n < FM_MAX_CAP; i++) {
            char name[FM_NAME];
            int is_dir = 0;
            if (!A || !A->fs || !A->fs->list_dir || A->fs->list_dir(cwd, i, name, sizeof(name), &is_dir) != 0) continue;
            if (!fm_ensure_cap(ent_n + 1)) break;
            fm_ent_t *en = &ents[ent_n++];
            scpy(en->name, sizeof(en->name), name);
            scpy(en->rel, sizeof(en->rel), name);
            en->is_dir = is_dir;
            en->size = 0;
            en->child_count = 0;
            char full[FM_PATH];
            path_child(cwd, name, is_dir, full, sizeof(full));
            if (is_dir) en->child_count = (uint32_t)fm_count_children(full);
            else if (A->fs->stat) {
                asi_stat_t st;
                if (A->fs->stat(full, &st) == 0) en->size = st.size;
            }
        }
    }

    for (int i = 1; i < ent_n; i++) {
        fm_ent_t item = ents[i];
        int j = i - 1;
        while (j >= 0 && ent_cmp(&ents[j], &item) > 0) { ents[j + 1] = ents[j]; j--; }
        ents[j + 1] = item;
    }

    if (s_multi) for (int i = 0; i < ent_n; i++) s_multi[i] = 0;
    sel = -1;
    s_last_sel = -1;
    s_selected_n = 0;

    int shown = 0;
    for (int i = 0; i < ent_n; i++) {
        if (!ent_vis(i)) continue;
        if (shown > 0) make_row_divider();
        rows[i] = make_row(i);
        shown++;
    }

    update_breadcrumb();
    fm_update_sort_labels();
    uint32_t acc_hi = fm_accent_bright();
    for (int i = 0; i < FM_NAV; i++) {
        if (!nav_btns[i]) continue;
        if (i == FM_NAV - 1 && !s_usb_present) { lv_obj_set_hidden(nav_btns[i], true); continue; }
        lv_obj_set_hidden(nav_btns[i], false);
        int current = seq(cwd, NAV_PATH[i]);
        lv_obj_set_style_bg_color(nav_btns[i], lv_color_hex(current ? ADL_ACCENT : fm_col_surface()), 0);
        lv_obj_set_style_bg_opa(nav_btns[i], current ? 42 : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(nav_btns[i], lv_color_hex(current ? ADL_ACCENT : fm_col_nav_hov()), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(nav_btns[i], current ? 60 : LV_OPA_COVER, LV_STATE_HOVERED);
        if (nav_lbls[i])
            lv_obj_set_style_text_color(nav_lbls[i], lv_color_hex(current ? acc_hi : FM_SECONDARY), 0);
        if (nav_ico_off[i]) lv_obj_set_hidden(nav_ico_off[i], current != 0);
        if (nav_ico_on[i]) lv_obj_set_hidden(nav_ico_on[i], current == 0);
    }
    for (int i = 0; i < FM_NAV; i++) {
        if (!mob_pill_btns[i]) continue;
        if (i == FM_NAV - 1 && !s_usb_present) { lv_obj_set_hidden(mob_pill_btns[i], true); continue; }
        lv_obj_set_hidden(mob_pill_btns[i], false);
        int current = seq(cwd, NAV_PATH[i]);
        lv_obj_set_style_bg_color(mob_pill_btns[i], lv_color_hex(current ? ADL_ACCENT : fm_col_card()), 0);
        lv_obj_set_style_bg_opa(mob_pill_btns[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(mob_pill_btns[i], current ? 0 : 1, 0);
        lv_obj_set_style_border_color(mob_pill_btns[i], lv_color_hex(fm_col_brd()), 0);
        lv_obj_set_style_border_opa(mob_pill_btns[i], fm_dark_glass() ? 36 : 120, 0);
        if (mob_pill_lbls[i]) {
            lv_obj_set_style_text_color(mob_pill_lbls[i], lv_color_hex(current ? 0xFFFFFFu : FM_SECONDARY), 0);
            fm_style_font(mob_pill_lbls[i], fm_small_font());
        }
    }

    if (s_empty_lbl) {
        if (ent_n == 0) lv_label_set_text(s_empty_lbl, "Bu klasör boş");
        else if (shown == 0) lv_label_set_text(s_empty_lbl, "Eşleşen öğe yok");
        lv_obj_set_style_text_color(s_empty_lbl, lv_color_hex(FM_SECONDARY), 0);
        lv_obj_set_style_text_align(s_empty_lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_hidden(s_empty_lbl, shown != 0);
    }

    fm_update_status();
    fm_update_toolbar();
    update_detail();
}

static void fm_navigate(const char *path, int remember) {
    if (!path || !path[0]) return;
    if (fm_path_is_usb(path)) fm_sync_usb();
    if (remember) fm_add_history(cwd);
    scpy(cwd, FM_PATH, path);
    sel = -1;
    refresh();
}

static void nav_cb(lv_event_t *e) {
    const char *path = (const char *)lv_event_get_user_data(e);
    fm_navigate(path, 1);
}

static void open_cb(lv_event_t *e) {
    (void)e;
    if (sel < 0 || sel >= ent_n) return;
    char full[FM_PATH];
    path_child(cwd, ents[sel].rel, 0, full, sizeof(full));
    if (!ents[sel].is_dir) {
        arctian_shell_open_file(full);
        return;
    }
    fm_navigate(full, 1);
}

static void refresh_cb(lv_event_t *e) { (void)e; refresh(); }

/* ---- Recursive remove / Trash with .meta ---- */
static int fm_is_protected(const char *path) {
    if (!A || !A->fs || !A->fs->stat || !path || !path[0]) return 0;
    asi_stat_t st;
    if (A->fs->stat(path, &st) == 0 && (st.mode & AFS_MODE_PROTECTED)) return 1;
    return 0;
}

static int fm_remove_tree(const char *path, int depth) {
    if (depth > 12 || !A || !A->fs) return -1;
    asi_stat_t st;
    if (A->fs->stat && A->fs->stat(path, &st) == 0 && st.is_dir) {
        if (A->fs->count_dir && A->fs->list_dir) {
            for (;;) {
                int c = A->fs->count_dir(path);
                if (c <= 0) break;
                char nm[FM_NAME];
                int isd = 0;
                if (A->fs->list_dir(path, 0, nm, sizeof(nm), &isd) != 0 || !nm[0]) break;
                char sub[FM_PATH];
                path_child(path, nm, 0, sub, sizeof(sub));
                if (fm_remove_tree(sub, depth + 1) != 0) break;
            }
        }
        char dp[FM_PATH];
        scpy(dp, sizeof(dp), path);
        int l = slen(dp);
        if (l > 0 && dp[l - 1] != '/') scat(dp, sizeof(dp), "/");
        return A->fs->remove(dp);
    }
    return A->fs->remove(path);
}

static int fm_copy_file_data(const char *src_full, const char *dst_dir, const char *dst_nm) {
    if (!A || !A->fs || !A->fs->stat || !A->fs->read_path || !A->fs->create_in || !A->fs->write) return 0;
    asi_stat_t st;
    if (A->fs->stat(src_full, &st) != 0 || st.is_dir) return 0;
    uint8_t *buf = (uint8_t *)A->mem->alloc(st.size ? st.size : 1u);
    if (!buf) return 0;
    if (st.size > 0 && A->fs->read_path(src_full, buf, st.size) != st.size) {
        A->mem->free(buf);
        return 0;
    }
    void *dh = dst_dir[0] ? A->fs->create_in(dst_dir, dst_nm, 0)
                          : (A->fs->create ? A->fs->create(0, dst_nm, 0) : 0);
    int ok = (dh && A->fs->write(dh, buf, st.size) == 0);
    A->mem->free(buf);
    return ok;
}

static int fm_copy_tree_into(const char *src_dir, const char *dst_dir, int depth) {
    if (depth > 12 || !A || !A->fs) return 0;
    if (A->fs->mkdir && A->fs->mkdir(dst_dir) != 0) return 0;
    if (!A->fs->count_dir || !A->fs->list_dir) return 1;
    int cnt = A->fs->count_dir(src_dir);
    for (int i = 0; i < cnt; i++) {
        char nm[FM_NAME];
        int isd = 0;
        if (A->fs->list_dir(src_dir, i, nm, sizeof(nm), &isd) != 0 || !nm[0]) continue;
        char sp[FM_PATH], dp[FM_PATH];
        path_child(src_dir, nm, 0, sp, sizeof(sp));
        path_child(dst_dir, nm, 0, dp, sizeof(dp));
        if (isd) {
            if (!fm_copy_tree_into(sp, dp, depth + 1)) return 0;
        } else {
            if (!fm_copy_file_data(sp, dst_dir, nm)) return 0;
        }
    }
    return 1;
}

static int fm_trash_item(const char *full_no_slash, int is_dir) {
    if (fm_is_protected(full_no_slash)) return -2;
    if (!A || !A->fs || !A->fs->mkdir || !A->fs->create_in || !A->fs->write) return -1;
    A->fs->mkdir(FM_TRASH_DIR);

    const char *base = full_no_slash;
    for (const char *p = full_no_slash; *p; p++) if (*p == '/') base = p + 1;
    if (!base[0]) return -1;

    char cand[FM_NAME];
    int bl = slen(base);
    if (bl >= FM_NAME - 8) bl = FM_NAME - 9;
    int dot = -1;
    if (!is_dir) for (int i = 0; i < bl; i++) if (base[i] == '.') dot = i;

    for (int k = 1; k < 500; k++) {
        if (k == 1) {
            scpy(cand, sizeof(cand), base);
        } else {
            char suf[16], num[8];
            u2s(num, sizeof(num), (uint32_t)k);
            scpy(suf, sizeof(suf), " ("); scat(suf, sizeof(suf), num); scat(suf, sizeof(suf), ")");
            if (dot > 0) {
                int o = 0;
                for (int i = 0; i < dot && o < FM_NAME - 1; i++) cand[o++] = base[i];
                cand[o] = 0;
                scat(cand, sizeof(cand), suf);
                scat(cand, sizeof(cand), base + dot);
            } else {
                scpy(cand, sizeof(cand), base);
                scat(cand, sizeof(cand), suf);
            }
        }
        char tchk[FM_PATH];
        path_child(FM_TRASH_DIR, cand, 0, tchk, sizeof(tchk));
        if (!fm_path_exists(tchk)) break;
        if (k == 499) return -1;
    }

    char dst_full[FM_PATH];
    path_child(FM_TRASH_DIR, cand, 0, dst_full, sizeof(dst_full));

    int moved = 0;
    if (A->fs->rename && A->fs->rename(full_no_slash, dst_full) == 0) {
        moved = 1;
    } else if (is_dir) {
        if (fm_copy_tree_into(full_no_slash, dst_full, 0)) {
            fm_remove_tree(full_no_slash, 0);
            moved = 1;
        }
    } else {
        if (fm_copy_file_data(full_no_slash, FM_TRASH_DIR, cand)) {
            A->fs->remove(full_no_slash);
            moved = 1;
        }
    }
    if (!moved) return -1;

    char meta_nm[FM_NAME + 8];
    scpy(meta_nm, sizeof(meta_nm), cand);
    scat(meta_nm, sizeof(meta_nm), ".meta");
    void *mh = A->fs->create_in(FM_TRASH_DIR, meta_nm, 0);
    if (mh) A->fs->write(mh, full_no_slash, (uint32_t)slen(full_no_slash));
    return 0;
}

static void del_cb(lv_event_t *e) {
    (void)e;
    if (!A || !A->fs || !A->fs->remove || !fm_has_selection()) return;
    int in_trash = starts_with(cwd, FM_TRASH_DIR);
    int blocked = 0;
    for (int i = 0; i < ent_n; i++) {
        if (!fm_selected(i)) continue;
        char full[FM_PATH];
        path_child(cwd, ents[i].rel, 0, full, sizeof(full));
        if (fm_is_protected(full)) {
            blocked = 1;
            continue;
        }
        if (in_trash) {
            if (fm_remove_tree(full, 0) != 0) blocked = 1;
        } else {
            int tr = fm_trash_item(full, ents[i].is_dir);
            if (tr == -2) {
                blocked = 1;
            } else if (tr != 0) {
                if (fm_remove_tree(full, 0) != 0) blocked = 1;
            }
        }
    }
    sel = -1;
    s_selected_n = 0;
    refresh();
    if (blocked && status_lbl)
        lv_label_set_text(status_lbl, "Sistem uygulamasi silinemez (korumali).");
}

static void newdir_ok(const char *name) {
    char nm[FM_NAME];
    trim_name(nm, sizeof(nm), name);
    if (!nm[0]) return;
    char full[FM_PATH];
    path_child(cwd, nm, 0, full, sizeof(full));
    if (fm_path_exists(full)) return;
    if (A && A->fs && A->fs->create_in) A->fs->create_in(cwd, nm, 1);
    refresh();
}

static void newfile_ok(const char *name) {
    char nm[FM_NAME];
    trim_name(nm, sizeof(nm), name);
    if (!nm[0]) return;
    char full[FM_PATH];
    path_child(cwd, nm, 0, full, sizeof(full));
    if (fm_path_exists(full)) return;
    if (A && A->fs && A->fs->create_in) {
        void *h = A->fs->create_in(cwd, nm, 0);
        if (h && A->fs->write) A->fs->write(h, "", 0);
    }
    refresh();
}

static lv_obj_t *mk_btn(lv_obj_t *parent, const char *txt, int w, int h,
                        uint32_t bg, lv_event_cb_t cb, void *ud) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg == FM_ACCENT ? FM_ACCENT : fm_col_hover()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(b, bg == FM_ACCENT ? 225 : LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_style_border_width(b, bg == FM_ACCENT ? 0 : 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(b, fm_opa_brd(), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, 12, 0);
    lv_obj_set_style_pad_ver(b, 0, 0);
    adl_focus_ring_attach(b);
    lv_obj_t *label = lv_label_create(b);
    lv_label_set_text(label, txt);
    lv_obj_set_style_text_color(label, lv_color_hex(bg == FM_ACCENT ? 0xFFFFFFu : FM_TEXT), 0);
    fm_style_font(label, fm_text_font());
    lv_obj_center(label);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static lv_obj_t *mk_icon_btn(lv_obj_t *parent, const char *svg_tmpl, uint32_t ico_col,
                             int sz, lv_event_cb_t cb, void *ud) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, sz, sz);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_pill()), 0);
    lv_obj_set_style_bg_opa(b, fm_dark_glass() ? 185 : 220, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_hover()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_sel()), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(b, fm_dark_glass() ? 28 : 90, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    adl_focus_ring_attach(b);
    lv_obj_t *ic = fm_make_svg_icon(b, svg_tmpl, ico_col, 16);
    if (ic) {
        lv_obj_set_clickable(ic, false);
        lv_obj_center(ic);
    }
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static void mk_nav(lv_obj_t *parent, int idx) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, LV_PCT(100), 40);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_surface()), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_nav_hov()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_left(b, 12, 0);
    lv_obj_set_style_pad_right(b, 12, 0);
    adl_focus_ring_attach(b);

    lv_obj_t *ioff = fm_make_svg_icon(b, FM_SVG_NAV[idx], FM_SECONDARY, 18);
    if (ioff) {
        lv_obj_set_clickable(ioff, false);
        lv_obj_align(ioff, LV_ALIGN_LEFT_MID, 0, 0);
    }
    lv_obj_t *ion = fm_make_svg_icon(b, FM_SVG_NAV[idx], fm_accent_bright(), 18);
    if (ion) {
        lv_obj_set_clickable(ion, false);
        lv_obj_align(ion, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_set_hidden(ion, true);
    }

    lv_obj_t *label = lv_label_create(b);
    lv_label_set_text(label, NAV_LABEL[idx]);
    fm_style_font(label, fm_text_font());
    lv_obj_set_style_text_color(label, lv_color_hex(FM_SECONDARY), 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(label, 124);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 26, 0);
    lv_obj_add_event_cb(b, nav_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)NAV_PATH[idx]);

    nav_btns[idx] = b;
    nav_lbls[idx] = label;
    nav_ico_off[idx] = ioff;
    nav_ico_on[idx] = ion;
}

static void fm_back_cb(lv_event_t *e) {
    (void)e;
    if (s_history_n <= 0) return;
    s_history_n--;
    scpy(cwd, FM_PATH, s_history[s_history_n]);
    sel = -1;
    refresh();
}

static void fm_escape_cb(lv_event_t *e) {
    if (lv_event_get_key(e) == LV_KEY_ESC && s_search) {
        lv_textarea_set_text(s_search, "");
        scpy(s_filter, sizeof(s_filter), "");
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, 0);
        refresh();
    }
}

static void fm_search_changed_cb(lv_event_t *e) {
    (void)e;
    if (!s_search) return;
    scpy(s_filter, sizeof(s_filter), lv_textarea_get_text(s_search));
    if (!s_filter[0]) {
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, 0);
    }
    refresh();
}

static void rec_toggle_cb(lv_event_t *e) {
    (void)e;
    s_search_rec = !s_search_rec;
    if (s_rec_btn) {
        lv_obj_set_style_bg_color(s_rec_btn, lv_color_hex(s_search_rec ? ADL_ACCENT : fm_col_pill()), 0);
        lv_obj_set_style_bg_opa(s_rec_btn, s_search_rec ? 44 : (fm_dark_glass() ? 185 : 220), 0);
        lv_obj_set_style_bg_color(s_rec_btn, lv_color_hex(s_search_rec ? ADL_ACCENT : fm_col_hover()), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(s_rec_btn, s_search_rec ? 64 : LV_OPA_COVER, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(s_rec_btn, lv_color_hex(s_search_rec ? ADL_ACCENT : fm_col_brd()), 0);
        lv_obj_set_style_border_opa(s_rec_btn, s_search_rec ? 120 : (fm_dark_glass() ? 28 : 90), 0);
        if (s_rec_ico_off) lv_obj_set_hidden(s_rec_ico_off, s_search_rec != 0);
        if (s_rec_ico_on) lv_obj_set_hidden(s_rec_ico_on, s_search_rec == 0);
    }
    refresh();
}

static void fm_header_sort_cb(lv_event_t *e) {
    int by_count = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_sort_count == by_count) s_sort_desc = !s_sort_desc;
    else { s_sort_count = by_count; s_sort_desc = 0; }
    refresh();
}

static void fm_update_sort_labels(void) {
    if (head_name) lv_label_set_text(head_name, s_sort_count ? "Ad" : (s_sort_desc ? "Ad ↓" : "Ad ↑"));
    if (head_count) lv_label_set_text(head_count, s_sort_count ? (s_sort_desc ? "Tür / Öğe ↓" : "Tür / Öğe ↑") : "Tür / Öğe");
}

static void fm_update_toolbar(void) {
    if (!back_btn) return;
    int enabled = s_history_n > 0;
    if (enabled) {
        lv_obj_clear_state(back_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(back_btn, LV_OPA_COVER, 0);
    } else {
        lv_obj_add_state(back_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(back_btn, LV_OPA_40, 0);
    }
}

static void fm_menu_close(void) {
    int was_open = context_backdrop || context_menu || menu_group || s_menu_focused;
    if (context_backdrop) { lv_obj_delete(context_backdrop); context_backdrop = 0; }
    context_menu = 0;
    menu_item_n = 0;
    s_menu_focused = 0;
    if (was_open) {
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, menu_prev_group);
        menu_prev_group = 0;
        if (menu_group) { lv_group_delete(menu_group); menu_group = 0; }
    }
}

static void fm_menu_overlay_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) fm_menu_close();
}

static void fm_menu_action_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_READY && !lv_obj_has_state(lv_event_get_target(e), LV_STATE_FOCUSED)) return;
    int action = (int)(intptr_t)lv_event_get_user_data(e);
    fm_menu_close();
    switch (action) {
        case 0: open_cb(0); break;
        case 1: prompt_newdir_cb(0); break;
        case 2: prompt_newfile_cb(0); break;
        case 3: rename_cb(0); break;
        case 4: clip_sel(0); break;
        case 5: clip_sel(1); break;
        case 6: del_cb(0); break;
        case 7: refresh_cb(0); break;
        case 8: fm_zip_compress_sel(); break;
        case 9: fm_zip_extract_sel(); break;
        case 10: props_cb(0); break;
        case 11: do_paste(); break;
        case 12: fm_zip_preview_sel(); break;
    }
}

static void fm_menu_key_cb(lv_event_t *e) {
    uint32_t key = lv_event_get_key(e);
    if (key == LV_KEY_ESC) fm_menu_close();
    else if (key == LV_KEY_UP && menu_group) lv_group_focus_prev(menu_group);
    else if ((key == LV_KEY_DOWN || key == LV_KEY_NEXT) && menu_group) lv_group_focus_next(menu_group);
}

static lv_obj_t *fm_menu_add_item(lv_obj_t *menu, const char *label, const char *shortcut,
                                  int action, int enabled, int primary) {
    lv_obj_t *b = lv_button_create(menu);
    lv_obj_set_size(b, LV_PCT(100), 34);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? fm_col_menu_hi() : fm_col_card()), 0);
    lv_obj_set_style_bg_opa(b, primary ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(fm_col_sel()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_style_text_color(b, lv_color_hex(enabled ? FM_TEXT : FM_TERTIARY), LV_STATE_DISABLED);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_left(b, 12, 0);
    lv_obj_set_style_pad_right(b, 12, 0);
    if (!enabled) lv_obj_add_state(b, LV_STATE_DISABLED);
    adl_focus_ring_attach(b);
    lv_obj_t *left = lv_label_create(b);
    lv_label_set_text(left, label);
    lv_obj_set_style_text_color(left, lv_color_hex(action == 6 ? FM_DANGER : (enabled ? FM_TEXT : FM_TERTIARY)), 0);
    fm_style_font(left, fm_text_font());
    lv_obj_align(left, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *right = lv_label_create(b);
    lv_label_set_text(right, shortcut);
    lv_obj_set_style_text_color(right, lv_color_hex(primary ? FM_SECONDARY : FM_TERTIARY), 0);
    fm_style_font(right, fm_small_font());
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(b, fm_menu_action_cb, LV_EVENT_CLICKED, (void *)(intptr_t)action);
    lv_obj_add_event_cb(b, fm_menu_key_cb, LV_EVENT_KEY, 0);
    lv_obj_add_event_cb(b, fm_menu_action_cb, LV_EVENT_READY, (void *)(intptr_t)action);
    if (menu_item_n < (int)(sizeof(menu_items) / sizeof(menu_items[0]))) menu_items[menu_item_n++] = b;
    return b;
}

static void fm_menu_separator(lv_obj_t *menu) {
    lv_obj_t *sep = lv_obj_create(menu);
    lv_obj_remove_style_all(sep);
    lv_obj_set_size(sep, LV_PCT(100), 9);
    lv_obj_set_scrollable(sep, false);
    lv_obj_t *line = lv_obj_create(sep);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(line, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_bg_opa(line, 110, 0);
    lv_obj_align(line, LV_ALIGN_CENTER, 0, 0);
}

static void fm_menu_show(int x, int y, int empty_space) {
    fm_menu_close();
    lv_obj_t *body = fm_body ? fm_body : lv_obj_get_parent(list_box);
    context_backdrop = lv_obj_create(body);
    lv_obj_remove_style_all(context_backdrop);
    lv_obj_set_size(context_backdrop, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(context_backdrop, 0, 0);
    lv_obj_set_style_bg_opa(context_backdrop, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(context_backdrop, true);
    lv_obj_set_scrollable(context_backdrop, false);
    lv_obj_add_event_cb(context_backdrop, fm_menu_overlay_cb, LV_EVENT_CLICKED, 0);

    context_menu = lv_obj_create(context_backdrop);
    lv_obj_remove_style_all(context_menu);
    lv_obj_set_size(context_menu, FM_MENU_W, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(context_menu, lv_color_hex(fm_col_card()), 0);
    lv_obj_set_style_bg_opa(context_menu, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(context_menu, 1, 0);
    lv_obj_set_style_border_color(context_menu, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(context_menu, fm_opa_brd(), 0);
    lv_obj_set_style_radius(context_menu, 18, 0);
    lv_obj_set_style_pad_all(context_menu, 6, 0);
    lv_obj_set_style_pad_row(context_menu, 2, 0);
    lv_obj_set_style_pad_column(context_menu, 0, 0);
    lv_obj_set_style_shadow_width(context_menu, 24, 0);
    lv_obj_set_style_shadow_color(context_menu, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(context_menu, 100, 0);
    lv_obj_set_style_shadow_offset_y(context_menu, 10, 0);
    lv_obj_set_flex_flow(context_menu, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(context_menu, false);

    int has_sel = fm_has_selection();
    const char *clip = arctian_clipboard_get();
    int has_clip = clip && clip[0];
    int is_zip = has_sel && sel >= 0 && sel < ent_n && !ents[sel].is_dir && ci_eq(ext_of(ents[sel].name), "zip");

    if (!empty_space) {
        fm_menu_add_item(context_menu, "Aç", "Enter", 0, has_sel, 1);
        fm_menu_separator(context_menu);
    }
    fm_menu_add_item(context_menu, "Yeni klasör", "", 1, 1, 0);
    fm_menu_add_item(context_menu, "Yeni dosya", "", 2, 1, 0);
    if (has_clip) fm_menu_add_item(context_menu, "Yapıştır", "Ctrl+V", 11, 1, 0);
    fm_menu_separator(context_menu);
    if (!empty_space) {
        fm_menu_add_item(context_menu, "Yeniden adlandır", "F2", 3, has_sel, 0);
        fm_menu_add_item(context_menu, "Kopyala", "Ctrl+C", 4, has_sel, 0);
        fm_menu_add_item(context_menu, "Taşı", "Ctrl+X", 5, has_sel, 0);
        fm_menu_separator(context_menu);
        fm_menu_add_item(context_menu, "ZIP olarak sıkıştır", "", 8, has_sel, 0);
        if (is_zip) {
            fm_menu_add_item(context_menu, "ZIP İçeriğini Gör", "", 12, 1, 0);
            fm_menu_add_item(context_menu, "ZIP'i buraya çıkar", "", 9, 1, 0);
        }
        fm_menu_add_item(context_menu, "Özellikler", "", 10, has_sel, 0);
        fm_menu_separator(context_menu);
        fm_menu_add_item(context_menu, "Sil", "Del", 6, has_sel, 0);
        fm_menu_separator(context_menu);
    }
    fm_menu_add_item(context_menu, "Yenile", "F5", 7, 1, 0);

    lv_obj_update_layout(context_menu);
    int bw = lv_obj_get_width(body), bh = lv_obj_get_height(body);
    lv_area_t body_area;
    lv_obj_get_coords(body, &body_area);
    int mx = x - body_area.x1, my = y - body_area.y1;
    int mw = lv_obj_get_width(context_menu), mh = lv_obj_get_height(context_menu);
    int max_x = bw - mw;
    int max_y = bh - mh;
    if (max_x < 0) max_x = 0;
    if (max_y < 0) max_y = 0;
    if (mx > max_x) mx = max_x;
    if (my > max_y) my = max_y;
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    lv_obj_set_pos(context_menu, mx, my);

    lv_indev_t *kp = lv_port_get_keypad();
    menu_prev_group = kp ? lv_indev_get_group(kp) : 0;
    menu_group = lv_group_create();
    for (int i = 0; i < menu_item_n; i++) lv_group_add_obj(menu_group, menu_items[i]);
    if (kp) lv_indev_set_group(kp, menu_group);
    if (menu_item_n) lv_group_focus_obj(menu_items[0]);
    s_menu_focused = 1;
}

static void fm_input_poll_cb(lv_timer_t *t) {
    (void)t;
    if (!A || !fm_body || !A->input || !A->input->mouse_buttons || !A->input->mouse_x || !A->input->mouse_y) return;
    lv_obj_t *shell = lv_obj_get_parent(fm_body);
    if (shell && lv_obj_is_hidden(shell)) {
        s_prev_right = (A->input->mouse_buttons() >> 1) & 1;
        s_prev_left = A->input->mouse_buttons() & 1;
        return;
    }
    int buttons = A->input->mouse_buttons();
    int right = (buttons >> 1) & 1;
    int left = buttons & 1;
    int x = A->input->mouse_x(), y = A->input->mouse_y();
    lv_area_t shell_area;
    if (shell) {
        lv_obj_get_coords(shell, &shell_area);
        if (x < shell_area.x1 || x > shell_area.x2 || y < shell_area.y1 || y > shell_area.y2) {
            if (context_menu && left && !s_prev_left) fm_menu_close();
            s_prev_right = right;
            s_prev_left = left;
            return;
        }
    }
    if (context_menu && left && !s_prev_left) {
        lv_area_t menu_area;
        lv_obj_get_coords(context_menu, &menu_area);
        if (x < menu_area.x1 || x > menu_area.x2 || y < menu_area.y1 || y > menu_area.y2)
            fm_menu_close();
    }
    if (++s_usb_poll_ticks >= 20) {
        s_usb_poll_ticks = 0;
        fm_sync_usb();
    }
    if (right && !s_prev_right) {
        if (context_menu) fm_menu_close();
        else {
            int found = -1;
            for (int i = 0; i < ent_n; i++) {
                if (!rows || !rows[i]) continue;
                lv_area_t a;
                lv_obj_get_coords(rows[i], &a);
                if (x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2) { found = i; break; }
            }
            if (found >= 0) {
                if (!fm_selected(found)) {
                    if (s_multi) for (int i = 0; i < ent_n; i++) s_multi[i] = 0;
                    if (s_multi) s_multi[found] = 1;
                    sel = found;
                    s_last_sel = found;
                    apply_sel();
                    update_detail();
                }
                fm_menu_show(x, y, 0);
            } else {
                lv_area_t a, h;
                lv_obj_get_coords(list_box, &a);
                lv_obj_get_coords(table_head, &h);
                if ((x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2) ||
                    (x >= h.x1 && x <= h.x2 && y >= h.y1 && y <= h.y2))
                    fm_menu_show(x, y, 1);
            }
        }
    }
    s_prev_right = right;
    s_prev_left = left;
}

typedef struct {
    int is_mobile;
    int side_w;
    int main_x, main_w, hpad, content_w;
    int tb_y, tb_h, pills_y, pills_h, st_h, head_h;
    int search_w, btn_sz, btn_gap, crumb_w;
    int card_y, card_h;
} fm_geom_t;

static void fm_mob_fonts_refresh(void) {
    if (s_mob_mode && mobile_shell_is_active()) {
        fm_mob_font = adl_font_get(fm_clamp(ms_dp(14), 13, 50));
        fm_mob_font_small = adl_font_get(fm_clamp(ms_dp(12), 11, 44));
        fm_mob_font_bold = adl_font_get(fm_clamp(ms_dp(20), 17, 66));
    } else {
        fm_mob_font = 0;
        fm_mob_font_small = 0;
        fm_mob_font_bold = 0;
    }
}

static void fm_calc_geom(int W, int H, fm_geom_t *g) {
    if (W < 360) W = 1080;
    if (H < 240) H = 600;
    s_mob_mode = fm_is_mobile(W);
    g->is_mobile = s_mob_mode;
    fm_mob_fonts_refresh();

    if (s_mob_mode) {
        int top_inset = mobile_shell_is_active() ? mobile_shell_status_h() : 0;
        int bot_inset = mobile_shell_is_active() ? mobile_shell_nav_h() : 0;
        g->side_w = 0;
        g->main_x = 0;
        g->main_w = W;
        g->hpad = fm_mdp(12);
        g->content_w = W - 2 * g->hpad;
        if (g->content_w < 180) g->content_w = 180;
        g->tb_y = top_inset + fm_mdp(6);
        g->tb_h = fm_mdp(50);
        g->btn_sz = fm_mdp(38);
        g->btn_gap = fm_mdp(8);
        g->pills_y = g->tb_y + g->tb_h + fm_mdp(6);
        g->pills_h = fm_mdp(40);
        g->st_h = fm_mdp(30);
        g->head_h = fm_mdp(34);
        g->search_w = g->content_w - 3 * (g->btn_sz + g->btn_gap) - fm_mdp(8);
        if (g->search_w < 96) g->search_w = 96;
        g->crumb_w = 0;
        g->card_y = g->pills_y + g->pills_h + fm_mdp(8);
        g->card_h = H - bot_inset - g->card_y - g->st_h - fm_mdp(4);
        if (g->card_h < 120) g->card_h = 120;
        list_w = g->content_w - fm_mdp(20);
        if (list_w < 100) list_w = 100;
        return;
    }

    g->side_w = (W < 620) ? 160 : 192;
    g->main_x = g->side_w;
    g->main_w = W - g->side_w;
    g->hpad = (g->main_w < 460) ? 10 : 18;
    g->content_w = g->main_w - 2 * g->hpad;
    if (g->content_w < 160) g->content_w = 160;
    g->tb_y = 8;
    g->tb_h = 52;
    g->pills_y = 0;
    g->pills_h = 0;
    g->st_h = 32;
    g->head_h = 34;
    g->btn_sz = 34;
    g->btn_gap = 8;
    g->search_w = (g->content_w < 540) ? 136 : 180;
    int right_w = g->search_w + 3 * g->btn_sz + 3 * g->btn_gap;
    g->crumb_w = g->content_w - 44 - right_w - 10;
    if (g->crumb_w < 80) g->crumb_w = 80;
    g->card_y = g->tb_y + g->tb_h + 4;
    g->card_h = H - g->card_y - g->st_h - 6;
    if (g->card_h < 120) g->card_h = 120;
    list_w = g->content_w - 20;
    if (list_w < 100) list_w = 100;
}

static void fm_apply_layout_mode(const fm_geom_t *g, int H) {
    if (!g) return;
    int mob = g->is_mobile;
    if (ui_side) {
        lv_obj_set_hidden(ui_side, mob != 0);
        if (!mob) {
            lv_obj_set_pos(ui_side, 0, 0);
            lv_obj_set_size(ui_side, g->side_w, H);
            int nlw = g->side_w - 70;
            if (nlw < 60) nlw = 60;
            for (int i = 0; i < FM_NAV; i++) if (nav_lbls[i]) lv_obj_set_width(nav_lbls[i], nlw);
        }
    }
    if (ui_tb) {
        lv_obj_set_pos(ui_tb, g->main_x + g->hpad, g->tb_y);
        lv_obj_set_size(ui_tb, g->content_w, g->tb_h);
    }
    if (back_btn) {
        lv_obj_set_size(back_btn, g->btn_sz, g->btn_sz);
        lv_obj_align(back_btn, LV_ALIGN_LEFT_MID, 0, 0);
    }
    if (crumb_box) {
        lv_obj_set_hidden(crumb_box, mob != 0);
        if (!mob) {
            lv_obj_set_pos(crumb_box, 44, (g->tb_h - g->btn_sz) / 2);
            lv_obj_set_size(crumb_box, g->crumb_w, g->btn_sz);
        }
    }
    if (s_refresh_btn) {
        lv_obj_set_hidden(s_refresh_btn, mob != 0);
        if (!mob) {
            lv_obj_set_size(s_refresh_btn, g->btn_sz, g->btn_sz);
            lv_obj_align(s_refresh_btn, LV_ALIGN_RIGHT_MID, 0, 0);
        }
    }
    if (s_rec_btn) {
        lv_obj_set_hidden(s_rec_btn, mob != 0);
        if (!mob) {
            lv_obj_set_size(s_rec_btn, g->btn_sz, g->btn_sz);
            lv_obj_align(s_rec_btn, LV_ALIGN_RIGHT_MID, -2 * (g->btn_sz + g->btn_gap), 0);
        }
    }
    if (s_newdir_btn) {
        lv_obj_set_size(s_newdir_btn, g->btn_sz, g->btn_sz);
        lv_obj_align(s_newdir_btn, LV_ALIGN_RIGHT_MID, mob ? 0 : -(g->btn_sz + g->btn_gap), 0);
    }
    if (s_mob_search_btn) {
        lv_obj_set_hidden(s_mob_search_btn, mob == 0);
        if (mob) {
            lv_obj_set_size(s_mob_search_btn, g->btn_sz, g->btn_sz);
            lv_obj_align(s_mob_search_btn, LV_ALIGN_RIGHT_MID, -(g->btn_sz + g->btn_gap), 0);
        }
    }
    if (s_mob_title_lbl) {
        lv_obj_set_hidden(s_mob_title_lbl, (!mob || s_mob_search_open) ? true : false);
        if (mob && !s_mob_search_open) {
            fm_style_font(s_mob_title_lbl, fm_heading_font());
            lv_obj_set_width(s_mob_title_lbl, g->search_w);
            lv_obj_align(s_mob_title_lbl, LV_ALIGN_LEFT_MID, g->btn_sz + fm_mdp(12), 0);
        }
    }
    if (s_search_wrap) {
        lv_obj_set_hidden(s_search_wrap, (mob && !s_mob_search_open) ? true : false);
        lv_obj_set_size(s_search_wrap, g->search_w, g->btn_sz);
        if (mob) {
            lv_obj_align(s_search_wrap, LV_ALIGN_LEFT_MID, g->btn_sz + fm_mdp(8), 0);
        } else {
            lv_obj_align(s_search_wrap, LV_ALIGN_RIGHT_MID, -3 * (g->btn_sz + g->btn_gap), 0);
        }
        if (s_search) {
            lv_obj_set_size(s_search, LV_PCT(100), g->btn_sz);
            fm_style_font(s_search, fm_text_font());
        }
    }
    if (ui_mob_pills) {
        lv_obj_set_hidden(ui_mob_pills, mob == 0);
        if (mob) {
            lv_obj_set_pos(ui_mob_pills, g->hpad, g->pills_y);
            lv_obj_set_size(ui_mob_pills, g->content_w, g->pills_h);
            for (int i = 0; i < FM_NAV; i++) {
                if (mob_pill_btns[i]) {
                    lv_obj_set_height(mob_pill_btns[i], fm_mdp(34));
                    lv_obj_set_style_pad_hor(mob_pill_btns[i], fm_mdp(14), 0);
                }
            }
        }
    }
    if (ui_list_card) {
        lv_obj_set_pos(ui_list_card, g->main_x + g->hpad, g->card_y);
        lv_obj_set_size(ui_list_card, g->content_w, g->card_h);
        lv_obj_set_style_radius(ui_list_card, mob ? fm_mdp(22) : 22, 0);
    }
    if (table_head) lv_obj_set_size(table_head, LV_PCT(100), g->head_h);
    {
        int cnt_w = mob ? fm_mdp(100) : 136;
        int nhw = list_w - 24 - cnt_w;
        if (nhw < 80) nhw = 80;
        if (head_name) {
            fm_style_font(head_name, fm_small_font());
            lv_obj_set_size(lv_obj_get_parent(head_name), nhw, g->head_h);
        }
        if (head_count) {
            fm_style_font(head_count, fm_small_font());
            lv_obj_set_width(head_count, cnt_w);
            lv_obj_set_size(lv_obj_get_parent(head_count), cnt_w, g->head_h);
        }
    }
    if (s_empty_lbl) {
        fm_style_font(s_empty_lbl, fm_text_font());
        lv_obj_set_width(s_empty_lbl, list_w - 24);
        lv_obj_align(s_empty_lbl, LV_ALIGN_CENTER, 0, g->head_h / 2);
    }
    if (ui_st) {
        int bot_inset = (mob && mobile_shell_is_active()) ? mobile_shell_nav_h() : 0;
        lv_obj_set_pos(ui_st, g->main_x + g->hpad, H - bot_inset - g->st_h - (mob ? fm_mdp(4) : 4));
        lv_obj_set_size(ui_st, g->content_w, g->st_h);
        int st_left_w = (g->content_w - 24) * 38 / 100;
        int st_right_w = (g->content_w - 24) * 58 / 100;
        if (st_left_w < 60) st_left_w = 60;
        if (st_right_w < 80) st_right_w = 80;
        if (status_lbl) {
            fm_style_font(status_lbl, fm_small_font());
            lv_obj_set_width(status_lbl, st_left_w);
        }
        if (s_det_strip_lbl) {
            fm_style_font(s_det_strip_lbl, fm_small_font());
            lv_obj_set_width(s_det_strip_lbl, st_right_w);
        }
    }
}

static void mob_search_toggle_cb(lv_event_t *e) {
    (void)e;
    if (!s_mob_mode) return;
    s_mob_search_open = !s_mob_search_open;
    if (!s_mob_search_open && s_search) {
        if (s_filter[0]) {
            lv_textarea_set_text(s_search, "");
            s_filter[0] = 0;
        }
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, 0);
    }
    if (fm_body) {
        fm_geom_t g;
        int W = lv_obj_get_width(fm_body), H = lv_obj_get_height(fm_body);
        fm_calc_geom(W, H, &g);
        fm_apply_layout_mode(&g, H);
    }
    if (s_mob_search_open && s_search) {
        search_click_cb(0);
    } else {
        refresh();
    }
}

static void build_ui(lv_obj_t *win) {
    if (mobile_shell_is_active()) {
        lv_obj_add_flag(win, LV_OBJ_FLAG_USER_4);
    }
    lv_obj_update_layout(win);
    int W = lv_obj_get_width(win), H = lv_obj_get_height(win);
    if (W < 360) W = 1080;
    if (H < 240) H = 600;
    lv_obj_set_style_bg_color(win, lv_color_hex(fm_col_bg()), 0);
    lv_obj_set_style_bg_opa(win, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(win, 0, 0);
    lv_obj_set_style_radius(win, 0, 0);
    lv_obj_set_style_pad_all(win, 0, 0);
    lv_obj_set_scrollable(win, false);

    fm_geom_t g;
    fm_calc_geom(W, H, &g);

    /* Left Sidebar: subtle surface + ultra-subtle 1px right divider */
    ui_side = lv_obj_create(win);
    lv_obj_remove_style_all(ui_side);
    lv_obj_set_scrollable(ui_side, false);
    lv_obj_set_pos(ui_side, 0, 0);
    lv_obj_set_size(ui_side, g.side_w, H);
    lv_obj_set_style_bg_color(ui_side, lv_color_hex(fm_col_surface()), 0);
    lv_obj_set_style_bg_opa(ui_side, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ui_side, 0, 0);
    lv_obj_set_style_border_width(ui_side, 1, 0);
    lv_obj_set_style_border_side(ui_side, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_color(ui_side, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(ui_side, fm_dark_glass() ? 24 : 80, 0);
    lv_obj_set_style_pad_top(ui_side, 18, 0);
    lv_obj_set_style_pad_bottom(ui_side, 14, 0);
    lv_obj_set_style_pad_left(ui_side, 10, 0);
    lv_obj_set_style_pad_right(ui_side, 10, 0);
    lv_obj_set_style_pad_row(ui_side, 4, 0);
    lv_obj_set_flex_flow(ui_side, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *side_heading = lv_label_create(ui_side);
    lv_label_set_text(side_heading, "Hızlı Erişim");
    lv_obj_set_style_text_color(side_heading, lv_color_hex(FM_TERTIARY), 0);
    fm_style_font(side_heading, fm_small_font());
    lv_obj_set_style_pad_left(side_heading, 12, 0);
    lv_obj_set_style_pad_top(side_heading, 2, 0);
    lv_obj_set_style_pad_bottom(side_heading, 6, 0);
    for (int i = 0; i < FM_NAV; i++) mk_nav(ui_side, i);

    s_usb_eject_btn = mk_btn(ui_side, "USB Çıkar", LV_PCT(100), 34, fm_col_card(), fm_usb_eject_cb, 0);
    lv_obj_set_hidden(s_usb_eject_btn, true);

    /* Right Main Area: Clean Header / Toolbar (52px) */
    lv_obj_t *toolbar = lv_obj_create(win);
    lv_obj_remove_style_all(toolbar);
    lv_obj_set_scrollable(toolbar, false);
    lv_obj_set_size(toolbar, g.content_w, g.tb_h);
    lv_obj_set_pos(toolbar, g.main_x + g.hpad, g.tb_y);
    lv_obj_set_style_bg_opa(toolbar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(toolbar, 0, 0);
    ui_tb = toolbar;

    back_btn = mk_icon_btn(toolbar, FM_SVG_BACK, FM_TEXT, g.btn_sz, fm_back_cb, 0);
    lv_obj_align(back_btn, LV_ALIGN_LEFT_MID, 0, 0);
    path_lbl = 0;

    crumb_box = lv_obj_create(toolbar);
    lv_obj_remove_style_all(crumb_box);
    lv_obj_set_size(crumb_box, g.crumb_w, g.btn_sz);
    lv_obj_set_pos(crumb_box, 44, (g.tb_h - g.btn_sz) / 2);
    lv_obj_set_flex_flow(crumb_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(crumb_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(crumb_box, 4, 0);
    lv_obj_set_scrollable(crumb_box, false);

    s_refresh_btn = mk_icon_btn(toolbar, FM_SVG_REFRESH, FM_TEXT, g.btn_sz, refresh_cb, 0);
    lv_obj_align(s_refresh_btn, LV_ALIGN_RIGHT_MID, 0, 0);

    s_newdir_btn = mk_icon_btn(toolbar, FM_SVG_NEWDIR, FM_TEXT, g.btn_sz, prompt_newdir_cb, 0);
    lv_obj_align(s_newdir_btn, LV_ALIGN_RIGHT_MID, -(g.btn_sz + g.btn_gap), 0);

    s_mob_search_btn = mk_icon_btn(toolbar, FM_SVG_SEARCH, FM_TEXT, g.btn_sz, mob_search_toggle_cb, 0);
    lv_obj_align(s_mob_search_btn, LV_ALIGN_RIGHT_MID, -(g.btn_sz + g.btn_gap), 0);

    s_mob_title_lbl = lv_label_create(toolbar);
    lv_label_set_text(s_mob_title_lbl, "Dosyalarım");
    lv_label_set_long_mode(s_mob_title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(s_mob_title_lbl, lv_color_hex(FM_TEXT), 0);
    fm_style_font(s_mob_title_lbl, fm_heading_font());

    s_rec_btn = lv_button_create(toolbar);
    lv_obj_set_size(s_rec_btn, g.btn_sz, g.btn_sz);
    lv_obj_set_style_radius(s_rec_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_rec_btn, lv_color_hex(fm_col_pill()), 0);
    lv_obj_set_style_bg_opa(s_rec_btn, fm_dark_glass() ? 185 : 220, 0);
    lv_obj_set_style_bg_color(s_rec_btn, lv_color_hex(fm_col_hover()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(s_rec_btn, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_style_border_width(s_rec_btn, 1, 0);
    lv_obj_set_style_border_color(s_rec_btn, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(s_rec_btn, fm_dark_glass() ? 28 : 90, 0);
    lv_obj_set_style_shadow_width(s_rec_btn, 0, 0);
    lv_obj_set_style_pad_all(s_rec_btn, 0, 0);
    adl_focus_ring_attach(s_rec_btn);
    s_rec_ico_off = fm_make_svg_icon(s_rec_btn, FM_SVG_SUBDIR, FM_TEXT, 16);
    if (s_rec_ico_off) { lv_obj_set_clickable(s_rec_ico_off, false); lv_obj_center(s_rec_ico_off); }
    s_rec_ico_on = fm_make_svg_icon(s_rec_btn, FM_SVG_SUBDIR, fm_accent_bright(), 16);
    if (s_rec_ico_on) {
        lv_obj_set_clickable(s_rec_ico_on, false);
        lv_obj_center(s_rec_ico_on);
        lv_obj_set_hidden(s_rec_ico_on, true);
    }
    lv_obj_add_event_cb(s_rec_btn, rec_toggle_cb, LV_EVENT_CLICKED, 0);
    lv_obj_align(s_rec_btn, LV_ALIGN_RIGHT_MID, -2 * (g.btn_sz + g.btn_gap), 0);

    s_search_wrap = lv_obj_create(toolbar);
    lv_obj_remove_style_all(s_search_wrap);
    lv_obj_set_scrollable(s_search_wrap, false);
    lv_obj_set_size(s_search_wrap, g.search_w, g.btn_sz);
    lv_obj_align(s_search_wrap, LV_ALIGN_RIGHT_MID, -3 * (g.btn_sz + g.btn_gap), 0);
    lv_obj_set_style_bg_color(s_search_wrap, lv_color_hex(fm_col_surface()), 0);
    lv_obj_set_style_bg_opa(s_search_wrap, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_search_wrap, 1, 0);
    lv_obj_set_style_border_color(s_search_wrap, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(s_search_wrap, fm_dark_glass() ? 36 : 120, 0);
    lv_obj_set_style_radius(s_search_wrap, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(s_search_wrap, search_click_cb, LV_EVENT_CLICKED, 0);

    s_search = lv_textarea_create(s_search_wrap);
    lv_textarea_set_one_line(s_search, true);
    lv_obj_set_scrollbar_mode(s_search, LV_SCROLLBAR_MODE_OFF);
    lv_textarea_set_cursor_click_pos(s_search, true);
    lv_obj_set_size(s_search, LV_PCT(100), g.btn_sz);
    lv_obj_center(s_search);
    lv_textarea_set_placeholder_text(s_search, "Ara...");
    lv_obj_set_style_bg_opa(s_search, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_search, 0, 0);
    lv_obj_set_style_shadow_width(s_search, 0, 0);
    lv_obj_set_style_radius(s_search, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_left(s_search, 32, 0);
    lv_obj_set_style_pad_right(s_search, 12, 0);
    fm_style_font(s_search, fm_text_font());
    lv_obj_set_style_text_color(s_search, lv_color_hex(FM_TEXT), 0);
    lv_obj_set_style_text_color(s_search, lv_color_hex(FM_SECONDARY), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(s_search, fm_search_changed_cb, LV_EVENT_VALUE_CHANGED, 0);
    lv_obj_add_event_cb(s_search, search_click_cb, LV_EVENT_CLICKED, 0);
    lv_obj_add_event_cb(s_search, fm_escape_cb, LV_EVENT_KEY, 0);
    adl_focus_ring_attach(s_search);

    {
        lv_obj_t *sic = fm_make_svg_icon(s_search_wrap, FM_SVG_SEARCH, FM_SECONDARY, 14);
        if (sic) {
            lv_obj_set_clickable(sic, false);
            lv_obj_set_ignore_layout(sic, true);
            lv_obj_align(sic, LV_ALIGN_LEFT_MID, 12, 0);
        }
    }

    /* Mobile One UI 9 Location Pills Row (scrollable horizontally) */
    ui_mob_pills = lv_obj_create(win);
    lv_obj_remove_style_all(ui_mob_pills);
    lv_obj_set_scroll_dir(ui_mob_pills, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(ui_mob_pills, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(ui_mob_pills, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ui_mob_pills, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(ui_mob_pills, fm_mdp(8), 0);
    lv_obj_set_style_pad_ver(ui_mob_pills, fm_mdp(2), 0);
    for (int i = 0; i < FM_NAV; i++) {
        mob_pill_btns[i] = 0;
        mob_pill_lbls[i] = 0;
        if (i == 5) continue; /* keep core 5 pills (+ USB when present) */
        lv_obj_t *pb = lv_button_create(ui_mob_pills);
        lv_obj_set_size(pb, LV_SIZE_CONTENT, fm_mdp(34));
        lv_obj_set_style_radius(pb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(pb, lv_color_hex(fm_col_card()), 0);
        lv_obj_set_style_bg_opa(pb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(pb, 1, 0);
        lv_obj_set_style_border_color(pb, lv_color_hex(fm_col_brd()), 0);
        lv_obj_set_style_border_opa(pb, fm_dark_glass() ? 36 : 120, 0);
        lv_obj_set_style_shadow_width(pb, 0, 0);
        lv_obj_set_style_pad_hor(pb, fm_mdp(14), 0);
        lv_obj_set_style_pad_ver(pb, 0, 0);
        lv_obj_add_event_cb(pb, nav_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)NAV_PATH[i]);

        lv_obj_t *pl = lv_label_create(pb);
        lv_label_set_text(pl, NAV_LABEL[i]);
        lv_obj_set_style_text_color(pl, lv_color_hex(FM_SECONDARY), 0);
        fm_style_font(pl, fm_small_font());
        lv_obj_center(pl);

        mob_pill_btns[i] = pb;
        mob_pill_lbls[i] = pl;
        if (i == FM_NAV - 1) lv_obj_set_hidden(pb, true);
    }

    /* One UI 9 Rounded File Card (radius 22, ADL_SURFACE_2, border_opa 22) */
    ui_list_card = lv_obj_create(win);
    lv_obj_remove_style_all(ui_list_card);
    lv_obj_set_scrollable(ui_list_card, false);
    lv_obj_set_pos(ui_list_card, g.main_x + g.hpad, g.card_y);
    lv_obj_set_size(ui_list_card, g.content_w, g.card_h);
    lv_obj_set_style_bg_color(ui_list_card, lv_color_hex(fm_col_card()), 0);
    lv_obj_set_style_bg_opa(ui_list_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ui_list_card, 22, 0);
    lv_obj_set_style_border_width(ui_list_card, 1, 0);
    lv_obj_set_style_border_color(ui_list_card, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(ui_list_card, fm_dark_glass() ? 22 : 80, 0);
    lv_obj_set_style_pad_top(ui_list_card, 8, 0);
    lv_obj_set_style_pad_bottom(ui_list_card, 8, 0);
    lv_obj_set_style_pad_left(ui_list_card, 10, 0);
    lv_obj_set_style_pad_right(ui_list_card, 10, 0);
    lv_obj_set_style_pad_row(ui_list_card, 2, 0);
    lv_obj_set_flex_flow(ui_list_card, LV_FLEX_FLOW_COLUMN);

    table_head = lv_obj_create(ui_list_card);
    lv_obj_remove_style_all(table_head);
    lv_obj_set_size(table_head, LV_PCT(100), g.head_h);
    lv_obj_set_flex_flow(table_head, LV_FLEX_FLOW_ROW);
    lv_obj_set_scrollable(table_head, false);
    lv_obj_set_style_pad_left(table_head, 12, 0);
    lv_obj_set_style_pad_right(table_head, 12, 0);
    lv_obj_set_style_border_width(table_head, 1, 0);
    lv_obj_set_style_border_side(table_head, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(table_head, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(table_head, fm_dark_glass() ? 20 : 60, 0);

    int nhw = list_w - 24 - 136;
    if (nhw < 80) nhw = 80;
    lv_obj_t *name_head_btn = lv_button_create(table_head);
    lv_obj_set_size(name_head_btn, nhw, g.head_h);
    lv_obj_set_style_bg_opa(name_head_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(name_head_btn, lv_color_hex(fm_col_hover()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(name_head_btn, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_style_radius(name_head_btn, 10, 0);
    lv_obj_set_style_border_width(name_head_btn, 0, 0);
    lv_obj_set_style_shadow_width(name_head_btn, 0, 0);
    lv_obj_set_style_pad_all(name_head_btn, 0, 0);
    adl_focus_ring_attach(name_head_btn);
    head_name = lv_label_create(name_head_btn);
    lv_label_set_text(head_name, "Ad ↑");
    lv_obj_set_style_text_color(head_name, lv_color_hex(FM_TERTIARY), 0);
    fm_style_font(head_name, fm_small_font());
    lv_obj_align(head_name, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_event_cb(name_head_btn, fm_header_sort_cb, LV_EVENT_CLICKED, (void *)(intptr_t)0);

    lv_obj_t *count_head_btn = lv_button_create(table_head);
    lv_obj_set_size(count_head_btn, 136, g.head_h);
    lv_obj_set_style_bg_opa(count_head_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(count_head_btn, lv_color_hex(fm_col_hover()), LV_STATE_HOVERED);
    lv_obj_set_style_bg_opa(count_head_btn, LV_OPA_COVER, LV_STATE_HOVERED);
    lv_obj_set_style_radius(count_head_btn, 10, 0);
    lv_obj_set_style_border_width(count_head_btn, 0, 0);
    lv_obj_set_style_shadow_width(count_head_btn, 0, 0);
    lv_obj_set_style_pad_all(count_head_btn, 0, 0);
    adl_focus_ring_attach(count_head_btn);
    head_count = lv_label_create(count_head_btn);
    lv_label_set_text(head_count, "Tür / Öğe");
    lv_obj_set_style_text_color(head_count, lv_color_hex(FM_TERTIARY), 0);
    fm_style_font(head_count, fm_small_font());
    lv_obj_set_width(head_count, 136);
    lv_obj_set_style_text_align(head_count, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(head_count, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(count_head_btn, fm_header_sort_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);

    list_box = lv_obj_create(ui_list_card);
    lv_obj_remove_style_all(list_box);
    lv_obj_set_width(list_box, LV_PCT(100));
    lv_obj_set_flex_grow(list_box, 1);
    lv_obj_set_style_bg_opa(list_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(list_box, 2, 0);
    lv_obj_set_style_pad_row(list_box, 1, 0);
    lv_obj_set_flex_flow(list_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list_box, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_event_cb(list_box, fm_menu_overlay_cb, LV_EVENT_CLICKED, 0);

    s_empty_lbl = lv_label_create(ui_list_card);
    lv_label_set_text(s_empty_lbl, "");
    lv_obj_set_style_text_color(s_empty_lbl, lv_color_hex(FM_SECONDARY), 0);
    fm_style_font(s_empty_lbl, fm_text_font());
    lv_obj_set_style_text_align(s_empty_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_empty_lbl, list_w - 24);
    lv_obj_set_ignore_layout(s_empty_lbl, true);
    lv_obj_align(s_empty_lbl, LV_ALIGN_CENTER, 0, g.head_h / 2);
    lv_obj_set_hidden(s_empty_lbl, true);

    /* Hidden compatibility container so legacy detail references stay valid */
    ui_det = lv_obj_create(win);
    lv_obj_remove_style_all(ui_det);
    lv_obj_set_size(ui_det, 0, 0);
    lv_obj_set_hidden(ui_det, true);
    det_name = lv_label_create(ui_det);
    det_meta = lv_label_create(ui_det);
    det_hint = lv_label_create(ui_det);
    det_prev = lv_label_create(ui_det);
    det_zip_btn = mk_btn(ui_det, "ZIP", 10, 10, ADL_ACCENT, det_zip_btn_cb, 0);

    /* Compact Bottom Info Strip (32px, borderless/subtle) */
    ui_st = lv_obj_create(win);
    lv_obj_remove_style_all(ui_st);
    lv_obj_set_scrollable(ui_st, false);
    lv_obj_set_size(ui_st, g.content_w, g.st_h);
    lv_obj_set_pos(ui_st, g.main_x + g.hpad, H - g.st_h - 4);
    lv_obj_set_style_bg_opa(ui_st, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ui_st, 0, 0);
    lv_obj_set_style_pad_left(ui_st, 8, 0);
    lv_obj_set_style_pad_right(ui_st, 8, 0);

    int st_left_w = (g.content_w - 24) * 42 / 100;
    int st_right_w = (g.content_w - 24) * 54 / 100;
    if (st_left_w < 60) st_left_w = 60;
    if (st_right_w < 80) st_right_w = 80;

    status_lbl = lv_label_create(ui_st);
    lv_label_set_text(status_lbl, "0 öğe");
    lv_label_set_long_mode(status_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(status_lbl, st_left_w);
    lv_obj_set_style_text_color(status_lbl, lv_color_hex(FM_TERTIARY), 0);
    fm_style_font(status_lbl, fm_small_font());
    lv_obj_align(status_lbl, LV_ALIGN_LEFT_MID, 0, 0);

    s_det_strip_lbl = lv_label_create(ui_st);
    lv_label_set_text(s_det_strip_lbl, s_mob_mode ? cwd : "Sağ tık: işlemler");
    lv_label_set_long_mode(s_det_strip_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_det_strip_lbl, st_right_w);
    lv_obj_set_style_text_align(s_det_strip_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(s_det_strip_lbl, lv_color_hex(FM_TERTIARY), 0);
    fm_style_font(s_det_strip_lbl, fm_small_font());
    lv_obj_align(s_det_strip_lbl, LV_ALIGN_RIGHT_MID, 0, 0);

    fm_apply_layout_mode(&g, H);
}

static void fm_relayout(lv_obj_t *win) {
    if (!win) return;
    int W = lv_obj_get_width(win), H = lv_obj_get_height(win);
    if (W < 360 || H < 240) return;

    fm_geom_t g;
    fm_calc_geom(W, H, &g);
    fm_apply_layout_mode(&g, H);

    if (context_menu) fm_menu_close();
    refresh();
}

static void fm_resize_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_SIZE_CHANGED)
        fm_relayout(lv_event_get_target(e));
}

static void fm_relayout_timer_cb(lv_timer_t *t) {
    (void)t;
    relayout_timer = 0;
    if (fm_body) fm_relayout(fm_body);
}

/* ------------------------------------------------------------------ */
/* Dosya/Klasör kopyalama, taşıma, ZIP                                */
/* ------------------------------------------------------------------ */
static void fm_split(const char *full, char *dir, int dcap, char *nm, int ncap) {
    int last = -1;
    for (int i = 0; full[i]; i++) if (full[i] == '/') last = i;
    scpy(nm, ncap, full + last + 1);
    if (last < 0) { dir[0] = 0; return; }
    int k = 0;
    for (int i = 0; i < last && k < dcap - 1; i++) dir[k++] = full[i];
    dir[k] = 0;
}

static void fm_full_in(const char *dir, const char *nm, char *out, int cap) {
    out[0] = 0;
    if (dir[0]) { scat(out, cap, dir); int l = slen(out); if (l > 0 && out[l - 1] != '/') scat(out, cap, "/"); }
    scat(out, cap, nm);
}

static int fm_copy_one(const char *src_full, const char *dst_dir,
                       char *dst_nm_out, int cap) {
    if (!A || !A->fs || !A->fs->stat) return 0;
    asi_stat_t st;
    if (A->fs->stat(src_full, &st) != 0) return 0;

    char sdir[FM_PATH], snm[FM_NAME];
    fm_split(src_full, sdir, sizeof(sdir), snm, sizeof(snm));
    if (!snm[0]) return 0;

    if (st.is_dir) {
        char sp_slash[FM_PATH], dp_slash[FM_PATH];
        scpy(sp_slash, sizeof(sp_slash), src_full); scat(sp_slash, sizeof(sp_slash), "/");
        scpy(dp_slash, sizeof(dp_slash), dst_dir); scat(dp_slash, sizeof(dp_slash), "/");
        if (starts_with(dp_slash, sp_slash)) return 0; /* Kendisinin icine kopyalanamaz */
    }

    char cand[FM_NAME];
    scpy(cand, FM_NAME, snm);
    for (int t = 0; t < 6; t++) {
        char full[FM_PATH];
        fm_full_in(dst_dir, cand, full, sizeof(full));
        if (!fm_path_exists(full)) {
            if (dst_nm_out) scpy(dst_nm_out, cap, cand);
            if (st.is_dir) return fm_copy_tree_into(src_full, full, 0);
            return fm_copy_file_data(src_full, dst_dir, cand);
        }
        char alt[FM_NAME], nb[8];
        scpy(alt, FM_NAME, snm);
        if (t == 0) scat(alt, FM_NAME, " (kopya)");
        else { u2s(nb, sizeof(nb), (uint32_t)(t + 1)); scat(alt, FM_NAME, " (kopya "); scat(alt, FM_NAME, nb); scat(alt, FM_NAME, ")"); }
        scpy(cand, FM_NAME, alt);
    }
    return 0;
}

static void push_op(const fm_op_t *op) {
    if (s_op_n >= FM_UNDO_LV) {
        for (int i = 1; i < FM_UNDO_LV; i++) s_ops[i - 1] = s_ops[i];
        s_op_n--;
    }
    s_ops[s_op_n++] = *op;
}

static void clip_sel(int cut) {
    static char acc[2048];
    acc[0] = 0;
    int n = 0;
    for (int i = 0; i < ent_n; i++) {
        if (!fm_selected(i)) continue;
        char full[FM_PATH];
        path_child(cwd, ents[i].rel, 0, full, sizeof(full));
        if (n) scat(acc, sizeof(acc), "\n");
        scat(acc, sizeof(acc), full);
        n++;
    }
    if (!n) {
        if (status_lbl) lv_label_set_text(status_lbl, "Seçili öge yok");
        return;
    }
    arctian_clipboard_set(acc);
    s_cut = cut;
    if (status_lbl) {
        char st[64];
        u2s(st, sizeof(st), (uint32_t)n);
        scat(st, sizeof(st), cut ? " öge kesildi" : " öge kopyalandı");
        lv_label_set_text(status_lbl, st);
    }
}

static void do_paste(void) {
    const char *clip = arctian_clipboard_get();
    if (!clip || !clip[0]) {
        if (status_lbl) lv_label_set_text(status_lbl, "Panoda öge yok");
        return;
    }
    char srcs[FM_UNDO_FILES][FM_PATH];
    int n = 0;
    const char *p = clip;
    while (*p && n < FM_UNDO_FILES) {
        char line[FM_PATH];
        int k = 0;
        while (*p && *p != '\n' && k < FM_PATH - 1) line[k++] = *p++;
        line[k] = 0;
        if (*p == '\n') p++;
        if (!line[0] || !fm_path_exists(line)) continue;
        scpy(srcs[n], FM_PATH, line);
        n++;
    }
    if (!n) {
        if (status_lbl) lv_label_set_text(status_lbl, "Panoda öge yok");
        return;
    }
    fm_op_t op;
    op.type = s_cut ? 2 : 1;
    op.n = 0;
    for (int i = 0; i < n; i++) {
        char dname[FM_NAME];
        if (!fm_copy_one(srcs[i], cwd, dname, sizeof(dname))) continue;
        char dfull[FM_PATH];
        fm_full_in(cwd, dname, dfull, sizeof(dfull));
        scpy(op.src[op.n], FM_PATH, srcs[i]);
        scpy(op.dst[op.n], FM_PATH, dfull);
        op.n++;
        if (s_cut) {
            if (!fm_is_protected(srcs[i])) fm_remove_tree(srcs[i], 0);
        }
    }
    if (s_cut) s_cut = 0;
    if (op.n > 0) push_op(&op);
    if (status_lbl) {
        char st[64];
        u2s(st, sizeof(st), (uint32_t)op.n);
        scat(st, sizeof(st), " öge yapıştırıldı");
        lv_label_set_text(status_lbl, st);
    }
    refresh();
}

static void fm_zip_compress_sel(void) {
    if (!fm_has_selection() || !A || !A->mem || !A->mem->alloc) return;
    int first = -1, cnt = 0;
    for (int i = 0; i < ent_n; i++) {
        if (!fm_selected(i)) continue;
        if (first < 0) first = i;
        cnt++;
    }
    if (first < 0 || cnt <= 0) return;

    const char **paths = (const char **)A->mem->alloc((size_t)cnt * sizeof(const char *));
    char *buf = (char *)A->mem->alloc((size_t)cnt * FM_PATH);
    if (!paths || !buf) {
        if (paths) A->mem->free(paths);
        if (buf) A->mem->free(buf);
        return;
    }
    int k = 0;
    for (int i = 0; i < ent_n; i++) {
        if (!fm_selected(i)) continue;
        char *dst = buf + k * FM_PATH;
        path_child(cwd, ents[i].rel, 0, dst, FM_PATH);
        paths[k++] = dst;
    }

    char out_zip[FM_PATH], zname[FM_NAME];
    scpy(zname, sizeof(zname), ents[first].name);
    scat(zname, sizeof(zname), ".zip");
    path_child(cwd, zname, 0, out_zip, sizeof(out_zip));

    int added = 0;
    int rc = mz_zip_create(A, out_zip, paths, k, 1, &added);
    A->mem->free(paths);
    A->mem->free(buf);

    if (rc == 0) {
        if (status_lbl) {
            char st[96];
            scpy(st, sizeof(st), "ZIP oluşturuldu: ");
            scat(st, sizeof(st), zname);
            lv_label_set_text(status_lbl, st);
        }
        refresh();
    } else if (status_lbl) {
        lv_label_set_text(status_lbl, "ZIP oluşturulamadı");
    }
}

static void fm_zip_extract_sel(void) {
    if (sel < 0 || sel >= ent_n || ents[sel].is_dir) return;
    char zfull[FM_PATH];
    path_child(cwd, ents[sel].rel, 0, zfull, sizeof(zfull));
    int ext = 0;
    if (mz_zip_extract(A, zfull, cwd, &ext) == 0) {
        if (status_lbl) {
            char st[64], nb[12];
            u2s(nb, sizeof(nb), (uint32_t)ext);
            scpy(st, sizeof(st), "ZIP çıkarıldı: ");
            scat(st, sizeof(st), nb);
            scat(st, sizeof(st), " öge");
            lv_label_set_text(status_lbl, st);
        }
        refresh();
    } else if (status_lbl) {
        lv_label_set_text(status_lbl, "ZIP çıkarılamadı");
    }
}

static lv_obj_t *s_props_ov = 0;
static lv_obj_t *s_zip_ov = 0;

static void props_close_cb(lv_event_t *e) {
    lv_obj_t *ov = (lv_obj_t *)lv_event_get_user_data(e);
    if (!ov) return;
    if (ov == s_props_ov) s_props_ov = 0;
    if (ov == s_zip_ov) s_zip_ov = 0;
    lv_obj_delete(ov);
}

static void fm_zip_preview_sel(void) {
    if (sel < 0 || sel >= ent_n || ents[sel].is_dir || !A || !A->mem || !A->mem->alloc) return;
    char zfull[FM_PATH];
    path_child(cwd, ents[sel].rel, 0, zfull, sizeof(zfull));

    const int max_entries = 64;
    mz_zip_info_t *info = (mz_zip_info_t *)A->mem->alloc((size_t)max_entries * sizeof(mz_zip_info_t));
    if (!info) return;
    int tot = 0;
    if (mz_zip_list(A, zfull, info, max_entries, &tot) != 0) {
        A->mem->free(info);
        if (status_lbl) lv_label_set_text(status_lbl, "ZIP içeriği okunamadı");
        return;
    }

    if (s_zip_ov) { lv_obj_t *old = s_zip_ov; s_zip_ov = 0; lv_obj_delete(old); }
    lv_obj_t *ov = lv_obj_create(lv_screen_active());
    s_zip_ov = ov;
    lv_obj_remove_style_all(ov);
    lv_obj_set_style_bg_color(ov, lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(ov, 150, 0);
    lv_obj_set_size(ov, LV_PCT(100), LV_PCT(100));
    lv_obj_align(ov, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_clickable(ov, true);
    lv_obj_set_scrollable(ov, false);

    lv_obj_t *p = lv_obj_create(ov);
    lv_obj_remove_style_all(p);
    {
        int sw = fm_body ? lv_obj_get_width(fm_body) : 560;
        int pw = s_mob_mode ? fm_clamp(sw - fm_mdp(28), 260, 560) : 560;
        int ph = s_mob_mode ? fm_mdp(380) : 400;
        lv_obj_set_size(p, pw, ph);
    }
    lv_obj_center(p);
    lv_obj_set_style_bg_color(p, lv_color_hex(fm_col_card()), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 22, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(p, fm_opa_brd(), 0);
    lv_obj_set_style_pad_all(p, 20, 0);
    lv_obj_set_style_pad_row(p, 12, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(p, false);

    char hdr[160], nb[12];
    scpy(hdr, sizeof(hdr), "ZIP İçeriği — ");
    scat(hdr, sizeof(hdr), ents[sel].name);
    scat(hdr, sizeof(hdr), " (");
    u2s(nb, sizeof(nb), (uint32_t)tot);
    scat(hdr, sizeof(hdr), nb);
    scat(hdr, sizeof(hdr), " öge)");
    lv_obj_t *tl = lv_label_create(p);
    lv_label_set_text(tl, hdr);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(tl, LV_PCT(100));
    lv_obj_set_style_text_color(tl, lv_color_hex(ADL_TEXT), 0);
    fm_style_font(tl, fm_heading_font());

    lv_obj_t *lst = lv_obj_create(p);
    lv_obj_remove_style_all(lst);
    lv_obj_set_width(lst, LV_PCT(100));
    lv_obj_set_flex_grow(lst, 1);
    lv_obj_set_style_bg_color(lst, lv_color_hex(fm_col_surface()), 0);
    lv_obj_set_style_bg_opa(lst, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(lst, 16, 0);
    lv_obj_set_style_border_width(lst, 1, 0);
    lv_obj_set_style_border_color(lst, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(lst, fm_opa_brd(), 0);
    lv_obj_set_style_pad_all(lst, 10, 0);
    lv_obj_set_style_pad_row(lst, 4, 0);
    lv_obj_set_flex_flow(lst, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(lst, LV_DIR_VER);

    int lim = tot < max_entries ? tot : max_entries;
    if (lim == 0) {
        lv_obj_t *el = lv_label_create(lst);
        lv_label_set_text(el, "Arşiv boş.");
        lv_obj_set_style_text_color(el, lv_color_hex(FM_SECONDARY), 0);
        fm_style_font(el, fm_text_font());
    } else {
        for (int i = 0; i < lim; i++) {
            lv_obj_t *r = lv_obj_create(lst);
            lv_obj_remove_style_all(r);
            lv_obj_set_size(r, LV_PCT(100), 24);
            lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(r, 8, 0);
            lv_obj_set_scrollable(r, false);

            lv_obj_t *nl = lv_label_create(r);
            lv_label_set_text(nl, info[i].name);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
            lv_obj_set_flex_grow(nl, 1);
            lv_obj_set_style_text_color(nl, lv_color_hex(info[i].is_dir ? 0x60A5FA : ADL_TEXT), 0);
            fm_style_font(nl, fm_font_small ? fm_font_small : fm_text_font());

            char sz[24];
            if (info[i].is_dir) scpy(sz, sizeof(sz), "Klasör");
            else human(sz, sizeof(sz), info[i].uncomp_size);
            lv_obj_t *sl = lv_label_create(r);
            lv_label_set_text(sl, sz);
            lv_obj_set_style_text_color(sl, lv_color_hex(FM_SECONDARY), 0);
            fm_style_font(sl, fm_font_small ? fm_font_small : fm_text_font());
        }
        if (tot > max_entries) {
            lv_obj_t *ml = lv_label_create(lst);
            lv_label_set_text(ml, "... (ilk 64 öge gösteriliyor)");
            lv_obj_set_style_text_color(ml, lv_color_hex(FM_TERTIARY), 0);
            fm_style_font(ml, fm_font_small ? fm_font_small : fm_text_font());
        }
    }
    A->mem->free(info);

    lv_obj_t *b = lv_button_create(p);
    lv_obj_set_size(b, 114, 36);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(ADL_ACCENT), 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, props_close_cb, LV_EVENT_CLICKED, ov);
    lv_obj_t *bl = lv_label_create(b);
    lv_label_set_text(bl, "Kapat");
    lv_obj_set_style_text_color(bl, lv_color_hex(0xFFFFFF), 0);
    fm_style_font(bl, fm_text_font());
    lv_obj_center(bl);
}

static void props_show(void) {
    if (sel < 0 || sel >= ent_n) {
        if (status_lbl) lv_label_set_text(status_lbl, "Önce bir öge seçin");
        return;
    }
    fm_ent_t *en = &ents[sel];
    char full[FM_PATH];
    path_child(cwd, en->rel, en->is_dir, full, sizeof(full));

    asi_stat_t st;
    int have = 0;
    if (A && A->fs && A->fs->stat) have = (A->fs->stat(full, &st) == 0);

    if (s_props_ov) { lv_obj_t *old = s_props_ov; s_props_ov = 0; lv_obj_delete(old); }
    lv_obj_t *ov = lv_obj_create(lv_screen_active());
    s_props_ov = ov;
    lv_obj_remove_style_all(ov);
    lv_obj_set_style_bg_color(ov, lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(ov, 150, 0);
    lv_obj_set_size(ov, LV_PCT(100), LV_PCT(100));
    lv_obj_align(ov, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_clickable(ov, true);
    lv_obj_set_scrollable(ov, false);

    lv_obj_t *p = lv_obj_create(ov);
    lv_obj_remove_style_all(p);
    {
        int sw = fm_body ? lv_obj_get_width(fm_body) : 520;
        int pw = s_mob_mode ? fm_clamp(sw - fm_mdp(28), 260, 520) : 520;
        int ph = s_mob_mode ? fm_mdp(320) : 320;
        lv_obj_set_size(p, pw, ph);
    }
    lv_obj_center(p);
    lv_obj_set_style_bg_color(p, lv_color_hex(fm_col_card()), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 22, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(p, fm_opa_brd(), 0);
    lv_obj_set_style_pad_all(p, 20, 0);
    lv_obj_set_style_pad_row(p, 8, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(p, false);

    lv_obj_t *t = lv_label_create(p);
    lv_label_set_text(t, "Özellikler");
    lv_obj_set_style_text_color(t, lv_color_hex(ADL_TEXT), 0);
    fm_style_font(t, fm_heading_font());

    char v0[FM_PATH + 8], v1[FM_NAME], v2[64], v3[96], perm[32];
    scpy(v1, sizeof(v1), en->name);
    if (en->is_dir) scpy(v2, sizeof(v2), "Klasör");
    else {
        const char *ex = ext_of(en->name);
        if (ex[0]) { scpy(v2, sizeof(v2), "Dosya ("); scat(v2, sizeof(v2), ex); scat(v2, sizeof(v2), ")"); }
        else scpy(v2, sizeof(v2), "Dosya");
    }
    if (have && !st.is_dir) human(v3, sizeof(v3), st.size);
    else if (en->is_dir) scpy(v3, sizeof(v3), "-");
    else scpy(v3, sizeof(v3), "bilinmiyor");
    if (have) {
        uint32_t m = st.mode & 0777u;
        perm[0] = '0';
        perm[1] = (char)('0' + ((m >> 6) & 7));
        perm[2] = (char)('0' + ((m >> 3) & 7));
        perm[3] = (char)('0' + (m & 7));
        perm[4] = 0;
    } else scpy(perm, sizeof(perm), "-");
    scpy(v0, sizeof(v0), full);

    const char *labels[5] = {"Ad", "Tür", "Boyut", "İzinler", "Yol"};
    const char *vals[5] = {v1, v2, v3, perm, v0};
    for (int i = 0; i < 5; i++) {
        lv_obj_t *r = lv_obj_create(p);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, LV_PCT(100), 26);
        lv_obj_set_scrollable(r, false);
        lv_obj_t *l = lv_label_create(r);
        lv_label_set_text(l, labels[i]);
        lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT_DIM), 0);
        fm_style_font(l, fm_text_font());
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *vl = lv_label_create(r);
        lv_label_set_text(vl, vals[i]);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(vl, s_mob_mode ? fm_mdp(180) : 360);
        lv_obj_set_style_text_color(vl, lv_color_hex(ADL_TEXT), 0);
        fm_style_font(vl, fm_text_font());
        lv_obj_align(vl, LV_ALIGN_RIGHT_MID, 0, 0);
    }

    lv_obj_t *b = lv_button_create(p);
    lv_obj_set_size(b, 114, 36);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(ADL_ACCENT), 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_align(b, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_add_event_cb(b, props_close_cb, LV_EVENT_CLICKED, ov);
    lv_obj_add_event_cb(ov, props_close_cb, LV_EVENT_CLICKED, ov);
    lv_obj_t *bl = lv_label_create(b);
    lv_label_set_text(bl, "Kapat");
    lv_obj_set_style_text_color(bl, lv_color_hex(0xFFFFFF), 0);
    fm_style_font(bl, fm_text_font());
    lv_obj_center(bl);
}

static void props_cb(lv_event_t *e) { (void)e; props_show(); }

static void rename_ok(const char *name) {
    char nm[FM_NAME];
    trim_name(nm, sizeof(nm), name);
    if (!nm[0] || sel < 0 || sel >= ent_n) return;
    if (seq(nm, ents[sel].name)) return;

    char parent[FM_PATH], orig_nm[FM_NAME];
    char cur_full[FM_PATH];
    path_child(cwd, ents[sel].rel, 0, cur_full, sizeof(cur_full));
    fm_split(cur_full, parent, sizeof(parent), orig_nm, sizeof(orig_nm));

    char from[FM_PATH], to[FM_PATH];
    path_child(parent, orig_nm, ents[sel].is_dir, from, sizeof(from));
    path_child(parent, nm, ents[sel].is_dir, to, sizeof(to));
    if (fm_path_exists(to)) {
        if (status_lbl) lv_label_set_text(status_lbl, "Bu adda bir öge zaten var");
        return;
    }

    int rc = -1;
    if (fm_is_protected(from)) {
        if (status_lbl) lv_label_set_text(status_lbl, "Sistem uygulamasi silinemez (korumali).");
        return;
    }
    if (A && A->fs && A->fs->rename) rc = A->fs->rename(from, to);
    if (rc != 0) {
        if (status_lbl) lv_label_set_text(status_lbl, "Yeniden adlandırılamadı");
        return;
    }
    if (status_lbl) lv_label_set_text(status_lbl, "Yeniden adlandırıldı");
    refresh();
}

static void rename_cb(lv_event_t *e) {
    (void)e;
    if (sel < 0 || sel >= ent_n) {
        if (status_lbl) lv_label_set_text(status_lbl, "Önce bir öge seçin");
        return;
    }
    char title[128];
    scpy(title, sizeof(title), "Yeniden adlandır: ");
    scat(title, sizeof(title), ents[sel].name);
    prompt_open(title, ents[sel].name, rename_ok);
}

static void do_undo(void) {
    if (s_op_n <= 0) {
        if (status_lbl) lv_label_set_text(status_lbl, "Geri alınacak işlem yok");
        return;
    }
    if (!A || !A->fs) return;
    fm_op_t op = s_ops[--s_op_n];
    for (int i = 0; i < op.n; i++) {
        if (op.type == 1) {
            fm_remove_tree(op.dst[i], 0);
        } else {
            char sdir[FM_PATH], snm[FM_NAME];
            fm_split(op.src[i], sdir, sizeof(sdir), snm, sizeof(snm));
            asi_stat_t st;
            if (A->fs->stat && A->fs->stat(op.dst[i], &st) == 0 && st.is_dir) {
                if (fm_copy_tree_into(op.dst[i], op.src[i], 0))
                    fm_remove_tree(op.dst[i], 0);
            } else {
                if (fm_copy_file_data(op.dst[i], sdir, snm))
                    A->fs->remove(op.dst[i]);
            }
        }
    }
    if (status_lbl) lv_label_set_text(status_lbl, "İşlem geri alındı");
    refresh();
}

static void do_move_to(int i, const char *dst_dir) {
    if (!A || !A->fs || !A->fs->remove) return;
    if (seq(cwd, dst_dir)) return;
    char full[FM_PATH];
    path_child(cwd, ents[i].rel, 0, full, sizeof(full));
    if (fm_is_protected(full)) {
        if (status_lbl) lv_label_set_text(status_lbl, "Sistem uygulamasi silinemez (korumali).");
        return;
    }
    char dname[FM_NAME];
    if (!fm_copy_one(full, dst_dir, dname, sizeof(dname))) {
        if (status_lbl) lv_label_set_text(status_lbl, "Taşınamadı");
        return;
    }
    fm_remove_tree(full, 0);
    fm_op_t op;
    op.type = 2;
    op.n = 1;
    scpy(op.src[0], FM_PATH, full);
    fm_full_in(dst_dir, dname, op.dst[0], FM_PATH);
    push_op(&op);
    if (status_lbl) lv_label_set_text(status_lbl, "Taşındı");
    refresh();
}

static void fm_hotkey(int hk) {
    if (hk == 3) clip_sel(0);
    else if (hk == 4) clip_sel(1);
    else if (hk == 5) do_paste();
    else if (hk == 7) do_undo();
}

static int fm_drop_cb(const char *src) {
    if (!src || !src[0] || !fm_path_exists(src)) return 0;
    char dname[FM_NAME];
    if (!fm_copy_one(src, cwd, dname, sizeof(dname))) return 0;
    char dfull[FM_PATH];
    fm_full_in(cwd, dname, dfull, sizeof(dfull));
    fm_op_t op;
    op.type = 1;
    op.n = 1;
    scpy(op.src[0], FM_PATH, src);
    scpy(op.dst[0], FM_PATH, dfull);
    push_op(&op);
    refresh();
    return 1;
}

static void search_changed_cb(lv_event_t *e) { fm_search_changed_cb(e); }

static void search_click_cb(lv_event_t *e) {
    (void)e;
    if (!s_search) return;
    if (!g_group) g_group = lv_group_create();
    lv_group_remove_all_objs(g_group);
    lv_group_add_obj(g_group, s_search);
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, g_group);
    lv_group_focus_obj(s_search);
}

static void prompt_close(void) {
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, 0);
    if (g_prompt_ov) { lv_obj_delete(g_prompt_ov); g_prompt_ov = 0; }
    g_prompt_ta = 0;
    g_prompt_ok = 0;
}

static void prompt_ok_cb(lv_event_t *e) {
    (void)e;
    char buf[FM_PATH];
    const char *t = g_prompt_ta ? lv_textarea_get_text(g_prompt_ta) : "";
    if (!t || !t[0]) t = g_prompt_ta ? lv_textarea_get_placeholder_text(g_prompt_ta) : "";
    scpy(buf, FM_PATH, t ? t : "");
    void (*fn)(const char *) = g_prompt_ok;
    prompt_close();
    if (fn) fn(buf);
}

static void prompt_cancel_cb(lv_event_t *e) { (void)e; prompt_close(); }

static void prompt_open(const char *title, const char *def, void (*ok)(const char *)) {
    prompt_close();
    g_prompt_ok = ok;

    lv_obj_t *ov = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(ov);
    lv_obj_set_style_bg_color(ov, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(ov, 150, 0);
    lv_obj_set_size(ov, LV_PCT(100), LV_PCT(100));
    lv_obj_align(ov, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_clickable(ov, true);
    lv_obj_set_scrollable(ov, false);

    lv_obj_t *panel = lv_obj_create(ov);
    lv_obj_remove_style_all(panel);
    lv_obj_set_style_bg_color(panel, lv_color_hex(fm_col_card()), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(panel, 22, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_border_opa(panel, fm_opa_brd(), 0);
    lv_obj_set_style_pad_all(panel, 20, 0);
    lv_obj_set_style_pad_row(panel, 12, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(panel, false);
    {
        int sw = fm_body ? lv_obj_get_width(fm_body) : 460;
        int pw = s_mob_mode ? fm_clamp(sw - fm_mdp(28), 260, 460) : 460;
        int ph = s_mob_mode ? fm_mdp(224) : 224;
        lv_obj_set_size(panel, pw, ph);
    }
    lv_obj_align(panel, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *ti = lv_label_create(panel);
    lv_label_set_text(ti, title);
    lv_obj_set_style_text_color(ti, lv_color_hex(ADL_TEXT), 0);
    fm_style_font(ti, fm_heading_font());

    g_prompt_ta = lv_textarea_create(panel);
    lv_textarea_set_one_line(g_prompt_ta, true);
    lv_obj_set_width(g_prompt_ta, LV_PCT(100));
    lv_obj_set_height(g_prompt_ta, 42);
    lv_obj_set_style_radius(g_prompt_ta, 14, 0);
    lv_obj_set_style_bg_color(g_prompt_ta, lv_color_hex(fm_col_surface()), 0);
    lv_obj_set_style_bg_opa(g_prompt_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_prompt_ta, 1, 0);
    lv_obj_set_style_border_color(g_prompt_ta, lv_color_hex(fm_col_brd()), 0);
    lv_obj_set_style_text_color(g_prompt_ta, lv_color_hex(ADL_TEXT), 0);
    fm_style_font(g_prompt_ta, fm_text_font());
    lv_textarea_set_placeholder_text(g_prompt_ta, def ? def : "");

    lv_obj_t *hint = lv_label_create(panel);
    lv_label_set_text(hint, "Adı klavyeden yazın, sonra Tamam'a basın.");
    lv_obj_set_style_text_color(hint, lv_color_hex(ADL_TEXT_DIM), 0);
    fm_style_font(hint, fm_small_font());

    lv_obj_t *rowc = lv_obj_create(panel);
    lv_obj_remove_style_all(rowc);
    lv_obj_set_width(rowc, LV_PCT(100));
    lv_obj_set_height(rowc, 40);
    lv_obj_set_flex_flow(rowc, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rowc, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(rowc, 10, 0);
    lv_obj_set_scrollable(rowc, false);
    mk_btn(rowc, "İptal", 96, 36, fm_col_surface(), prompt_cancel_cb, 0);
    mk_btn(rowc, "Tamam", 96, 36, ADL_ACCENT, prompt_ok_cb, 0);

    g_prompt_ov = ov;
    if (!g_group) g_group = lv_group_create();
    lv_group_remove_all_objs(g_group);
    lv_group_add_obj(g_group, g_prompt_ta);
    lv_obj_add_event_cb(g_prompt_ta, prompt_ok_cb, LV_EVENT_READY, 0);
    lv_indev_t *kp = lv_port_get_keypad();
    if (kp) lv_indev_set_group(kp, g_group);
    lv_group_focus_obj(g_prompt_ta);
}

static void prompt_newdir_cb(lv_event_t *e) { (void)e; prompt_open("Yeni Klasör", "yeni_klasor", newdir_ok); }
static void prompt_newfile_cb(lv_event_t *e) { (void)e; prompt_open("Yeni Dosya", "yeni_dosya.txt", newfile_ok); }

static void fm_del_cb(lv_event_t *e) {
    (void)e;
    prompt_close();
    fm_menu_close();
    if (s_props_ov) { lv_obj_t *ov = s_props_ov; s_props_ov = 0; lv_obj_delete(ov); }
    if (s_zip_ov) { lv_obj_t *ov = s_zip_ov; s_zip_ov = 0; lv_obj_delete(ov); }
    clear_det_img();
    if (input_timer) { lv_timer_delete(input_timer); input_timer = 0; }
    if (relayout_timer) { lv_timer_delete(relayout_timer); relayout_timer = 0; }
    if (A && A->mem && A->mem->free) {
        if (ents) A->mem->free(ents);
        if (rows) A->mem->free(rows);
        if (s_multi) A->mem->free(s_multi);
    }
    ents = 0; rows = 0; s_multi = 0; ent_cap = 0;
    path_lbl = 0; crumb_box = 0; table_head = 0; list_box = 0; ui_tb = 0; back_btn = 0;
    s_newdir_btn = 0; s_refresh_btn = 0; s_search_wrap = 0;
    s_mob_title_lbl = 0; s_mob_search_btn = 0; ui_mob_pills = 0;
    s_mob_mode = 0; s_mob_search_open = 0; s_long_pressed = 0;
    fm_mob_font = 0; fm_mob_font_small = 0; fm_mob_font_bold = 0;
    context_menu = 0; context_backdrop = 0; fm_body = 0; ui_side = 0; ui_list_card = 0; ui_det = 0; ui_st = 0;
    status_lbl = 0; s_det_strip_lbl = 0; det_name = 0; det_meta = 0; det_prev = 0; det_hint = 0; det_zip_btn = 0;
    head_name = 0; head_count = 0;
    for (int i = 0; i < FM_NAV; i++) {
        nav_btns[i] = 0; nav_lbls[i] = 0; nav_ico_off[i] = 0; nav_ico_on[i] = 0;
        mob_pill_btns[i] = 0; mob_pill_lbls[i] = 0;
    }
    s_usb_eject_btn = 0; s_usb_ejected = 0;
    s_search = 0; s_rec_btn = 0; s_rec_ico_off = 0; s_rec_ico_on = 0; s_search_rec = 0; s_filter[0] = 0;
    s_drag_i = -1; s_drag_on = 0; s_cut = 0; s_empty_lbl = 0;
    s_history_n = 0; s_selected_n = 0; s_usb_poll_ticks = 0;
    s_prev_right = 0; s_prev_left = 0; sel = -1; s_last_sel = -1; ent_n = 0;
    A = 0;
}

void app_entry(lv_obj_t *win, asi_t *asi) {
    A = asi;
    fm_body = win;
    fm_font = adl_font() ? adl_font() : adl_font_get(14);
    fm_font_small = adl_font_get(12);
    fm_font_bold = adl_font_get(16);
    fm_mob_font = 0; fm_mob_font_small = 0; fm_mob_font_bold = 0;
    s_mob_mode = 0; s_mob_search_open = 0; s_long_pressed = 0;
    s_mob_title_lbl = 0; s_mob_search_btn = 0; ui_mob_pills = 0;
    for (int i = 0; i < FM_NAV; i++) { mob_pill_btns[i] = 0; mob_pill_lbls[i] = 0; }
    fm_ensure_cap(FM_CAP_INIT);

    sel = -1; s_last_sel = -1; s_selected_n = 0; s_history_n = 0;
    s_sort_count = 0; s_sort_desc = 0; s_usb_poll_ticks = 0; s_usb_ejected = 0;
    s_prev_right = 0; s_prev_left = 0; s_op_n = 0; s_cut = 0;
    s_search_rec = 0; s_filter[0] = 0; ent_n = 0;
    scpy(cwd, FM_PATH, "C:");

    build_ui(win);
    arctian_shell_set_relayout(win, fm_relayout);
    lv_obj_add_event_cb(win, fm_resize_cb, LV_EVENT_SIZE_CHANGED, 0);
    if (relayout_timer) lv_timer_delete(relayout_timer);
    relayout_timer = lv_timer_create(fm_relayout_timer_cb, 300, 0);
    lv_timer_set_repeat_count(relayout_timer, 1);
    arctian_shell_set_hotkey(win, fm_hotkey);
    arctian_shell_set_drop(win, fm_drop_cb);

    lv_obj_add_event_cb(win, fm_del_cb, LV_EVENT_DELETE, 0);
    fm_update_toolbar();
    fm_sync_usb();
    refresh();
    input_timer = lv_timer_create(fm_input_poll_cb, 25, 0);
    (void)search_changed_cb;
}
