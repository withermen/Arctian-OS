#include "dsk.h"
#include "dpi.h"


/* ---------------------------------------------------------------- */
/* Uygulama bazinda pencere boyut/konum hafizasi (settings.cfg)      */
/* ---------------------------------------------------------------- */

static void win_geom_key(char *out, int cap, const char *title) {
    int n = 0;
    const char *p = "win_";
    while (*p && n < cap - 1) out[n++] = *p++;
    while (*title && n < cap - 1) out[n++] = *title++;
    out[n] = 0;
    for (int i = 0; out[i]; i++)
        if (out[i] == ' ' || out[i] == '/') out[i] = '_';
}


static void num_cat(char *out, int cap, int v, int sep) {
    int n = 0;
    while (out[n]) n++;
    char tmp[12];
    int tn = 0;
    if (v < 0) { if (n < cap - 1) out[n++] = '-'; v = -v; }
    if (v == 0) tmp[tn++] = '0';
    while (v && tn < 11) { tmp[tn++] = (char)('0' + v % 10); v /= 10; }
    while (tn && n < cap - 1) out[n++] = tmp[--tn];
    if (sep && n < cap - 1) out[n++] = ',';
    out[n] = 0;
}


static int win_geom_parse(const char *s, int *w, int *h, int *x, int *y) {
    int v[4];
    for (int k = 0; k < 4; k++) {
        int sign = 1, val = 0, any = 0;
        while (*s == ' ') s++;
        if (*s == '-') { sign = -1; s++; }
        while (*s >= '0' && *s <= '9') { val = val * 10 + (*s - '0'); s++; any = 1; }
        if (!any) return 0;
        v[k] = sign * val;
        if (*s == ',') s++;
    }
    if (v[0] < 260 || v[0] > 4096) return 0;
    if (v[1] < 180 || v[1] > 4096) return 0;
    if (v[2] < -1000 || v[2] > 8000) return 0;
    if (v[3] < -1000 || v[3] > 8000) return 0;
    *w = v[0]; *h = v[1]; *x = v[2]; *y = v[3];
    return 1;
}


static void win_geom_save(winrec_t *r) {
    if (!r || !r->win) return;
    /* tam ekran uygulama: geometri hatirlanmaz, her acilista tam ekran. */
    if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_3)) return;
    /* ekran kapli (buyuk) modda kapatildiysa buyutulmeden onceki geometri
     * hatirlanir (yoksa varsayilan boyutla yeniden acilir). */
    if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_1)) {
        if (r->max_saved_w > 0 && r->max_saved_h > 0) {
            char gk[32], gv[40];
            win_geom_key(gk, (int)sizeof(gk), r->title);
            gv[0] = 0;
            num_cat(gv, (int)sizeof(gv), r->max_saved_w, 1);
            num_cat(gv, (int)sizeof(gv), r->max_saved_h, 1);
            num_cat(gv, (int)sizeof(gv), r->max_saved_x, 1);
            num_cat(gv, (int)sizeof(gv), r->max_saved_y, 0);
            kv_set(gk, gv);
        }
        return;
    }
    char gk[32], gv[40];
    win_geom_key(gk, (int)sizeof(gk), r->title);
    gv[0] = 0;
    num_cat(gv, (int)sizeof(gv), lv_obj_get_width(r->win), 1);
    num_cat(gv, (int)sizeof(gv), lv_obj_get_height(r->win), 1);
    num_cat(gv, (int)sizeof(gv), lv_obj_get_x(r->win), 1);
    num_cat(gv, (int)sizeof(gv), lv_obj_get_y(r->win), 0);
    kv_set(gk, gv);
}


void update_app_indicators(void) {
    /* Taskbar kapsami degisti; ana dongude tb_poll yeniden kurar. */
    g_tb_dirty = 1;
}


/* Kapali pencerelerin kaydlari burada geri donusturulur; her acilista yeni
 * bellek istenmez, kayip da birikmez. Fazlasi serbest birakilir (.bss kucuk kalir). */
#define REC_FREE_CAP 64
static winrec_t *s_rec_free[REC_FREE_CAP];
static int s_rec_free_n;

static void win_clear_transient_refs(winrec_t *r);
static void win_focus_update(int force);
static void win_alt_tab_close(void);
static void win_alt_tab_tick(void);
static void win_hotkey_hook_ensure(void);

void win_close_rec(winrec_t *r) {
    if (!r) return;
    win_clear_transient_refs(r);
    win_geom_save(r);
    if (r->pid > 0 && g_asi->proc && g_asi->proc->app_close) {
        g_asi->proc->app_close(r->pid, 0);
        r->pid = 0;
    }
    if (r->btn) lv_obj_delete(r->btn);
    if (r->win) lv_obj_delete(r->win);
    r->btn = 0; r->win = 0;
    for (int i = 0; i < MAX_WINS; i++)
        if (g_recs[i] == r) { g_recs[i] = 0; break; }
    if (s_rec_free_n < REC_FREE_CAP)
        s_rec_free[s_rec_free_n++] = r;
    else if (g_asi && g_asi->mem && g_asi->mem->free)
        g_asi->mem->free(r);
    win_focus_update(1);
    update_app_indicators();
    tb_adaptive_sync();
}


/* Acilis/kapanma solmasi: yalnizca opa oynatilir; boyut/konum degismez.
 * g_reduce_motion kapaliysa hic animasyon kurulmaz, opa aninda ayarlanir. */
static void win_fade_exec_cb(void * var, int32_t v) {
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

/* Solma bitti: mevcut silme yolunu cagrir. Pencere yol ustunde
 * shell_rebuild gibi bir yoldan erken silindiyse LVGL animasyonu da
 * siler ve bu callback calismaz; yine de kayit yeniden kullanilmis olabilecegi
 * icin winrec_alive + USER_2 (solma isareti) kontrol edilir. */
static void win_close_done_cb(lv_anim_t * a) {
    winrec_t * r = (winrec_t *)lv_anim_get_user_data(a);
    if (!r || !winrec_alive(r) || !r->win) return;
    if (!lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_2)) return;
    win_close_rec(r);
}

static void win_close_start(winrec_t *r) {
    if (!r || !r->win) return;
    if (posix_win_is_grabbed()) posix_win_ungrab();
    if (g_reduce_motion) { win_close_rec(r); return; }
    /* cift cagri korumasi: solma suruyor, ikinci cagri no-op */
    if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_2)) return;
    lv_obj_add_flag(r->win, LV_OBJ_FLAG_USER_2);
    lv_anim_delete(r->win, win_fade_exec_cb);   /* ortada acilis solmasi varsa */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, r->win);
    lv_anim_set_values(&a, 255, 0);
    lv_anim_set_duration(&a, 110);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, win_fade_exec_cb);
    lv_anim_set_completed_cb(&a, win_close_done_cb);
    lv_anim_set_user_data(&a, r);
    lv_anim_start(&a);
}

void win_close_cb(lv_event_t *e) {
    win_close_start((winrec_t *)lv_event_get_user_data(e));
}


static void win_min_rec(winrec_t *r) {
    if (r && r->win) {
        if (posix_win_is_grabbed()) posix_win_ungrab();
        lv_obj_add_flag(r->win, LV_OBJ_FLAG_HIDDEN);
        win_focus_update(1);
        update_app_indicators();
        tb_adaptive_sync();
    }
}

void win_min_cb(lv_event_t *e) {
    win_min_rec((winrec_t *)lv_event_get_user_data(e));
}


/* USER_2 isaretli govdeyi bulur (kabuk: launch.c koyar). Baslik cubugu
 * USER_2 tasimadigi icin bastan aramak yeterlidir. */
static lv_obj_t *win_body_of(lv_obj_t *win) {
    int n = lv_obj_get_child_cnt(win);
    for (int i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(win, i);
        if (c && lv_obj_has_flag(c, LV_OBJ_FLAG_USER_2)) return c;
    }
    return 0;
}

static lv_obj_t *win_titlebar_of(lv_obj_t *win) {
    if (!win || lv_obj_has_flag(win, LV_OBJ_FLAG_USER_3)) return 0;
    lv_obj_t *tb = lv_obj_get_child(win, 0);
    if (tb && !lv_obj_has_flag(tb, LV_OBJ_FLAG_USER_2)) return tb;
    return 0;
}

/* ---- Boyutlanima bildirimi yerlestirim disina tasinir ---------------
 * LV_EVENT_SIZE_CHANGED, lv_obj_set_size'in icinden — yani LVGL'nin
 * yerlestirim yiginin ortasinda — firlar. relayout callback'i govdedeki
 * yuzlerce nesneyi silip yeniden kurabiliyor (ofis uygulamalari); bunu
 * yerlestirmenin ortasinda kosmak LVGL ic yapilarini bozuyor (ofis calismasinda
 * Abakus'un #GP ile devrilmesinin kokü budur). Bildirimi tek atimlik
 * kisa bir zamanlayiciyla yerlestirim sonrasina akiyoruz; ust uste
 * boyut degisimleri tek kurulumda birlesir. Dosya yoneticisinin kendi
 * icinde kullandigi kalibin kabuk düzeyinde uygulanmis hali. */
static lv_timer_t *s_rel_timer;
static winrec_t   *s_rel_rec;
static lv_obj_t   *s_rel_win;

static void win_rel_fire(lv_timer_t *t) {
    (void)t;
    s_rel_timer = 0;                 /* repeat=1: LVGL zamanlayiciyi siler */
    winrec_t *r = s_rel_rec;
    lv_obj_t *win = s_rel_win;
    s_rel_rec = 0; s_rel_win = 0;
    /* Pencere bu sirada kapandiysa (veya kayit geri alindiyssa) dokunmayiz. */
    if (!r || !r->win || r->win != win || !r->relayout) return;
    lv_obj_t *body = win_body_of(win);
    r->relayout(body ? body : win);
}

static void win_rel_defer(winrec_t *r) {
    s_rel_rec = r;
    s_rel_win = r->win;
    if (s_rel_timer) {               /* bekleyen bildirim tazel: tek kurulum */
        lv_timer_reset(s_rel_timer);
        return;
    }
    s_rel_timer = lv_timer_create(win_rel_fire, 120, 0);
    lv_timer_set_repeat_count(s_rel_timer, 1);
}

static void win_layout_children(winrec_t *r) {
    if (!r || !r->win) return;
    int W = lv_obj_get_width(r->win);
    int H = lv_obj_get_height(r->win);
    /* tam ekran (USER_3): baslik cubugu yok; govde ekranin tamamini kaplar */
    if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_3)) {
        lv_obj_t *fsb = win_body_of(r->win);
        if (fsb) {
            lv_obj_set_pos(fsb, 0, 0);
            lv_obj_set_size(fsb, W, H);
        }
        return;
    }
    int is_max = lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_1);
    lv_obj_t *tb = win_titlebar_of(r->win);
    int tbh = dpi_px(36);            /* baslik cubugu tabani 36 px, dpi olcekli */
    if (tb) {
        if (is_max) {
            lv_obj_add_flag(tb, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(tb, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_size(tb, W - 2, tbh);
            lv_obj_align(tb, LV_ALIGN_TOP_MID, 0, 1);
            lv_obj_t *tl = lv_obj_get_child(tb, 0);
            if (tl && lv_obj_check_type(tl, &lv_label_class)) {
                int bwd = dpi_px(26);
                int bgap = dpi_px(6);
                int rpad = dpi_px(14);
                int ctrl_w = rpad + 3 * bwd + 2 * bgap + dpi_px(12);
                int tw_ctrl = (W - 2) - dpi_px(18) - ctrl_w;
                int tw_mid  = (W - 2) / 2 - dpi_px(18) - dpi_px(28);
                int tw = (tw_mid < tw_ctrl) ? tw_mid : tw_ctrl;
                if (tw < dpi_px(40)) tw = dpi_px(40);
                lv_obj_set_width(tl, tw);
            }
        }
    }
    lv_obj_t *body = win_body_of(r->win);
    if (body) {
        if (is_max) {
            lv_obj_set_pos(body, 0, 0);
            lv_obj_set_size(body, W, H);
        } else {
            lv_obj_set_pos(body, 2, tbh + 2);
            lv_obj_set_size(body, W - 4, H - (tbh + 6));
        }
    }
}

static lv_obj_t *s_drag_win = 0;
static int       s_drag_saved_shw = -1;
static lv_obj_t *s_rs_win = 0;
static winrec_t *s_focused_rec = 0;

static int win_is_light_ui(void) {
    return (adl_light() || adl_contrast()) ? 1 : 0;
}

static void win_apply_focus_style(winrec_t *r, int active) {
    if (!r || !r->win || !lv_obj_is_valid(r->win)) return;
    lv_obj_t *w = r->win;
    lv_obj_t *tb = win_titlebar_of(w);

    if (lv_obj_has_flag(w, LV_OBJ_FLAG_USER_3) || lv_obj_has_flag(w, LV_OBJ_FLAG_USER_1)) {
        lv_obj_set_style_clip_corner(w, false, 0);
        lv_obj_set_style_radius(w, 0, 0);
        lv_obj_set_style_border_width(w, 0, 0);
        lv_obj_set_style_bg_opa(w, LV_OPA_COVER, 0);
        lv_obj_set_style_shadow_width(w, 0, 0);
        lv_obj_set_style_shadow_opa(w, 0, 0);
        if (tb) lv_obj_set_style_radius(tb, 0, 0);
        return;
    }

    int light_ui = win_is_light_ui();
    int def_r = kv_get_int("roundwin", 1) ? dk_s(26) : 0;
    int wr = r->max_saved_r >= 0 ? r->max_saved_r : def_r;
    uint32_t bcol = light_ui
        ? (active ? (adl_contrast() ? ADL_ACCENT : 0x94A3B8u) : ADL_BORDER)
        : 0xFFFFFFu;
    lv_opa_t bopa = light_ui ? (active ? 190 : 140) : (active ? 52 : 28);
    int sh_w = active ? dk_s(32) : dk_s(20);
    int sh_opa = active ? 128 : 64;
    int sh_y = active ? dk_s(10) : dk_s(5);

    lv_obj_set_style_clip_corner(w, wr > 0, 0);
    lv_obj_set_style_radius(w, wr, 0);
    lv_obj_set_style_bg_opa(w, adl_contrast() ? 255 : (light_ui ? 244 : 234), 0);
    lv_obj_set_style_border_width(w, 1, 0);
    lv_obj_set_style_border_color(w, lv_color_hex(bcol), 0);
    lv_obj_set_style_border_opa(w, bopa, 0);
    lv_obj_set_style_shadow_color(w, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(w, sh_opa, 0);
    lv_obj_set_style_shadow_ofs_y(w, sh_y, 0);
    if (s_drag_win == w) {
        s_drag_saved_shw = sh_w;
    } else if (s_rs_win != w) {
        lv_obj_set_style_shadow_width(w, sh_w, 0);
    }

    if (tb) {
        uint32_t tb_bg = light_ui ? ADL_SURFACE : 0xFFFFFFu;
        lv_opa_t tb_opa = light_ui ? LV_OPA_COVER : (active ? 20 : 12);
        uint32_t tb_div = light_ui ? ADL_BORDER : 0xFFFFFFu;
        lv_opa_t tb_div_opa = light_ui ? 160 : 26;
        uint32_t txt_col = light_ui
            ? (active ? ADL_TEXT : ADL_TEXT_DIM)
            : (active ? 0xF8FAFCu : 0x9BA6B8u);
        lv_obj_set_style_radius(tb, 0, 0);
        lv_obj_set_style_bg_color(tb, lv_color_hex(tb_bg), 0);
        lv_obj_set_style_bg_opa(tb, tb_opa, 0);
        lv_obj_set_style_border_color(tb, lv_color_hex(tb_div), 0);
        lv_obj_set_style_border_opa(tb, tb_div_opa, 0);
        lv_obj_t *tl = lv_obj_get_child(tb, 0);
        if (tl && lv_obj_check_type(tl, &lv_label_class))
            lv_obj_set_style_text_color(tl, lv_color_hex(txt_col), 0);
        uint32_t nch = lv_obj_get_child_count(tb);
        for (uint32_t i = 0; i < nch; i++) {
            lv_obj_t *ch = lv_obj_get_child(tb, (int32_t)i);
            if (ch && lv_obj_has_flag(ch, LV_OBJ_FLAG_USER_1)) {
                lv_obj_set_style_bg_color(ch, lv_color_hex(light_ui ? ADL_TEXT_DIM : 0xFFFFFFu), 0);
                lv_obj_set_style_bg_opa(ch, light_ui ? (active ? 90 : 50) : (active ? 66 : 36), 0);
                break;
            }
        }
    }
}

static void win_focus_update(int force) {
    winrec_t *top = winrec_top();
    if (!force && top == s_focused_rec) return;
    s_focused_rec = top;
    for (int i = 0; i < MAX_WINS; i++) {
        winrec_t *r = g_recs[i];
        if (!r || !r->win || !lv_obj_is_valid(r->win)) continue;
        win_apply_focus_style(r, r == top);
    }
}

static void win_apply_chrome(winrec_t *r, int max) {
    if (!r || !r->win) return;
    lv_obj_t *w = r->win;
    lv_obj_t *tb = win_titlebar_of(w);
    if (max) {
        lv_obj_set_style_clip_corner(w, false, 0);
        lv_obj_set_style_radius(w, 0, 0);
        lv_obj_set_style_border_width(w, 0, 0);
        lv_obj_set_style_shadow_width(w, 0, 0);
        lv_obj_set_style_shadow_opa(w, 0, 0);
        if (tb) lv_obj_set_style_radius(tb, 0, 0);
    } else {
        win_apply_focus_style(r, r == winrec_top());
    }
}

/* pencere boyutu degince: baslik cubugu genislesin + icerik yeniden aksin.
 * launch.c'nin olusturdugu govde (USER2 isaretli) pencereyle birlikte
 * boyutlandirilir; uygulamalar icerigi govdeye cizdigi icin relayout da
 * govde nesnesini alir (pencereyi alsa baslik payi kadar kaydirirdi). */
static void win_size_cb(lv_event_t *e) {
    winrec_t *r = (winrec_t *)lv_event_get_user_data(e);
    if (!r || !r->win) return;
    win_layout_children(r);
    if (r->relayout) win_rel_defer(r);
}


/* Nesneyi SAHIP pencere kaydina baglar. Uygulamalar entry()'de kendilerine
 * verilen BODY nesnesini geri passer; dogru karsilastirma icin ata nesnelere
 * dogru cikilir (aksi halde kayit sessizce bulunamazdi). */
static winrec_t *winrec_own(lv_obj_t *o) {
    for (lv_obj_t *p = o; p; p = lv_obj_get_parent(p))
        for (int i = 0; i < MAX_WINS; i++)
            if (g_recs[i] && g_recs[i]->win == p) return g_recs[i];
    return 0;
}

/* Disariya acik sarmalayici: baska moduller (wlf_host) pencere kaydini
 * buradan alir; winrec_own dosya icinde kalmaya devam eder. */
winrec_t *winrec_of(lv_obj_t *o) { return winrec_own(o); }


void win_set_relayout(lv_obj_t *win, void (*cb)(lv_obj_t *)) {
    winrec_t *r = winrec_own(win);
    if (r) r->relayout = cb;
}


/* Pencereye ait klavye grubunu kaydeder. Odak yonetimi pencere one
 * geldiginde bu grubu geri yukler; boylece tuslar eski uygulamada kalmaz. */
void win_set_focus_group(lv_obj_t *win, lv_group_t *g) {
    winrec_t *r = winrec_own(win);
    if (r) r->fgroup = g;
}


/* ---------------- Sanal masaustleri ----------------
 * 3 calisma alani. Her pencere acildigi anda etkin alana atanir; alan
 * degisiminde yalnizca o alana ait pencereler gorunur. Simge durumuna
 * kucultme (kullanici) ile alan gizlemesi ayri tutulur (ws_hidden). */
int g_ws = 0;
#define WS_COUNT_MAX 4

/* Calisma alani sayisi ayardan gelir (0.6): 1..4, varsayilan 3. */
static int ws_count(void) {
    int n = kv_get_int("ws_count", 3);
    if (n < 1) n = 1;
    if (n > WS_COUNT_MAX) n = WS_COUNT_MAX;
    return n;
}

void workspace_apply(void) {
    for (int j = 0; j < MAX_WINS; j++) {
        winrec_t *r = g_recs[j];
        if (!r || !r->win) continue;
        if (r->ws == g_ws) {
            if (r->ws_hidden) {
                r->ws_hidden = 0;
                lv_obj_remove_flag(r->win, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            if (!lv_obj_has_flag(r->win, LV_OBJ_FLAG_HIDDEN)) {
                r->ws_hidden = 1;
                lv_obj_add_flag(r->win, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
    /* yeni alanda one gelen pencere: odak da oraya tasinir */
    winrec_t *top = winrec_top();
    if (top && top->win) lv_obj_move_foreground(top->win);
    win_focus_update(1);
    update_app_indicators();
    tb_adaptive_sync();
}

/* Alan degisiminde kisa bir HUD gosterir (0.6): ust ortada "2 / 3".
 * Bildirim yigina da kayit dusulur. */
static void ws_hud_del_cb(lv_timer_t *t) {
    lv_obj_t *o = (lv_obj_t *)lv_timer_get_user_data(t);
    if (o && lv_obj_is_valid(o)) lv_obj_delete(o);
    lv_timer_delete(t);
}

void workspace_notify(void) {
    char b[8];
    b[0] = (char)('1' + g_ws);
    b[1] = 0;
    arctian_notify("Çalışma alanı", b);

    lv_obj_t *box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(box);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(box, ui_s(220), ui_s(56));
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, ui_s(24));
    lv_obj_set_style_bg_color(box, lv_color_hex(ADL_SURFACE), 0);
    lv_obj_set_style_bg_opa(box, 230, 0);
    lv_obj_set_style_radius(box, ui_s(28), 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(ADL_BORDER), 0);

    lv_obj_t *l = lv_label_create(box);
    char t[32];
    int k = 0;
    const char *pre = "Çalışma alanı ";
    for (int i = 0; pre[i] && k < (int)sizeof(t) - 6; i++) t[k++] = pre[i];
    t[k++] = (char)('1' + g_ws);
    t[k++] = ' ';
    t[k++] = '/';
    t[k++] = ' ';
    t[k++] = (char)('0' + ws_count());
    t[k] = 0;
    lv_label_set_text(l, t);
    lv_obj_set_style_text_color(l, lv_color_hex(ADL_TEXT), 0);
    lv_obj_set_style_text_font(l, adl_font(), 0);
    lv_obj_center(l);

    lv_obj_move_foreground(box);
    lv_timer_create(ws_hud_del_cb, 1200, box);
}


/* 0.6: etkin pencereyi baska calisma alanina tasir (Ctrl+Alt+Shift+,/.).
 * Pencere gizlenir ve alan degistiginde orada belirir. */
void workspace_move_top(int delta) {
    winrec_t *top = winrec_top();
    if (!top) return;
    int cnt = ws_count();
    int nw = top->ws + delta;
    if (nw < 0) nw = cnt - 1;
    if (nw >= cnt) nw = 0;
    if (nw == top->ws) return;
    top->ws = nw;

    /* Pencere su an gorunuyorsa alandan ayrildigi icin gizlenir. */
    if (nw != g_ws) {
        if (!lv_obj_has_flag(top->win, LV_OBJ_FLAG_HIDDEN)) {
            top->ws_hidden = 1;
            lv_obj_add_flag(top->win, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (top->ws_hidden) {
        top->ws_hidden = 0;
        lv_obj_remove_flag(top->win, LV_OBJ_FLAG_HIDDEN);
    }
    update_app_indicators();
    tb_ws_refresh();
    tb_adaptive_sync();

    char b[8];
    b[0] = (char)('1' + nw);
    b[1] = 0;
    arctian_notify("Pencere taşındı", b);
}

void workspace_switch(int delta) {
    int cnt = ws_count();
    if (g_ws >= cnt) g_ws = cnt - 1;
    int nw = g_ws + delta;
    if (nw < 0) nw = cnt - 1;
    if (nw >= cnt) nw = 0;
    if (nw == g_ws) return;
    g_ws = nw;
    workspace_apply();
    workspace_notify();
    tb_ws_refresh();   /* gorev cubugundaki noktalar (0.6) */
}


/* Klavye kisayolunu pencereye yonlendir: masaustu bir textarea'ya
 * ulasamazsa bu cb cagrilir (Dosya Yoneticisi Ctrl+C/X/V/Z icin). */
void win_set_hotkey(lv_obj_t *win, void (*cb)(int hk)) {
    winrec_t *r = winrec_own(win);
    if (r) r->hotkey = cb;
}


/* Pencereyi surukle-birak hedefi yap.      */
void win_set_drop(lv_obj_t *win, int (*cb)(const char *src)) {
    winrec_t *r = winrec_own(win);
    if (r) r->drop = cb;
}


/* Uygulama API (app.h): pencere boyutu degisince icerigi yeniden yerlestir */
void arctian_shell_set_relayout(lv_obj_t *win, void (*cb)(lv_obj_t *)) {
    win_set_relayout(win, cb);
}


void arctian_shell_set_hotkey(lv_obj_t *win, void (*cb)(int hk)) {
    win_set_hotkey(win, cb);
}


void arctian_shell_set_drop(lv_obj_t *win, int (*cb)(const char *src)) {
    win_set_drop(win, cb);
}


/* (x,y) noktasindaki en ust pencereye dosya birak.      */
int arctian_shell_drop_at(int x, int y, const char *src_path) {
    winrec_t *r = win_at(x, y);
    return (r && r->drop && src_path) ? r->drop(src_path) : 0;
}


/* ---------------- Snap yerlesimleri (plan §20.9 md.7-8) ----------------
 * Sol/sag yari ve ust kenar = maksimize. Iki yari aralarinda bosluk yok,
 * yan yana tam dolar; alt kenar gorev cubugu alanina kadar iner.
 * Tum olculer dpi_px ile olceklenir. */
enum { SNAP_LEFT = 1, SNAP_RIGHT = 2, SNAP_MAX = 3 };

/* Alt sinir: gorev cubugu alani korunur (TB_BH/TB_Y_OFF zaten dk_s ile
 * olcekli). Cok kucuk ekranda tam yukseklige donulur. */
static int snap_bottom(void) {
    int sh = g_asi->gfx->height();
    if (g_taskbar && lv_obj_has_flag(g_taskbar, LV_OBJ_FLAG_HIDDEN) && win_fs_active())
        return sh;
    int bottom = sh - (TB_BH + TB_Y_OFF);
    if (bottom < dpi_px(200)) bottom = sh;
    return bottom;
}

/* snap gecis animasyonu: x/y/w/h ayri ayri oynar, tek karede birlesir */
static void snap_anim_x(void *var, int32_t v) { lv_obj_set_x((lv_obj_t *)var, (int)v); }
static void snap_anim_y(void *var, int32_t v) { lv_obj_set_y((lv_obj_t *)var, (int)v); }
static void snap_anim_w(void *var, int32_t v) { lv_obj_set_width((lv_obj_t *)var, (int)v); }
static void snap_anim_h(void *var, int32_t v) { lv_obj_set_height((lv_obj_t *)var, (int)v); }

static void snap_anim_prop(lv_obj_t *w, lv_anim_exec_xcb_t cb, int32_t from, int32_t to) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, w);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, 130);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_start(&a);
}

/* Hedef geometriye gecis. Hareketi azalt (g_reduce_motion) acikken
 * animasyon kurulmaz; boyut/konum aninda uygulanir. */
static void snap_move_to(lv_obj_t *w, int x, int y, int ww, int hh) {
    if (!w) return;
    if (g_reduce_motion) {
        lv_obj_set_pos(w, x, y);
        lv_obj_set_size(w, ww, hh);
        return;
    }
    lv_anim_delete(w, snap_anim_x);
    lv_anim_delete(w, snap_anim_y);
    lv_anim_delete(w, snap_anim_w);
    lv_anim_delete(w, snap_anim_h);
    snap_anim_prop(w, snap_anim_x, lv_obj_get_x(w), x);
    snap_anim_prop(w, snap_anim_y, lv_obj_get_y(w), y);
    snap_anim_prop(w, snap_anim_w, lv_obj_get_width(w), ww);
    snap_anim_prop(w, snap_anim_h, lv_obj_get_height(w), hh);
}

/* Normal geometriyi hatirla (maksimize veya sol/sag snap oncesi). */
static void win_save_pre_geom(winrec_t *r) {
    if (!r || !r->win) return;
    lv_obj_t *w = r->win;
    if (!lv_obj_has_flag(w, LV_OBJ_FLAG_USER_1) && r->snap_side == 0) {
        lv_obj_update_layout(w);
        r->max_saved_w = lv_obj_get_width(w);
        r->max_saved_h = lv_obj_get_height(w);
        r->max_saved_x = lv_obj_get_x(w);
        r->max_saved_y = lv_obj_get_y(w);
        r->max_saved_r = lv_obj_get_style_radius(w, 0);
        lv_obj_t *tb = win_titlebar_of(w);
        r->max_saved_tb_r = tb ? lv_obj_get_style_radius(tb, 0) : r->max_saved_r;
    }
}

/* Maksimize: mevcut geometriyi ve kose/kenarlik bicimini hatirla; ince ustbarin
 * hemen altindan ekranin en alt kenarina kadar tam doldur (dock asagi iner). */
static void win_apply_max(winrec_t *r) {
    lv_obj_t *w = r->win;
    if (!w || lv_obj_has_flag(w, LV_OBJ_FLAG_USER_3)) return;
    win_save_pre_geom(r);
    r->snap_side = 0;
    lv_obj_add_flag(w, LV_OBJ_FLAG_USER_1);
    lv_obj_set_style_align(w, LV_ALIGN_DEFAULT, 0);
    win_apply_chrome(r, 1);
    lv_obj_t *tb = win_titlebar_of(w);
    if (tb) lv_obj_add_flag(tb, LV_OBJ_FLAG_HIDDEN);
    win_layout_children(r);
    int top_h = tb_topbar_height();
    int sh = g_asi->gfx->height();
    int mh = sh - top_h;
    if (mh < dpi_px(180)) { top_h = 0; mh = sh; }
    snap_move_to(w, 0, top_h, g_asi->gfx->width(), mh);
    if (r->relayout) win_rel_defer(r);
    win_focus_update(1);
    tb_adaptive_sync();
}

/* Geri al: buyutulmeden/snap'ten onceki geometri ve kose/kenarlik; kayit yoksa 520x340. */
static void win_restore_max(winrec_t *r) {
    lv_obj_t *w = r->win;
    if (!w || lv_obj_has_flag(w, LV_OBJ_FLAG_USER_3)) return;
    lv_obj_remove_flag(w, LV_OBJ_FLAG_USER_1);
    r->snap_side = 0;
    win_apply_chrome(r, 0);
    lv_obj_t *tb = win_titlebar_of(w);
    if (tb) lv_obj_remove_flag(tb, LV_OBJ_FLAG_HIDDEN);
    win_layout_children(r);
    if (r->max_saved_w > 0 && r->max_saved_h > 0) {
        snap_move_to(w, r->max_saved_x, r->max_saved_y,
                     r->max_saved_w, r->max_saved_h);
    } else {
        int dw = dpi_px(520), dh = dpi_px(340);
        snap_move_to(w, (g_asi->gfx->width() - dw) / 2,
                     (g_asi->gfx->height() - dh) / 2, dw, dh);
    }
    if (r->relayout) win_rel_defer(r);
    win_focus_update(1);
    tb_adaptive_sync();
}

/* Yerlesimi uygula. Sol/sag yari bitisik: sol 0..sw/2, sag sw/2..sw,
 * boylece iki pencere aralarinda bosluk birakmadan ekrani doldurur. */
static void win_snap_layout(winrec_t *r, int mode) {
    if (!r || !r->win) return;
    lv_obj_t *w = r->win;
    if (lv_obj_has_flag(w, LV_OBJ_FLAG_USER_3)) return;  /* tam ekran snap'lenmez */
    lv_obj_set_style_align(w, LV_ALIGN_DEFAULT, 0);
    int sw = g_asi->gfx->width();
    int bottom = snap_bottom();
    int lw = sw / 2;
    int rw = sw - sw / 2;
    if (mode == SNAP_LEFT) {
        win_save_pre_geom(r);
        lv_obj_remove_flag(w, LV_OBJ_FLAG_USER_1);
        r->snap_side = SNAP_LEFT;
        win_apply_chrome(r, 0);
        win_layout_children(r);
        snap_move_to(w, 0, 0, lw, bottom);
        tb_adaptive_sync();
    } else if (mode == SNAP_RIGHT) {
        win_save_pre_geom(r);
        lv_obj_remove_flag(w, LV_OBJ_FLAG_USER_1);
        r->snap_side = SNAP_RIGHT;
        win_apply_chrome(r, 0);
        win_layout_children(r);
        snap_move_to(w, sw - rw, 0, rw, bottom);
        tb_adaptive_sync();
    } else if (mode == SNAP_MAX) {
        if (lv_obj_has_flag(w, LV_OBJ_FLAG_USER_1)) {
            int top_h = tb_topbar_height();
            int sh = g_asi->gfx->height();
            snap_move_to(w, 0, top_h, sw, (sh > top_h + 180) ? (sh - top_h) : sh);
            tb_adaptive_sync();
            return;  /* zaten buyuk: ince ustbarin altina geri oturt */
        }
        win_apply_max(r);
    }
}


/* baslik cubuguna cift tik: ekran kapla / geri al */
void title_dbl_cb(lv_event_t *e) {
    win_max_cb(e);
}


static void win_toggle_max_rec(winrec_t *r) {
    if (!r || !r->win) return;
    if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_3)) return;
    if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_1)) win_restore_max(r);
    else win_apply_max(r);
    lv_obj_move_foreground(r->win);
    win_focus_update(1);
}

void win_max_cb(lv_event_t *e) {
    win_toggle_max_rec((winrec_t *)lv_event_get_user_data(e));
}

void win_set_maximized(lv_obj_t *win, int max) {
    winrec_t *r = winrec_own(win);
    if (!r || !r->win) return;
    if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_3)) return;
    int is_max = lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_1) ? 1 : 0;
    if (max && !is_max) {
        win_apply_max(r);
        lv_obj_move_foreground(r->win);
    } else if (!max && is_max) {
        win_restore_max(r);
    }
    win_focus_update(1);
}


/* Global snap kisayolu kancasi (plan §20.9 md.8). main.c klavye olay
 * dongusunden cagirir (henuz bagli degil — S3 disi tek satir baglama).
 * 20=sol yari, 21=sag yari, 22=maksimize/geri al, 23=geri al. */
void win_snap_hotkey(int hk) {
    winrec_t *r = winrec_top();
    if (!r || !r->win) return;
    if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_3)) return;
    if (hk == 20) {
        win_snap_layout(r, SNAP_LEFT);
    } else if (hk == 21) {
        win_snap_layout(r, SNAP_RIGHT);
    } else if (hk == 22) {
        if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_1)) win_restore_max(r);
        else win_apply_max(r);
    } else if (hk == 23) {
        if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_1) || r->snap_side != 0)
            win_restore_max(r);
        else
            return;
    } else {
        return;
    }
    lv_obj_move_foreground(r->win);
    win_focus_update(1);
}


/* ---------------------------------------------------------------- */
/* 8-yonlu pencere boyutlandirma (kenar 6px, kose 10px)               */
/* ---------------------------------------------------------------- */
enum {
    RESIZE_NONE = 0,
    RESIZE_L = 1 << 0,
    RESIZE_R = 1 << 1,
    RESIZE_T = 1 << 2,
    RESIZE_B = 1 << 3
};

static winrec_t *s_rs_rec = 0;
static int       s_rs_dir = RESIZE_NONE;
static int       s_rs_sx = 0, s_rs_sy = 0;
static int       s_rs_ox = 0, s_rs_oy = 0, s_rs_ow = 0, s_rs_oh = 0;
static int       s_rs_pl = 0;

static void win_clear_transient_refs(winrec_t *r) {
    if (s_focused_rec == r) s_focused_rec = 0;
    if (s_rel_rec == r) {
        if (s_rel_timer) { lv_timer_delete(s_rel_timer); s_rel_timer = 0; }
        s_rel_rec = 0;
        s_rel_win = 0;
    }
    if (s_rs_rec == r) {
        s_rs_rec = 0;
        s_rs_win = 0;
        s_rs_dir = RESIZE_NONE;
    }
    if (r && r->win && s_drag_win == r->win) {
        s_drag_win = 0;
        s_drag_saved_shw = -1;
    }
}

int win_resize_is_active(void) {
    return s_rs_win != 0;
}

int win_drag_is_active(void) {
    return s_drag_win != 0;
}

static int win_resize_hit(lv_obj_t *win, int mx, int my) {
    if (!win || lv_obj_has_flag(win, LV_OBJ_FLAG_HIDDEN)) return RESIZE_NONE;
    if (lv_obj_has_flag(win, LV_OBJ_FLAG_USER_3)) return RESIZE_NONE; /* tam ekran */
    if (lv_obj_has_flag(win, LV_OBJ_FLAG_USER_1)) return RESIZE_NONE; /* maksimize */
    int wx = lv_obj_get_x(win), wy = lv_obj_get_y(win);
    int ww = lv_obj_get_width(win), hh = lv_obj_get_height(win);
    if (mx < wx || mx >= wx + ww || my < wy || my >= wy + hh) return RESIZE_NONE;

    const int edge = 6;
    const int corner = 10;
    int lx = mx - wx;
    int rx = (wx + ww - 1) - mx;
    int ty = my - wy;
    int by = (wy + hh - 1) - my;

    if (lx < corner && ty < corner) return RESIZE_L | RESIZE_T;
    if (rx < corner && ty < corner) return RESIZE_R | RESIZE_T;
    if (lx < corner && by < corner) return RESIZE_L | RESIZE_B;
    if (rx < corner && by < corner) return RESIZE_R | RESIZE_B;

    int mask = RESIZE_NONE;
    if (lx < edge) mask |= RESIZE_L;
    if (rx < edge) mask |= RESIZE_R;
    if (ty < edge) mask |= RESIZE_T;
    if (by < edge) mask |= RESIZE_B;
    return mask;
}

static winrec_t *win_top_unobscured_at(int mx, int my) {
    lv_obj_t *scr = lv_screen_active();
    uint32_t n = lv_obj_get_child_count(scr);
    for (int i = (int)n - 1; i >= 0; i--) {
        lv_obj_t *ch = lv_obj_get_child(scr, i);
        if (!ch || lv_obj_has_flag(ch, LV_OBJ_FLAG_HIDDEN)) continue;
        if (ch == g_wallpaper || ch == g_icon_layer) continue;
        if (!lv_obj_has_flag(ch, LV_OBJ_FLAG_CLICKABLE)) continue;
        if (!rect_at(ch, mx, my)) continue;
        for (int j = 0; j < MAX_WINS; j++) {
            if (g_recs[j] && g_recs[j]->win == ch) return g_recs[j];
        }
        return 0; /* ustte panel/menu/dock var */
    }
    return 0;
}

void win_resize_poll(void) {
    win_hotkey_hook_ensure();
    win_alt_tab_tick();
    win_focus_update(0);
    if (!g_asi || !g_asi->input || !g_asi->gfx) return;
    int left = (g_asi->input->mouse_buttons && (g_asi->input->mouse_buttons() & 1)) ? 1 : 0;

    static uint64_t s_rs_last_ms = 0;
    static int32_t  s_rs_saved_shw = 0;

    if (s_rs_win) {
        if (!left || !winrec_alive(s_rs_rec) || s_rs_rec->win != s_rs_win) {
            winrec_t *done_rec = (winrec_alive(s_rs_rec) && s_rs_rec->win == s_rs_win) ? s_rs_rec : 0;
            if (done_rec && s_rs_saved_shw > 0)
                lv_obj_set_style_shadow_width(s_rs_win, s_rs_saved_shw, 0);
            s_rs_saved_shw = 0;
            s_rs_win = 0;
            s_rs_rec = 0;
            s_rs_dir = RESIZE_NONE;
            if (done_rec) win_focus_update(1);
            if (s_rel_timer) lv_timer_ready(s_rel_timer);
            s_rs_pl = left;
            return;
        }
        uint64_t now_ms = (g_asi->time && g_asi->time->ticks_ms) ? g_asi->time->ticks_ms() : 0;
        if (now_ms && s_rs_last_ms && (now_ms - s_rs_last_ms) < 16u) {
            s_rs_pl = left;
            return;
        }
        s_rs_last_ms = now_ms;
        int mx = g_asi->input->mouse_x();
        int my = g_asi->input->mouse_y();
        int sw = g_asi->gfx->width();
        int sh = g_asi->gfx->height();
        int min_w = 260;
        int min_h = 180;
        if (min_w > sw) min_w = sw;
        if (min_h > sh) min_h = sh;

        int dx = mx - s_rs_sx;
        int dy = my - s_rs_sy;
        int left_x = s_rs_ox;
        int right_x = s_rs_ox + s_rs_ow;
        int top_y = s_rs_oy;
        int bot_y = s_rs_oy + s_rs_oh;

        if (s_rs_dir & RESIZE_L) {
            left_x = s_rs_ox + dx;
            if (left_x < 0) left_x = 0;
            if (right_x - left_x < min_w) left_x = right_x - min_w;
        }
        if (s_rs_dir & RESIZE_R) {
            right_x = s_rs_ox + s_rs_ow + dx;
            if (right_x > sw) right_x = sw;
            if (right_x - left_x < min_w) right_x = left_x + min_w;
        }
        if (s_rs_dir & RESIZE_T) {
            top_y = s_rs_oy + dy;
            if (top_y < 0) top_y = 0;
            if (bot_y - top_y < min_h) top_y = bot_y - min_h;
        }
        if (s_rs_dir & RESIZE_B) {
            bot_y = s_rs_oy + s_rs_oh + dy;
            if (bot_y > sh) bot_y = sh;
            if (bot_y - top_y < min_h) bot_y = top_y + min_h;
        }

        int nx = left_x;
        int ny = top_y;
        int nw = right_x - left_x;
        int nh = bot_y - top_y;

        if (nx != lv_obj_get_x(s_rs_win) || ny != lv_obj_get_y(s_rs_win))
            lv_obj_set_pos(s_rs_win, nx, ny);
        if (nw != lv_obj_get_width(s_rs_win) || nh != lv_obj_get_height(s_rs_win))
            lv_obj_set_size(s_rs_win, nw, nh);

        s_rs_pl = left;
        return;
    }

    if (left && !s_rs_pl && !g_modal) {
        int mx = g_asi->input->mouse_x();
        int my = g_asi->input->mouse_y();
        winrec_t *r = win_top_unobscured_at(mx, my);
        if (r && r->win) {
            if (r != winrec_top()) {
                lv_obj_move_foreground(r->win);
                win_focus_update(1);
            }
            int dir = win_resize_hit(r->win, mx, my);
            if (dir != RESIZE_NONE) {
                s_rs_rec = r;
                s_rs_win = r->win;
                s_rs_dir = dir;
                s_rs_sx = mx;
                s_rs_sy = my;
                s_rs_ox = lv_obj_get_x(r->win);
                s_rs_oy = lv_obj_get_y(r->win);
                s_rs_ow = lv_obj_get_width(r->win);
                s_rs_oh = lv_obj_get_height(r->win);
                s_rs_saved_shw = lv_obj_get_style_shadow_width(r->win, LV_PART_MAIN);
                if (s_rs_saved_shw > 0) lv_obj_set_style_shadow_width(r->win, 0, 0);
                s_rs_last_ms = 0;
                lv_obj_set_style_align(r->win, LV_ALIGN_DEFAULT, 0);
                lv_obj_move_foreground(r->win);
                win_focus_update(1);
            }
        }
    }
    s_rs_pl = left;
}


/* baslik cubugundan surukleme (delta tabanli, guvenli) */
void title_drag_cb(lv_event_t *e) {
    if (win_resize_is_active()) return;
    static int s_drag_sy = 0;
    static uint64_t s_drag_last_ms = 0;
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *win = (lv_obj_t *)lv_event_get_user_data(e);
    if (!win) return;

    if (code == LV_EVENT_PRESSED) {
        lv_indev_t *indev = lv_indev_get_act();
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        g_last_x = p.x;
        g_last_y = p.y;
        s_drag_sy = p.y;
        s_drag_last_ms = 0;
        s_drag_win = win;
        s_drag_saved_shw = lv_obj_get_style_shadow_width(win, LV_PART_MAIN);
        if (s_drag_saved_shw > 0) lv_obj_set_style_shadow_width(win, 0, 0);
        lv_obj_set_style_align(win, LV_ALIGN_DEFAULT, 0);
        lv_obj_move_foreground(win);
        win_focus_update(1);
    } else if (code == LV_EVENT_PRESSING) {
        if (g_asi && g_asi->time && g_asi->time->ticks_ms) {
            uint64_t now = g_asi->time->ticks_ms();
            if (s_drag_last_ms && now - s_drag_last_ms < 16u) return;
            s_drag_last_ms = now;
        }
        lv_indev_t *indev = lv_indev_get_act();
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        if (lv_obj_has_flag(win, LV_OBJ_FLAG_USER_1)) {
            if (p.y - s_drag_sy < dpi_px(8)) {
                g_last_x = p.x;
                g_last_y = p.y;
                return;
            }
            winrec_t *r = winrec_own(win);
            if (r) {
                int sw = g_asi->gfx->width();
                int sh = g_asi->gfx->height();
                int rw = r->max_saved_w > 0 ? r->max_saved_w : dpi_px(520);
                int rh = r->max_saved_h > 0 ? r->max_saved_h : dpi_px(340);
                if (rw > sw) rw = sw;
                if (rh > sh - dpi_px(40)) rh = sh - dpi_px(40);
                lv_anim_delete(win, snap_anim_x);
                lv_anim_delete(win, snap_anim_y);
                lv_anim_delete(win, snap_anim_w);
                lv_anim_delete(win, snap_anim_h);
                lv_obj_remove_flag(win, LV_OBJ_FLAG_USER_1);
                r->snap_side = 0;
                win_apply_chrome(r, 0);
                lv_obj_set_size(win, rw, rh);
                win_layout_children(r);
                int rx = p.x - rw / 2;
                if (rx < 0) rx = 0;
                if (rx + rw > sw) rx = sw - rw;
                int ry = p.y - dpi_px(18);
                if (ry < 0) ry = 0;
                lv_obj_set_pos(win, rx, ry);
                tb_adaptive_sync();
            }
            g_last_x = p.x;
            g_last_y = p.y;
            return;
        }
        int dx = p.x - g_last_x;
        int dy = p.y - g_last_y;
        g_last_x = p.x;
        g_last_y = p.y;
        if (dx == 0 && dy == 0) return;

        winrec_t *r = winrec_own(win);
        if (r) r->snap_side = 0;

        int cur_x = lv_obj_get_x(win);
        int cur_y = lv_obj_get_y(win);
        int nx = cur_x + dx;
        int ny = cur_y + dy;

        /* pencereyi ekranda tut */
        int sw = g_asi->gfx->width();
        int sh = g_asi->gfx->height();
        int ww = lv_obj_get_width(win);
        if (nx < 0) nx = 0;
        if (ny < 0) ny = 0;
        if (nx + ww > sw) nx = sw - ww;
        if (ny > sh - dpi_px(120)) ny = sh - dpi_px(120);   /* altta gorunur kenar */
        if (nx != cur_x || ny != cur_y)
            lv_obj_set_pos(win, nx, ny);
    } else if (code == LV_EVENT_RELEASED) {
        if (s_drag_win == win && s_drag_saved_shw > 0) {
            lv_obj_set_style_shadow_width(win, s_drag_saved_shw, 0);
        }
        s_drag_win = 0;
        s_drag_saved_shw = -1;
        win_focus_update(1);
        lv_indev_t *indev = lv_indev_get_act();
        lv_point_t p = { g_last_x, g_last_y };
        if (indev) lv_indev_get_point(indev, &p);
        int sw = g_asi->gfx->width();
        int snap = dpi_px(8);        /* kenara yapisma esigi dpi olcekli */
        winrec_t *r = winrec_own(win);
        if (!r) return;
        /* ust kenar once gelir: maksimize; sonra sol/sag yari (imlec koordinati) */
        if (p.y <= snap) win_snap_layout(r, SNAP_MAX);
        else if (!lv_obj_has_flag(win, LV_OBJ_FLAG_USER_1)) {
            if (p.x <= snap) win_snap_layout(r, SNAP_LEFT);
            else if (p.x >= sw - snap) win_snap_layout(r, SNAP_RIGHT);
        }
    }
}


/* Pencere kontrol dugmesi: One UI 9 / DeX dairesel yari-saydam kapsul;
 * kapat'in uzeri #FF5F57. */
void add_ctrl(lv_obj_t *tb, const char *svg, uint32_t bgcol,
                     lv_event_cb_t cb, void *ud, int xoff) {
    int light_ui = win_is_light_ui();
    int is_close = (bgcol == 0xFF5F57u || bgcol == 0xC42B1Cu) ? 1 : 0;
    int bsz = dpi_px(26);
    if (bsz < 22) bsz = 22;

    lv_obj_t *b = lv_button_create(tb);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, bsz, bsz);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(light_ui ? 0x334155u : 0xFFFFFFu), 0);
    lv_obj_set_style_bg_opa(b, light_ui ? 140 : 20, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(light_ui ? ADL_BORDER : 0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(b, light_ui ? 120 : 31, 0);

    if (is_close) {
        lv_obj_set_style_bg_color(b, lv_color_hex(0xFF5F57u), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(b, lv_color_hex(0xFF5F57u), LV_STATE_HOVERED);
        lv_obj_set_style_border_opa(b, LV_OPA_COVER, LV_STATE_HOVERED);
        lv_obj_set_style_shadow_width(b, dpi_px(10), LV_STATE_HOVERED);
        lv_obj_set_style_shadow_color(b, lv_color_hex(0xFF5F57u), LV_STATE_HOVERED);
        lv_obj_set_style_shadow_opa(b, 128, LV_STATE_HOVERED);
        lv_obj_set_style_bg_color(b, lv_color_hex(0xE04840u), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_border_color(b, lv_color_hex(0xE04840u), LV_STATE_PRESSED);
    } else {
        lv_obj_set_style_bg_color(b, lv_color_hex(light_ui ? 0x1E293Bu : 0xFFFFFFu), LV_STATE_HOVERED);
        lv_obj_set_style_bg_opa(b, light_ui ? 190 : 46, LV_STATE_HOVERED);
        lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFFu), LV_STATE_HOVERED);
        lv_obj_set_style_border_opa(b, 64, LV_STATE_HOVERED);
        lv_obj_set_style_bg_color(b, lv_color_hex(light_ui ? 0x0F172Au : 0xFFFFFFu), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, light_ui ? 220 : 72, LV_STATE_PRESSED);
    }

    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, xoff, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *ic = make_icon(b, svg, dpi_px(11));
    if (ic) lv_obj_center(ic);
}


lv_obj_t *create_window(const char *title, int w, int h) {
    win_hotkey_hook_ensure();
    int tbh = dpi_px(36);            /* baslik cubugu taban yuksekligi */
    int bwd = dpi_px(26);            /* dairesel kapsul dugme capi */
    if (bwd < 22) bwd = 22;
    int bgap = dpi_px(6);            /* dugmeler arasi bosluk */
    int rpad = dpi_px(14);           /* sag kenar boslugu */
    int sw = g_asi->gfx->width();
    int sh = g_asi->gfx->height();
    int open_cnt = 0;
    for (int i = 0; i < MAX_WINS; i++)
        if (g_recs[i] && g_recs[i]->win) open_cnt++;
    int casc = (open_cnt % 7) * dpi_px(22);
    int wx = (sw - w) / 2 - dpi_px(48) + casc;
    int wy = (sh - h) / 2 - dpi_px(56) + casc;
    if (wx + w > sw - dpi_px(12)) wx = sw - w - dpi_px(12);
    if (wy + h > sh - dpi_px(76)) wy = sh - h - dpi_px(76);
    if (wx < dpi_px(8)) wx = dpi_px(8);
    if (wy < dpi_px(8)) wy = dpi_px(8);

    /* Uygulamada hatirlanan boyut/konum varsa uygula     */
    {
        char gk[32];
        win_geom_key(gk, (int)sizeof(gk), title);
        const char *gs = kv_get(gk, 0);
        int gw, gh, gx, gy;
        if (gs && win_geom_parse(gs, &gw, &gh, &gx, &gy)) {
            w = gw; h = gh;
            wx = gx; wy = gy;
            if (wx + w > g_asi->gfx->width()) wx = g_asi->gfx->width() - w;
            int mg = dpi_px(40);     /* geri yuklemede ust kenar payi */
            if (wy + h > g_asi->gfx->height() - mg) wy = g_asi->gfx->height() - mg - h;
            if (wx < 0) wx = 0;
            if (wy < 0) wy = 0;
        }
    }

    /* Ayarlar > Gorunum "roundwin": kapaliysa dikdortgen kose, aciksa One UI 9 (26px). */
    int wr = kv_get_int("roundwin", 1) ? dk_s(26) : 0;
    int light_ui = win_is_light_ui();

    lv_obj_t *win = lv_obj_create(lv_screen_active());
    base_obj(win, ADL_SURFACE, wr, light_ui ? ADL_BORDER : 0xFFFFFFu);
    lv_obj_set_style_bg_opa(win, adl_contrast() ? 255 : (light_ui ? 244 : 234), 0);
    lv_obj_set_style_border_opa(win, light_ui ? 190 : 52, 0);
    lv_obj_set_style_clip_corner(win, wr > 0, 0);
    lv_obj_set_style_pad_all(win, 0, 0);
    lv_obj_set_size(win, w, h);
    lv_obj_set_style_align(win, LV_ALIGN_DEFAULT, 0);
    lv_obj_set_pos(win, wx, wy);

    /* baslik cubugu (One UI 9 buzlu cam ust serit, altta ince ayirici) */
    lv_obj_t *tb = lv_obj_create(win);
    lv_obj_remove_style_all(tb);
    lv_obj_remove_flag(tb, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(tb, lv_color_hex(light_ui ? ADL_SURFACE : 0xFFFFFFu), 0);
    lv_obj_set_style_bg_opa(tb, light_ui ? LV_OPA_COVER : 20, 0);
    lv_obj_set_style_radius(tb, 0, 0);
    lv_obj_set_style_border_width(tb, 1, 0);
    lv_obj_set_style_border_side(tb, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(tb, lv_color_hex(light_ui ? ADL_BORDER : 0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(tb, light_ui ? 160 : 26, 0);
    lv_obj_set_style_pad_all(tb, 0, 0);
    lv_obj_set_size(tb, w - 2, tbh);
    lv_obj_align(tb, LV_ALIGN_TOP_MID, 0, 1);
    lv_obj_add_flag(tb, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(tb, LV_OBJ_FLAG_PRESS_LOCK); /* imlec basliktan ciksa da basili kalsin */
    lv_obj_add_event_cb(tb, title_drag_cb, LV_EVENT_PRESSED, win);
    lv_obj_add_event_cb(tb, title_drag_cb, LV_EVENT_PRESSING, win);
    lv_obj_add_event_cb(tb, title_drag_cb, LV_EVENT_RELEASED, win);

    lv_obj_t *t = label(tb, title, light_ui ? ADL_TEXT : 0xF8FAFCu);
    {
        lv_font_t *tf = adl_font_get(dpi_font_px(12));
        if (tf) lv_obj_set_style_text_font(t, tf, 0);
    }
    {
        int ctrl_w = rpad + 3 * bwd + 2 * bgap + dpi_px(12);
        int tw_ctrl = (w - 2) - dpi_px(18) - ctrl_w;
        int tw_mid  = (w - 2) / 2 - dpi_px(18) - dpi_px(28);
        int tw = (tw_mid < tw_ctrl) ? tw_mid : tw_ctrl;
        if (tw < dpi_px(40)) tw = dpi_px(40);
        lv_obj_set_width(t, tw);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    }
    lv_obj_align(t, LV_ALIGN_LEFT_MID, dpi_px(18), 0);

    /* Samsung One UI / DeX ust orta surukleme tutamac hapi (44x4px) */
    {
        int hh = dpi_px(4);
        if (hh < 3) hh = 3;
        lv_obj_t *handle = lv_obj_create(tb);
        lv_obj_remove_style_all(handle);
        lv_obj_remove_flag(handle, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(handle, LV_OBJ_FLAG_USER_1);
        lv_obj_set_size(handle, dpi_px(44), hh);
        lv_obj_set_style_radius(handle, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(handle, lv_color_hex(light_ui ? ADL_TEXT_DIM : 0xFFFFFFu), 0);
        lv_obj_set_style_bg_opa(handle, light_ui ? 90 : 66, 0);
        lv_obj_align(handle, LV_ALIGN_CENTER, 0, 0);
    }

    /* running kaydi: once serbest listeden dener, yoksa yeni ayirir */
    winrec_t *r = 0;
    while (s_rec_free_n > 0 && !r) r = s_rec_free[--s_rec_free_n];
    if (!r) r = (winrec_t *)g_asi->mem->alloc(sizeof(winrec_t));
    if (r) {
    r->win = win; r->btn = 0;
    scopy(r->title, title, 39);
    r->pid = 0;
    r->relayout = 0;
    r->hotkey = 0; r->drop = 0;   /* geri donen kayıtta eski callback kalmasin */
    r->max_saved_w = r->max_saved_h = r->max_saved_x = r->max_saved_y = 0;
    r->max_saved_r = r->max_saved_tb_r = -1;
    r->snap_side = 0;
    r->fgroup = 0;
    r->ws = g_ws;
    r->ws_hidden = 0;
    if (g_asi->proc && g_asi->proc->app_open_caps)
        r->pid = g_asi->proc->app_open_caps(title, g_pending_caps);
    else if (g_asi->proc && g_asi->proc->app_open)
        r->pid = g_asi->proc->app_open(title);
    g_pending_caps = CAP_ALL;
    int slot = -1;
    for (int i = 0; i < MAX_WINS; i++) if (!g_recs[i]) { slot = i; break; }
    /* Yer yoksa mevcut kayit ezilmez; pencere kayitsiz calisir. */
    if (slot >= 0) g_recs[slot] = r;

    /* kontrol butonlari (kucult / buyut / kapat) - dairesel cam kapsul */
    add_ctrl(tb, SVG_CLOSE, 0xFF5F57u, win_close_cb, r, -rpad);
    add_ctrl(tb, SVG_MAX,   0xFFFFFFu, win_max_cb,   r, -(rpad + bwd + bgap));
    add_ctrl(tb, SVG_MIN,   0xFFFFFFu, win_min_cb,   r, -(rpad + 2 * (bwd + bgap)));

    lv_obj_add_event_cb(win, win_size_cb, LV_EVENT_SIZE_CHANGED, r);
    lv_obj_add_event_cb(tb, title_dbl_cb, LV_EVENT_DOUBLE_CLICKED, r);
    }
    /* acilis solmasi: opa 0 -> 255, ~140 ms ease-out; boyut/konum degmez */
    if (!g_reduce_motion) {
        lv_obj_set_style_opa(win, LV_OPA_TRANSP, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, win);
        lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
        lv_anim_set_duration(&a, 140);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, win_fade_exec_cb);
        lv_anim_start(&a);
    }
    update_app_indicators();
    lv_obj_move_foreground(win);
    win_focus_update(1);
    return win;
}


/* 0.8: cercevesiz tam ekran pencere (ofis uygulamalari). Baslik cubugu,
 * dugme, yuvarlak köse YOK; uygulama kendi 36 px baslik cubugunu kendisi
 * cizer. Geometri settings.cfg'ye yazilmaz — her acilista tam ekrandir. */
lv_obj_t *create_window_fs(const char *title, int w, int h) {
    win_hotkey_hook_ensure();
    lv_obj_t *win = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(win);
    lv_obj_set_style_bg_color(win, lv_color_hex(ADL_SURFACE), 0);
    lv_obj_set_style_bg_opa(win, LV_OPA_COVER, 0);
    lv_obj_set_pos(win, 0, 0);
    lv_obj_set_size(win, w, h);
    lv_obj_remove_flag(win, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(win, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(win, LV_OBJ_FLAG_USER_3);   /* kabuk: bu tam ekrandir */

    winrec_t *r = 0;
    while (s_rec_free_n > 0 && !r) r = s_rec_free[--s_rec_free_n];
    if (!r) r = (winrec_t *)g_asi->mem->alloc(sizeof(winrec_t));
    if (r) {
        r->win = win; r->btn = 0;
        scopy(r->title, title, 39);
        r->pid = 0;
        r->relayout = 0;
        r->hotkey = 0; r->drop = 0;
        r->max_saved_w = r->max_saved_h = r->max_saved_x = r->max_saved_y = 0;
    r->max_saved_r = r->max_saved_tb_r = -1;
        r->snap_side = 0;
        r->fgroup = 0;
        r->ws = g_ws;
        r->ws_hidden = 0;
        if (g_asi->proc && g_asi->proc->app_open_caps)
            r->pid = g_asi->proc->app_open_caps(title, g_pending_caps);
        else if (g_asi->proc && g_asi->proc->app_open)
            r->pid = g_asi->proc->app_open(title);
        g_pending_caps = CAP_ALL;
        int slot = -1;
        for (int i = 0; i < MAX_WINS; i++) if (!g_recs[i]) { slot = i; break; }
        if (slot >= 0) g_recs[slot] = r;
        lv_obj_add_event_cb(win, win_size_cb, LV_EVENT_SIZE_CHANGED, r);
    }
    update_app_indicators();
    lv_obj_move_foreground(win);
    win_focus_update(1);
    return win;
}

/* Ekranda gorunur tam ekran pencere var mi? Gorev cubugu buna gore
 * gizlenir (ofis uygulamalari acikken dock kaybolur). */
int win_fs_active(void) {
    for (int i = 0; i < MAX_WINS; i++) {
        winrec_t *r = g_recs[i];
        if (!r || !r->win) continue;
        if (!lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_3)) continue;
        if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_HIDDEN)) continue;
        return 1;
    }
    return 0;
}

/* Ekranda gorunur maksimize (USER_1) pencere var mi? */
int win_max_active(void) {
    for (int i = 0; i < MAX_WINS; i++) {
        winrec_t *r = g_recs[i];
        if (!r || !r->win) continue;
        if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_HIDDEN)) continue;
        if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_1)) return 1;
    }
    return 0;
}

const char *win_max_active_title(void) {
    lv_obj_t *scr = lv_screen_active();
    if (scr) {
        uint32_t n = lv_obj_get_child_count(scr);
        for (int i = (int)n - 1; i >= 0; i--) {
            lv_obj_t *ch = lv_obj_get_child(scr, i);
            if (!ch || lv_obj_has_flag(ch, LV_OBJ_FLAG_HIDDEN)) continue;
            if (!lv_obj_has_flag(ch, LV_OBJ_FLAG_USER_1) &&
                !lv_obj_has_flag(ch, LV_OBJ_FLAG_USER_3)) continue;
            for (int j = 0; j < MAX_WINS; j++) {
                if (g_recs[j] && g_recs[j]->win == ch)
                    return g_recs[j]->title[0] ? g_recs[j]->title : "Arctian OS";
            }
        }
    }
    return "Arctian OS";
}


int win_pid(lv_obj_t *win) {
    for (int i = 0; i < MAX_WINS; i++)
        if (g_recs[i] && g_recs[i]->win == win) return g_recs[i]->pid;
    return 0;
}


winrec_t *winrec_top(void) {
    lv_obj_t *scr = lv_screen_active();
    uint32_t n = lv_obj_get_child_count(scr);
    for (int i = (int)n - 1; i >= 0; i--) {
        lv_obj_t *ch = lv_obj_get_child(scr, i);
        if (!ch || lv_obj_has_flag(ch, LV_OBJ_FLAG_HIDDEN)) continue;
        for (int j = 0; j < MAX_WINS; j++)
            if (g_recs[j] && g_recs[j]->win == ch) return g_recs[j];
    }
    return 0;
}

static winrec_t *win_top_visible_ws(void) {
    lv_obj_t *scr = lv_screen_active();
    if (!scr) return 0;
    uint32_t n = lv_obj_get_child_count(scr);
    for (int i = (int)n - 1; i >= 0; i--) {
        lv_obj_t *ch = lv_obj_get_child(scr, i);
        if (!ch || lv_obj_has_flag(ch, LV_OBJ_FLAG_HIDDEN)) continue;
        if (lv_obj_has_flag(ch, LV_OBJ_FLAG_USER_2)) continue;
        for (int j = 0; j < MAX_WINS; j++) {
            winrec_t *r = g_recs[j];
            if (r && r->win == ch && r->ws == g_ws) return r;
        }
    }
    return 0;
}

int win_has_visible_active(void) {
    return win_top_visible_ws() ? 1 : 0;
}

void win_active_minimize(void) {
    win_min_rec(win_top_visible_ws());
}

void win_active_toggle_max(void) {
    win_toggle_max_rec(win_top_visible_ws());
}

void win_active_close(void) {
    win_close_start(win_top_visible_ws());
}


winrec_t *win_find(const char *title) {
    for (int j = 0; j < MAX_WINS; j++) {
        winrec_t *r = g_recs[j];
        if (r && r->win && title_eq(r->title, title)) return r;
    }
    return 0;
}

int winrec_alive(winrec_t *r) {
    if (!r) return 0;
    for (int i = 0; i < MAX_WINS; i++)
        if (g_recs[i] == r) return 1;
    return 0;
}

int window_at(int x, int y) {
    for (int i = 0; i < MAX_WINS; i++) {
        if (!g_recs[i] || !g_recs[i]->win) continue;
        if (rect_at(g_recs[i]->win, x, y)) return 1;
    }
    return 0;
}


/* Nokta uzerindeki (en ustteki) pencere kaydi — surukle-birak icin. */
winrec_t *win_at(int x, int y) {
    lv_obj_t *scr = lv_screen_active();
    uint32_t n = lv_obj_get_child_count(scr);
    for (int i = (int)n - 1; i >= 0; i--) {
        lv_obj_t *ch = lv_obj_get_child(scr, i);
        if (!ch || lv_obj_has_flag(ch, LV_OBJ_FLAG_HIDDEN)) continue;
        for (int j = 0; j < MAX_WINS; j++)
            if (g_recs[j] && g_recs[j]->win == ch && rect_at(ch, x, y))
                return g_recs[j];
    }
    return 0;
}

void win_relayout_for_resolution(int aw, int ah) {
    if (aw < 1 || ah < 1) return;
    int bottom = snap_bottom();
    int min_w = 260, min_h = 180;
    if (min_w > aw) min_w = aw;
    if (min_h > ah) min_h = ah;
    int max_h = bottom - dpi_px(8);
    if (max_h < min_h) max_h = ah;

    for (int i = 0; i < MAX_WINS; i++) {
        winrec_t *r = g_recs[i];
        if (!r || !r->win) continue;
        lv_obj_t *w = r->win;
        lv_anim_delete(w, snap_anim_x);
        lv_anim_delete(w, snap_anim_y);
        lv_anim_delete(w, snap_anim_w);
        lv_anim_delete(w, snap_anim_h);

        if (lv_obj_has_flag(w, LV_OBJ_FLAG_USER_3)) {
            lv_obj_set_pos(w, 0, 0);
            lv_obj_set_size(w, aw, ah);
        } else if (lv_obj_has_flag(w, LV_OBJ_FLAG_USER_1)) {
            if (r->max_saved_w > aw) r->max_saved_w = aw;
            if (r->max_saved_h > max_h) r->max_saved_h = max_h;
            if (r->max_saved_x + r->max_saved_w > aw)
                r->max_saved_x = (aw > r->max_saved_w) ? (aw - r->max_saved_w) : 0;
            if (r->max_saved_y + r->max_saved_h > bottom)
                r->max_saved_y = (bottom > r->max_saved_h) ? (bottom - r->max_saved_h) : 0;
            if (r->max_saved_x < 0) r->max_saved_x = 0;
            if (r->max_saved_y < 0) r->max_saved_y = 0;
            int top_h = tb_topbar_height();
            int mh = (ah > top_h + min_h) ? (ah - top_h) : ah;
            lv_obj_set_pos(w, 0, (ah > top_h + min_h) ? top_h : 0);
            lv_obj_set_size(w, aw, mh);
        } else if (r->snap_side == SNAP_LEFT) {
            lv_obj_set_pos(w, 0, 0);
            lv_obj_set_size(w, aw / 2, bottom);
        } else if (r->snap_side == SNAP_RIGHT) {
            int rw = aw - aw / 2;
            lv_obj_set_pos(w, aw - rw, 0);
            lv_obj_set_size(w, rw, bottom);
        } else {
            int wx = lv_obj_get_x(w);
            int wy = lv_obj_get_y(w);
            int ww = lv_obj_get_width(w);
            int wh = lv_obj_get_height(w);
            if (ww > aw) ww = aw;
            if (ww < min_w) ww = min_w;
            if (wh > max_h) wh = max_h;
            if (wh < min_h) wh = min_h;
            if (wx + ww > aw) wx = aw - ww;
            if (wx < 0) wx = 0;
            if (wy + wh > bottom) wy = bottom - wh;
            if (wy < 0) wy = 0;
            lv_obj_set_pos(w, wx, wy);
            lv_obj_set_size(w, ww, wh);
        }
        win_layout_children(r);
        lv_obj_update_layout(w);
        if (r->relayout) {
            lv_obj_t *body = win_body_of(w);
            r->relayout(body ? body : w);
        }
    }
    if (s_rel_timer) { lv_timer_delete(s_rel_timer); s_rel_timer = 0; }
    s_rel_rec = 0;
    s_rel_win = 0;
    win_alt_tab_close();
    win_focus_update(1);
}

/* ---------------------------------------------------------------- */
/* Liquid Glass Alt+Tab pencere degistirici (lv_layer_top)          */
/* ---------------------------------------------------------------- */
static lv_obj_t *s_at_ov = 0;
static lv_obj_t *s_at_panel = 0;
static winrec_t *s_at_recs[MAX_WINS];
static lv_obj_t *s_at_cards[MAX_WINS];
static lv_obj_t *s_at_labels[MAX_WINS];
static int       s_at_n = 0;
static int       s_at_idx = -1;
static int       s_at_saw_alt = 0;
static int       s_at_took_modal = 0;
static int       s_at_shell_gen = -1;
static uint64_t  s_at_last_ms = 0;
static int     (*s_orig_hotkey_pop)(void) = 0;

static uint64_t win_now_ms(void) {
    return (g_asi && g_asi->time && g_asi->time->ticks_ms) ? g_asi->time->ticks_ms() : 0;
}

static void win_alt_tab_close(void) {
    if (s_at_ov && lv_obj_is_valid(s_at_ov)) {
        lv_obj_delete(s_at_ov);
    }
    s_at_ov = 0;
    s_at_panel = 0;
    s_at_n = 0;
    s_at_idx = -1;
    s_at_saw_alt = 0;
    if (s_at_took_modal) {
        if (!g_dialog && !g_context_menu) g_modal = 0;
        s_at_took_modal = 0;
    }
}

static void win_alt_tab_paint(void) {
    int light_ui = win_is_light_ui();
    for (int i = 0; i < s_at_n; i++) {
        lv_obj_t *c = s_at_cards[i];
        if (!c || !lv_obj_is_valid(c)) continue;
        int on = (i == s_at_idx);
        uint32_t bg = light_ui ? ADL_SURFACE_2 : (on ? 0x242F48u : 0x1B2233u);
        uint32_t bdr = on ? ADL_ACCENT : (light_ui ? ADL_BORDER : 0xFFFFFFu);
        lv_opa_t bopa = on ? LV_OPA_COVER : (light_ui ? 96 : 20);
        lv_obj_set_style_bg_color(c, lv_color_hex(bg), 0);
        lv_obj_set_style_bg_opa(c, on ? 245 : 196, 0);
        lv_obj_set_style_border_width(c, on ? 2 : 1, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(bdr), 0);
        lv_obj_set_style_border_opa(c, bopa, 0);
        lv_obj_set_style_shadow_width(c, on ? dk_s(14) : 0, 0);
        lv_obj_set_style_shadow_color(c, lv_color_hex(0x000000), 0);
        lv_obj_set_style_shadow_opa(c, on ? 70 : 0, 0);
        lv_obj_t *tl = s_at_labels[i];
        if (tl && lv_obj_is_valid(tl)) {
            uint32_t tc = light_ui
                ? (on ? ADL_TEXT : ADL_TEXT_DIM)
                : (on ? 0xEEF0F6u : 0xAEB8CCu);
            lv_obj_set_style_text_color(tl, lv_color_hex(tc), 0);
        }
    }
    if (s_at_idx >= 0 && s_at_idx < s_at_n && s_at_cards[s_at_idx])
        lv_obj_scroll_to_view(s_at_cards[s_at_idx], LV_ANIM_OFF);
}

static void win_alt_tab_activate(int idx) {
    winrec_t *target = (idx >= 0 && idx < s_at_n) ? s_at_recs[idx] : 0;
    win_alt_tab_close();
    if (!target || !winrec_alive(target) || !target->win || !lv_obj_is_valid(target->win))
        return;
    if (lv_obj_has_flag(target->win, LV_OBJ_FLAG_HIDDEN) && !target->ws_hidden)
        lv_obj_remove_flag(target->win, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(target->win);
    win_focus_update(1);
    update_app_indicators();
    tb_adaptive_sync();
}

static void win_at_backdrop_cb(lv_event_t *e) {
    if (lv_event_get_target(e) != s_at_ov) return;
    win_alt_tab_close();
}

static void win_at_card_cb(lv_event_t *e) {
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    win_alt_tab_activate(idx);
}

static int win_alt_tab_collect(void) {
    int n = 0;
    lv_obj_t *scr = lv_screen_active();
    if (scr) {
        uint32_t cnt = lv_obj_get_child_count(scr);
        for (int i = (int)cnt - 1; i >= 0 && n < MAX_WINS; i--) {
            lv_obj_t *ch = lv_obj_get_child(scr, i);
            if (!ch || lv_obj_has_flag(ch, LV_OBJ_FLAG_HIDDEN)) continue;
            if (lv_obj_has_flag(ch, LV_OBJ_FLAG_USER_2)) continue;
            for (int j = 0; j < MAX_WINS; j++) {
                winrec_t *r = g_recs[j];
                if (r && r->win == ch && r->ws == g_ws && !r->ws_hidden) {
                    s_at_recs[n++] = r;
                    break;
                }
            }
        }
    }
    for (int j = 0; j < MAX_WINS && n < MAX_WINS; j++) {
        winrec_t *r = g_recs[j];
        if (!r || !r->win || !lv_obj_is_valid(r->win)) continue;
        if (r->ws != g_ws || r->ws_hidden) continue;
        if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_USER_2)) continue;
        if (!lv_obj_has_flag(r->win, LV_OBJ_FLAG_HIDDEN)) continue;
        s_at_recs[n++] = r;
    }
    return n;
}

static void win_alt_tab_show(void) {
    if (s_at_ov && (s_at_shell_gen != g_shell_gen || !lv_obj_is_valid(s_at_ov))) {
        s_at_ov = 0;
        s_at_panel = 0;
        s_at_n = 0;
        s_at_idx = -1;
        s_at_took_modal = 0;
    }

    if (s_at_ov && s_at_panel && s_at_n > 0) {
        s_at_idx = (s_at_idx + 1) % s_at_n;
        s_at_last_ms = win_now_ms();
        if (g_asi && g_asi->input && g_asi->input->alt_down && g_asi->input->alt_down())
            s_at_saw_alt = 1;
        win_alt_tab_paint();
        return;
    }

    int n = win_alt_tab_collect();
    if (n < 1) return;

    s_at_n = n;
    s_at_idx = (n > 1) ? 1 : 0;
    s_at_shell_gen = g_shell_gen;
    s_at_last_ms = win_now_ms();
    s_at_saw_alt = (g_asi && g_asi->input && g_asi->input->alt_down &&
                    g_asi->input->alt_down()) ? 1 : 0;
    if (!g_modal) {
        g_modal = 1;
        s_at_took_modal = 1;
    }

    int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
    int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
    int light_ui = win_is_light_ui();

    s_at_ov = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_at_ov);
    lv_obj_set_size(s_at_ov, sw, sh);
    lv_obj_set_pos(s_at_ov, 0, 0);
    lv_obj_remove_flag(s_at_ov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_at_ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_at_ov, win_at_backdrop_cb, LV_EVENT_CLICKED, 0);

    const int cw = dk_s(148);
    const int ch = dk_s(118);
    const int gap = dk_s(10);
    const int pad = dk_s(14);
    int content_w = n * cw + (n - 1) * gap + 2 * pad;
    int max_pw = sw - dk_s(64);
    int pw = (content_w > max_pw) ? max_pw : content_w;
    int ph = ch + 2 * pad;

    s_at_panel = lv_obj_create(s_at_ov);
    lv_obj_remove_style_all(s_at_panel);
    lv_obj_set_size(s_at_panel, pw, ph);
    lv_obj_align(s_at_panel, LV_ALIGN_CENTER, 0, -dk_s(16));
    if (content_w <= pw)
        lv_obj_remove_flag(s_at_panel, LV_OBJ_FLAG_SCROLLABLE);
    else
        lv_obj_set_scroll_dir(s_at_panel, LV_DIR_HOR);
    lv_obj_set_style_bg_color(s_at_panel, lv_color_hex(light_ui ? ADL_SURFACE : 0x121621u), 0);
    lv_obj_set_style_bg_opa(s_at_panel, light_ui ? (adl_contrast() ? 255 : 236) : 212, 0);
    lv_obj_set_style_radius(s_at_panel, dk_s(26), 0);
    lv_obj_set_style_border_width(s_at_panel, 1, 0);
    lv_obj_set_style_border_color(s_at_panel, lv_color_hex(light_ui ? ADL_BORDER : 0xFFFFFFu), 0);
    lv_obj_set_style_border_opa(s_at_panel, light_ui ? 160 : 41, 0);
    lv_obj_set_style_shadow_width(s_at_panel, dk_s(28), 0);
    lv_obj_set_style_shadow_color(s_at_panel, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(s_at_panel, 110, 0);
    lv_obj_set_style_shadow_ofs_y(s_at_panel, dk_s(10), 0);
    lv_obj_set_style_pad_all(s_at_panel, 0, 0);

    lv_font_t *tf = adl_font_get(dpi_font_px(12));
    for (int i = 0; i < n; i++) {
        winrec_t *r = s_at_recs[i];
        lv_obj_t *c = lv_obj_create(s_at_panel);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, cw, ch);
        lv_obj_set_pos(c, pad + i * (cw + gap), pad);
        lv_obj_set_style_radius(c, dk_s(14), 0);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, win_at_card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        int ai = app_idx_by_title(r->title);
        const arctian_app_t *app = (ai >= 0) ? app_get(ai) : 0;
        lv_obj_t *ic = app ? make_app_icon(c, app, dk_s(44))
                           : make_icon(c, SVG_FILE, dk_s(38));
        if (ic) lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, dk_s(18));

        const char *title = (r->title[0]) ? r->title : "Pencere";
        lv_obj_t *tl = label(c, title, light_ui ? ADL_TEXT : 0xEEF0F6u);
        if (tf) lv_obj_set_style_text_font(tl, tf, 0);
        lv_obj_set_width(tl, cw - dk_s(18));
        lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
        lv_obj_align(tl, LV_ALIGN_BOTTOM_MID, 0, -dk_s(14));

        if (lv_obj_has_flag(r->win, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_t *dot = lv_obj_create(c);
            lv_obj_remove_style_all(dot);
            lv_obj_set_size(dot, dk_s(6), dk_s(6));
            lv_obj_set_style_radius(dot, dk_s(3), 0);
            lv_obj_set_style_bg_color(dot, lv_color_hex(light_ui ? ADL_TEXT_DIM : 0x7A8499u), 0);
            lv_obj_set_style_bg_opa(dot, 200, 0);
            lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_align(dot, LV_ALIGN_TOP_RIGHT, -dk_s(10), dk_s(10));
        }

        s_at_cards[i] = c;
        s_at_labels[i] = tl;
    }

    win_alt_tab_paint();
    if (!g_reduce_motion) {
        lv_obj_set_style_opa(s_at_panel, LV_OPA_TRANSP, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_at_panel);
        lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
        lv_anim_set_duration(&a, 110);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, win_fade_exec_cb);
        lv_anim_start(&a);
    }
}

static void win_alt_tab_tick(void) {
    if (!s_at_ov) return;
    if (g_lock_request) {
        win_alt_tab_close();
        return;
    }
    if (s_at_shell_gen != g_shell_gen || !lv_obj_is_valid(s_at_ov)) {
        s_at_ov = 0;
        s_at_panel = 0;
        s_at_n = 0;
        s_at_idx = -1;
        s_at_saw_alt = 0;
        s_at_took_modal = 0;
        return;
    }
    int alt_now = (g_asi && g_asi->input && g_asi->input->alt_down)
                  ? (g_asi->input->alt_down() ? 1 : 0) : 0;
    if (alt_now) s_at_saw_alt = 1;
    if (s_at_saw_alt && !alt_now) {
        win_alt_tab_activate(s_at_idx);
        return;
    }
    uint64_t now = win_now_ms();
    uint64_t timeout = alt_now ? 5000u : 1400u;
    if (now && s_at_last_ms && (now - s_at_last_ms) >= timeout) {
        win_alt_tab_activate(s_at_idx);
    }
}

static int win_hotkey_pop_hook(void) {
    int hk = s_orig_hotkey_pop ? s_orig_hotkey_pop() : 0;
    if (hk == 1) {
        posix_win_ungrab();
        win_alt_tab_show();
        return 0;
    }
    return hk;
}

static void win_hotkey_hook_ensure(void) {
    if (!g_asi || !g_asi->input || !g_asi->input->hotkey_pop) return;
    if (g_asi->input->hotkey_pop != win_hotkey_pop_hook) {
        s_orig_hotkey_pop = g_asi->input->hotkey_pop;
        g_asi->input->hotkey_pop = win_hotkey_pop_hook;
    }
}

