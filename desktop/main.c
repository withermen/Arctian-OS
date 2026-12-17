#include "dsk.h"
#include "dpi.h"
#include "oom_ui.h"
#include "mobile_shell.h"
#include <stdint.h>
#include <string.h>
/* Secim araligini gormek icin LVGL ozel basligi (Ctrl+C/X/A): altyapi
 * derleme yolunun parcasidir. */
#include "src/widgets/textarea/lv_textarea_private.h"


/* Odakli textarea'nin etiketi (secim cizimi icin); ta'nin ilk cocugu. */
static lv_obj_t *ta_label(lv_obj_t *ta) {
    return (ta && lv_obj_get_child_count(ta) > 0) ? lv_obj_get_child(ta, 0) : 0;
}


static int ta_has_sel(lv_obj_t *ta) {
    return ta && lv_textarea_text_is_selected(ta);
}


/* Secili metni al (yoksa 0 doner). */
static int ta_sel_text(lv_obj_t *ta, char *out, int cap) {
    if (!ta_has_sel(ta) || !out || cap < 1) return 0;
    lv_obj_t *lab = ta_label(ta);
    const char *txt = lv_textarea_get_text(ta);
    if (!lab || !txt) return 0;
    uint32_t a = lv_label_get_text_selection_start(lab);
    uint32_t b = lv_label_get_text_selection_end(lab);
    if (a > b) { uint32_t t = a; a = b; b = t; }
    uint32_t len = (uint32_t)strlen(txt);
    if (b > len) b = len;
    if (a >= b) return 0;
    uint32_t n = b - a;
    if (n >= (uint32_t)cap) n = (uint32_t)cap - 1;
    for (uint32_t i = 0; i < n; i++) out[i] = txt[a + i];
    out[n] = 0;
    return (int)n;
}


/* Tum metni sec (Ctrl+A): LVGL icin iki yer guncellenir — silme islemlerinin
 * baktigi ta->sel_* ve cizim/text_is_selected'in baktigi etiket. */
static void ta_select_all(lv_obj_t *ta) {
    if (!ta) return;
    lv_textarea_set_text_selection(ta, true);
    const char *txt = lv_textarea_get_text(ta);
    uint32_t len = txt ? (uint32_t)strlen(txt) : 0;
    lv_textarea_t *t = (lv_textarea_t *)ta;
    t->sel_start = 0;
    t->sel_end = len;
    lv_obj_t *lab = ta_label(ta);
    if (lab) {
        lv_label_set_text_selection_start(lab, 0);
        lv_label_set_text_selection_end(lab, len);
    }
    lv_obj_invalidate(ta);
}


/* Secimi sil: LVGL BACKSPACE olayi secim varsa tumunu siler. */
static void ta_delete_selection(lv_obj_t *ta) {
    if (!ta) return;
    uint32_t k = (uint32_t)LV_KEY_BACKSPACE;
    lv_obj_send_event(ta, LV_EVENT_KEY, &k);
}


/* Odakli textarea'ya pano islemi uygula. 1 = islendi (textarea odakta);
 * 0 = odakli textarea yok -> kisayol en ust pencereye yonlendirilir. */
static int clip_action(int code) {
    lv_indev_t *kp = lv_port_get_keypad();
    lv_group_t *g = kp ? lv_indev_get_group(kp) : 0;
    lv_obj_t *foc = g ? lv_group_get_focused(g) : 0;
    if (!foc || !lv_obj_check_type(foc, &lv_textarea_class)) return 0;

    static char sel[4096];

    if (code == 3) {                                  /* Ctrl+C kopyala */
        if (ta_has_sel(foc)) {
            ta_sel_text(foc, sel, sizeof(sel));
            arctian_clipboard_set(sel);
        } else {
            arctian_clipboard_set(lv_textarea_get_text(foc));
        }
        return 1;
    }
    if (code == 4) {                                  /* Ctrl+X kes */
        if (ta_has_sel(foc)) {
            ta_sel_text(foc, sel, sizeof(sel));
            arctian_clipboard_set(sel);
            ta_delete_selection(foc);
        } else {
            arctian_clipboard_set(lv_textarea_get_text(foc));
            lv_textarea_set_text(foc, "");
        }
        return 1;
    }
    if (code == 5) {                                  /* Ctrl+V yapistir */
        const char *s = arctian_clipboard_get();
        if (s && s[0]) {
            if (ta_has_sel(foc)) ta_delete_selection(foc);   /* secimi ezer */
            lv_textarea_add_text(foc, s);
        }
        return 1;
    }
    if (code == 6) { ta_select_all(foc); return 1; }  /* Ctrl+A tumunu sec */
    if (code == 7) { arctian_shell_text_undo(0); return 1; } /* Ctrl+Z */
    if (code == 8) { arctian_shell_text_undo(1); return 1; } /* Ctrl+Y */
    return 1;
}

/* ------------------------------------------------------------------ */
/* Alt+Tab pencere degistirici - baslikli onizleme kartlari           */
/* Panel acikken her Alt+Tab bir ilerletir; 1.6 sn dokunulmazsa       */
/* vurgulanan pencere one cikar ve panel kapanir.                     */
/* ------------------------------------------------------------------ */
static lv_obj_t *s_sw_panel;
static int s_sw_idx = -1;
static uint64_t s_sw_last;

int switcher_is_open(void) {
    return s_sw_panel ? 1 : 0;
}

static uint64_t switcher_now(void) {
    return (g_asi->time && g_asi->time->ticks_ms) ? g_asi->time->ticks_ms() : 0;
}

static void switcher_close(void) {
    if (s_sw_panel) lv_obj_delete(s_sw_panel);
    s_sw_panel = 0;
    s_sw_idx = -1;
}

static void switcher_activate(void) {
    lv_obj_t *wins[MAX_WINS];
    int n = 0;
    for (int i = 0; i < MAX_WINS; i++)
        if (g_recs[i] && g_recs[i]->win) wins[n++] = g_recs[i]->win;
    if (n > 0 && s_sw_idx >= 0) {
        lv_obj_t *w = wins[s_sw_idx % n];
        lv_obj_remove_flag(w, LV_OBJ_FLAG_HIDDEN);  /* kucultulmusse geri ac */
        lv_obj_move_foreground(w);
    }
    switcher_close();
}

static void switcher_paint(int n) {
    for (int i = 0; i < n && s_sw_panel; i++) {
        lv_obj_t *card = lv_obj_get_child(s_sw_panel, i);
        if (!card) continue;
        int on = (i == s_sw_idx);
        lv_obj_set_style_bg_color(card, lv_color_hex(on ? 0x3A4152 : ADL_SURFACE), 0);
        lv_obj_set_style_border_width(card, on ? 2 : 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(on ? ADL_ACCENT
                                                            : ADL_BORDER), 0);
    }
}

static void switcher_card_cb(lv_event_t *e) {
    s_sw_idx = (int)(intptr_t)lv_event_get_user_data(e);
    switcher_activate();
}

static void switcher_tick(void) {
    if (!s_sw_panel) return;
    if (switcher_now() - s_sw_last < 1600) return;
    switcher_activate();
}

static void switcher_show(void) {
    winrec_t *recs[MAX_WINS];
    int n = 0;
    for (int i = 0; i < MAX_WINS; i++)
        if (g_recs[i] && g_recs[i]->win) recs[n++] = g_recs[i];
    if (n < 1) return;

    if (!s_sw_panel) {
        const int cw = 210, ch = 150, gap = 14, pad = 10;
        int sw = (g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
        int pw = n * (cw + gap) - gap + 2 * pad;
        if (pw > sw - 40) pw = sw - 40;
        s_sw_panel = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(s_sw_panel);
        if (n * (cw + gap) - gap + 2 * pad <= pw)
            lv_obj_remove_flag(s_sw_panel, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_sw_panel, pw, ch + 2 * pad);
        lv_obj_align(s_sw_panel, LV_ALIGN_TOP_MID, 0, 96);
        lv_obj_set_style_bg_color(s_sw_panel, lv_color_hex(0x0E1015), 0);
        lv_obj_set_style_bg_opa(s_sw_panel, 216, 0);
        lv_obj_set_style_radius(s_sw_panel, 14, 0);
        lv_obj_set_style_pad_all(s_sw_panel, pad, 0);
        for (int i = 0; i < n; i++) {
            lv_obj_t *c = lv_obj_create(s_sw_panel);
            lv_obj_remove_style_all(c);
            lv_obj_set_size(c, cw, ch);
            lv_obj_set_style_radius(c, 8, 0);
            lv_obj_set_style_bg_color(c, lv_color_hex(ADL_SURFACE), 0);
            lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(c, 1, 0);
            lv_obj_set_style_border_color(c, lv_color_hex(ADL_BORDER), 0);
            /* mini baslik cubugu (pencere rengi temsili) */
            lv_obj_t *bar = lv_obj_create(c);
            lv_obj_remove_style_all(bar);
            lv_obj_set_size(bar, cw - 16, 18);
            lv_obj_set_pos(bar, 8, 8);
            lv_obj_set_style_radius(bar, 4, 0);
            lv_obj_set_style_bg_color(bar, lv_color_hex(ADL_ACCENT), 0);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
            /* icerik satirlari temsili */
            for (int k = 0; k < 3; k++) {
                lv_obj_t *ln = lv_obj_create(c);
                lv_obj_remove_style_all(ln);
                lv_obj_set_size(ln, cw - 44 - k * 16, 6);
                lv_obj_set_pos(ln, 14, 44 + k * 15);
                lv_obj_set_style_radius(ln, 3, 0);
                lv_obj_set_style_bg_color(ln, lv_color_hex(ADL_SURFACE_2), 0);
                lv_obj_set_style_bg_opa(ln, LV_OPA_COVER, 0);
            }
            lv_obj_t *tl = label(c, recs[i]->title, ADL_TEXT);
            lv_obj_set_width(tl, cw - 20);
            lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
            lv_obj_align(tl, LV_ALIGN_BOTTOM_MID, 0, -9);
            lv_obj_add_event_cb(c, switcher_card_cb, LV_EVENT_CLICKED,
                                (void *)(intptr_t)i);
        }
        /* ilk acilista one cikandan sonraki pencere secili gelsin */
        int top = 0;
        winrec_t *tr = winrec_top();
        for (int i = 0; i < n; i++)
            if (recs[i] == tr) { top = i; break; }
        s_sw_idx = (top + 1) % n;
    } else {
        s_sw_idx = (s_sw_idx + 1) % n;
    }
    s_sw_last = switcher_now();
    switcher_paint(n);
}

/* Giris: duz binary modul olarak yuklenir — ilk bayt .text.entry olmali
 * (linker.ld: *(.text.entry) en onde). Ozellik yoksa yanlis fonksiyon
 * cagirilir ve masaustu hic baslamaz. */
/* ---- Kare hizi HUD'u (0.6) ----
 * Ctrl+Alt+F ile acilir; sag ustte gercek fps ve kare suresini gosterir.
 * Performans calismasinin etkisini kullanici da gorebilsin. */
static lv_obj_t *s_hud;
static int       s_hud_on;

static void hud_update(uint64_t now) {
    static uint32_t frames;
    static uint64_t t0;
    static uint32_t last_frames;
    if (!s_hud_on) {
        if (s_hud && !lv_obj_has_flag(s_hud, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(s_hud, LV_OBJ_FLAG_HIDDEN);
        frames = 0; t0 = 0;
        return;
    }
    if (!s_hud) {
        s_hud = lv_obj_create(lv_screen_active());
        lv_obj_remove_style_all(s_hud);
        lv_obj_remove_flag(s_hud, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_hud, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_hud, ui_s(190), ui_s(44));
        lv_obj_align(s_hud, LV_ALIGN_TOP_RIGHT, -ui_s(24), ui_s(24));
        lv_obj_set_style_bg_color(s_hud, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(s_hud, 170, 0);
        lv_obj_set_style_radius(s_hud, ui_s(10), 0);
        lv_obj_set_style_pad_all(s_hud, ui_s(8), 0);
        lv_obj_t *l = lv_label_create(s_hud);
        lv_label_set_text(l, "fps --");
        lv_obj_set_style_text_color(l, lv_color_hex(0x53E68A), 0);
        lv_obj_set_style_text_font(l, adl_font(), 0);
        lv_obj_center(l);
    }
    lv_obj_remove_flag(s_hud, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_hud);

    if (!t0) t0 = now;
    frames++;
    if (now - t0 >= 1000) {
        last_frames = (uint32_t)((uint64_t)frames * 1000u / (now - t0));
        frames = 0; t0 = now;
        lv_obj_t *l = lv_obj_get_child(s_hud, 0);
        if (l) {
            char b[40];
            int n = 0;
            const char *p = "fps ";
            while (*p) b[n++] = *p++;
            uint32_t v = last_frames;
            char tmp[8]; int k = 0;
            if (!v) tmp[k++] = '0';
            while (v && k < 8) { tmp[k++] = (char)('0' + v % 10); v /= 10; }
            while (k) b[n++] = tmp[--k];
            b[n++] = ' ';
            b[n++] = ' '; b[n++] = '|'; b[n++] = ' ';
            p = "kare ";
            while (*p) b[n++] = *p++;
            p = "çizim";
            while (*p) b[n++] = *p++;
            b[n] = 0;
            lv_label_set_text(l, b);
        }
    }
}

void fps_hud_toggle(void) { s_hud_on = !s_hud_on; }

/* v1.1 UTF-8 Turkce klavye girisi: odakli LVGL lv_textarea icin Unicode
 * kod noktalarini (cp >= 0x80) dogrudan UTF-8 metin olarak ekler; ozel
 * LV_KEY_* ve ASCII tuslari ise normal KEYPAD yoluyla iletilir. */
static void dsk_cp_to_utf8(uint32_t cp, char out[5]) {
    if (cp == 0) {
        out[0] = '\0';
    } else if (cp < 0x80u) {
        out[0] = (char)cp;
        out[1] = '\0';
    } else if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        out[2] = '\0';
    } else if (cp < 0x10000u) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        out[3] = '\0';
    } else if (cp <= 0x10FFFFu) {
        out[0] = (char)(0xF0u | (cp >> 18));
        out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = (char)(0x80u | (cp & 0x3Fu));
        out[4] = '\0';
    } else {
        out[0] = '\0';
    }
}

/* Ctrl+Shift+M harici Ctrl+Shift+* tuslarinin kaybolmamasi icin yerel
 * geri-itme kuyrugu (key_avail / key_pop / key_pop_cp / key_pop_utf8). */
#define DSK_KEY_PB_MAX 16
static asi_t       s_asi_wrap;
static asi_input_t s_input_wrap;
static asi_input_t s_orig_input;
static uint32_t    s_key_pb[DSK_KEY_PB_MAX];
static int         s_key_pb_head = 0;
static int         s_key_pb_tail = 0;
static int         s_key_pb_cnt  = 0;

static int dsk_pb_push(uint32_t cp) {
    if (cp == 0 || s_key_pb_cnt >= DSK_KEY_PB_MAX) return 0;
    s_key_pb[s_key_pb_head] = cp;
    s_key_pb_head = (s_key_pb_head + 1) % DSK_KEY_PB_MAX;
    s_key_pb_cnt++;
    return 1;
}

static uint32_t dsk_pb_pop(void) {
    if (s_key_pb_cnt <= 0) return 0;
    uint32_t cp = s_key_pb[s_key_pb_tail];
    s_key_pb_tail = (s_key_pb_tail + 1) % DSK_KEY_PB_MAX;
    s_key_pb_cnt--;
    return cp;
}

static int dsk_key_avail(void) {
    if (s_key_pb_cnt > 0) return 1;
    return s_orig_input.key_avail ? s_orig_input.key_avail() : 0;
}

static uint32_t dsk_key_pop_cp(void) {
    if (s_key_pb_cnt > 0) return dsk_pb_pop();
    if (s_orig_input.key_pop_cp) return s_orig_input.key_pop_cp();
    if (s_orig_input.key_pop) {
        int c = s_orig_input.key_pop();
        return (c >= 0) ? (uint32_t)c : 0u;
    }
    return 0;
}

static int dsk_key_pop(void) {
    while (s_key_pb_cnt > 0) {
        uint32_t cp = dsk_pb_pop();
        if (cp > 0 && cp < 0x80u) return (int)cp;
        if (s_key_pb_cnt == 0 && !s_orig_input.key_pop) return -1;
    }
    return s_orig_input.key_pop ? s_orig_input.key_pop() : -1;
}

static int dsk_key_pop_utf8(char out[5]) {
    if (!out) return 0;
    if (s_key_pb_cnt > 0) {
        uint32_t cp = dsk_pb_pop();
        dsk_cp_to_utf8(cp, out);
        int len = 0;
        while (out[len]) len++;
        return len;
    }
    if (s_orig_input.key_pop_utf8) return s_orig_input.key_pop_utf8(out);
    uint32_t cp = dsk_key_pop_cp();
    dsk_cp_to_utf8(cp, out);
    int len = 0;
    while (out[len]) len++;
    return len;
}

static void dsk_keypad_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    static int s_held = 0;
    static int s_burst = 0;
    if (s_held) {
        s_held = 0;
        data->state = LV_INDEV_STATE_RELEASED;
        if (s_burst < 8 && g_asi && g_asi->input &&
            g_asi->input->key_avail && g_asi->input->key_avail()) {
            data->continue_reading = true;
        } else {
            s_burst = 0;
        }
        return;
    }
    if (!g_asi || !g_asi->input) {
        s_burst = 0;
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    uint32_t cp = 0;
    if (g_asi->input->key_pop_cp) {
        cp = g_asi->input->key_pop_cp();
    } else if (g_asi->input->key_pop) {
        int c = g_asi->input->key_pop();
        if (c >= 0) cp = (uint32_t)c;
    }

    if (cp == 0) {
        s_burst = 0;
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    if (posix_win_is_grabbed() && (cp == 'z' || cp == 'Z')) {
        int ctrl_d = (g_asi->input->ctrl_down && g_asi->input->ctrl_down()) ? 1 : 0;
        int alt_d  = (g_asi->input->alt_down && g_asi->input->alt_down()) ? 1 : 0;
        if (!ctrl_d && !alt_d) {
            posix_win_ungrab();
            s_burst = 0;
            data->state = LV_INDEV_STATE_RELEASED;
            return;
        }
    }

    if (cp >= 0x80u) {
        lv_group_t *g = lv_indev_get_group(indev);
        lv_obj_t *focused = g ? lv_group_get_focused(g) : NULL;
        if (focused && lv_obj_check_type(focused, &lv_textarea_class)) {
            char utf8_buf[5];
            dsk_cp_to_utf8(cp, utf8_buf);
            if (utf8_buf[0]) lv_textarea_add_text(focused, utf8_buf);
        }
        data->state = LV_INDEV_STATE_RELEASED;
        if (s_burst < 8 && g_asi->input->key_avail && g_asi->input->key_avail()) {
            s_burst++;
            data->continue_reading = true;
        } else {
            s_burst = 0;
        }
        return;
    }

    s_held = 1;
    s_burst++;
    if (cp == '\n' || cp == '\r')      data->key = LV_KEY_ENTER;
    else if (cp == '\b')               data->key = LV_KEY_BACKSPACE;
    else if (cp == '\t')               data->key = LV_KEY_NEXT;
    else if (cp == 0x1Bu)              data->key = LV_KEY_ESC;
    else                               data->key = cp;
    data->state = LV_INDEV_STATE_PRESSED;
}

void desktop_main(void *arg) __attribute__((section(".text.entry")));

/* 0.7: ayar okuyuculari (update.c bunlari cagirir).      */
static int upd_auto_setting(void)  { return kv_get_int("update_auto", 1); }
static int upd_delay_setting(void) {
    int v = kv_get_int("update_delay_days", 0);
    if (v < 0) v = 0;
    if (v > 30) v = 30;
    return v;
}

/* ------------------------------------------------------------------ */
/* 0.7: olayin hedefi bir kutulu uygulamanin govedesiyse olay           */
/* uygulama kodu sayilir; dosya/komut kapilari o an acilir.            */
/* linker `--wrap=lv_obj_send_event` ile LVGL'in tek gonderim            */
/* noktasi uzerine gelistirildi.                                        */
/* ------------------------------------------------------------------ */
extern lv_result_t __real_lv_obj_send_event(lv_obj_t *obj,
                                            lv_event_code_t event_code,
                                            void *param);

lv_result_t __wrap_lv_obj_send_event(lv_obj_t *obj,
                                     lv_event_code_t event_code,
                                     void *param) {
    static int in_hook = 0;
    int mine = perm_begin_obj(obj);
    lv_result_t r = __real_lv_obj_send_event(obj, event_code, param);
    if (mine) perm_end_obj();
    if (!in_hook && mobile_shell_is_active()) {
        if (r == LV_RESULT_OK || event_code == LV_EVENT_DELETE) {
            in_hook = 1;
            mobile_shell_on_obj_event(obj, event_code);
            in_hook = 0;
        }
    }
    return r;
}

static lv_indev_read_cb_t s_orig_ptr_read = 0;

static void dsk_ptr_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    if (s_orig_ptr_read) s_orig_ptr_read(indev, data);
    if (win_resize_is_active()) {
        data->state = LV_INDEV_STATE_RELEASED;
        data->continue_reading = false;
    }
    if (posix_win_is_grabbed()) {
        int sw = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 1280;
        int sh = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 720;
        data->point.x = sw / 2;
        data->point.y = sh / 2;
        data->state = LV_INDEV_STATE_RELEASED;
        data->continue_reading = false;
    }
}

void desktop_main(void *arg) {
    if (s_desktop_started) {
        if (g_recover.active) {
            recover_set_reason("Uygulama geçersiz bir adres çağırdı");
            arctian_longjmp(&g_recover, 3);
        }
        return;
    }
    s_desktop_started = 1;
    g_asi = (asi_t *)arg;
    if (g_asi && g_asi->input) {
        s_asi_wrap = *g_asi;
        s_orig_input = *g_asi->input;
        s_input_wrap = s_orig_input;
        s_input_wrap.key_avail = dsk_key_avail;
        s_input_wrap.key_pop = dsk_key_pop;
        s_input_wrap.key_pop_cp = dsk_key_pop_cp;
        s_input_wrap.key_pop_utf8 = dsk_key_pop_utf8;
        s_asi_wrap.input = &s_input_wrap;
        g_asi = &s_asi_wrap;
    }

    lv_port_init(g_asi);
    {
        lv_indev_t *ptr = lv_port_get_indev();
        if (ptr) {
            s_orig_ptr_read = lv_indev_get_read_cb(ptr);
            lv_indev_set_read_cb(ptr, dsk_ptr_read_cb);
        }
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_read_cb(kp, dsk_keypad_read_cb);
    }
    disk_unlock_run(g_asi);   /* disk kilitliyse ac; ayarlar disktan okunur */
    dpi_init();               /* kv yuklenmeden once varsayilan 100 */
    settings_load();          /* fontscale/contrast/focusring tercihleri */
    /* 0.7 (H3): RTC/NTP UTC tutar; gosterilen saat yerel olmali.
     * Ayar yoksa Europe/Istanbul (UTC+3) varsayilir. */
    if (g_asi->time && g_asi->time->set_tz_offset)
        g_asi->time->set_tz_offset(kv_get_int("tz_minutes", 180));
    perm_init();              /* 0.7: karar deposu + dosya kapisi */
    sec_cfg_load();           /* Arctian Shield: siki izin + AV yapilandirmasi */
    if (g_asi->wlf) {
        g_asi->wlf->api_for_body = (void *(*)(void *))wlf_api_get;
        g_asi->wlf->app_exited = wlf_host_close_body;
    }
    posix_win_init();
    slot_init(g_asi);         /* 0.7: A/B yuva durumu */
    adl_font_init();          /* yaz olcegi ayarlanmis olur (kv -> adl_*) */
    adl_wolf_theme_init();

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(ADL_BG), 0);
    lv_obj_set_style_text_font(scr, adl_font(), 0);

    /* Klavye ile tam gezinme: masaustu grubu — simgeler ve gorev
     * cubugu dugmeleri buraya eklenir; Tab/Enter ile gezinilir. */
    g_desktop_group = lv_group_create();

    build_cursor();
    if (g_asi->input->kbd_layout) {
        const char *kbd = kv_get("kbd", "trq");
        g_asi->input->kbd_layout(kbd[0] == 'e' ? 2 : (kbd[2] == 'f' ? 1 : 0));
    }
    boot_apply_saved_resolution();
    ui_scale_refresh();
    build_wallpaper();
#ifdef ARCTIAN_AUTOUSER
    /* Gelistirme (ekran goruntusu): hesap yoksa varsayilan kullanici ac. */
    if (!arctian_auth_has_user()) {
        arctian_auth_create_user("arctian", 0);
        arctian_auth_set_current("arctian");
    }
#endif
#ifdef ARCTIAN_DEBUG_BOOT
    if (!arctian_auth_has_user()) {
        arctian_auth_create_user("debug", 0);
        arctian_auth_set_current("debug");
    }
#else
    lock_screen_run(g_asi);
#endif
    dyn_scan_afs();
    dsk_loading_pump();
    update_init(g_asi);
    update_set_installer(store_install);
    update_set_notify(rebuild_shell_ui);
    update_set_settings(upd_auto_setting, upd_delay_setting);
    /* 0.7: acilis adimi. Kapanista bitmemis kurulum burada biter.
     * 0.8.2: yuva geri donusu artik bootloader'da (media_boot_attempt);
     * buraya ulasan cekirdek masaustune kadar cikmis demektir. */
    {
        slot_mark_boot_ok();
        update_boot_step();
    }
    dsk_loading_pump();
    {
#ifdef ARCTIAN_MOBILE_BUILD
        int use_mobile_shell = 1;
#else
        int mob_w = (g_asi && g_asi->gfx && g_asi->gfx->width) ? g_asi->gfx->width() : 0;
        int mob_h = (g_asi && g_asi->gfx && g_asi->gfx->height) ? g_asi->gfx->height() : 0;
        int use_mobile_shell = mobile_shell_is_portrait(mob_w, mob_h);
#endif
        if (use_mobile_shell) {
            mobile_shell_init_overlay(scr);
            dsk_loading_pump();
        } else {
            build_desktop_icons();
            dsk_loading_pump();
            build_start_menu(scr);
            dsk_loading_pump();
            build_taskbar(scr);
        }
    }
    assistant_init();   /* asistan paneli — gorev cubugu dugmesiyle acilir */
    oom_ui_init();      /* RAM Doldu! kurtarma ekrani hazirligi */

    qc_init();   /* hizli ayarlar + OSD + bildirim merkezi + perdeler */
    dsk_loading_pump();
    {
        /* Varsayilan keypad grubu: masaustu gezinme. Uygulamalar
         * kendi gruplarini kurar/kaldirir; ana dongu bosalirsa geri koyar. */
        lv_indev_t *kp = lv_port_get_keypad();
        if (kp) lv_indev_set_group(kp, g_desktop_group);
    }


#ifdef ARCTIAN_DS_TEST
    duckstore_selftest();
#endif
#ifdef ARCTIAN_UPDATE_SELFTEST
    update_selftest();
#endif
#ifdef ARCTIAN_06_TEST
    t06_selftest();
#endif
#ifdef ARCTIAN_07_TEST
    t07_selftest();
#endif

    /* Kapatilabilir karsilama penceresi */
#ifdef ARCTIAN_DEBUG_BOOT
    /* debug build: karsilama + tur atlanir */
    if (g_asi && g_asi->fs && g_asi->fs->stat && g_asi->fs->read_path &&
        g_asi->fs->create_in && g_asi->fs->write && g_asi->mem && g_asi->mem->alloc) {
        asi_stat_t mst;
        if (g_asi->fs->stat("D:/DOOMAUTO.TXT", &mst) == 0) {
            static const char *const kCpSrc[2] = { "D:/DOOM.ELF", "D:/DOOM1.WAD" };
            static const char *const kCpDst[2] = { "doom.elf", "doom1.wad" };
            for (int ci = 0; ci < 2; ci++) {
                asi_stat_t fst;
                if (g_asi->fs->stat(kCpSrc[ci], &fst) == 0 && !fst.is_dir && fst.size > 0) {
                    uint8_t *buf = (uint8_t *)g_asi->mem->alloc(fst.size);
                    if (buf) {
                        uint32_t got = g_asi->fs->read_path(kCpSrc[ci], buf, fst.size);
                        if (got == fst.size) {
                            void *fh = g_asi->fs->create_in("C:/", kCpDst[ci], 0);
                            if (fh) g_asi->fs->write(fh, buf, got);
                        }
                        g_asi->mem->free(buf);
                    }
                }
            }
            char werr[96];
            if (wlf_install_file("D:/DOOM.WLF", werr, sizeof(werr)) == 0) {
                rebuild_menu_ui();
                arctian_shell_launch("doom");
            }
        }
    }
#else
    build_welcome_window();
    if (kv_get_int("setup_done", 0) && !kv_get_int("tour_done", 0)) tour_show();
#endif
    dsk_loading_hide();

    for (;;) {
        /* Ctrl+Shift+M: "RAM Doldu!" kurtarma ekranini manuel tetikle;
         * diger Ctrl+Shift+* tuslarini geri-itme kuyruguna al ki kaybolmasin. */
        if (s_orig_input.ctrl_down && s_orig_input.shift_down &&
            s_orig_input.ctrl_down() && s_orig_input.shift_down() &&
            s_orig_input.key_avail && (s_orig_input.key_pop_cp || s_orig_input.key_pop)) {
            while (s_orig_input.key_avail() && s_key_pb_cnt < DSK_KEY_PB_MAX) {
                uint32_t cp = 0;
                if (s_orig_input.key_pop_cp) {
                    cp = s_orig_input.key_pop_cp();
                } else if (s_orig_input.key_pop) {
                    int c = s_orig_input.key_pop();
                    if (c >= 0) cp = (uint32_t)c;
                }
                if (cp == 0) break;
                if (cp == 'M' || cp == 'm') {
                    oom_ui_enter(1);
                } else {
                    dsk_pb_push(cp);
                }
            }
        }
        if (!oom_ui_is_open()) {
            if (g_asi->wlf && g_asi->wlf->broker_drain)
                g_asi->wlf->broker_drain();
            if (g_asi->posix && g_asi->posix->gfx_drain)
                g_asi->posix->gfx_drain();
            if (g_asi->system && g_asi->system->sec_consent_drain)
                g_asi->system->sec_consent_drain();
            posix_win_poll_input();
        } else {
            posix_win_ungrab();
        }
        oom_ui_tick();
        if (g_lock_request) {
            posix_win_ungrab();
            g_lock_request = 0;
            lock_hide_desktop(1);
            lock_screen_run(g_asi);
            lock_hide_desktop(0);
            rebuild_menu_ui();
            dsk_loading_hide();
        }
        /* Bosta otomatik kilit: ayar aciksa 5 dk girdisiz kalinca kilit (500ms aralik). */
        {
            static uint64_t s_idle_ms;
            static uint64_t s_idle_chk_ms;
            static int s_ipx = -1, s_ipy = -1, s_ibt = -1;
            uint64_t now = (g_asi->time && g_asi->time->ticks_ms)
                           ? g_asi->time->ticks_ms() : 0;
            if (!s_idle_ms) s_idle_ms = now;
            if (!now || now - s_idle_chk_ms >= 500u) {
                s_idle_chk_ms = now;
                int mx = g_asi->input->mouse_x();
                int my = g_asi->input->mouse_y();
                int mb = g_asi->input->mouse_buttons();
                if (mx != s_ipx || my != s_ipy || mb != s_ibt) {
                    s_ipx = mx; s_ipy = my; s_ibt = mb;
                    s_idle_ms = now;
                }
                int idle_min = kv_get_int("idle_lock_min", 0);
                if (idle_min <= 0) idle_min = kv_get_int("idle_lock", 0) ? 5 : 0;
                if (idle_min > 0 && now - s_idle_ms > (uint64_t)idle_min * 60000u) {
                    s_idle_ms = now;
                    g_lock_request = 1;
                }
            }
        }
        /* Uygulamalar keypad grubunu sifirlarken masaustu gezinmesini
         * ayakta tut. */
        if (g_desktop_group && !oom_ui_is_open()) {
            lv_indev_t *kp = lv_port_get_keypad();
            if (kp && !lv_indev_get_group(kp)) lv_indev_set_group(kp, g_desktop_group);
        }
        /* Odak yonetimi: one gelen pencere degistiginde klavye grubunu o
         * pencerenin grubuna gecir. Baslat menusu aciksa dokunma (arama
         * kutusu odakli kalir). */
        if (!oom_ui_is_open()) {
            winrec_t *topw = winrec_top();
            static winrec_t *s_last_top;
            /* kayitlar geri donusumlu; kapanip yeni pencereye devredilmis
             * bir adres eski top sanilmasin */
            if (s_last_top && !winrec_alive(s_last_top)) s_last_top = 0;
            int sm_open = g_start_menu && !lv_obj_has_flag(g_start_menu, LV_OBJ_FLAG_HIDDEN);
            if (!sm_open && topw != s_last_top) {
                s_last_top = topw;
                lv_indev_t *kp = lv_port_get_keypad();
                if (kp) {
                    lv_group_t *want = (topw && topw->fgroup &&
                                        lv_group_get_obj_count(topw->fgroup) > 0)
                                       ? topw->fgroup : g_desktop_group;
                    if (want && lv_indev_get_group(kp) != want)
                        lv_indev_set_group(kp, want);
                }
            }
        }



        hud_update((g_asi->time && g_asi->time->ticks_ms) ? g_asi->time->ticks_ms() : 0);
        lv_port_tick_advance(16);
        if (g_asi->input && g_asi->input->hotkey_pop) {
            int hk = g_asi->input->hotkey_pop();
            if (hk >= 3 && hk <= 8) {
                /* Kisayol onceligi: kisayol isleyicisi kayitli olan on plan
                 * penceresine ilet (FM: dosya kopyala/yapistir/geri-al).
                 * Pencere yoksa odakli textarea'ya uygula (editor/panel). */
                winrec_t *r = winrec_top();
                if (r && r->hotkey) r->hotkey(hk);
                else clip_action(hk);
            } else if (hk == 1) {
                posix_win_ungrab();
                switcher_show();   /* Alt+Tab: pano acik degilse ac, degilse ilerlet */
            } else if (hk == 2) {
                static uint64_t hot_last;
                uint64_t hn = (g_asi->time && g_asi->time->ticks_ms)
                              ? g_asi->time->ticks_ms() : 0;
                if (hn - hot_last > 1200) {
                    hot_last = hn;
                    open_app("Terminal");
                }
            } else if (hk == 9) {
                help_toggle();  /* Ctrl+Alt+H: "Ne yapabilirim?" */
            } else if (hk == 10) {
                workspace_switch(-1);   /* Ctrl+Alt+, : onceki calisma alani */
            } else if (hk == 11) {
                workspace_switch(1);    /* Ctrl+Alt+. : sonraki calisma alani */
            } else if (hk == 15) {
                workspace_move_top(-1); /* Ctrl+Alt+Shift+, : pencereyi sola tasi */
            } else if (hk == 16) {
                workspace_move_top(1);  /* Ctrl+Alt+Shift+. : pencereyi saga tasi */
            } else if (hk == 12) {
                assistant_toggle();     /* Ctrl+Alt+A: asistan */
            } else if (hk == 13) {
                fps_hud_toggle();       /* Ctrl+Alt+F : kare hizi HUD'u */
            } else if (hk >= 20 && hk <= 23) {
                win_snap_hotkey(hk);    /* Ctrl+Alt+ok: snap yerlesimleri */
            } else if (hk == 30) {
                posix_win_ungrab();
                tb_peek_toggle();       /* Win tusu: dock peek ac/kapat */
            }
        }
        uint64_t loop_now = (g_asi->time && g_asi->time->ticks_ms)
                            ? g_asi->time->ticks_ms() : 0;
        switcher_tick();
        win_resize_poll();
        {
            static uint64_t s_house_ms = 0;
            if (!loop_now || loop_now - s_house_ms >= 30u) {
                s_house_ms = loop_now;
                if (!win_resize_is_active() && !mobile_shell_is_active()) poll_icons();
                clock_tick();
                power_tick();
                tb_poll();
                if (mobile_shell_is_active()) mobile_shell_tick();
                dsk_loading_tick();
                /* 1.2: Disk writeback yalnizca kullanici fare/pencere suruklemiyorken
                 * bosta calisir; onplan animasyon ve fareyi bloklamaz (en fazla 1/sn). */
                {
                    static int s_wb_last_mx = -1, s_wb_last_my = -1;
                    static uint64_t s_wb_idle_ms = 0;
                    static uint64_t s_wb_last_ms = 0;
                    int cmx = (g_asi->input && g_asi->input->mouse_x) ? g_asi->input->mouse_x() : 0;
                    int cmy = (g_asi->input && g_asi->input->mouse_y) ? g_asi->input->mouse_y() : 0;
                    if (cmx != s_wb_last_mx || cmy != s_wb_last_my ||
                        win_resize_is_active() || win_drag_is_active()) {
                        s_wb_last_mx = cmx;
                        s_wb_last_my = cmy;
                        s_wb_idle_ms = loop_now;
                    } else if (loop_now - s_wb_idle_ms >= 600u &&
                               (!s_wb_last_ms || loop_now - s_wb_last_ms >= 1000u)) {
                        s_wb_last_ms = loop_now;
                        if (g_asi->system && g_asi->system->writeback) g_asi->system->writeback();
                    }
                }
                if (g_asi->proc && g_asi->proc->reap) g_asi->proc->reap(0);
                static int spool_tick;
                if (++spool_tick >= 40) {
                    spool_tick = 0;
                    if (g_asi->spool && g_asi->spool->process) g_asi->spool->process();
                }
            }
        }
        /* 0.7: masaustu kendi yetkisiyle calisir. Odaktaki uygulamanin
         * yetki maskesi tum donguye artik yayilmaz; kutulu uygulamaya erisim
         * yalnizca kapidan (perm.c) gecer. */
        if (g_asi->sandbox) g_asi->sandbox->leave();
        {
            static uint64_t s_io_ms = 0;
            if (!loop_now || loop_now - s_io_ms >= 4u) {
                s_io_ms = loop_now;
                if (g_asi->net && g_asi->net->service) g_asi->net->service();
                if (g_asi->audio && g_asi->audio->service) g_asi->audio->service();
            }
        }
        if (!oom_ui_is_open()) posix_win_flush_dirty();
        lv_timer_handler();
        if (g_asi->sandbox) g_asi->sandbox->leave();
        if (s_res_pending >= 0) {
            int ri = s_res_pending;
            s_res_pending = -1;
            oom_ui_reset_after_rebuild();
            shell_apply_resolution(ri);
            g_shell_dirty = 0;
        }
        if (g_shell_dirty) {
            adl_wolf_theme_init();
            if (g_shell_dirty & 2) {
                g_shell_dirty &= ~2;
                rebuild_menu_ui();
            } else if (g_shell_dirty & 1) {
                g_shell_dirty &= ~1;
                rebuild_desktop_ui();
            }
        }
        /* Kirli bolge sunumu: yalnizca biriken kirli dikdortgen / sinir kutusu
         * VRAM/VirtIO'ya aktarilir (VSync mesgul-bekleme takilmasi yok). */
        int presented = 0;
        {
            lv_port_rect_t rects[LV_PORT_MAX_DIRTY];
            int n = lv_port_take_dirty_list(rects, LV_PORT_MAX_DIRTY);
            if (n > 0) {
                presented = 1;
                if (!g_asi->gfx->present_rect) {
                    if (g_asi->gfx->flip)
                        g_asi->gfx->flip();
                    else
                        g_asi->gfx->present();
                } else {
                    int sw = (g_asi->gfx->width) ? g_asi->gfx->width() : 3840;
                    int sh = (g_asi->gfx->height) ? g_asi->gfx->height() : 2160;
                    int m = 0;
                    for (int i = 0; i < n; i++) {
                        int x0 = rects[i].x, y0 = rects[i].y;
                        int x1 = x0 + rects[i].w, y1 = y0 + rects[i].h;
                        if (x0 < 0) x0 = 0;
                        if (y0 < 0) y0 = 0;
                        if (x1 > sw) x1 = sw;
                        if (y1 > sh) y1 = sh;
                        if (x1 > x0 && y1 > y0) {
                            rects[m].x = x0;
                            rects[m].y = y0;
                            rects[m].w = x1 - x0;
                            rects[m].h = y1 - y0;
                            m++;
                        }
                    }
                    n = m;
                    /* Ortuşen veya birbirine yakin dikdortgenleri birlestir ki
                     * ayni karede cift flush / WebKit tarama titremesi olmasin. */
                    for (int merged = 1; merged && n > 1; ) {
                        merged = 0;
                        for (int i = 0; i < n && !merged; i++) {
                            int ax0 = rects[i].x, ay0 = rects[i].y;
                            int ax1 = ax0 + rects[i].w, ay1 = ay0 + rects[i].h;
                            uint64_t aa = (uint64_t)rects[i].w * (uint64_t)rects[i].h;
                            for (int j = i + 1; j < n; j++) {
                                int bx0 = rects[j].x, by0 = rects[j].y;
                                int bx1 = bx0 + rects[j].w, by1 = by0 + rects[j].h;
                                uint64_t ba = (uint64_t)rects[j].w * (uint64_t)rects[j].h;
                                int ux0 = (ax0 < bx0) ? ax0 : bx0;
                                int uy0 = (ay0 < by0) ? ay0 : by0;
                                int ux1 = (ax1 > bx1) ? ax1 : bx1;
                                int uy1 = (ay1 > by1) ? ay1 : by1;
                                uint64_t ua = (uint64_t)(ux1 - ux0) * (uint64_t)(uy1 - uy0);
                                uint64_t min_a = (aa < ba) ? aa : ba;
                                int touches = (ax0 <= bx1 && bx0 <= ax1 && ay0 <= by1 && by0 <= ay1);
                                if (touches || ua <= aa + ba + (min_a >> 1)) {
                                    rects[i].x = ux0;
                                    rects[i].y = uy0;
                                    rects[i].w = ux1 - ux0;
                                    rects[i].h = uy1 - uy0;
                                    rects[j] = rects[n - 1];
                                    n--;
                                    merged = 1;
                                    break;
                                }
                            }
                        }
                    }
                    if (n > 0) {
                        uint64_t dirty_area = 0;
                        int min_x = rects[0].x, min_y = rects[0].y;
                        int max_x = rects[0].x + rects[0].w, max_y = rects[0].y + rects[0].h;
                        for (int i = 0; i < n; i++) {
                            dirty_area += (uint64_t)rects[i].w * (uint64_t)rects[i].h;
                            if (rects[i].x < min_x) min_x = rects[i].x;
                            if (rects[i].y < min_y) min_y = rects[i].y;
                            if (rects[i].x + rects[i].w > max_x) max_x = rects[i].x + rects[i].w;
                            if (rects[i].y + rects[i].h > max_y) max_y = rects[i].y + rects[i].h;
                        }
                        uint64_t bbox_area = (max_x > min_x && max_y > min_y)
                                             ? (uint64_t)(max_x - min_x) * (uint64_t)(max_y - min_y)
                                             : 0ull;
                        uint64_t coalesce_limit = posix_win_has_visible()
                                                  ? (dirty_area * 2ull)
                                                  : (dirty_area + (dirty_area >> 1));
                        if (n == 1) {
                            g_asi->gfx->present_rect(rects[0].x, rects[0].y,
                                                     rects[0].w, rects[0].h);
                        } else if ((n > 4 || (bbox_area > 0 && bbox_area <= coalesce_limit)) &&
                                   max_x > min_x && max_y > min_y) {
                            g_asi->gfx->present_rect(min_x, min_y, max_x - min_x, max_y - min_y);
                        } else {
                            for (int i = 0; i < n; i++) {
                                g_asi->gfx->present_rect(rects[i].x, rects[i].y,
                                                         rects[i].w, rects[i].h);
                            }
                        }
                    }
                }
            }
        }
        /* Uyarlanabilir uyku: aktifken (surukleme/animasyon/girdi/Ring-3) 1 ms
         * temposu; tamamen bostayken 8 ms uyku (girdi gelince aninda uyanir). */
        {
            static uint64_t s_last_act_ms = 0;
            static int s_act_mx = -1, s_act_my = -1, s_act_mb = -1;
            uint64_t now_ms = (g_asi->time && g_asi->time->ticks_ms)
                              ? g_asi->time->ticks_ms() : 0;
            int busy = presented || win_drag_is_active() || win_resize_is_active() ||
                       (lv_anim_count_running() > 0) || posix_win_has_pending_dirty() ||
                       posix_win_has_visible() || g_shell_dirty || g_lock_request ||
                       (s_res_pending >= 0);
            if (!busy && g_asi->input) {
                if (g_asi->input->key_avail && g_asi->input->key_avail()) busy = 1;
                if (!busy && g_asi->input->mouse_x && g_asi->input->mouse_y &&
                    g_asi->input->mouse_buttons) {
                    int mx = g_asi->input->mouse_x();
                    int my = g_asi->input->mouse_y();
                    int mb = g_asi->input->mouse_buttons();
                    if (mx != s_act_mx || my != s_act_my || mb != s_act_mb) {
                        s_act_mx = mx; s_act_my = my; s_act_mb = mb;
                        busy = 1;
                    }
                }
            }
            if (busy || !now_ms || !s_last_act_ms) {
                s_last_act_ms = now_ms;
#ifdef __x86_64__
                asm volatile("hlt");
#elif defined(__aarch64__) || defined(__arm__)
                __asm__ volatile("yield");
#endif
            } else if ((now_ms - s_last_act_ms) < 200u) {
#ifdef __x86_64__
                asm volatile("hlt");
#elif defined(__aarch64__) || defined(__arm__)
                __asm__ volatile("yield");
#endif
            } else {
                uint64_t until = now_ms + 8u;
                while (g_asi->time->ticks_ms() < until) {
#ifdef __x86_64__
                    asm volatile("hlt");
#elif defined(__aarch64__) || defined(__arm__)
                    if (g_asi->time && g_asi->time->sleep_ms) g_asi->time->sleep_ms(1);
                    else __asm__ volatile("yield");
#endif
                    if (g_shell_dirty || g_lock_request || s_res_pending >= 0) {
                        s_last_act_ms = g_asi->time->ticks_ms();
                        break;
                    }
                    if (g_asi->input) {
                        if (g_asi->input->key_avail && g_asi->input->key_avail()) {
                            s_last_act_ms = g_asi->time->ticks_ms();
                            break;
                        }
                        if (g_asi->input->mouse_x && g_asi->input->mouse_y &&
                            g_asi->input->mouse_buttons) {
                            int mx = g_asi->input->mouse_x();
                            int my = g_asi->input->mouse_y();
                            int mb = g_asi->input->mouse_buttons();
                            if (mx != s_act_mx || my != s_act_my || mb != s_act_mb) {
                                s_act_mx = mx; s_act_my = my; s_act_mb = mb;
                                s_last_act_ms = g_asi->time->ticks_ms();
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
}


