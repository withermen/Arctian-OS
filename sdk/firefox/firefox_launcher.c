/* Firefox Self-Extracting Launcher (Ring-3 Static ELF64) for Arctian OS (x86_64 & aarch64)
 *
 * Single-file AppImage-style launcher embedded inside firefox.wlf / firefox-aarch64.wlf:
 *   1. On first run (missing /opt/firefox/.ready_161):
 *      - Locates the embedded "ARCFX1\0\0" trailer in its own .wlf file
 *      - Opens a dark Arctian UI progress window
 *      - Streams embedded firefox_bundle.tar.gz to /tmp/firefox_bundle.tar.gz
 *      - Extracts it into /opt/firefox via /apps/busybox.wlf tar -xzf
 *      - Ensures /lib/ld-musl-<arch>.so.1 exists
 *      - Writes /opt/firefox/.ready_161
 *   2. Launches /opt/firefox/usr/bin/arctian-wayland if wayland-0 is inactive
 *   3. Sets Wayland/GTK3/Firefox environment variables and execve's
 *      /opt/firefox/usr/lib/firefox/firefox
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "arctian_ui.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#define WAYLAND_RUNTIME_DIR "/run/user/1000"
#define WAYLAND_SOCKET_NAME "wayland-0"
#define WAYLAND_SOCKET_PATH WAYLAND_RUNTIME_DIR "/" WAYLAND_SOCKET_NAME

#define OPT_FIREFOX_DIR     "/opt/firefox"
#define FIREFOX_HOME_DIR    OPT_FIREFOX_DIR "/home"
#define READY_MARKER_PATH   OPT_FIREFOX_DIR "/.ready_161"
#define TMP_TAR_PATH        "/tmp/firefox_bundle.tar.gz"
#define BUNDLED_WAYLAND_BIN OPT_FIREFOX_DIR "/usr/bin/arctian-wayland"
#define FALLBACK_WAYLAND    "/apps/arctian-wayland.wlf"
#define FIREFOX_BIN         OPT_FIREFOX_DIR "/usr/lib/firefox/firefox"

#if defined(__aarch64__)
#define FIREFOX_WLF_NAME      "firefox-aarch64.wlf"
#define BUNDLED_LD_MUSL       OPT_FIREFOX_DIR "/lib/ld-musl-aarch64.so.1"
#define SYSTEM_LD_MUSL        "/lib/ld-musl-aarch64.so.1"
#define SYSTEM_LIBC_MUSL      "/lib/libc.musl-aarch64.so.1"
#define BUNDLED_LD_PATH_CFG   OPT_FIREFOX_DIR "/etc/ld-musl-aarch64.path"
#define SYSTEM_LD_PATH_CFG    "/etc/ld-musl-aarch64.path"
#define FALLBACK_WAYLAND_ALT  "/apps/arctian-wayland-aarch64.wlf"
#define FALLBACK_BUSYBOX_ALT  "/apps/busybox-aarch64.wlf"
#define FALLBACK_BUSYBOX_CALT "C:/apps/busybox-aarch64.wlf"
#else
#define FIREFOX_WLF_NAME      "firefox.wlf"
#define BUNDLED_LD_MUSL       OPT_FIREFOX_DIR "/lib/ld-musl-x86_64.so.1"
#define SYSTEM_LD_MUSL        "/lib/ld-musl-x86_64.so.1"
#define SYSTEM_LIBC_MUSL      "/lib/libc.musl-x86_64.so.1"
#define BUNDLED_LD_PATH_CFG   OPT_FIREFOX_DIR "/etc/ld-musl-x86_64.path"
#define SYSTEM_LD_PATH_CFG    "/etc/ld-musl-x86_64.path"
#endif

#define ARCFX_MAGIC         "ARCFX1\0\0"
#define WLF_SIG_MAGIC       "ASG1"
#define WLF_SIG_TRAILER_SZ  260u /* "ASG1" (4) + RSA-2048 (256) */

#define STREAM_CHUNK_SZ     (256u * 1024u)
#define STREAM_CHUNK_FALLBK (64u * 1024u)

#define PROG_WIN_W          520u
#define PROG_WIN_H          216u
#define COL_FX_ORANGE       0xFFFF7139u
#define COL_FX_PURPLE       0xFF9059FFu

typedef struct __attribute__((packed)) {
    char     magic[8];
    uint64_t tar_offset;
    uint64_t tar_size;
} arcfx_trailer_t;

_Static_assert(sizeof(arcfx_trailer_t) == 24, "arcfx_trailer_t must be 24 bytes");

/* ---- Filesystem & I/O Helpers ---- */

static int ensure_dir(const char *path, mode_t mode) {
    char buf[512];
    size_t len = strlen(path);
    if (len == 0 || len >= sizeof(buf)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(buf, path, len + 1);

    for (size_t i = 1; i < len; i++) {
        if (buf[i] == '/') {
            buf[i] = '\0';
            if (buf[0] != '\0' && mkdir(buf, mode) != 0 && errno != EEXIST) {
                return -1;
            }
            buf[i] = '/';
        }
    }
    if (mkdir(buf, mode) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static ssize_t pread_full(int fd, void *buf, size_t len, uint64_t off) {
    uint8_t *dst = (uint8_t *)buf;
    size_t done = 0;
    if (lseek(fd, (off_t)off, SEEK_SET) < 0) {
        return -1;
    }
    while (done < len) {
        ssize_t n = read(fd, dst + done, len - done);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) break;
        done += (size_t)n;
    }
    return (ssize_t)done;
}

static int write_full(int fd, const void *buf, size_t len) {
    const uint8_t *src = (const uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, src + done, len - done);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) {
            errno = EIO;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int copy_file(const char *src_path, const char *dst_path, mode_t mode) {
    int in_fd = open(src_path, O_RDONLY);
    if (in_fd < 0) return -1;

    int out_fd = open(dst_path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (out_fd < 0) {
        close(in_fd);
        return -1;
    }

    uint8_t buf[32768];
    int rc = 0;
    for (;;) {
        ssize_t n = read(in_fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            rc = -1;
            break;
        }
        if (n == 0) break;
        if (write_full(out_fd, buf, (size_t)n) != 0) {
            rc = -1;
            break;
        }
    }

    close(out_fd);
    close(in_fd);
    if (rc == 0) {
        chmod(dst_path, mode);
    } else {
        unlink(dst_path);
    }
    return rc;
}

/* ---- Progress Window UI (arctian_ui.h) ---- */

static void draw_progress_ui(aui_win_t *win, int has_ui, int pct,
                             const char *status, const char *detail, int is_error) {
    if (!has_ui || !win || !win->open) return;

    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    aui_clear(win, AUI_COL_BG);

    /* Main card */
    int32_t cx = 16, cy = 14;
    int32_t cw = (int32_t)win->w - 32;
    int32_t ch = (int32_t)win->h - 28;
    aui_fill_round_rect(win, cx, cy, cw, ch, 10, AUI_COL_SURFACE);
    aui_draw_round_rect(win, cx, cy, cw, ch, 10, AUI_COL_BORDER);

    /* Firefox badge */
    aui_fill_round_rect(win, cx + 18, cy + 18, 42, 42, 10,
                        is_error ? AUI_COL_RED : COL_FX_ORANGE);
    aui_draw_round_rect(win, cx + 18, cy + 18, 42, 42, 10,
                        is_error ? AUI_COL_RED : COL_FX_PURPLE);
    aui_draw_text(win, cx + 31, cy + 31, "FX", AUI_COL_WHITE);

    /* Header & subtitle */
    aui_draw_text(win, cx + 74, cy + 20,
                  "Firefox 161.0.1 (Türkçe)", AUI_COL_TEXT);
    aui_draw_text(win, cx + 74, cy + 42,
                  "İlk açılış hazırlanıyor...",
                  AUI_COL_TEXT_DIM);

    /* Divider */
    aui_draw_hline(win, cx + 18, cy + 74, cw - 36, AUI_COL_BORDER);

    /* Status & percentage */
    aui_draw_text_clipped(win, cx + 18, cy + 88, cw - 92,
                          status ? status : "",
                          is_error ? AUI_COL_RED : AUI_COL_TEXT);

    char pct_buf[16];
    snprintf(pct_buf, sizeof(pct_buf), "%3d%%", pct);
    aui_draw_text(win, cx + cw - 54, cy + 88, pct_buf,
                  is_error ? AUI_COL_RED : COL_FX_ORANGE);

    /* Progress bar track */
    int32_t bx = cx + 18;
    int32_t by = cy + 116;
    int32_t bw = cw - 36;
    int32_t bh = 18;
    aui_fill_round_rect(win, bx, by, bw, bh, 6, AUI_COL_SURFACE2);
    aui_draw_round_rect(win, bx, by, bw, bh, 6, AUI_COL_BORDER);

    if (pct > 0) {
        int32_t fill_w = (bw * pct) / 100;
        if (fill_w < 10 && pct > 0) fill_w = 10;
        if (fill_w > bw) fill_w = bw;
        uint32_t fill_col = is_error ? AUI_COL_RED
                            : ((pct >= 100) ? AUI_COL_GREEN : COL_FX_ORANGE);
        aui_fill_round_rect(win, bx + 1, by + 1, fill_w - 2, bh - 2, 5, fill_col);
    }

    /* Detail line */
    aui_draw_text_clipped(win, cx + 18, cy + 148, cw - 36,
                          detail ? detail : "", AUI_COL_TEXT_MUTED);

    aui_present(win);
}

static void pump_ui_events(aui_win_t *win, int has_ui) {
    if (!has_ui || !win || !win->open) return;
    arctian_gfx_event_t ev;
    while (aui_poll(win, &ev, 0) > 0) {
        if (!win->open) break;
    }
}

/* ---- Embedded Bundle Locator & Extractor ---- */

static int try_read_trailer_at(int fd, uint64_t off, uint64_t file_size,
                                 uint64_t *tar_off_out, uint64_t *tar_sz_out) {
    arcfx_trailer_t tr;
    if (pread_full(fd, &tr, sizeof(tr), off) != (ssize_t)sizeof(tr)) {
        return 0;
    }
    if (memcmp(tr.magic, ARCFX_MAGIC, 8) != 0) {
        return 0;
    }
    if (tr.tar_size == 0 || tr.tar_offset > file_size ||
        tr.tar_size > file_size - tr.tar_offset) {
        return 0;
    }
    uint8_t gz[2] = { 0, 0 };
    if (pread_full(fd, gz, 2, tr.tar_offset) != 2) {
        return 0;
    }
    if (gz[0] != 0x1Fu || gz[1] != 0x8Bu) {
        return 0;
    }
    *tar_off_out = tr.tar_offset;
    *tar_sz_out = tr.tar_size;
    return 1;
}

static int find_embedded_tar(int fd, uint64_t *tar_off_out, uint64_t *tar_sz_out) {
    off_t end = lseek(fd, 0, SEEK_END);
    if (end < (off_t)sizeof(arcfx_trailer_t)) {
        return 0;
    }
    uint64_t file_size = (uint64_t)end;

    /* Signed .wlf places ASG1 + 256B RSA-2048 signature at EOF */
    if (file_size >= (uint64_t)(WLF_SIG_TRAILER_SZ + sizeof(arcfx_trailer_t))) {
        char sig_magic[4];
        if (pread_full(fd, sig_magic, 4, file_size - WLF_SIG_TRAILER_SZ) == 4 &&
            memcmp(sig_magic, WLF_SIG_MAGIC, 4) == 0) {
            if (try_read_trailer_at(fd,
                                    file_size - WLF_SIG_TRAILER_SZ - sizeof(arcfx_trailer_t),
                                    file_size, tar_off_out, tar_sz_out)) {
                return 1;
            }
        }
    }

    /* Unsigned .wlf / raw combined image places ARCFX1 trailer directly at EOF */
    return try_read_trailer_at(fd, file_size - sizeof(arcfx_trailer_t),
                               file_size, tar_off_out, tar_sz_out);
}

static int open_self_wlf(int argc, char **argv,
                         uint64_t *tar_off_out, uint64_t *tar_sz_out) {
    const char *candidates[10];
    int n = 0;

    candidates[n++] = "/proc/self/exe";
    if (argc > 0 && argv && argv[0] && argv[0][0]) {
        candidates[n++] = argv[0];
    }
#if defined(__aarch64__)
    candidates[n++] = "/apps/firefox-aarch64.wlf";
    candidates[n++] = "C:/apps/firefox-aarch64.wlf";
    candidates[n++] = "/apps/firefox.wlf";
    candidates[n++] = "C:/apps/firefox.wlf";
    candidates[n++] = "/indirilenler/firefox-aarch64.wlf";
    candidates[n++] = "/indirilenler/firefox.wlf";
    candidates[n++] = "/belgeler/firefox-aarch64.wlf";
    candidates[n++] = "/belgeler/firefox.wlf";
#else
    candidates[n++] = "/apps/firefox.wlf";
    candidates[n++] = "C:/apps/firefox.wlf";
    candidates[n++] = "/indirilenler/firefox.wlf";
    candidates[n++] = "/belgeler/firefox.wlf";
#endif

    for (int i = 0; i < n; i++) {
        int fd = open(candidates[i], O_RDONLY);
        if (fd < 0) continue;
        if (find_embedded_tar(fd, tar_off_out, tar_sz_out)) {
            return fd;
        }
        close(fd);
    }
    return -1;
}

static int run_tar_extract(aui_win_t *win, int has_ui) {
    pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        char *bb_argv[] = {
            "busybox", "tar", "-xzf", TMP_TAR_PATH, "-C", OPT_FIREFOX_DIR, NULL
        };
#if defined(__aarch64__)
        execve(FALLBACK_BUSYBOX_ALT, bb_argv, environ);
        execve(FALLBACK_BUSYBOX_CALT, bb_argv, environ);
#endif
        execve("/apps/busybox.wlf", bb_argv, environ);
        execve("C:/apps/busybox.wlf", bb_argv, environ);
        execve("/bin/busybox", bb_argv, environ);

        char *tar_argv[] = {
            "tar", "-xzf", TMP_TAR_PATH, "-C", OPT_FIREFOX_DIR, NULL
        };
        execve("/bin/tar", tar_argv, environ);
        execve("/usr/bin/tar", tar_argv, environ);
        _exit(127);
    }

    uint64_t t0 = aui_now_ms();
    int last_pct = 45;
    int status = 0;
    for (;;) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            break;
        }
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }

        pump_ui_events(win, has_ui);
        uint64_t elapsed = aui_now_ms() - t0;
        /* Smoothly advance from 45% to 92% over ~15s while tar extracts */
        int pct = 45 + (int)((elapsed * 47u) / 15000u);
        if (pct > 92) pct = 92;
        if (pct != last_pct) {
            last_pct = pct;
            draw_progress_ui(win, has_ui, pct,
                             "Firefox ve GTK3/Wayland dosyaları açılıyor...",
                             "Hedef: " OPT_FIREFOX_DIR, 0);
        }
        usleep(30000);
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return -1;
    }
    return 0;
}

static void ensure_musl_loader(void) {
    struct stat st;
    ensure_dir("/lib", 0755);

    if (stat(SYSTEM_LD_MUSL, &st) != 0) {
        copy_file(BUNDLED_LD_MUSL, SYSTEM_LD_MUSL, 0755);
    }
    if (stat(SYSTEM_LIBC_MUSL, &st) != 0) {
        if (symlink(SYSTEM_LD_MUSL, SYSTEM_LIBC_MUSL) != 0) {
            copy_file(BUNDLED_LD_MUSL, SYSTEM_LIBC_MUSL, 0755);
        }
    }
    if (stat(SYSTEM_LD_PATH_CFG, &st) != 0) {
        ensure_dir("/etc", 0755);
        copy_file(BUNDLED_LD_PATH_CFG, SYSTEM_LD_PATH_CFG, 0644);
    }
}

static int install_embedded_runtime_if_needed(int argc, char **argv) {
    struct stat st;
    if (stat(READY_MARKER_PATH, &st) == 0 && stat(FIREFOX_BIN, &st) == 0) {
        ensure_musl_loader();
        return 0;
    }

    aui_win_t win;
    int has_ui = (aui_open(&win,
                           "Firefox 161 — İlk Açılış Hazırlanıyor...",
                           PROG_WIN_W, PROG_WIN_H) == 0);

    draw_progress_ui(&win, has_ui, 2,
                     "Gömülü Firefox paketi doğrulanıyor...",
                     "Tek dosyalık .wlf arşivi okunuyor", 0);

    uint64_t tar_off = 0, tar_sz = 0;
    int self_fd = open_self_wlf(argc, argv, &tar_off, &tar_sz);
    if (self_fd < 0) {
        fprintf(stderr, "[firefox_launcher] ARCFX1 embedded runtime not found!\n");
        draw_progress_ui(&win, has_ui, 100,
                         "Hata: Gömülü Firefox arşivi bulunamadı!",
                         FIREFOX_WLF_NAME " içinde ARCFX1 bloğu eksik", 1);
        if (has_ui) {
            usleep(2500000);
            aui_close(&win);
        }
        return -1;
    }

    ensure_dir("/tmp", 0777);
    ensure_dir(OPT_FIREFOX_DIR, 0755);

    int out_fd = open(TMP_TAR_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out_fd < 0) {
        fprintf(stderr, "[firefox_launcher] open(%s): %s\n", TMP_TAR_PATH, strerror(errno));
        close(self_fd);
        if (has_ui) aui_close(&win);
        return -1;
    }

    size_t buf_sz = STREAM_CHUNK_SZ;
    uint8_t *buf = (uint8_t *)malloc(buf_sz);
    if (!buf) {
        buf_sz = STREAM_CHUNK_FALLBK;
        buf = (uint8_t *)malloc(buf_sz);
    }
    if (!buf) {
        close(out_fd);
        close(self_fd);
        if (has_ui) aui_close(&win);
        return -1;
    }

    if (lseek(self_fd, (off_t)tar_off, SEEK_SET) < 0) {
        free(buf);
        close(out_fd);
        close(self_fd);
        unlink(TMP_TAR_PATH);
        if (has_ui) aui_close(&win);
        return -1;
    }

    uint64_t written = 0;
    int last_pct = -1;
    int stream_err = 0;
    uint64_t total_mb = (tar_sz + (1024u * 1024u - 1u)) / (1024u * 1024u);

    while (written < tar_sz) {
        size_t want = buf_sz;
        if ((uint64_t)want > tar_sz - written) {
            want = (size_t)(tar_sz - written);
        }
        ssize_t got = read(self_fd, buf, want);
        if (got < 0) {
            if (errno == EINTR) continue;
            stream_err = 1;
            break;
        }
        if (got == 0) {
            stream_err = 1;
            break;
        }
        if (write_full(out_fd, buf, (size_t)got) != 0) {
            stream_err = 1;
            break;
        }
        written += (uint64_t)got;

        int pct = (int)((written * 45u) / tar_sz);
        if (pct != last_pct) {
            last_pct = pct;
            pump_ui_events(&win, has_ui);
            char det[96];
            uint64_t cur_mb = written / (1024u * 1024u);
            snprintf(det, sizeof(det), "%llu / %llu MiB aktarıldı -> %s",
                     (unsigned long long)cur_mb,
                     (unsigned long long)total_mb,
                     TMP_TAR_PATH);
            draw_progress_ui(&win, has_ui, pct,
                             "Gömülü Firefox paketi çıkarılıyor...",
                             det, 0);
        }
    }

    free(buf);
    close(out_fd);
    close(self_fd);

    if (stream_err) {
        unlink(TMP_TAR_PATH);
        draw_progress_ui(&win, has_ui, 45,
                         "Hata: Paket akışı başarısız oldu!",
                         "Disk alanını kontrol edin", 1);
        if (has_ui) {
            usleep(2500000);
            aui_close(&win);
        }
        return -1;
    }

    draw_progress_ui(&win, has_ui, 46,
                     "Firefox ve GTK3/Wayland dosyaları açılıyor...",
                     "Hedef: " OPT_FIREFOX_DIR, 0);

    if (run_tar_extract(&win, has_ui) != 0) {
        unlink(TMP_TAR_PATH);
        draw_progress_ui(&win, has_ui, 90,
                         "Hata: Arşiv açma (tar) başarısız oldu!",
                         "/apps/busybox.wlf tar -xzf çalıştırılamadı", 1);
        if (has_ui) {
            usleep(2500000);
            aui_close(&win);
        }
        return -1;
    }

    draw_progress_ui(&win, has_ui, 95,
                     "Dinamik bağlayıcı ve ortam ayarlanıyor...",
                     SYSTEM_LD_MUSL " kontrol ediliyor", 0);
    ensure_musl_loader();
    unlink(TMP_TAR_PATH);

    int mfd = open(READY_MARKER_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (mfd >= 0) {
        static const char marker[] = "161.0.1\n";
        (void)write_full(mfd, marker, sizeof(marker) - 1);
        close(mfd);
    }

    draw_progress_ui(&win, has_ui, 100,
                     "Hazır! Firefox 161.0.1 başlatılıyor...",
                     OPT_FIREFOX_DIR " kurulumu tamamlandı", 0);
    if (has_ui) {
        usleep(200000);
        aui_close(&win);
    }
    return 0;
}

/* ---- Wayland Compositor & Firefox Launch ---- */

static int wayland_socket_listening(const char *sock_path) {
    struct stat st;
    if (stat(sock_path, &st) != 0) {
        return 0;
    }

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return 1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(addr.sun_path)) {
        close(fd);
        return 0;
    }
    memcpy(addr.sun_path, sock_path, strlen(sock_path) + 1);

    int ok = (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    close(fd);
    return ok;
}

static void start_wayland_compositor_if_needed(void) {
    if (wayland_socket_listening(WAYLAND_SOCKET_PATH)) {
        return;
    }

    const char *comp_bin = NULL;
    struct stat st;
    if (stat(BUNDLED_WAYLAND_BIN, &st) == 0) {
        comp_bin = BUNDLED_WAYLAND_BIN;
#if defined(__aarch64__)
    } else if (stat(FALLBACK_WAYLAND_ALT, &st) == 0) {
        comp_bin = FALLBACK_WAYLAND_ALT;
#endif
    } else if (stat(FALLBACK_WAYLAND, &st) == 0) {
        comp_bin = FALLBACK_WAYLAND;
    } else {
        return;
    }

    pid_t pid = fork();
    if (pid == 0) {
        char *comp_argv[] = { (char *)comp_bin, NULL };
        execve(comp_bin, comp_argv, environ);
        _exit(127);
    }
    if (pid < 0) {
        return;
    }

    /* Wait up to 3 seconds (150 x 20ms) for the compositor socket to come up */
    for (int i = 0; i < 150; i++) {
        if (wayland_socket_listening(WAYLAND_SOCKET_PATH)) {
            break;
        }
        usleep(20000);
    }
}

static void detect_icu_data_dir(char *out, size_t out_sz) {
    static const char icu_base[] = OPT_FIREFOX_DIR "/usr/share/icu";
    DIR *dir = opendir(icu_base);
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char cand[512];
            int n = snprintf(cand, sizeof(cand), "%s/%s", icu_base, ent->d_name);
            if (n > 0 && (size_t)n < sizeof(cand)) {
                struct stat st;
                if (stat(cand, &st) == 0 && S_ISDIR(st.st_mode)) {
                    snprintf(out, out_sz, "%s", cand);
                    closedir(dir);
                    return;
                }
            }
        }
        closedir(dir);
    }
    snprintf(out, out_sz, "%s/78.3", icu_base);
}

typedef struct {
    const char *key;
    const char *val;
} ff_pref_t;

static const ff_pref_t k_ff_default_prefs[] = {
    { "webgl.force-enabled", "true" },
    { "webgl.disabled", "false" },
    { "gfx.webrender.software", "true" },
    { "toolkit.legacyUserProfileCustomizations.stylesheets", "true" },
};

#define FF_NUM_DEFAULT_PREFS (sizeof(k_ff_default_prefs) / sizeof(k_ff_default_prefs[0]))
#define FF_MAX_PREF_FILE_SZ  (1024u * 1024u)

static void ensure_js_prefs(const char *path, const char *fn_name) {
    char *existing = NULL;
    size_t existing_len = 0;

    int rfd = open(path, O_RDONLY);
    if (rfd >= 0) {
        struct stat st;
        if (fstat(rfd, &st) == 0 && st.st_size > 0) {
            if ((uint64_t)st.st_size > FF_MAX_PREF_FILE_SZ) {
                close(rfd);
                return;
            }
            existing = (char *)malloc((size_t)st.st_size + 1u);
            if (!existing) {
                close(rfd);
                return;
            }
            ssize_t got = pread_full(rfd, existing, (size_t)st.st_size, 0);
            if (got < 0) {
                free(existing);
                close(rfd);
                return;
            }
            existing_len = (size_t)got;
            existing[existing_len] = '\0';
        }
        close(rfd);
    }

    int missing[FF_NUM_DEFAULT_PREFS];
    int any_missing = 0;
    for (size_t i = 0; i < FF_NUM_DEFAULT_PREFS; i++) {
        char needle[128];
        snprintf(needle, sizeof(needle), "\"%s\"", k_ff_default_prefs[i].key);
        if (!existing || strstr(existing, needle) == NULL) {
            missing[i] = 1;
            any_missing = 1;
        } else {
            missing[i] = 0;
        }
    }

    if (!any_missing) {
        free(existing);
        return;
    }

    int wfd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (wfd < 0) {
        free(existing);
        return;
    }

    if (existing_len > 0) {
        if (write_full(wfd, existing, existing_len) != 0) {
            close(wfd);
            free(existing);
            return;
        }
        if (existing[existing_len - 1] != '\n') {
            (void)write_full(wfd, "\n", 1);
        }
    }

    for (size_t i = 0; i < FF_NUM_DEFAULT_PREFS; i++) {
        if (!missing[i]) continue;
        char line[256];
        int n = snprintf(line, sizeof(line), "%s(\"%s\", %s);\n",
                         fn_name, k_ff_default_prefs[i].key, k_ff_default_prefs[i].val);
        if (n > 0 && (size_t)n < sizeof(line)) {
            (void)write_full(wfd, line, (size_t)n);
        }
    }

    close(wfd);
    free(existing);
}

static void ensure_profile_user_js(const char *profile_dir) {
    if (!profile_dir || !profile_dir[0]) return;
    if (ensure_dir(profile_dir, 0755) != 0) return;

    char user_js[512];
    int n = snprintf(user_js, sizeof(user_js), "%s/user.js", profile_dir);
    if (n > 0 && (size_t)n < sizeof(user_js)) {
        ensure_js_prefs(user_js, "user_pref");
    }
}

static void ensure_default_profile(const char *mozilla_ff_dir) {
    char def_prof[512];
    int n = snprintf(def_prof, sizeof(def_prof), "%s/arctian.default", mozilla_ff_dir);
    if (n > 0 && (size_t)n < sizeof(def_prof)) {
        ensure_profile_user_js(def_prof);
    }

    char ini_path[512];
    n = snprintf(ini_path, sizeof(ini_path), "%s/profiles.ini", mozilla_ff_dir);
    if (n <= 0 || (size_t)n >= sizeof(ini_path)) return;

    struct stat st;
    if (stat(ini_path, &st) == 0) return;

    int fd = open(ini_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;

    static const char ini_body[] =
        "[General]\n"
        "StartWithLastProfile=1\n"
        "Version=2\n\n"
        "[Profile0]\n"
        "Name=default\n"
        "IsRelative=1\n"
        "Path=arctian.default\n"
        "Default=1\n";
    (void)write_full(fd, ini_body, sizeof(ini_body) - 1);
    close(fd);
}

static void ensure_firefox_prefs(int argc, char **argv) {
    struct stat st;
    static const char defaults_pref_dir[] = OPT_FIREFOX_DIR "/usr/lib/firefox/defaults/pref";
    if (stat(defaults_pref_dir, &st) == 0 && S_ISDIR(st.st_mode)) {
        ensure_js_prefs(OPT_FIREFOX_DIR "/usr/lib/firefox/defaults/pref/arctian_webgl.js", "pref");
    }

    /* Ensure user.js for any explicit --profile / -profile argument */
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (!arg) continue;
        if ((strcmp(arg, "--profile") == 0 || strcmp(arg, "-profile") == 0) && i + 1 < argc) {
            ensure_profile_user_js(argv[i + 1]);
            i++;
        } else if (strncmp(arg, "--profile=", 10) == 0) {
            ensure_profile_user_js(arg + 10);
        } else if (strncmp(arg, "-profile=", 9) == 0) {
            ensure_profile_user_js(arg + 9);
        }
    }

    static const char mozilla_ff_dir[] = FIREFOX_HOME_DIR "/.mozilla/firefox";
    if (ensure_dir(mozilla_ff_dir, 0755) != 0) return;

    int found_profile = 0;
    DIR *dir = opendir(mozilla_ff_dir);
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            if (strcmp(ent->d_name, "Crash Reports") == 0 ||
                strcmp(ent->d_name, "Pending Pings") == 0) {
                continue;
            }
            char sub[512];
            int n = snprintf(sub, sizeof(sub), "%s/%s", mozilla_ff_dir, ent->d_name);
            if (n > 0 && (size_t)n < sizeof(sub) &&
                stat(sub, &st) == 0 && S_ISDIR(st.st_mode)) {
                ensure_profile_user_js(sub);
                found_profile = 1;
            }
        }
        closedir(dir);
    }

    if (!found_profile) {
        ensure_default_profile(mozilla_ff_dir);
    }
}

static int has_flag(int argc, char **argv, const char *flag) {
    for (int i = 1; i < argc; i++) {
        if (argv[i] && strcmp(argv[i], flag) == 0) {
            return 1;
        }
    }
    return 0;
}

static void set_firefox_env(void) {
    char icu_data[512];
    detect_icu_data_dir(icu_data, sizeof(icu_data));

    setenv("WAYLAND_DISPLAY", WAYLAND_SOCKET_NAME, 1);
    setenv("XDG_RUNTIME_DIR", WAYLAND_RUNTIME_DIR, 1);
    setenv("GDK_BACKEND", "wayland", 1);
    setenv("MOZ_ENABLE_WAYLAND", "1", 1);
    setenv("GTK_A11Y", "none", 1);
    setenv("MOZ_DISABLE_CONTENT_SANDBOX", "1", 1);
    setenv("MOZ_DISABLE_GMP_SANDBOX", "1", 1);
    setenv("MOZ_DISABLE_RDD_SANDBOX", "1", 1);
    setenv("HOME", FIREFOX_HOME_DIR, 1);
    setenv("LD_LIBRARY_PATH",
           OPT_FIREFOX_DIR "/usr/lib/firefox:"
           OPT_FIREFOX_DIR "/usr/lib:"
           OPT_FIREFOX_DIR "/lib", 1);
    setenv("FONTCONFIG_PATH", OPT_FIREFOX_DIR "/etc/fonts", 1);
    setenv("XDG_DATA_DIRS", OPT_FIREFOX_DIR "/usr/share", 1);
    setenv("XKB_CONFIG_ROOT", OPT_FIREFOX_DIR "/usr/share/xkeyboard-config-2", 1);
    setenv("XKB_CONFIG_EXTRA_PATH", OPT_FIREFOX_DIR "/usr/share/X11/xkb", 1);
    setenv("XLOCALEDIR", OPT_FIREFOX_DIR "/usr/share/X11/locale", 1);
    setenv("XCURSOR_PATH", OPT_FIREFOX_DIR "/usr/share/icons", 1);
    setenv("ICU_DATA", icu_data, 1);
    setenv("GLYCIN_DISABLE_SANDBOX", "i-know-the-risks", 1);
    setenv("GDK_PIXBUF_MODULE_FILE",
           OPT_FIREFOX_DIR "/usr/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache", 1);
    setenv("GDK_PIXBUF_MODULEDIR",
           OPT_FIREFOX_DIR "/usr/lib/gdk-pixbuf-2.0/2.10.0/loaders", 1);
    setenv("MOZ_DISABLE_WAYLAND_PROXY", "1", 1);
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
}

int main(int argc, char **argv) {
    if (ensure_dir(WAYLAND_RUNTIME_DIR, 0700) != 0) {
        fprintf(stderr, "[firefox_launcher] warning: mkdir %s: %s\n",
                WAYLAND_RUNTIME_DIR, strerror(errno));
    }
    if (ensure_dir("/dev/shm", 0777) != 0) {
        fprintf(stderr, "[firefox_launcher] warning: mkdir /dev/shm: %s\n",
                strerror(errno));
    }
    ensure_dir("/tmp", 0777);

    if (install_embedded_runtime_if_needed(argc, argv) != 0) {
        return 1;
    }

    ensure_dir(FIREFOX_HOME_DIR, 0755);
    ensure_firefox_prefs(argc, argv);

    if (has_flag(argc, argv, "--extract-only")) {
        return 0;
    }

    set_firefox_env();
    start_wayland_compositor_if_needed();

    int extra = (argc > 1) ? (argc - 1) : 0;
    char **ff_argv = (char **)calloc((size_t)(extra + 2), sizeof(char *));
    if (!ff_argv) {
        fprintf(stderr, "[firefox_launcher] out of memory\n");
        return 1;
    }
    ff_argv[0] = (char *)FIREFOX_BIN;
    for (int i = 1; i < argc; i++) {
        ff_argv[i] = argv[i];
    }
    ff_argv[extra + 1] = NULL;

    execve(FIREFOX_BIN, ff_argv, environ);
    fprintf(stderr, "[firefox_launcher] execve(%s) failed: %s\n",
            FIREFOX_BIN, strerror(errno));
    free(ff_argv);
    return 127;
}
