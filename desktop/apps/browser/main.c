/* Arctian Tarayıcısı — ARMv7 WebKit2GTK (MT6580) + WPE WebKit + HTTPS Fallback */
#include "app.h"
#include "adl_wolf.h"
#include "mobile_shell.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#define BR_AWK_BIN      "/system/webkit/bin/arctian-webkit"
#define BR_AWK_CURL     "/system/webkit/usr/bin/curl"
#define BR_AWK_SHM_PATH "/tmp/arctian_wk_fb.bin"
#define BR_AWK_LOG_PATH "/tmp/arctian_webkit.log"
#define BR_SHM_MAGIC    0x41574B31u /* "AWK1" */
#define BR_MAX_W        800u
#define BR_MAX_H        800u

typedef struct {
    uint32_t magic;
    uint32_t version;
    volatile uint32_t seq;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    volatile uint32_t loading;
    volatile uint32_t progress_pct;
    volatile uint32_t can_back;
    volatile uint32_t can_forward;
    volatile uint32_t ready;
    volatile uint32_t err_code;
    char url[1024];
    char title[256];
    char status_msg[256];
    uint32_t pixels[BR_MAX_W * BR_MAX_H];
} br_awk_shm_t;

typedef struct {
    asi_t      *asi;
    lv_obj_t   *win;
    lv_obj_t   *root;
    lv_obj_t   *toolbar;
    lv_obj_t   *btn_back;
    lv_obj_t   *btn_fwd;
    lv_obj_t   *btn_reload;
    lv_obj_t   *lbl_reload;
    lv_obj_t   *url_ta;
    lv_obj_t   *btn_kb;
    lv_obj_t   *prog_bar;
    lv_obj_t   *vp_wrap;
    lv_obj_t   *canvas;
    lv_obj_t   *status_banner;
    lv_obj_t   *status_lbl;
    lv_obj_t   *web_kb_bar;
    lv_obj_t   *web_kb_ta;
    lv_obj_t   *fb_panel;
    lv_obj_t   *fb_body_lbl;
    lv_timer_t *poll_timer;

    uint32_t   *cv_buf;
    int         cv_w;
    int         cv_h;
    int         vp_w;
    int         vp_h;

    int         webkit_mode;
    int         fallback_mode;
    uint32_t    last_seq;
    int         last_loading;
    uint32_t    last_pct;
    char        last_url[1024];
    char        last_status[256];
    int         url_editing;

    /* Touch tap vs vertical drag state */
    int         touch_down;
    int         touch_dragging;
    int         touch_x0;
    int         touch_y0;
    int         touch_last_y;
    uint32_t    last_scroll_ms;

    /* Incremental page-input sync for on-screen keyboard */
    char        web_kb_prev[256];

#if defined(__linux__)
    pid_t         wk_pid;
    int           wk_cmd_fd;
    int           shm_fd;
    br_awk_shm_t *shm;
#endif
} browser_ctx_t;

static browser_ctx_t *g_br = NULL;

static int br_dp(int dp) {
    return mobile_shell_is_active() ? ms_dp(dp) : dp;
}

static void br_str_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint32_t br_ticks_ms(browser_ctx_t *br) {
    if (br && br->asi && br->asi->time && br->asi->time->ticks_ms) {
        return (uint32_t)br->asi->time->ticks_ms();
    }
    return lv_tick_get();
}

static lv_font_t *br_font(int px) {
    lv_font_t *f = adl_font_get(px);
    return f ? f : adl_font();
}

/* =========================================================================
 * Linux / MT6580 WebKit2GTK Host IPC
 * ========================================================================= */

#if defined(__linux__)
static void br_send_cmd(browser_ctx_t *br, const char *cmd) {
    if (!br || br->wk_cmd_fd < 0 || !cmd || !*cmd) return;
    size_t len = strlen(cmd);
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(br->wk_cmd_fd, cmd + off, len - off);
        if (w > 0) {
            off += (size_t)w;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    if (len == 0 || cmd[len - 1] != '\n') {
        ssize_t nw = write(br->wk_cmd_fd, "\n", 1);
        (void)nw;
    }
}

static void br_stop_webkit(browser_ctx_t *br) {
    if (!br) return;
    if (br->wk_cmd_fd >= 0) {
        br_send_cmd(br, "QUIT\n");
        close(br->wk_cmd_fd);
        br->wk_cmd_fd = -1;
    }
    if (br->wk_pid > 0) {
        int st = 0;
        pid_t r = waitpid(br->wk_pid, &st, WNOHANG);
        if (r == 0) {
            usleep(60000);
            r = waitpid(br->wk_pid, &st, WNOHANG);
            if (r == 0) {
                kill(br->wk_pid, SIGTERM);
                usleep(60000);
                if (waitpid(br->wk_pid, &st, WNOHANG) == 0) {
                    kill(br->wk_pid, SIGKILL);
                    waitpid(br->wk_pid, &st, 0);
                }
            }
        }
        br->wk_pid = -1;
    }
    if (br->shm && br->shm != MAP_FAILED) {
        munmap(br->shm, sizeof(br_awk_shm_t));
        br->shm = NULL;
    }
    if (br->shm_fd >= 0) {
        close(br->shm_fd);
        br->shm_fd = -1;
    }
}

static int br_start_webkit(browser_ctx_t *br, const char *init_url) {
    if (!br) return -1;
    if (access(BR_AWK_BIN, X_OK) != 0) {
        return -1;
    }

    int pfd[2] = { -1, -1 };
    if (pipe(pfd) != 0) {
        return -1;
    }

    int sfd = open(BR_AWK_SHM_PATH, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (sfd < 0 || ftruncate(sfd, (off_t)sizeof(br_awk_shm_t)) != 0) {
        if (sfd >= 0) close(sfd);
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }

    br_awk_shm_t *shm = (br_awk_shm_t *)mmap(
        NULL, sizeof(br_awk_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
    if (shm == MAP_FAILED) {
        close(sfd);
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    memset(shm, 0, offsetof(br_awk_shm_t, pixels));

    char w_str[16], h_str[16], ep_str[32];
    int vw = (br->vp_w >= 200 && br->vp_w <= (int)BR_MAX_W) ? br->vp_w : 480;
    int vh = (br->vp_h >= 160 && br->vp_h <= (int)BR_MAX_H) ? br->vp_h : 640;
    snprintf(w_str, sizeof(w_str), "%d", vw);
    snprintf(h_str, sizeof(h_str), "%d", vh);

    uint64_t epoch = 0;
    if (br->asi && br->asi->time && br->asi->time->unix_now) {
        epoch = br->asi->time->unix_now();
    }
    snprintf(ep_str, sizeof(ep_str), "%llu", (unsigned long long)epoch);

    pid_t pid = fork();
    if (pid < 0) {
        munmap(shm, sizeof(br_awk_shm_t));
        close(sfd);
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pfd[1]);
        if (pfd[0] != STDIN_FILENO) {
            dup2(pfd[0], STDIN_FILENO);
            close(pfd[0]);
        }
        int lfd = open(BR_AWK_LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (lfd >= 0) {
            dup2(lfd, STDOUT_FILENO);
            dup2(lfd, STDERR_FILENO);
            close(lfd);
        }
        char *argv[] = {
            (char *)BR_AWK_BIN,
            "--width", w_str,
            "--height", h_str,
            "--shm", (char *)BR_AWK_SHM_PATH,
            "--url", (char *)(init_url && *init_url ? init_url : "arctian://home"),
            "--epoch", ep_str,
            NULL
        };
        char *envp[] = {
            "HOME=/tmp/wk_home",
            "TMPDIR=/tmp",
            "PATH=/system/webkit/bin:/system/webkit/usr/bin:/system/bin:/bin",
            "LD_LIBRARY_PATH=/system/webkit/lib:/system/webkit/usr/lib",
            "SSL_CERT_FILE=/system/webkit/etc/ssl/certs/ca-certificates.crt",
            "GIO_MODULE_DIR=/system/webkit/usr/lib/gio/modules",
            "FONTCONFIG_PATH=/system/webkit/etc/fonts",
            "FONTCONFIG_FILE=/system/webkit/etc/fonts/fonts.conf",
            "XKB_CONFIG_ROOT=/system/webkit/usr/share/X11/xkb",
            "WEBKIT_DISABLE_COMPOSITING_MODE=1",
            "WEBKIT_DISABLE_DMABUF_RENDERER=1",
            "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1",
            "LIBGL_ALWAYS_SOFTWARE=1",
            NULL
        };
        execve(BR_AWK_BIN, argv, envp);
        _exit(127);
    }

    close(pfd[0]);
    int fl = fcntl(pfd[1], F_GETFL, 0);
    if (fl >= 0) fcntl(pfd[1], F_SETFL, fl | O_NONBLOCK);

    br->wk_pid = pid;
    br->wk_cmd_fd = pfd[1];
    br->shm_fd = sfd;
    br->shm = shm;
    br->webkit_mode = 1;
    br->fallback_mode = 0;
    return 0;
}
#endif

/* =========================================================================
 * Built-in HTTPS/HTTP HTML Fallback Renderer
 * ========================================================================= */

static void br_html_to_text(const char *html, uint32_t len, char *out, size_t cap) {
    if (!html || !out || cap == 0) return;
    size_t o = 0;
    int in_tag = 0;
    int in_skip = 0;
    int last_sp = 1;
    char tag[32];
    size_t tlen = 0;

    for (uint32_t i = 0; i < len && o + 4 < cap; i++) {
        char c = html[i];
        if (!in_tag) {
            if (c == '<') {
                in_tag = 1;
                tlen = 0;
                continue;
            }
            if (in_skip) continue;
            if (c == '&') {
                if (i + 4 <= len && strncmp(html + i, "&lt;", 4) == 0) { c = '<'; i += 3; }
                else if (i + 4 <= len && strncmp(html + i, "&gt;", 4) == 0) { c = '>'; i += 3; }
                else if (i + 5 <= len && strncmp(html + i, "&amp;", 5) == 0) { c = '&'; i += 4; }
                else if (i + 6 <= len && strncmp(html + i, "&quot;", 6) == 0) { c = '"'; i += 5; }
                else if (i + 6 <= len && strncmp(html + i, "&nbsp;", 6) == 0) { c = ' '; i += 5; }
            }
            if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
                if (!last_sp) {
                    out[o++] = ' ';
                    last_sp = 1;
                }
            } else {
                out[o++] = c;
                last_sp = 0;
            }
        } else {
            if (c == '>') {
                tag[tlen] = '\0';
                for (size_t k = 0; k < tlen; k++) {
                    if (tag[k] >= 'A' && tag[k] <= 'Z') tag[k] = (char)(tag[k] + 32);
                }
                if (strncmp(tag, "script", 6) == 0 || strncmp(tag, "style", 5) == 0) {
                    in_skip = 1;
                } else if (strncmp(tag, "/script", 7) == 0 || strncmp(tag, "/style", 6) == 0) {
                    in_skip = 0;
                } else if (!in_skip && (strcmp(tag, "br") == 0 || strcmp(tag, "br/") == 0 ||
                                        strcmp(tag, "/p") == 0 || strcmp(tag, "/div") == 0 ||
                                        strcmp(tag, "/li") == 0 || strncmp(tag, "/h", 2) == 0 ||
                                        strcmp(tag, "/tr") == 0)) {
                    if (o > 0 && out[o - 1] != '\n') {
                        out[o++] = '\n';
                        last_sp = 1;
                    }
                }
                in_tag = 0;
            } else if (tlen + 1 < sizeof(tag)) {
                tag[tlen++] = c;
            }
        }
    }
    out[o] = '\0';
}

static void br_fallback_show_home(browser_ctx_t *br) {
    if (!br || !br->fb_panel || !br->fb_body_lbl) return;
    lv_obj_set_hidden(br->fb_panel, false);
    if (br->canvas) lv_obj_set_hidden(br->canvas, true);
    if (br->status_banner) lv_obj_set_hidden(br->status_banner, true);

    lv_label_set_text(
        br->fb_body_lbl,
        "Arctian Tarayıcısı — Yerleşik HTTPS Modu\n\n"
        "WebKit2GTK motoru henüz hazır değil veya bulunamadı "
        "(/system/webkit/bin/arctian-webkit).\n\n"
        "Yukarıdaki adres çubuğuna bir URL yazarak HTTP/HTTPS "
        "üzerinden metin görünümünde sayfa açabilirsiniz.");
}

static void br_fallback_fetch(browser_ctx_t *br, const char *raw_url) {
    if (!br || !br->fb_panel || !br->fb_body_lbl || !raw_url || !*raw_url) return;
    char url[1024];
    if (strstr(raw_url, "://") != NULL) {
        br_str_copy(url, sizeof(url), raw_url);
    } else {
        snprintf(url, sizeof(url), "https://%s", raw_url);
    }

    lv_obj_set_hidden(br->fb_panel, false);
    if (br->canvas) lv_obj_set_hidden(br->canvas, true);
    if (br->url_ta) lv_textarea_set_text(br->url_ta, url);
    lv_label_set_text(br->fb_body_lbl, "Sayfa getiriliyor...");
    lv_refr_now(NULL);

    char *fetched = NULL;
    uint32_t flen = 0;

#if defined(__linux__)
    if (access(BR_AWK_CURL, X_OK) == 0) {
        char cmd[1280];
        snprintf(cmd, sizeof(cmd),
                 "SSL_CERT_FILE=/system/webkit/etc/ssl/certs/ca-certificates.crt "
                 "LD_LIBRARY_PATH=/system/webkit/lib:/system/webkit/usr/lib "
                 "%s -fsSL --max-time 12 '%s' 2>/dev/null",
                 BR_AWK_CURL, url);
        FILE *fp = popen(cmd, "r");
        if (fp) {
            size_t cap = 65536;
            fetched = (char *)malloc(cap);
            if (fetched) {
                size_t tot = 0;
                while (tot + 1 < cap) {
                    size_t n = fread(fetched + tot, 1, cap - 1 - tot, fp);
                    if (n == 0) break;
                    tot += n;
                }
                fetched[tot] = '\0';
                flen = (uint32_t)tot;
            }
            pclose(fp);
        }
    }
#endif

    if ((!fetched || flen == 0) && br->asi && br->asi->net) {
        const char *res = NULL;
        if (strncmp(url, "https://", 8) == 0 && br->asi->net->https_get) {
            res = br->asi->net->https_get(url, &flen);
        } else if (br->asi->net->http_get) {
            res = br->asi->net->http_get(url, &flen);
        }
        if (res && flen > 0) {
            static char text_buf[16384];
            br_html_to_text(res, flen, text_buf, sizeof(text_buf));
            lv_label_set_text(br->fb_body_lbl, text_buf[0] ? text_buf : res);
            if (fetched) free(fetched);
            return;
        }
    }

    if (fetched && flen > 0) {
        static char text_buf[16384];
        br_html_to_text(fetched, flen, text_buf, sizeof(text_buf));
        lv_label_set_text(br->fb_body_lbl, text_buf[0] ? text_buf : "(Boş yanıt)");
        free(fetched);
    } else {
        if (fetched) free(fetched);
        lv_label_set_text(br->fb_body_lbl,
                          "Bağlantı kurulamadı. Wi-Fi bağlantısını ve adresi kontrol edin.");
    }
}

/* =========================================================================
 * UI Actions & Navigation
 * ========================================================================= */

static void br_navigate(browser_ctx_t *br, const char *url) {
    if (!br || !url) return;
    while (*url == ' ' || *url == '\t') url++;
    if (!*url) return;

#if defined(__linux__)
    if (br->webkit_mode && br->wk_cmd_fd >= 0) {
        char cmd[1200];
        snprintf(cmd, sizeof(cmd), "NAV %s\n", url);
        br_send_cmd(br, cmd);
        return;
    }
#endif
    br_fallback_fetch(br, url);
}

static void br_ensure_canvas_buf(browser_ctx_t *br, int w, int h) {
    if (!br || !br->canvas || w < 64 || h < 64) return;
    if (w > (int)BR_MAX_W) w = (int)BR_MAX_W;
    if (h > (int)BR_MAX_H) h = (int)BR_MAX_H;
    if (br->cv_buf && br->cv_w == w && br->cv_h == h) return;

    size_t sz = (size_t)w * (size_t)h * 4u;
    uint32_t *nb = (uint32_t *)realloc(br->cv_buf, sz);
    if (!nb) return;
    br->cv_buf = nb;
    br->cv_w = w;
    br->cv_h = h;
    for (int i = 0; i < w * h; i++) {
        br->cv_buf[i] = 0xFF090F1Eu;
    }
    lv_canvas_set_buffer(br->canvas, br->cv_buf, (uint32_t)w, (uint32_t)h,
                         LV_COLOR_FORMAT_ARGB8888);
    lv_obj_set_size(br->canvas, w, h);
    lv_obj_invalidate(br->canvas);
}

static void br_relayout(lv_obj_t *win) {
    browser_ctx_t *br = g_br;
    if (!br || br->win != win || !br->root) return;

    lv_obj_update_layout(win);
    int w = lv_obj_get_width(win);
    int h = lv_obj_get_height(win);
    if (w < 240) w = 480;
    if (h < 200) h = 700;

    int top_pad = mobile_shell_is_active() ? mobile_shell_status_h() : 0;
    int bot_pad = mobile_shell_is_active() ? mobile_shell_nav_h() : 0;

    lv_obj_set_pos(br->root, 0, top_pad);
    lv_obj_set_size(br->root, w, h - top_pad - bot_pad);

    int rw = w;
    int rh = h - top_pad - bot_pad;
    int tb_h = br_dp(44);
    int pb_h = br_dp(3);
    int kb_bar_h = (br->web_kb_bar && !lv_obj_is_hidden(br->web_kb_bar))
        ? br_dp(42) : 0;

    if (br->toolbar) {
        lv_obj_set_pos(br->toolbar, 0, 0);
        lv_obj_set_size(br->toolbar, rw, tb_h);
    }
    if (br->prog_bar) {
        lv_obj_set_pos(br->prog_bar, 0, tb_h);
        lv_obj_set_size(br->prog_bar, rw, pb_h);
    }
    if (br->web_kb_bar && kb_bar_h > 0) {
        lv_obj_set_pos(br->web_kb_bar, 0, tb_h + pb_h);
        lv_obj_set_size(br->web_kb_bar, rw, kb_bar_h);
    }

    int vp_y = tb_h + pb_h + kb_bar_h;
    int vp_h = rh - vp_y;
    if (vp_h < 120) vp_h = 120;

    br->vp_w = rw;
    br->vp_h = vp_h;

    if (br->vp_wrap) {
        lv_obj_set_pos(br->vp_wrap, 0, vp_y);
        lv_obj_set_size(br->vp_wrap, rw, vp_h);
    }
    if (br->canvas) {
        br_ensure_canvas_buf(br, rw, vp_h);
    }
    if (br->fb_panel) {
        lv_obj_set_pos(br->fb_panel, 0, 0);
        lv_obj_set_size(br->fb_panel, rw, vp_h);
    }
#if defined(__linux__)
    if (br->webkit_mode && br->wk_cmd_fd >= 0) {
        char cmd[64];
        snprintf(cmd, sizeof(cmd), "RESIZE %d %d\n", rw, vp_h);
        br_send_cmd(br, cmd);
    }
#endif
}

static void br_back_cb(lv_event_t *e) {
    (void)e;
    browser_ctx_t *br = g_br;
#if defined(__linux__)
    if (br && br->webkit_mode) br_send_cmd(br, "BACK\n");
#else
    (void)br;
#endif
}

static void br_fwd_cb(lv_event_t *e) {
    (void)e;
    browser_ctx_t *br = g_br;
#if defined(__linux__)
    if (br && br->webkit_mode) br_send_cmd(br, "FWD\n");
#else
    (void)br;
#endif
}

static void br_reload_cb(lv_event_t *e) {
    (void)e;
    browser_ctx_t *br = g_br;
    if (!br) return;
#if defined(__linux__)
    if (br->webkit_mode) {
        br_send_cmd(br, br->last_loading ? "STOP\n" : "RELOAD\n");
        return;
    }
#endif
    if (br->url_ta) br_navigate(br, lv_textarea_get_text(br->url_ta));
}

static void br_url_event_cb(lv_event_t *e) {
    browser_ctx_t *br = g_br;
    if (!br) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_FOCUSED || code == LV_EVENT_CLICKED) {
        br->url_editing = 1;
        if (mobile_shell_is_active() && br->url_ta) {
            mobile_shell_kb_attach(br->url_ta);
        }
    } else if (code == LV_EVENT_DEFOCUSED) {
        br->url_editing = 0;
    } else if (code == LV_EVENT_READY) {
        br->url_editing = 0;
        if (mobile_shell_is_active()) mobile_shell_kb_hide();
        if (br->url_ta) {
            br_navigate(br, lv_textarea_get_text(br->url_ta));
        }
    }
}

static void br_kb_toggle_cb(lv_event_t *e) {
    (void)e;
    browser_ctx_t *br = g_br;
    if (!br || !br->web_kb_bar) return;
    int hidden = lv_obj_is_hidden(br->web_kb_bar) ? 1 : 0;
    if (hidden) {
        lv_obj_set_hidden(br->web_kb_bar, false);
        br->web_kb_prev[0] = '\0';
        if (br->web_kb_ta) lv_textarea_set_text(br->web_kb_ta, "");
        br_relayout(br->win);
        if (mobile_shell_is_active() && br->web_kb_ta) {
            mobile_shell_kb_attach(br->web_kb_ta);
        }
    } else {
        lv_obj_set_hidden(br->web_kb_bar, true);
        if (mobile_shell_is_active()) mobile_shell_kb_hide();
        br_relayout(br->win);
    }
}

static void br_web_kb_ta_cb(lv_event_t *e) {
    browser_ctx_t *br = g_br;
    if (!br || !br->web_kb_ta) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_FOCUSED || code == LV_EVENT_CLICKED) {
        if (mobile_shell_is_active()) mobile_shell_kb_attach(br->web_kb_ta);
    } else if (code == LV_EVENT_VALUE_CHANGED) {
#if defined(__linux__)
        if (!br->webkit_mode) return;
        const char *cur = lv_textarea_get_text(br->web_kb_ta);
        if (!cur) cur = "";
        size_t plen = strlen(br->web_kb_prev);
        size_t clen = strlen(cur);
        size_t common = 0;
        while (common < plen && common < clen && br->web_kb_prev[common] == cur[common]) {
            common++;
        }
        for (size_t i = common; i < plen; ) {
            unsigned char b = (unsigned char)br->web_kb_prev[i];
            i++;
            if ((b & 0xC0u) != 0x80u) {
                br_send_cmd(br, "KEY_SYM 0xff08\n");
            }
        }
        if (common < clen) {
            char cmd[512];
            snprintf(cmd, sizeof(cmd), "KEY_TEXT %s\n", cur + common);
            br_send_cmd(br, cmd);
        }
        br_str_copy(br->web_kb_prev, sizeof(br->web_kb_prev), cur);
#endif
    } else if (code == LV_EVENT_READY) {
#if defined(__linux__)
        if (br->webkit_mode) br_send_cmd(br, "KEY_SYM 0xff0d\n");
#endif
        br->web_kb_prev[0] = '\0';
        lv_textarea_set_text(br->web_kb_ta, "");
        if (mobile_shell_is_active()) mobile_shell_kb_hide();
        lv_obj_set_hidden(br->web_kb_bar, true);
        br_relayout(br->win);
    }
}

static void br_canvas_touch_cb(lv_event_t *e) {
    browser_ctx_t *br = g_br;
    if (!br || !br->canvas) return;
#if defined(__linux__)
    if (!br->webkit_mode || br->wk_cmd_fd < 0) return;

    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t pt = { 0, 0 };
    if (indev) lv_indev_get_point(indev, &pt);

    lv_area_t coords;
    lv_obj_get_coords(br->canvas, &coords);
    int lx = (int)(pt.x - coords.x1);
    int ly = (int)(pt.y - coords.y1);
    if (lx < 0) lx = 0;
    if (ly < 0) ly = 0;
    if (lx >= br->cv_w) lx = br->cv_w - 1;
    if (ly >= br->cv_h) ly = br->cv_h - 1;

    if (code == LV_EVENT_PRESSED) {
        if (br->url_editing) {
            br->url_editing = 0;
            if (mobile_shell_is_active()) mobile_shell_kb_hide();
        }
        br->touch_down = 1;
        br->touch_dragging = 0;
        br->touch_x0 = lx;
        br->touch_y0 = ly;
        br->touch_last_y = ly;
    } else if (code == LV_EVENT_PRESSING) {
        if (!br->touch_down) return;
        int dx_tot = lx - br->touch_x0;
        int dy_tot = ly - br->touch_y0;
        if (dx_tot < 0) dx_tot = -dx_tot;
        if (dy_tot < 0) dy_tot = -dy_tot;
        if (!br->touch_dragging && (dx_tot > 8 || dy_tot > 8)) {
            br->touch_dragging = 1;
        }
        if (br->touch_dragging) {
            int dy = ly - br->touch_last_y;
            uint32_t now = br_ticks_ms(br);
            if (dy != 0 && (now - br->last_scroll_ms >= 24u || abs(dy) >= 12)) {
                char cmd[64];
                snprintf(cmd, sizeof(cmd), "SCROLL %d %d %d\n", lx, ly, dy);
                br_send_cmd(br, cmd);
                br->touch_last_y = ly;
                br->last_scroll_ms = now;
            }
        }
    } else if (code == LV_EVENT_RELEASED) {
        if (!br->touch_down) return;
        int was_drag = br->touch_dragging;
        br->touch_down = 0;
        br->touch_dragging = 0;
        if (!was_drag) {
            char cmd[64];
            snprintf(cmd, sizeof(cmd), "TAP %d %d\n", lx, ly);
            br_send_cmd(br, cmd);
        }
    } else if (code == LV_EVENT_PRESS_LOST) {
        br->touch_down = 0;
        br->touch_dragging = 0;
    }
#else
    (void)e;
#endif
}

static void br_poll_timer_cb(lv_timer_t *t) {
    (void)t;
    browser_ctx_t *br = g_br;
    if (!br) return;

#if defined(__linux__)
    if (!br->webkit_mode || !br->shm) return;

    /* Check if child process exited unexpectedly */
    if (br->wk_pid > 0) {
        int st = 0;
        if (waitpid(br->wk_pid, &st, WNOHANG) == br->wk_pid) {
            br->wk_pid = -1;
            br->webkit_mode = 0;
            br->fallback_mode = 1;
            br_stop_webkit(br);
            br_fallback_show_home(br);
            return;
        }
    }

    br_awk_shm_t *shm = br->shm;
    if (shm->magic != BR_SHM_MAGIC) return;

    uint32_t seq = shm->seq;
    if (seq == br->last_seq) return;
    br->last_seq = seq;

    if (shm->ready && br->status_banner && !lv_obj_is_hidden(br->status_banner)) {
        lv_obj_set_hidden(br->status_banner, true);
    } else if (!shm->ready && br->status_lbl && strcmp(br->last_status, shm->status_msg) != 0) {
        br_str_copy(br->last_status, sizeof(br->last_status), shm->status_msg);
        lv_label_set_text(br->status_lbl, br->last_status);
    }

    if (shm->loading != (uint32_t)br->last_loading) {
        br->last_loading = (int)shm->loading;
        if (br->lbl_reload) {
            lv_label_set_text(br->lbl_reload, br->last_loading ? "✕" : "↻");
        }
        if (br->prog_bar) {
            lv_obj_set_hidden(br->prog_bar, br->last_loading ? false : true);
        }
    }
    if (br->prog_bar && shm->progress_pct != br->last_pct) {
        br->last_pct = shm->progress_pct;
        lv_bar_set_value(br->prog_bar, (int32_t)br->last_pct, LV_ANIM_OFF);
    }

    if (!br->url_editing && shm->url[0] && strcmp(br->last_url, shm->url) != 0) {
        br_str_copy(br->last_url, sizeof(br->last_url), shm->url);
        if (br->url_ta) lv_textarea_set_text(br->url_ta, br->last_url);
    }

    if (br->btn_back) {
        lv_obj_set_style_text_opa(br->btn_back, shm->can_back ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (br->btn_fwd) {
        lv_obj_set_style_text_opa(br->btn_fwd, shm->can_forward ? LV_OPA_COVER : LV_OPA_40, 0);
    }

    if (shm->ready && br->canvas && br->cv_buf && shm->width > 0 && shm->height > 0) {
        uint32_t copy_w = shm->width < (uint32_t)br->cv_w ? shm->width : (uint32_t)br->cv_w;
        uint32_t copy_h = shm->height < (uint32_t)br->cv_h ? shm->height : (uint32_t)br->cv_h;
        for (uint32_t y = 0; y < copy_h; y++) {
            memcpy(br->cv_buf + (size_t)y * (size_t)br->cv_w,
                   shm->pixels + (size_t)y * (size_t)shm->width,
                   (size_t)copy_w * 4u);
        }
        lv_obj_invalidate(br->canvas);
    }
#endif
}

static void br_quick_card_cb(lv_event_t *e) {
    const char *url = (const char *)lv_event_get_user_data(e);
    if (g_br && url) {
        br_navigate(g_br, url);
    }
}

static void br_del_cb(lv_event_t *e) {
    (void)e;
    browser_ctx_t *br = g_br;
    if (!br) return;
    g_br = NULL;
    if (br->poll_timer) {
        lv_timer_delete(br->poll_timer);
        br->poll_timer = NULL;
    }
#if defined(__linux__)
    br_stop_webkit(br);
#endif
    if (br->cv_buf) {
        free(br->cv_buf);
        br->cv_buf = NULL;
    }
    free(br);
}

static lv_obj_t *br_make_nav_btn(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, lv_obj_t **lbl_out) {
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, br_dp(34), br_dp(34));
    lv_obj_set_style_bg_color(b, lv_color_hex(0x162238), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, br_dp(10), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x283854), 0);
    lv_obj_set_clickable(b, true);
    lv_obj_set_scrollable(b, false);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(0xF1F5F9), 0);
    lv_obj_set_style_text_font(l, br_font(br_dp(14)), 0);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static int desktop_webkit_present(asi_t *asi) {
    if (!asi || !asi->fs) return 0;
    asi_stat_t wst;
    if (asi->fs->stat && asi->fs->stat("C:/webkit.wlf", &wst) == 0 &&
        !wst.is_dir && wst.size >= 64u)
        return 1;
    if (asi->fs->find && asi->fs->find(0, "C:/webkit.wlf") != 0)
        return 1;
    return 0;
}

void app_entry(lv_obj_t *win, asi_t *asi) {
#if !defined(__linux__)
    /* Desktop / Ring-3 WPE WebKit path (x86_64 / aarch64) — .wlf only */
    if (asi && asi->posix && asi->posix->spawn_elf_path && desktop_webkit_present(asi)) {
        char *wk_argv[2] = { "/webkit.wlf", 0 };
        if (asi->posix->spawn_elf_path("/webkit.wlf", wk_argv, 1) >= 0) {
            lv_obj_t *ok = lv_label_create(win);
            lv_label_set_text(ok, "Arctian Tarayıcısı başlatılıyor...");
            lv_obj_set_style_text_color(ok, lv_color_hex(ADL_TEXT), 0);
            lv_obj_set_style_text_font(ok, adl_font(), 0);
            lv_obj_center(ok);
            return;
        }
    }
#endif

    browser_ctx_t *br = (browser_ctx_t *)calloc(1, sizeof(browser_ctx_t));
    if (!br) return;
    br->asi = asi;
    br->win = win;
#if defined(__linux__)
    br->wk_pid = -1;
    br->wk_cmd_fd = -1;
    br->shm_fd = -1;
#endif
    g_br = br;

    lv_obj_set_scrollable(win, false);
    if (mobile_shell_is_active()) {
        lv_obj_set_user_flag(win, 4, true);
    }

    br->root = lv_obj_create(win);
    lv_obj_remove_style_all(br->root);
    lv_obj_set_style_bg_color(br->root, lv_color_hex(0x090F1E), 0);
    lv_obj_set_style_bg_opa(br->root, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(br->root, false);

    /* Top Navigation Bar (Arctian OS Mobile) */
    br->toolbar = lv_obj_create(br->root);
    lv_obj_remove_style_all(br->toolbar);
    lv_obj_set_style_bg_color(br->toolbar, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(br->toolbar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(br->toolbar, br_dp(6), 0);
    lv_obj_set_style_pad_right(br->toolbar, br_dp(6), 0);
    lv_obj_set_style_pad_gap(br->toolbar, br_dp(5), 0);
    lv_obj_set_flex_flow(br->toolbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(br->toolbar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(br->toolbar, false);

    br->btn_back = br_make_nav_btn(br->toolbar, "<", br_back_cb, NULL);
    br->btn_fwd = br_make_nav_btn(br->toolbar, ">", br_fwd_cb, NULL);
    br->btn_reload = br_make_nav_btn(br->toolbar, "↻", br_reload_cb, &br->lbl_reload);

    br->url_ta = lv_textarea_create(br->toolbar);
    lv_textarea_set_one_line(br->url_ta, true);
    lv_textarea_set_placeholder_text(br->url_ta, "URL veya arama...");
    lv_textarea_set_text(br->url_ta, "arctian://home");
    lv_obj_set_flex_grow(br->url_ta, 1);
    lv_obj_set_height(br->url_ta, br_dp(34));
    lv_obj_set_style_bg_color(br->url_ta, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_bg_opa(br->url_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(br->url_ta, 1, 0);
    lv_obj_set_style_border_color(br->url_ta, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(br->url_ta, br_dp(12), 0);
    lv_obj_set_style_text_color(br->url_ta, lv_color_hex(0xF8FAFC), 0);
    lv_obj_set_style_text_font(br->url_ta, br_font(br_dp(12)), 0);
    lv_obj_set_style_pad_top(br->url_ta, br_dp(7), 0);
    lv_obj_set_style_pad_bottom(br->url_ta, br_dp(6), 0);
    lv_obj_set_style_pad_left(br->url_ta, br_dp(10), 0);
    lv_obj_set_style_pad_right(br->url_ta, br_dp(10), 0);
    lv_obj_add_event_cb(br->url_ta, br_url_event_cb, LV_EVENT_ALL, NULL);

    br->btn_kb = br_make_nav_btn(br->toolbar, "KB", br_kb_toggle_cb, NULL);

    /* Loading progress bar */
    br->prog_bar = lv_bar_create(br->root);
    lv_bar_set_range(br->prog_bar, 0, 100);
    lv_bar_set_value(br->prog_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(br->prog_bar, lv_color_hex(0x1E293B), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(br->prog_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(br->prog_bar, lv_color_hex(0x38BDF8), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(br->prog_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(br->prog_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(br->prog_bar, 0, LV_PART_INDICATOR);
    lv_obj_set_hidden(br->prog_bar, true);

    /* Optional page text-input bar for typing inside webpage forms */
    br->web_kb_bar = lv_obj_create(br->root);
    lv_obj_remove_style_all(br->web_kb_bar);
    lv_obj_set_style_bg_color(br->web_kb_bar, lv_color_hex(0x131E34), 0);
    lv_obj_set_style_bg_opa(br->web_kb_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(br->web_kb_bar, br_dp(8), 0);
    lv_obj_set_style_pad_right(br->web_kb_bar, br_dp(8), 0);
    lv_obj_set_flex_flow(br->web_kb_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(br->web_kb_bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_hidden(br->web_kb_bar, true);

    br->web_kb_ta = lv_textarea_create(br->web_kb_bar);
    lv_textarea_set_one_line(br->web_kb_ta, true);
    lv_textarea_set_placeholder_text(br->web_kb_ta, "Sayfa alanına yazın (Enter = Gönder)...");
    lv_obj_set_flex_grow(br->web_kb_ta, 1);
    lv_obj_set_height(br->web_kb_ta, br_dp(32));
    lv_obj_set_style_bg_color(br->web_kb_ta, lv_color_hex(0x0B1220), 0);
    lv_obj_set_style_bg_opa(br->web_kb_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(br->web_kb_ta, 1, 0);
    lv_obj_set_style_border_color(br->web_kb_ta, lv_color_hex(0x38BDF8), 0);
    lv_obj_set_style_radius(br->web_kb_ta, br_dp(8), 0);
    lv_obj_set_style_text_color(br->web_kb_ta, lv_color_hex(0xF8FAFC), 0);
    lv_obj_set_style_text_font(br->web_kb_ta, br_font(br_dp(12)), 0);
    lv_obj_add_event_cb(br->web_kb_ta, br_web_kb_ta_cb, LV_EVENT_ALL, NULL);

    /* Viewport container */
    br->vp_wrap = lv_obj_create(br->root);
    lv_obj_remove_style_all(br->vp_wrap);
    lv_obj_set_style_bg_color(br->vp_wrap, lv_color_hex(0x090F1E), 0);
    lv_obj_set_style_bg_opa(br->vp_wrap, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(br->vp_wrap, false);

    br->canvas = lv_canvas_create(br->vp_wrap);
    lv_obj_set_pos(br->canvas, 0, 0);
    lv_obj_set_clickable(br->canvas, true);
    lv_obj_set_scrollable(br->canvas, false);
    lv_obj_add_event_cb(br->canvas, br_canvas_touch_cb, LV_EVENT_ALL, NULL);

    /* Splash / Startup banner over canvas while WebKit2GTK warms up */
    br->status_banner = lv_obj_create(br->vp_wrap);
    lv_obj_remove_style_all(br->status_banner);
    lv_obj_set_size(br->status_banner, br_dp(300), LV_SIZE_CONTENT);
    lv_obj_center(br->status_banner);
    lv_obj_set_style_bg_color(br->status_banner, lv_color_hex(0x111C33), 0);
    lv_obj_set_style_bg_opa(br->status_banner, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(br->status_banner, 1, 0);
    lv_obj_set_style_border_color(br->status_banner, lv_color_hex(0x38BDF8), 0);
    lv_obj_set_style_radius(br->status_banner, br_dp(14), 0);
    lv_obj_set_style_pad_all(br->status_banner, br_dp(16), 0);
    lv_obj_set_clickable(br->status_banner, false);

    br->status_lbl = lv_label_create(br->status_banner);
    lv_label_set_text(br->status_lbl, "Arctian Tarayıcısı\nWebKit2GTK başlatılıyor...");
    lv_label_set_long_mode(br->status_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(br->status_lbl, br_dp(264));
    lv_obj_set_style_text_align(br->status_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(br->status_lbl, lv_color_hex(0xF8FAFC), 0);
    lv_obj_set_style_text_font(br->status_lbl, br_font(br_dp(13)), 0);
    lv_obj_center(br->status_lbl);

    /* Fallback panel (used only if WebKit binary is unavailable) */
    br->fb_panel = lv_obj_create(br->vp_wrap);
    lv_obj_remove_style_all(br->fb_panel);
    lv_obj_set_style_bg_color(br->fb_panel, lv_color_hex(0x090F1E), 0);
    lv_obj_set_style_bg_opa(br->fb_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(br->fb_panel, br_dp(14), 0);
    lv_obj_set_style_pad_gap(br->fb_panel, br_dp(10), 0);
    lv_obj_set_flex_flow(br->fb_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(br->fb_panel, true);
    lv_obj_set_hidden(br->fb_panel, true);

    lv_obj_t *qrow = lv_obj_create(br->fb_panel);
    lv_obj_remove_style_all(qrow);
    lv_obj_set_size(qrow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(qrow, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(qrow, br_dp(8), 0);
    static const char *const k_qnames[] = { "GitHub", "DuckDuckGo", "Vikipedi", "Example" };
    static const char *const k_qurls[] = {
        "https://github.com",
        "https://duckduckgo.com",
        "https://tr.wikipedia.org",
        "https://example.com"
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *qb = lv_obj_create(qrow);
        lv_obj_remove_style_all(qb);
        lv_obj_set_size(qb, LV_SIZE_CONTENT, br_dp(32));
        lv_obj_set_style_bg_color(qb, lv_color_hex(0x162238), 0);
        lv_obj_set_style_bg_opa(qb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(qb, 1, 0);
        lv_obj_set_style_border_color(qb, lv_color_hex(0x38BDF8), 0);
        lv_obj_set_style_radius(qb, br_dp(10), 0);
        lv_obj_set_style_pad_left(qb, br_dp(12), 0);
        lv_obj_set_style_pad_right(qb, br_dp(12), 0);
        lv_obj_set_clickable(qb, true);
        lv_obj_t *ql = lv_label_create(qb);
        lv_label_set_text(ql, k_qnames[i]);
        lv_obj_set_style_text_color(ql, lv_color_hex(0x38BDF8), 0);
        lv_obj_set_style_text_font(ql, br_font(br_dp(12)), 0);
        lv_obj_center(ql);
        lv_obj_add_event_cb(qb, br_quick_card_cb, LV_EVENT_CLICKED, (void *)k_qurls[i]);
    }

    br->fb_body_lbl = lv_label_create(br->fb_panel);
    lv_obj_set_width(br->fb_body_lbl, LV_PCT(100));
    lv_label_set_long_mode(br->fb_body_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(br->fb_body_lbl, lv_color_hex(0xE2E8F0), 0);
    lv_obj_set_style_text_font(br->fb_body_lbl, br_font(br_dp(13)), 0);

    br_relayout(win);
    arctian_shell_set_relayout(win, br_relayout);
    lv_obj_add_event_cb(win, br_del_cb, LV_EVENT_DELETE, NULL);

    if (desktop_webkit_present(asi)) {
        /* unused on linux; keeps helper referenced cleanly */
    }

#if defined(__linux__)
    if (br_start_webkit(br, "arctian://home") == 0) {
        br->poll_timer = lv_timer_create(br_poll_timer_cb, 35, br);
    } else {
        br->fallback_mode = 1;
        br_fallback_show_home(br);
    }
#else
    br->fallback_mode = 1;
    br_fallback_show_home(br);
#endif
}
