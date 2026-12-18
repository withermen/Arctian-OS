#include "../../dsk.h"
#include "../../mobile_shell.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if defined(__ANDROID__) || defined(__linux__)
#include <fcntl.h>
#include <unistd.h>
#endif

#define BB_N        8
#define BB_TRAY_N   3
#define BB_MAX_CELL 9

typedef struct {
    int n;
    int r[BB_MAX_CELL];
    int c[BB_MAX_CELL];
    int h, w;
} bb_shape_t;

static const bb_shape_t k_shapes[] = {
    /* 1x1 */ { 1, {0}, {0}, 1, 1 },
    /* 1x2 */ { 2, {0,0}, {0,1}, 1, 2 },
    /* 2x1 */ { 2, {0,1}, {0,0}, 2, 1 },
    /* 1x3 */ { 3, {0,0,0}, {0,1,2}, 1, 3 },
    /* 3x1 */ { 3, {0,1,2}, {0,0,0}, 3, 1 },
    /* 1x4 */ { 4, {0,0,0,0}, {0,1,2,3}, 1, 4 },
    /* 4x1 */ { 4, {0,1,2,3}, {0,0,0,0}, 4, 1 },
    /* 1x5 */ { 5, {0,0,0,0,0}, {0,1,2,3,4}, 1, 5 },
    /* 5x1 */ { 5, {0,1,2,3,4}, {0,0,0,0,0}, 5, 1 },
    /* 2x2 */ { 4, {0,0,1,1}, {0,1,0,1}, 2, 2 },
    /* 3x3 */ { 9, {0,0,0,1,1,1,2,2,2}, {0,1,2,0,1,2,0,1,2}, 3, 3 },
    /* 2x3 */ { 6, {0,0,0,1,1,1}, {0,1,2,0,1,2}, 2, 3 },
    /* 3x2 */ { 6, {0,0,1,1,2,2}, {0,1,0,1,0,1}, 3, 2 },
    /* L3a */ { 3, {0,1,1}, {0,0,1}, 2, 2 },
    /* L3b */ { 3, {0,0,1}, {0,1,1}, 2, 2 },
    /* L3c */ { 3, {0,1,1}, {1,0,1}, 2, 2 },
    /* L3d */ { 3, {0,0,1}, {0,1,0}, 2, 2 },
    /* L4a */ { 4, {0,1,2,2}, {0,0,0,1}, 3, 2 },
    /* L4b */ { 4, {0,0,0,1}, {0,1,2,0}, 2, 3 },
    /* T4a */ { 4, {0,0,0,1}, {0,1,2,1}, 2, 3 },
    /* T4b */ { 4, {0,1,1,1}, {1,0,1,2}, 2, 3 },
    /* Z4a */ { 4, {0,0,1,1}, {0,1,1,2}, 2, 3 },
    /* S4a */ { 4, {0,0,1,1}, {1,2,0,1}, 2, 3 },
};
#define BB_SHAPE_COUNT ((int)(sizeof(k_shapes) / sizeof(k_shapes[0])))

static const uint32_t k_colors[] = {
    0x38BDF8u, /* Cyan */
    0xFB7185u, /* Coral Pink */
    0xFBBF24u, /* Amber Gold */
    0x34D399u, /* Emerald */
    0xA78BFAu, /* Violet */
    0xFB923Cu, /* Orange */
    0x60A5FAu, /* Sky Blue */
};
#define BB_COLOR_COUNT ((int)(sizeof(k_colors) / sizeof(k_colors[0])))

typedef struct {
    lv_obj_t *win;
    lv_obj_t *root;
    lv_obj_t *lbl_score;
    lv_obj_t *lbl_best;
    lv_obj_t *lbl_combo;
    lv_obj_t *board_box;
    lv_obj_t *cells[BB_N][BB_N];
    lv_obj_t *tray_cards[BB_TRAY_N];
    lv_obj_t *tray_mini[BB_TRAY_N][25];
    lv_obj_t *gameover_ov;
    lv_obj_t *lbl_go_score;
    lv_timer_t *flash_tmr;

    uint8_t   grid[BB_N][BB_N]; /* 0 = empty, 1..BB_COLOR_COUNT = color index */
    uint8_t   flash[BB_N][BB_N];
    int       tray_shape[BB_TRAY_N];
    uint8_t   tray_col[BB_TRAY_N];
    int       tray_used[BB_TRAY_N];
    int       sel;
    int       score;
    int       best;
    int       combo;
    int       prev_r, prev_c;
    int       prev_ok;
    int       cell_px;
    int       gap_px;
    int       pad_px;
    uint32_t  rng;
} bb_ctx_t;

static bb_ctx_t *g_bb = 0;

static uint32_t bb_rand(bb_ctx_t *b) {
    uint32_t x = b->rng;
    if (!x) x = 0x5A17C391u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    b->rng = x;
    return x;
}

static int bb_load_best(void) {
#if defined(__ANDROID__) || defined(__linux__)
    int fd = open("/userdata/blockblast_best.txt", O_RDONLY);
    if (fd >= 0) {
        char buf[32];
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            buf[n] = 0;
            int v = 0;
            for (int i = 0; buf[i] >= '0' && buf[i] <= '9'; i++) v = v * 10 + (buf[i] - '0');
            return v;
        }
    }
#endif
    return 0;
}

static void bb_save_best(int v) {
#if defined(__ANDROID__) || defined(__linux__)
    int fd = open("/userdata/blockblast_best.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "%d\n", v);
        if (n > 0) (void)write(fd, buf, (size_t)n);
        close(fd);
    }
#else
    (void)v;
#endif
}

static int bb_can_place(const bb_ctx_t *b, int shape_idx, int r0, int c0) {
    if (shape_idx < 0 || shape_idx >= BB_SHAPE_COUNT) return 0;
    const bb_shape_t *s = &k_shapes[shape_idx];
    for (int i = 0; i < s->n; i++) {
        int r = r0 + s->r[i];
        int c = c0 + s->c[i];
        if (r < 0 || r >= BB_N || c < 0 || c >= BB_N) return 0;
        if (b->grid[r][c] != 0) return 0;
    }
    return 1;
}

static int bb_any_move_for(const bb_ctx_t *b, int shape_idx) {
    for (int r = 0; r < BB_N; r++) {
        for (int c = 0; c < BB_N; c++) {
            if (bb_can_place(b, shape_idx, r, c)) return 1;
        }
    }
    return 0;
}

static int bb_any_move_left(const bb_ctx_t *b) {
    for (int i = 0; i < BB_TRAY_N; i++) {
        if (!b->tray_used[i] && bb_any_move_for(b, b->tray_shape[i])) return 1;
    }
    return 0;
}

static void bb_find_best_anchor(const bb_ctx_t *b, int shape_idx, int tr, int tc,
                                int *out_r, int *out_c, int *out_ok) {
    const bb_shape_t *s = &k_shapes[shape_idx];
    int cr = tr - s->h / 2;
    int cc = tc - s->w / 2;
    if (cr < 0) cr = 0;
    if (cc < 0) cc = 0;
    if (cr + s->h > BB_N) cr = BB_N - s->h;
    if (cc + s->w > BB_N) cc = BB_N - s->w;
    if (bb_can_place(b, shape_idx, cr, cc)) {
        *out_r = cr; *out_c = cc; *out_ok = 1;
        return;
    }
    if (bb_can_place(b, shape_idx, tr, tc)) {
        *out_r = tr; *out_c = tc; *out_ok = 1;
        return;
    }
    /* Try 1-cell neighborhood around centered anchor for friendly touch feel */
    static const int dr[] = { -1, 1, 0, 0, -1, -1, 1, 1 };
    static const int dc[] = { 0, 0, -1, 1, -1, 1, -1, 1 };
    for (int k = 0; k < 8; k++) {
        int nr = cr + dr[k];
        int nc = cc + dc[k];
        if (bb_can_place(b, shape_idx, nr, nc)) {
            *out_r = nr; *out_c = nc; *out_ok = 1;
            return;
        }
    }
    *out_r = cr; *out_c = cc; *out_ok = 0;
}

static void bb_render_board(bb_ctx_t *b) {
    uint8_t prev_mask[BB_N][BB_N];
    memset(prev_mask, 0, sizeof(prev_mask));
    if (b->sel >= 0 && b->sel < BB_TRAY_N && !b->tray_used[b->sel] &&
        b->prev_r >= 0 && b->prev_c >= 0) {
        const bb_shape_t *s = &k_shapes[b->tray_shape[b->sel]];
        for (int i = 0; i < s->n; i++) {
            int r = b->prev_r + s->r[i];
            int c = b->prev_c + s->c[i];
            if (r >= 0 && r < BB_N && c >= 0 && c < BB_N) {
                prev_mask[r][c] = b->prev_ok ? 1 : 2;
            }
        }
    }

    for (int r = 0; r < BB_N; r++) {
        for (int c = 0; c < BB_N; c++) {
            lv_obj_t *cell = b->cells[r][c];
            if (!cell) continue;
            if (b->flash[r][c]) {
                lv_obj_set_style_bg_color(cell, lv_color_hex(0xFFFFFFu), 0);
                lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
                lv_obj_set_style_border_color(cell, lv_color_hex(0x38BDF8u), 0);
                lv_obj_set_style_border_width(cell, 2, 0);
            } else if (prev_mask[r][c] == 1) {
                uint32_t col = k_colors[(b->tray_col[b->sel] - 1) % BB_COLOR_COUNT];
                lv_obj_set_style_bg_color(cell, lv_color_hex(col), 0);
                lv_obj_set_style_bg_opa(cell, 150, 0);
                lv_obj_set_style_border_color(cell, lv_color_hex(0xFFFFFFu), 0);
                lv_obj_set_style_border_width(cell, 2, 0);
            } else if (prev_mask[r][c] == 2) {
                lv_obj_set_style_bg_color(cell, lv_color_hex(0xEF4444u), 0);
                lv_obj_set_style_bg_opa(cell, 160, 0);
                lv_obj_set_style_border_color(cell, lv_color_hex(0xFCA5A5u), 0);
                lv_obj_set_style_border_width(cell, 1, 0);
            } else if (b->grid[r][c] != 0) {
                uint32_t col = k_colors[(b->grid[r][c] - 1) % BB_COLOR_COUNT];
                lv_obj_set_style_bg_color(cell, lv_color_hex(col), 0);
                lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
                lv_obj_set_style_border_color(cell, lv_color_hex(0xFFFFFFu), 0);
                lv_obj_set_style_border_opa(cell, 90, 0);
                lv_obj_set_style_border_width(cell, 2, 0);
            } else {
                lv_obj_set_style_bg_color(cell, lv_color_hex(0x162038u), 0);
                lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
                lv_obj_set_style_border_color(cell, lv_color_hex(0x233252u), 0);
                lv_obj_set_style_border_opa(cell, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(cell, 1, 0);
            }
        }
    }
}

static void bb_render_tray(bb_ctx_t *b) {
    for (int t = 0; t < BB_TRAY_N; t++) {
        lv_obj_t *card = b->tray_cards[t];
        if (!card) continue;
        int is_sel = (b->sel == t && !b->tray_used[t]);
        lv_obj_set_style_bg_color(card, lv_color_hex(is_sel ? 0x1E2E52u : 0x111A30u), 0);
        lv_obj_set_style_border_color(card, lv_color_hex(is_sel ? 0x38BDF8u : 0x243454u), 0);
        lv_obj_set_style_border_width(card, is_sel ? 3 : 1, 0);

        uint8_t mask[5][5];
        memset(mask, 0, sizeof(mask));
        if (!b->tray_used[t]) {
            const bb_shape_t *s = &k_shapes[b->tray_shape[t]];
            int orow = (5 - s->h) / 2;
            int ocol = (5 - s->w) / 2;
            for (int i = 0; i < s->n; i++) {
                int r = orow + s->r[i];
                int c = ocol + s->c[i];
                if (r >= 0 && r < 5 && c >= 0 && c < 5) mask[r][c] = 1;
            }
        }
        uint32_t col = k_colors[(b->tray_col[t] - 1) % BB_COLOR_COUNT];
        for (int r = 0; r < 5; r++) {
            for (int c = 0; c < 5; c++) {
                lv_obj_t *mc = b->tray_mini[t][r * 5 + c];
                if (!mc) continue;
                if (mask[r][c]) {
                    lv_obj_set_style_bg_color(mc, lv_color_hex(col), 0);
                    lv_obj_set_style_bg_opa(mc, LV_OPA_COVER, 0);
                } else {
                    lv_obj_set_style_bg_opa(mc, 0, 0);
                }
            }
        }
    }
}

static void bb_update_scores(bb_ctx_t *b) {
    char buf[48];
    if (b->score > b->best) {
        b->best = b->score;
        bb_save_best(b->best);
    }
    if (b->lbl_score) {
        snprintf(buf, sizeof(buf), "%d", b->score);
        lv_label_set_text(b->lbl_score, buf);
    }
    if (b->lbl_best) {
        snprintf(buf, sizeof(buf), "EN IYI: %d", b->best);
        lv_label_set_text(b->lbl_best, buf);
    }
}

static void bb_refill_tray(bb_ctx_t *b) {
    for (int i = 0; i < BB_TRAY_N; i++) {
        b->tray_shape[i] = (int)(bb_rand(b) % (uint32_t)BB_SHAPE_COUNT);
        b->tray_col[i]   = (uint8_t)(1 + (bb_rand(b) % (uint32_t)BB_COLOR_COUNT));
        b->tray_used[i]  = 0;
    }
    b->sel = 0;
}

static void bb_auto_select(bb_ctx_t *b) {
    if (b->sel >= 0 && b->sel < BB_TRAY_N && !b->tray_used[b->sel]) return;
    b->sel = -1;
    for (int i = 0; i < BB_TRAY_N; i++) {
        if (!b->tray_used[i]) { b->sel = i; break; }
    }
}

static void bb_flash_cb(lv_timer_t *t) {
    bb_ctx_t *b = (bb_ctx_t *)lv_timer_get_user_data(t);
    if (!b) return;
    memset(b->flash, 0, sizeof(b->flash));
    if (b->flash_tmr) {
        lv_timer_delete(b->flash_tmr);
        b->flash_tmr = 0;
    }
    bb_render_board(b);
}

static void bb_place_piece(bb_ctx_t *b, int r0, int c0) {
    if (b->sel < 0 || b->sel >= BB_TRAY_N || b->tray_used[b->sel]) return;
    int sidx = b->tray_shape[b->sel];
    if (!bb_can_place(b, sidx, r0, c0)) return;

    const bb_shape_t *s = &k_shapes[sidx];
    uint8_t col = b->tray_col[b->sel];
    for (int i = 0; i < s->n; i++) {
        b->grid[r0 + s->r[i]][c0 + s->c[i]] = col;
    }
    b->score += s->n * 2;
    b->tray_used[b->sel] = 1;
    b->prev_r = -1; b->prev_c = -1; b->prev_ok = 0;

    /* Check full rows & columns */
    int full_r[BB_N], full_c[BB_N];
    int cleared = 0;
    for (int r = 0; r < BB_N; r++) {
        int ok = 1;
        for (int c = 0; c < BB_N; c++) if (!b->grid[r][c]) { ok = 0; break; }
        full_r[r] = ok;
        if (ok) cleared++;
    }
    for (int c = 0; c < BB_N; c++) {
        int ok = 1;
        for (int r = 0; r < BB_N; r++) if (!b->grid[r][c]) { ok = 0; break; }
        full_c[c] = ok;
        if (ok) cleared++;
    }

    if (cleared > 0) {
        b->combo++;
        int pts = cleared * cleared * 15 * b->combo;
        b->score += pts;
        memset(b->flash, 0, sizeof(b->flash));
        for (int r = 0; r < BB_N; r++) {
            for (int c = 0; c < BB_N; c++) {
                if (full_r[r] || full_c[c]) {
                    b->grid[r][c] = 0;
                    b->flash[r][c] = 1;
                }
            }
        }
        if (b->lbl_combo) {
            char cbuf[48];
            if (cleared >= 3) snprintf(cbuf, sizeof(cbuf), "BLOCK BLAST! +%d", pts);
            else if (b->combo >= 2) snprintf(cbuf, sizeof(cbuf), "COMBO x%d! +%d", b->combo, pts);
            else snprintf(cbuf, sizeof(cbuf), "HARIKA! +%d", pts);
            lv_label_set_text(b->lbl_combo, cbuf);
        }
        if (b->flash_tmr) lv_timer_delete(b->flash_tmr);
        b->flash_tmr = lv_timer_create(bb_flash_cb, 160, b);
        lv_timer_set_repeat_count(b->flash_tmr, 1);
    } else {
        b->combo = 0;
        if (b->lbl_combo) lv_label_set_text(b->lbl_combo, "Parca sec ve tahtaya dokun");
    }

    int all_used = 1;
    for (int i = 0; i < BB_TRAY_N; i++) if (!b->tray_used[i]) { all_used = 0; break; }
    if (all_used) bb_refill_tray(b);
    else bb_auto_select(b);

    bb_update_scores(b);
    bb_render_tray(b);
    bb_render_board(b);

    if (!bb_any_move_left(b) && b->gameover_ov) {
        if (b->lbl_go_score) {
            char gbuf[64];
            snprintf(gbuf, sizeof(gbuf), "Skor: %d  |  En Iyi: %d", b->score, b->best);
            lv_label_set_text(b->lbl_go_score, gbuf);
        }
        lv_obj_set_hidden(b->gameover_ov, false);
        lv_obj_move_foreground(b->gameover_ov);
    }
}

static void bb_reset_game(bb_ctx_t *b) {
    memset(b->grid, 0, sizeof(b->grid));
    memset(b->flash, 0, sizeof(b->flash));
    b->score = 0;
    b->combo = 0;
    b->prev_r = -1; b->prev_c = -1; b->prev_ok = 0;
    bb_refill_tray(b);
    if (b->gameover_ov) lv_obj_set_hidden(b->gameover_ov, true);
    if (b->lbl_combo) lv_label_set_text(b->lbl_combo, "Parca sec ve tahtaya dokun");
    bb_update_scores(b);
    bb_render_tray(b);
    bb_render_board(b);
}

static void bb_restart_cb(lv_event_t *e) {
    (void)e;
    if (g_bb) bb_reset_game(g_bb);
}

static void bb_tray_cb(lv_event_t *e) {
    bb_ctx_t *b = g_bb;
    if (!b) return;
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= BB_TRAY_N || b->tray_used[idx]) return;
    b->sel = idx;
    b->prev_r = -1; b->prev_c = -1; b->prev_ok = 0;
    bb_render_tray(b);
    bb_render_board(b);
}

static void bb_board_touch_cb(lv_event_t *e) {
    bb_ctx_t *b = g_bb;
    if (!b || !b->board_box) return;
    if (b->sel < 0 || b->sel >= BB_TRAY_N || b->tray_used[b->sel]) return;

    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING &&
        code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) {
        return;
    }
    if (code == LV_EVENT_PRESS_LOST) {
        b->prev_r = -1; b->prev_c = -1; b->prev_ok = 0;
        bb_render_board(b);
        return;
    }

    lv_indev_t *ind = lv_indev_active();
    if (!ind) return;
    lv_point_t pt;
    lv_indev_get_point(ind, &pt);
    lv_area_t area;
    lv_obj_get_coords(b->board_box, &area);
    int step = b->cell_px + b->gap_px;
    if (step <= 0) return;
    int lx = (int)pt.x - (int)area.x1 - b->pad_px;
    int ly = (int)pt.y - (int)area.y1 - b->pad_px;
    int tc = lx / step;
    int tr = ly / step;
    if (tc < 0) tc = 0;
    if (tc >= BB_N) tc = BB_N - 1;
    if (tr < 0) tr = 0;
    if (tr >= BB_N) tr = BB_N - 1;

    int ar = 0, ac = 0, ok = 0;
    bb_find_best_anchor(b, b->tray_shape[b->sel], tr, tc, &ar, &ac, &ok);
    if (code == LV_EVENT_RELEASED) {
        if (ok) {
            bb_place_piece(b, ar, ac);
        } else {
            b->prev_r = -1; b->prev_c = -1; b->prev_ok = 0;
            bb_render_board(b);
        }
    } else {
        if (ar != b->prev_r || ac != b->prev_c || ok != b->prev_ok) {
            b->prev_r = ar; b->prev_c = ac; b->prev_ok = ok;
            bb_render_board(b);
        }
    }
}

static void bb_del_cb(lv_event_t *e) {
    (void)e;
    if (!g_bb) return;
    if (g_bb->flash_tmr) {
        lv_timer_delete(g_bb->flash_tmr);
        g_bb->flash_tmr = 0;
    }
    lv_free(g_bb);
    g_bb = 0;
}

void app_blockblast_entry(lv_obj_t *win, asi_t *asi) {
    (void)asi;
    if (g_bb) {
        if (g_bb->flash_tmr) lv_timer_delete(g_bb->flash_tmr);
        lv_free(g_bb);
        g_bb = 0;
    }
    bb_ctx_t *b = (bb_ctx_t *)lv_malloc(sizeof(bb_ctx_t));
    if (!b) return;
    memset(b, 0, sizeof(*b));
    g_bb = b;
    b->win = win;
    b->rng = (uint32_t)(lv_tick_get() ^ 0xA53C91E7u);
    b->best = bb_load_best();
    b->prev_r = -1; b->prev_c = -1;

    int is_mob = mobile_shell_is_active();
    int top_pad = is_mob ? mobile_shell_status_h() + 6 : 10;
    int bot_pad = is_mob ? mobile_shell_nav_h() + 10 : 12;
    if (is_mob) lv_obj_set_user_flag(win, 4, true);

    lv_obj_set_style_bg_color(win, lv_color_hex(0x0B1120u), 0);
    lv_obj_set_style_bg_opa(win, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(win, false);
    lv_obj_add_event_cb(win, bb_del_cb, LV_EVENT_DELETE, 0);

    int sw = (int)lv_obj_get_width(win);
    if (sw <= 100) sw = is_mob ? 480 : 460;

    b->root = lv_obj_create(win);
    lv_obj_remove_style_all(b->root);
    lv_obj_set_size(b->root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_top(b->root, top_pad, 0);
    lv_obj_set_style_pad_bottom(b->root, bot_pad, 0);
    lv_obj_set_style_pad_left(b->root, 12, 0);
    lv_obj_set_style_pad_right(b->root, 12, 0);
    lv_obj_set_flex_flow(b->root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b->root, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(b->root, false);

    /* Top Header: Best Score + Current Score + Restart */
    lv_obj_t *hdr = lv_obj_create(b->root);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LV_PCT(100), 68);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *left_box = lv_obj_create(hdr);
    lv_obj_remove_style_all(left_box);
    lv_obj_set_size(left_box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(left_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *title = lv_label_create(left_box);
    lv_label_set_text(title, "BLOCK BLAST");
    lv_obj_set_style_text_color(title, lv_color_hex(0x38BDF8u), 0);
    lv_obj_set_style_text_font(title, adl_font_get(18), 0);
    b->lbl_best = lv_label_create(left_box);
    lv_obj_set_style_text_color(b->lbl_best, lv_color_hex(0xFBBF24u), 0);
    lv_obj_set_style_text_font(b->lbl_best, adl_font_get(13), 0);

    b->lbl_score = lv_label_create(hdr);
    lv_obj_set_style_text_color(b->lbl_score, lv_color_hex(0xFFFFFFu), 0);
    lv_obj_set_style_text_font(b->lbl_score, adl_font_get(34), 0);

    lv_obj_t *btn_rst = lv_obj_create(hdr);
    lv_obj_remove_style_all(btn_rst);
    lv_obj_set_size(btn_rst, 46, 46);
    lv_obj_set_style_bg_color(btn_rst, lv_color_hex(0x1E293Bu), 0);
    lv_obj_set_style_bg_opa(btn_rst, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn_rst, 14, 0);
    lv_obj_set_style_border_width(btn_rst, 1, 0);
    lv_obj_set_style_border_color(btn_rst, lv_color_hex(0x334155u), 0);
    lv_obj_set_clickable(btn_rst, true);
    lv_obj_add_event_cb(btn_rst, bb_restart_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *lr = lv_label_create(btn_rst);
    lv_label_set_text(lr, "Y");
    lv_obj_set_style_text_color(lr, lv_color_hex(0xE2E8F0u), 0);
    lv_obj_set_style_text_font(lr, adl_font_get(18), 0);
    lv_obj_center(lr);

    /* Combo / Hint line */
    b->lbl_combo = lv_label_create(b->root);
    lv_label_set_text(b->lbl_combo, "Parca sec ve tahtaya dokun");
    lv_obj_set_style_text_color(b->lbl_combo, lv_color_hex(0x94A3B8u), 0);
    lv_obj_set_style_text_font(b->lbl_combo, adl_font_get(14), 0);

    /* 8x8 Board Container */
    int avail_w = sw - 24;
    if (avail_w > 444) avail_w = 444;
    b->pad_px  = 8;
    b->gap_px  = 4;
    b->cell_px = (avail_w - b->pad_px * 2 - b->gap_px * (BB_N - 1)) / BB_N;
    if (b->cell_px < 30) b->cell_px = 30;
    int board_sz = b->pad_px * 2 + b->cell_px * BB_N + b->gap_px * (BB_N - 1);

    b->board_box = lv_obj_create(b->root);
    lv_obj_remove_style_all(b->board_box);
    lv_obj_set_size(b->board_box, board_sz, board_sz);
    lv_obj_set_style_bg_color(b->board_box, lv_color_hex(0x0E172Au), 0);
    lv_obj_set_style_bg_opa(b->board_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b->board_box, 16, 0);
    lv_obj_set_style_border_width(b->board_box, 2, 0);
    lv_obj_set_style_border_color(b->board_box, lv_color_hex(0x1E3A5Fu), 0);
    lv_obj_set_scrollable(b->board_box, false);
    lv_obj_set_clickable(b->board_box, true);
    lv_obj_add_event_cb(b->board_box, bb_board_touch_cb, LV_EVENT_ALL, 0);

    for (int r = 0; r < BB_N; r++) {
        for (int c = 0; c < BB_N; c++) {
            lv_obj_t *cell = lv_obj_create(b->board_box);
            lv_obj_remove_style_all(cell);
            lv_obj_set_size(cell, b->cell_px, b->cell_px);
            lv_obj_set_pos(cell, b->pad_px + c * (b->cell_px + b->gap_px),
                           b->pad_px + r * (b->cell_px + b->gap_px));
            lv_obj_set_style_radius(cell, 8, 0);
            lv_obj_set_clickable(cell, false);
            b->cells[r][c] = cell;
        }
    }

    /* 3-Piece Tray */
    lv_obj_t *tray = lv_obj_create(b->root);
    lv_obj_remove_style_all(tray);
    lv_obj_set_size(tray, board_sz, 134);
    lv_obj_set_flex_flow(tray, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tray, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    int card_w = (board_sz - 16) / 3;
    int m_cell = (card_w - 22) / 5;
    if (m_cell > 20) m_cell = 20;
    if (m_cell < 12) m_cell = 12;
    int m_gap = 2;
    int m_tot = m_cell * 5 + m_gap * 4;

    for (int t = 0; t < BB_TRAY_N; t++) {
        lv_obj_t *card = lv_obj_create(tray);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, card_w, 126);
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_clickable(card, true);
        lv_obj_set_scrollable(card, false);
        lv_obj_add_event_cb(card, bb_tray_cb, LV_EVENT_CLICKED, (void *)(intptr_t)t);
        b->tray_cards[t] = card;

        int ox = (card_w - m_tot) / 2;
        int oy = (126 - m_tot) / 2;
        for (int r = 0; r < 5; r++) {
            for (int c = 0; c < 5; c++) {
                lv_obj_t *mc = lv_obj_create(card);
                lv_obj_remove_style_all(mc);
                lv_obj_set_size(mc, m_cell, m_cell);
                lv_obj_set_pos(mc, ox + c * (m_cell + m_gap), oy + r * (m_cell + m_gap));
                lv_obj_set_style_radius(mc, 4, 0);
                lv_obj_set_clickable(mc, false);
                b->tray_mini[t][r * 5 + c] = mc;
            }
        }
    }

    /* Game Over Overlay */
    b->gameover_ov = lv_obj_create(win);
    lv_obj_remove_style_all(b->gameover_ov);
    lv_obj_set_size(b->gameover_ov, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(b->gameover_ov, lv_color_hex(0x060A14u), 0);
    lv_obj_set_style_bg_opa(b->gameover_ov, 225, 0);
    lv_obj_set_flex_flow(b->gameover_ov, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b->gameover_ov, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(b->gameover_ov, 16, 0);
    lv_obj_set_hidden(b->gameover_ov, true);

    lv_obj_t *go_t = lv_label_create(b->gameover_ov);
    lv_label_set_text(go_t, "OYUN BITTI!");
    lv_obj_set_style_text_color(go_t, lv_color_hex(0xFB7185u), 0);
    lv_obj_set_style_text_font(go_t, adl_font_get(30), 0);

    b->lbl_go_score = lv_label_create(b->gameover_ov);
    lv_obj_set_style_text_color(b->lbl_go_score, lv_color_hex(0xF8FAFCu), 0);
    lv_obj_set_style_text_font(b->lbl_go_score, adl_font_get(18), 0);

    lv_obj_t *go_btn = lv_obj_create(b->gameover_ov);
    lv_obj_remove_style_all(go_btn);
    lv_obj_set_size(go_btn, 210, 54);
    lv_obj_set_style_bg_color(go_btn, lv_color_hex(0x38BDF8u), 0);
    lv_obj_set_style_bg_opa(go_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(go_btn, 16, 0);
    lv_obj_set_clickable(go_btn, true);
    lv_obj_add_event_cb(go_btn, bb_restart_cb, LV_EVENT_CLICKED, 0);
    lv_obj_t *go_bl = lv_label_create(go_btn);
    lv_label_set_text(go_bl, "Tekrar Oyna");
    lv_obj_set_style_text_color(go_bl, lv_color_hex(0x0B1120u), 0);
    lv_obj_set_style_text_font(go_bl, adl_font_get(18), 0);
    lv_obj_center(go_bl);

    bb_reset_game(b);
}
