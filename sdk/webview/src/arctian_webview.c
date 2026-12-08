/* Arctian OS Ring-3 Embedded Browser / WebView API (Gecko/Firefox + Wayland) */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "arctian/webview.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

#define WV_PROFILE_BASE      "/tmp/arctian_wv"
#define WAYLAND_RUNTIME_DIR  "/run/user/1000"
#define WAYLAND_SOCKET_NAME  "wayland-0"
#define WAYLAND_SOCKET_PATH  WAYLAND_RUNTIME_DIR "/" WAYLAND_SOCKET_NAME

#define OPT_FIREFOX_DIR      "/opt/firefox"
#define FIREFOX_HOME_DIR     OPT_FIREFOX_DIR "/home"
#define FIREFOX_BIN          OPT_FIREFOX_DIR "/usr/lib/firefox/firefox"
#define FIREFOX_WLF_PRIMARY  "/apps/firefox.wlf"
#define FIREFOX_WLF_ALT      "C:/apps/firefox.wlf"
#define BUNDLED_WAYLAND_BIN  OPT_FIREFOX_DIR "/usr/bin/arctian-wayland"
#define FALLBACK_WAYLAND     "/apps/arctian-wayland.wlf"
#define FALLBACK_WAYLAND_ALT "C:/apps/arctian-wayland.wlf"

#define BUNDLED_LD_MUSL      OPT_FIREFOX_DIR "/lib/ld-musl-x86_64.so.1"
#define SYSTEM_LD_MUSL       "/lib/ld-musl-x86_64.so.1"
#define SYSTEM_LIBC_MUSL     "/lib/libc.musl-x86_64.so.1"
#define BUNDLED_LD_PATH_CFG  OPT_FIREFOX_DIR "/etc/ld-musl-x86_64.path"
#define SYSTEM_LD_PATH_CFG   "/etc/ld-musl-x86_64.path"

struct arctian_webview {
    arctian_webview_state_t state;
    pid_t pid;
    int last_exit_status;
    int app_mode;
    int enable_webgl;
    int width;
    int height;
    int headless_dry_run;
    uint64_t spawn_time_ms;
    char profile_id[128];
    char profile_dir[256];
    char chrome_dir[320];
    char html_path[320];
    char user_js_path[320];
    char user_chrome_path[320];
    char title[256];
    char target_url[2048];
};

static unsigned int g_profile_seq = 0;

/* ---- Time & I/O Helpers ---- */

static uint64_t wv_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

static void wv_sleep_ms(unsigned int ms) {
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000u);
    req.tv_nsec = (long)((ms % 1000u) * 1000000u);
    while (nanosleep(&req, &req) != 0 && errno == EINTR) {
    }
}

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

static int write_file_bytes(const char *path, const void *data, size_t len, mode_t mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) {
        return -1;
    }
    int rc = (len > 0) ? write_full(fd, data, len) : 0;
    if (close(fd) != 0 && rc == 0) {
        rc = -1;
    }
    return rc;
}

static int copy_file(const char *src_path, const char *dst_path, mode_t mode) {
    int in_fd = open(src_path, O_RDONLY);
    if (in_fd < 0) return -1;

    int out_fd = open(dst_path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (out_fd < 0) {
        close(in_fd);
        return -1;
    }

    uint8_t buf[16384];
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

static void remove_dir_recursive(const char *path) {
    size_t prefix_len = strlen(WV_PROFILE_BASE "/");
    if (!path || strncmp(path, WV_PROFILE_BASE "/", prefix_len) != 0) {
        return;
    }
    if (path[prefix_len] == '\0') {
        return;
    }

    DIR *dir = opendir(path);
    if (!dir) {
        unlink(path);
        rmdir(path);
        return;
    }

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        char child[512];
        int n = snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(child)) {
            continue;
        }
        struct stat st;
        if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
            remove_dir_recursive(child);
        } else {
            unlink(child);
        }
    }
    closedir(dir);
    rmdir(path);
}

/* ---- Profile Generation ---- */

static void sanitize_profile_id(const char *src, char *dst, size_t dst_sz) {
    if (!src || src[0] == '\0') {
        unsigned int seq = ++g_profile_seq;
        snprintf(dst, dst_sz, "wv_%ld_%u", (long)getpid(), seq);
        return;
    }

    size_t out = 0;
    for (size_t i = 0; src[i] != '\0' && out + 1 < dst_sz; i++) {
        char c = src[i];
        int ok = ((c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') ||
                  c == '-' || c == '_' || c == '.');
        dst[out++] = ok ? c : '_';
    }
    dst[out] = '\0';

    if (out == 0 || strcmp(dst, ".") == 0 || strcmp(dst, "..") == 0) {
        unsigned int seq = ++g_profile_seq;
        snprintf(dst, dst_sz, "wv_%ld_%u", (long)getpid(), seq);
    }
}

static int write_profile_files(arctian_webview_t *wv) {
    if (ensure_dir("/tmp", 0777) != 0) return -1;
    if (ensure_dir(WV_PROFILE_BASE, 0755) != 0) return -1;
    if (ensure_dir(wv->profile_dir, 0755) != 0) return -1;
    if (ensure_dir(wv->chrome_dir, 0755) != 0) return -1;

    char js_buf[2048];
    int js_len = snprintf(
        js_buf, sizeof(js_buf),
        "// Arctian OS Ring-3 WebView isolated Gecko profile\n"
        "// Runtime env: MOZ_ENABLE_WAYLAND=1, LIBGL_ALWAYS_SOFTWARE=1\n"
        "user_pref(\"toolkit.legacyUserProfileCustomizations.stylesheets\", true);\n"
        "user_pref(\"gfx.webrender.all\", true);\n"
        "user_pref(\"gfx.webrender.software\", true);\n"
        "user_pref(\"gfx.webrender.software.webgl\", true);\n"
        "user_pref(\"layers.acceleration.force-enabled\", true);\n"
        "user_pref(\"webgl.disabled\", %s);\n"
        "user_pref(\"webgl.force-enabled\", %s);\n"
        "user_pref(\"webgl.enable-webgl2\", %s);\n"
        "user_pref(\"media.hardware-video-decoding.enabled\", false);\n"
        "user_pref(\"browser.shell.checkDefaultBrowser\", false);\n"
        "user_pref(\"browser.startup.homepage_override.mstone\", \"ignore\");\n"
        "user_pref(\"trailhead.firstrun.didSeeAboutWelcome\", true);\n"
        "user_pref(\"browser.aboutwelcome.enabled\", false);\n"
        "user_pref(\"browser.sessionstore.resume_from_crash\", false);\n"
        "user_pref(\"browser.tabs.warnOnClose\", false);\n"
        "user_pref(\"toolkit.telemetry.enabled\", false);\n"
        "user_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\n"
        "user_pref(\"security.fileuri.strict_origin_policy\", false);\n"
        "user_pref(\"dom.disable_open_during_load\", false);\n"
        "user_pref(\"intl.locale.requested\", \"tr,en-US\");\n"
        "user_pref(\"browser.toolbars.bookmarks.visibility\", \"%s\");\n",
        wv->enable_webgl ? "false" : "true",
        wv->enable_webgl ? "true" : "false",
        wv->enable_webgl ? "true" : "false",
        wv->app_mode ? "never" : "newtab"
    );

    if (js_len <= 0 || (size_t)js_len >= sizeof(js_buf)) {
        errno = ENAMETOOLONG;
        return -1;
    }

    if (write_file_bytes(wv->user_js_path, js_buf, (size_t)js_len, 0644) != 0) {
        return -1;
    }

    if (wv->app_mode != 0) {
        static const char user_chrome_css[] =
            "/* Arctian OS WebView App Mode: hide browser chrome, tabs, and URL bar */\n"
            "#TabsToolbar,\n"
            "#nav-bar,\n"
            "#PersonalToolbar,\n"
            "#titlebar,\n"
            "#sidebar-header,\n"
            "#statuspanel {\n"
            "    visibility: collapse !important;\n"
            "    display: none !important;\n"
            "    min-height: 0 !important;\n"
            "    max-height: 0 !important;\n"
            "    height: 0 !important;\n"
            "}\n"
            "\n"
            "#navigator-toolbox {\n"
            "    visibility: collapse !important;\n"
            "    border: none !important;\n"
            "    min-height: 0 !important;\n"
            "    max-height: 0 !important;\n"
            "}\n";
        if (write_file_bytes(wv->user_chrome_path, user_chrome_css,
                             sizeof(user_chrome_css) - 1u, 0644) != 0) {
            return -1;
        }
    } else {
        unlink(wv->user_chrome_path);
    }

    return 0;
}

/* ---- Firefox & Wayland Runtime Helpers ---- */

static void ensure_musl_loader(void) {
    struct stat st;
    if (stat(BUNDLED_LD_MUSL, &st) != 0) {
        return;
    }
    ensure_dir("/lib", 0755);
    if (stat(SYSTEM_LD_MUSL, &st) != 0) {
        copy_file(BUNDLED_LD_MUSL, SYSTEM_LD_MUSL, 0755);
    }
    if (stat(SYSTEM_LIBC_MUSL, &st) != 0) {
        if (symlink(SYSTEM_LD_MUSL, SYSTEM_LIBC_MUSL) != 0) {
            copy_file(BUNDLED_LD_MUSL, SYSTEM_LIBC_MUSL, 0755);
        }
    }
    if (stat(SYSTEM_LD_PATH_CFG, &st) != 0 && stat(BUNDLED_LD_PATH_CFG, &st) == 0) {
        ensure_dir("/etc", 0755);
        copy_file(BUNDLED_LD_PATH_CFG, SYSTEM_LD_PATH_CFG, 0644);
    }
}

static int ensure_firefox_unpacked(void) {
    struct stat st;
    if (stat(FIREFOX_BIN, &st) == 0) {
        ensure_musl_loader();
        return 0;
    }

    const char *wlf_path = NULL;
    if (stat(FIREFOX_WLF_PRIMARY, &st) == 0) {
        wlf_path = FIREFOX_WLF_PRIMARY;
    } else if (stat(FIREFOX_WLF_ALT, &st) == 0) {
        wlf_path = FIREFOX_WLF_ALT;
    } else {
        errno = ENOENT;
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        char *extract_argv[] = { (char *)wlf_path, "--extract-only", NULL };
        execve(wlf_path, extract_argv, environ);
        _exit(127);
    }

    int status = 0;
    for (;;) {
        pid_t w = waitpid(pid, &status, 0);
        if (w == pid) break;
        if (w < 0 && errno == EINTR) continue;
        return -1;
    }

    if (stat(FIREFOX_BIN, &st) != 0) {
        errno = ENOENT;
        return -1;
    }
    ensure_musl_loader();
    return 0;
}

static int wayland_socket_listening(const char *sock_path) {
    struct stat st;
    if (stat(sock_path, &st) != 0) {
        return 0;
    }

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return 0;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    size_t len = strlen(sock_path);
    if (len >= sizeof(addr.sun_path)) {
        close(fd);
        return 0;
    }
    memcpy(addr.sun_path, sock_path, len + 1);

    int ok = (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    close(fd);
    return ok;
}

static int ensure_wayland_running(void) {
    ensure_dir(WAYLAND_RUNTIME_DIR, 0700);
    ensure_dir("/dev/shm", 0777);
    ensure_dir("/tmp", 0777);

    if (wayland_socket_listening(WAYLAND_SOCKET_PATH)) {
        return 0;
    }

    const char *comp_bin = NULL;
    struct stat st;
    if (stat(BUNDLED_WAYLAND_BIN, &st) == 0) {
        comp_bin = BUNDLED_WAYLAND_BIN;
    } else if (stat(FALLBACK_WAYLAND, &st) == 0) {
        comp_bin = FALLBACK_WAYLAND;
    } else if (stat(FALLBACK_WAYLAND_ALT, &st) == 0) {
        comp_bin = FALLBACK_WAYLAND_ALT;
    } else {
        errno = ENOENT;
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        setenv("XDG_RUNTIME_DIR", WAYLAND_RUNTIME_DIR, 1);
        char *comp_argv[] = { (char *)comp_bin, NULL };
        execve(comp_bin, comp_argv, environ);
        _exit(127);
    }

    /* Wait up to 3 seconds (150 x 20ms) for the compositor socket */
    for (int i = 0; i < 150; i++) {
        if (wayland_socket_listening(WAYLAND_SOCKET_PATH)) {
            return 0;
        }
        wv_sleep_ms(20);
    }
    return wayland_socket_listening(WAYLAND_SOCKET_PATH) ? 0 : -1;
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

static void set_firefox_env(void) {
    char icu_data[512];
    detect_icu_data_dir(icu_data, sizeof(icu_data));

    setenv("WAYLAND_DISPLAY", WAYLAND_SOCKET_NAME, 1);
    setenv("XDG_RUNTIME_DIR", WAYLAND_RUNTIME_DIR, 1);
    setenv("GDK_BACKEND", "wayland", 1);
    setenv("MOZ_ENABLE_WAYLAND", "1", 1);
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
    setenv("GTK_A11Y", "none", 1);
    setenv("MOZ_DISABLE_CONTENT_SANDBOX", "1", 1);
    setenv("MOZ_DISABLE_GMP_SANDBOX", "1", 1);
    setenv("MOZ_DISABLE_RDD_SANDBOX", "1", 1);
    setenv("MOZ_DISABLE_WAYLAND_PROXY", "1", 1);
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
}

static void stop_child(arctian_webview_t *wv) {
    if (!wv || wv->pid <= 0) {
        return;
    }

    int status = 0;
    pid_t done = waitpid(wv->pid, &status, WNOHANG);
    if (done == wv->pid) {
        wv->pid = -1;
        return;
    }

    kill(wv->pid, SIGTERM);
    for (int i = 0; i < 100; i++) {
        done = waitpid(wv->pid, &status, WNOHANG);
        if (done == wv->pid) {
            wv->pid = -1;
            return;
        }
        if (done < 0 && errno != EINTR) {
            wv->pid = -1;
            return;
        }
        wv_sleep_ms(20);
    }

    kill(wv->pid, SIGKILL);
    for (;;) {
        done = waitpid(wv->pid, &status, 0);
        if (done == wv->pid) break;
        if (done < 0 && errno == EINTR) continue;
        break;
    }
    wv->pid = -1;
}

static int launch_firefox(arctian_webview_t *wv) {
    if (!wv) {
        errno = EINVAL;
        return -1;
    }

    if (wv->headless_dry_run) {
        wv->pid = -1;
        wv->spawn_time_ms = wv_now_ms();
        wv->state = ARCTIAN_WV_LOADING;
        return 0;
    }

    if (ensure_firefox_unpacked() != 0) {
        wv->state = ARCTIAN_WV_ERROR;
        return -1;
    }
    if (ensure_wayland_running() != 0) {
        wv->state = ARCTIAN_WV_ERROR;
        return -1;
    }
    ensure_dir(FIREFOX_HOME_DIR, 0755);

    char w_buf[16];
    char h_buf[16];
    snprintf(w_buf, sizeof(w_buf), "%d", (wv->width > 0) ? wv->width : 1024);
    snprintf(h_buf, sizeof(h_buf), "%d", (wv->height > 0) ? wv->height : 700);

    pid_t pid = fork();
    if (pid < 0) {
        wv->state = ARCTIAN_WV_ERROR;
        return -1;
    }
    if (pid == 0) {
        set_firefox_env();

        char *argv_buf[14];
        int argc = 0;
        argv_buf[argc++] = (char *)FIREFOX_BIN;
        argv_buf[argc++] = "--no-remote";
        argv_buf[argc++] = "--profile";
        argv_buf[argc++] = wv->profile_dir;
        argv_buf[argc++] = "-width";
        argv_buf[argc++] = w_buf;
        argv_buf[argc++] = "-height";
        argv_buf[argc++] = h_buf;
        if (wv->title[0] != '\0') {
            argv_buf[argc++] = "--name";
            argv_buf[argc++] = wv->title;
        }
        if (wv->target_url[0] != '\0') {
            argv_buf[argc++] = wv->target_url;
        }
        argv_buf[argc] = NULL;

        execve(FIREFOX_BIN, argv_buf, environ);
        _exit(127);
    }

    wv->pid = pid;
    wv->spawn_time_ms = wv_now_ms();
    wv->state = ARCTIAN_WV_LOADING;
    return 0;
}

/* ---- Public API ---- */

arctian_webview_t *arctian_webview_create(const arctian_webview_opts_t *opts) {
    arctian_webview_t *wv = (arctian_webview_t *)calloc(1, sizeof(*wv));
    if (!wv) {
        return NULL;
    }

    wv->pid = -1;
    wv->state = ARCTIAN_WV_IDLE;
    wv->width = (opts && opts->width > 0) ? opts->width : 1024;
    wv->height = (opts && opts->height > 0) ? opts->height : 700;
    wv->app_mode = opts ? opts->app_mode : 1;
    wv->enable_webgl = opts ? opts->enable_webgl : 1;

    const char *headless_env = getenv("ARCTIAN_WEBVIEW_HEADLESS");
    if (headless_env && strcmp(headless_env, "1") == 0) {
        wv->headless_dry_run = 1;
    }

    if (opts && opts->title && opts->title[0] != '\0') {
        snprintf(wv->title, sizeof(wv->title), "%s", opts->title);
    } else {
        snprintf(wv->title, sizeof(wv->title), "%s", "Arctian WebView");
    }

    sanitize_profile_id(opts ? opts->profile_id : NULL,
                        wv->profile_id, sizeof(wv->profile_id));
    snprintf(wv->profile_dir, sizeof(wv->profile_dir),
             "%s/%s", WV_PROFILE_BASE, wv->profile_id);
    snprintf(wv->chrome_dir, sizeof(wv->chrome_dir),
             "%s/chrome", wv->profile_dir);
    snprintf(wv->html_path, sizeof(wv->html_path),
             "%s/index.html", wv->profile_dir);
    snprintf(wv->user_js_path, sizeof(wv->user_js_path),
             "%s/user.js", wv->profile_dir);
    snprintf(wv->user_chrome_path, sizeof(wv->user_chrome_path),
             "%s/chrome/userChrome.css", wv->profile_dir);

    if (write_profile_files(wv) != 0) {
        remove_dir_recursive(wv->profile_dir);
        free(wv);
        return NULL;
    }

    if (opts && opts->html != NULL) {
        size_t len = (opts->html_len > 0) ? opts->html_len : strlen(opts->html);
        if (write_file_bytes(wv->html_path, opts->html, len, 0644) != 0) {
            remove_dir_recursive(wv->profile_dir);
            free(wv);
            return NULL;
        }
        snprintf(wv->target_url, sizeof(wv->target_url),
                 "file://%s", wv->html_path);
    } else if (opts && opts->url != NULL && opts->url[0] != '\0') {
        snprintf(wv->target_url, sizeof(wv->target_url), "%s", opts->url);
    }

    if (wv->target_url[0] != '\0') {
        if (launch_firefox(wv) != 0) {
            remove_dir_recursive(wv->profile_dir);
            free(wv);
            return NULL;
        }
    }

    return wv;
}

int arctian_webview_navigate(arctian_webview_t *wv, const char *url) {
    if (!wv || !url || url[0] == '\0') {
        errno = EINVAL;
        return -1;
    }

    if (snprintf(wv->target_url, sizeof(wv->target_url), "%s", url) >=
        (int)sizeof(wv->target_url)) {
        errno = ENAMETOOLONG;
        wv->state = ARCTIAN_WV_ERROR;
        return -1;
    }

    stop_child(wv);
    if (write_profile_files(wv) != 0) {
        wv->state = ARCTIAN_WV_ERROR;
        return -1;
    }
    return launch_firefox(wv);
}

int arctian_webview_load_html(arctian_webview_t *wv, const char *html, size_t len) {
    if (!wv || !html) {
        errno = EINVAL;
        return -1;
    }

    size_t actual_len = (len > 0) ? len : strlen(html);
    if (write_file_bytes(wv->html_path, html, actual_len, 0644) != 0) {
        wv->state = ARCTIAN_WV_ERROR;
        return -1;
    }

    snprintf(wv->target_url, sizeof(wv->target_url), "file://%s", wv->html_path);
    stop_child(wv);
    if (write_profile_files(wv) != 0) {
        wv->state = ARCTIAN_WV_ERROR;
        return -1;
    }
    return launch_firefox(wv);
}

arctian_webview_state_t arctian_webview_poll(arctian_webview_t *wv) {
    if (!wv) {
        return ARCTIAN_WV_ERROR;
    }

    if (wv->headless_dry_run) {
        if (wv->state == ARCTIAN_WV_LOADING) {
            wv->state = ARCTIAN_WV_READY;
        }
        return wv->state;
    }

    if (wv->pid > 0) {
        int status = 0;
        pid_t ret = waitpid(wv->pid, &status, WNOHANG);
        if (ret == wv->pid) {
            wv->pid = -1;
            wv->last_exit_status = status;
            if ((WIFEXITED(status) && WEXITSTATUS(status) == 0) ||
                (WIFSIGNALED(status) &&
                 (WTERMSIG(status) == SIGTERM || WTERMSIG(status) == SIGINT))) {
                wv->state = ARCTIAN_WV_CLOSED;
            } else {
                wv->state = ARCTIAN_WV_ERROR;
            }
        } else if (ret == 0) {
            if (wv->state == ARCTIAN_WV_LOADING) {
                uint64_t elapsed = wv_now_ms() - wv->spawn_time_ms;
                if (elapsed >= 250ull) {
                    wv->state = ARCTIAN_WV_READY;
                }
            }
        } else {
            if (errno == ECHILD) {
                wv->pid = -1;
                wv->state = ARCTIAN_WV_CLOSED;
            } else if (errno != EINTR) {
                wv->state = ARCTIAN_WV_ERROR;
            }
        }
    }

    return wv->state;
}

int arctian_webview_wait(arctian_webview_t *wv) {
    if (!wv) {
        errno = EINVAL;
        return -1;
    }

    for (;;) {
        arctian_webview_state_t st = arctian_webview_poll(wv);
        if (wv->headless_dry_run && st == ARCTIAN_WV_READY) {
            return 0;
        }
        if (st == ARCTIAN_WV_CLOSED || st == ARCTIAN_WV_IDLE) {
            return 0;
        }
        if (st == ARCTIAN_WV_ERROR) {
            return -1;
        }
        wv_sleep_ms(20);
    }
}

void arctian_webview_destroy(arctian_webview_t *wv) {
    if (!wv) {
        return;
    }

    stop_child(wv);
    remove_dir_recursive(wv->profile_dir);
    free(wv);
}

int arctian_webview_open_url(const char *url, const char *title, int app_mode) {
    if (!url || url[0] == '\0') {
        errno = EINVAL;
        return -1;
    }

    arctian_webview_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.url = url;
    opts.title = title;
    opts.width = 1024;
    opts.height = 720;
    opts.app_mode = app_mode;
    opts.enable_webgl = 1;

    arctian_webview_t *wv = arctian_webview_create(&opts);
    if (!wv) {
        return -1;
    }

    int rc = arctian_webview_wait(wv);
    arctian_webview_destroy(wv);
    return rc;
}
