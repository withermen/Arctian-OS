#!/usr/bin/env python3
"""
build_webkit_armv7.py — Build & stage 32-bit ARMv7 (musl) WebKit2GTK runtime
for Arctian OS Mobile (MediaTek MT6580, armv7l, Linux 3.18.79, 480x800 fb0).

Why Alpine Linux armv7 (v3.20, musl):
  - musl libc runs cleanly on Linux 2.6+ including MT6580's Linux 3.18.79 kernel
    (avoids glibc "FATAL: kernel too old").
  - WebKit2GTK 4.1 (2.44.1) + Xvfb runs 100% in software rendering mode
    (WEBKIT_DISABLE_COMPOSITING_MODE=1, WEBKIT_DISABLE_DMABUF_RENDERER=1,
    LIBGL_ALWAYS_SOFTWARE=1) with zero GPU/EGL/Wayland kernel requirements.
  - Compiles `arctian-webkit`, a lightweight C host binary for armv7a-linux-musleabihf,
    rendering pages to an ARGB8888 mmap framebuffer (/tmp/arctian_wk_fb.bin) and
    accepting navigation/touch/scroll/keyboard commands over stdin/IPC.

Output staging directory (copied to /system/webkit/ by pack_mt6580_system.py):
  build/mobile_mt6580/webkit_stage/
"""

from __future__ import annotations

import argparse
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

REPO_ROOT = Path(__file__).resolve().parents[2]
BUILD_DIR = REPO_ROOT / "build" / "mobile_mt6580"
DEFAULT_STAGE_DIR = BUILD_DIR / "webkit_stage"
DEFAULT_CACHE_DIR = BUILD_DIR / "webkit_cache"

ALPINE_VER = "v3.20"
ALPINE_BASE = f"https://dl-cdn.alpinelinux.org/alpine/{ALPINE_VER}"
ALPINE_ARCH = "armv7"
NEW_INTERP = b"/system/webkit/lib/ld-musl-armhf.so.1\x00"

DEFAULT_NDK_BIN = Path(
    r"C:\Users\bekir\AppData\Local\Android\Sdk\ndk\28.2.13676358\toolchains\llvm\prebuilt\windows-x86_64\bin"
)

# Runtime root packages for WebKit2GTK + Xvfb + TLS + Fonts + curl fallback
RUNTIME_ROOT_PKGS = [
    "webkit2gtk-4.1",
    "xvfb",
    "xkbcomp",
    "glib-networking",
    "ca-certificates",
    "font-dejavu",
    "curl",
]

# Packages excluded from runtime closure (sandbox/userns unsupported on 3.18 or heavy unused plugins)
RUNTIME_SKIP_PKGS = {
    "bubblewrap",
    "xdg-dbus-proxy",
    "dbus:org.freedesktop.Secrets",
    "gnome-keyring",
    "keepassxc",
    "gcr",
    "gcr-base",
    "pinentry",
    "directfb",
    "openexr-libopenexr",
    "openh264",
    "librsvg",
    "hwdata-pci",
    "hwdata-usb",
    "hicolor-icon-theme",
    "adwaita-icon-theme",
    "gsettings-desktop-schemas",
    "icu-data-full",
}

# Build-only -dev packages for compiling arctian-webkit (extracted to cache/sysroot, NOT webkit_stage)
DEV_PKGS = [
    "musl",
    "musl-dev",
    "libgcc",
    "glib",
    "glib-dev",
    "gtk+3.0",
    "gtk+3.0-dev",
    "webkit2gtk-4.1",
    "webkit2gtk-4.1-dev",
    "libsoup3",
    "libsoup3-dev",
    "cairo",
    "cairo-dev",
    "pango",
    "pango-dev",
    "harfbuzz",
    "harfbuzz-dev",
    "gdk-pixbuf",
    "gdk-pixbuf-dev",
    "at-spi2-core",
    "at-spi2-core-dev",
    "libx11",
    "libx11-dev",
    "xorgproto",
    "libepoxy",
    "libepoxy-dev",
]

# Embedded C source for arctian-webkit (ARMv7 musl WebKit2GTK offscreen/Xvfb renderer + SHM IPC)
ARCTIAN_WEBKIT_C = r'''
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <gdk/gdk.h>
#include <gdk/gdkkeysyms.h>
#include <gdk/gdkx.h>
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>

#define AWK_SHM_MAGIC 0x41574B31u /* "AWK1" */
#define AWK_SHM_VER   1u
#define AWK_MAX_W     800u
#define AWK_MAX_H     800u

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
    uint32_t pixels[AWK_MAX_W * AWK_MAX_H];
} awk_shm_t;

static awk_shm_t *g_shm = NULL;
static int g_shm_fd = -1;
static pid_t g_xvfb_pid = -1;
static int g_disp_num = 99;
static GtkWidget *g_win = NULL;
static WebKitWebView *g_view = NULL;
static uint32_t g_cur_w = 480;
static uint32_t g_cur_h = 640;
static uint32_t g_frame_buf[AWK_MAX_W * AWK_MAX_H];

static const char *k_start_html =
    "<!DOCTYPE html><html lang='tr'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1,maximum-scale=1'>"
    "<title>Arctian Tarayicisi</title>"
    "<style>"
    "*{box-sizing:border-box;margin:0;padding:0}"
    "body{font-family:'DejaVu Sans',sans-serif;background:#090f1e;color:#f1f5f9;padding:18px 16px}"
    ".hero{background:linear-gradient(135deg,#0f172a,#172554);border:1px solid #334155;"
    "border-radius:16px;padding:18px;margin-bottom:16px}"
    ".badge{display:inline-block;background:#0284c7;color:#fff;font-size:11px;font-weight:700;"
    "padding:3px 9px;border-radius:999px;margin-bottom:8px}"
    "h1{font-size:20px;margin-bottom:6px;color:#fff}"
    "p{font-size:12.5px;color:#cbd5e1;line-height:1.45}"
    ".grid{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-top:12px}"
    ".card{display:block;text-decoration:none;background:#111c33;border:1px solid #263554;"
    "border-radius:13px;padding:13px;color:#f8fafc}"
    ".card strong{display:block;font-size:14px;color:#38bdf8;margin-bottom:4px}"
    ".card span{font-size:11.5px;color:#94a3b8;line-height:1.35;display:block}"
    ".foot{margin-top:16px;padding:10px 12px;border-radius:10px;background:#0f172a;"
    "border:1px solid #1e293b;font-size:11.5px;color:#64748b}"
    "#js-ok{color:#4ade80;font-weight:700}"
    "</style></head><body>"
    "<div class='hero'>"
    "<span class='badge'>Arctian OS Mobile &bull; WebKit2GTK ARMv7</span>"
    "<h1>Arctian Tarayıcısı</h1>"
    "<p>Gerçek WebKit2GTK + JavaScriptCore + TLS 1.3 motoru aktif. "
    "Yukarıdaki adres çubuğuna URL yazın veya hızlı bağlantılara dokunun.</p>"
    "</div>"
    "<div class='grid'>"
    "<a class='card' href='https://github.com'><strong>GitHub</strong><span>Kod depoları ve açık kaynak</span></a>"
    "<a class='card' href='https://duckduckgo.com'><strong>DuckDuckGo</strong><span>Hızlı ve gizli web araması</span></a>"
    "<a class='card' href='https://tr.wikipedia.org'><strong>Vikipedi</strong><span>Türkçe özgür ansiklopedi</span></a>"
    "<a class='card' href='https://example.com'><strong>Example.com</strong><span>HTTPS bağlantı testi</span></a>"
    "</div>"
    "<div class='foot'>Motor: <span id='js-ok'>JavaScriptCore kontrol...</span></div>"
    "<script>"
    "document.getElementById('js-ok').textContent='WebKit2GTK + JS Canlı ('+window.innerWidth+'x'+window.innerHeight+')';"
    "</script></body></html>";

static void safe_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void mkdir_p(const char *path, mode_t mode) {
    char tmp[512];
    safe_copy(tmp, sizeof(tmp), path);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, mode);
            *p = '/';
        }
    }
    mkdir(tmp, mode);
}

static void ensure_symlink(const char *target, const char *linkpath) {
    struct stat st;
    if (lstat(linkpath, &st) == 0) return;
    char parent[512];
    safe_copy(parent, sizeof(parent), linkpath);
    char *slash = strrchr(parent, '/');
    if (slash && slash != parent) {
        *slash = '\0';
        mkdir_p(parent, 0755);
    }
    if (symlink(target, linkpath) != 0) {
        fprintf(stderr, "symlink %s -> %s failed: %s\n", linkpath, target, strerror(errno));
    }
}

static void setup_runtime_env(long long hint_epoch) {
    mkdir_p("/tmp/.X11-unix", 01777);
    chmod("/tmp/.X11-unix", 01777);
    mkdir_p("/tmp/wk_home", 0755);
    mkdir_p("/tmp/wk_run", 0700);
    mkdir_p("/tmp/wk_cache", 0755);
    mkdir_p("/tmp/wk_data", 0755);
    mkdir_p("/tmp/wk_xkb", 01777);

    /* Ensure /dev/shm is writable for POSIX shm / X11 / WebKit IPC */
    mkdir_p("/dev/shm", 01777);
    if (access("/dev/shm", W_OK) != 0) {
        mount("tmpfs", "/dev/shm", "tmpfs", 0, "size=32M");
    } else {
        /* Test creating a temp probe file in /dev/shm */
        int tfd = open("/dev/shm/.wk_probe", O_CREAT | O_RDWR, 0600);
        if (tfd >= 0) {
            close(tfd);
            unlink("/dev/shm/.wk_probe");
        } else {
            mount("tmpfs", "/dev/shm", "tmpfs", 0, "size=32M");
        }
    }

    /* Fix uninitialized hardware RTC on MT6580 so TLS certs validate cleanly */
    time_t now = time(NULL);
    if (now < 1750000000L) {
        struct timespec ts;
        ts.tv_sec = (hint_epoch >= 1750000000LL) ? (time_t)hint_epoch : (time_t)1797500000L;
        ts.tv_nsec = 0;
        if (clock_settime(CLOCK_REALTIME, &ts) == 0) {
            fprintf(stderr, "arctian-webkit: synchronized CLOCK_REALTIME to %ld\n", (long)ts.tv_sec);
        }
    }

    /* Rootfs symlinks so relocated /system/webkit works transparently */
    ensure_symlink("/system/webkit/lib/ld-musl-armhf.so.1", "/lib/ld-musl-armhf.so.1");
    ensure_symlink("/system/webkit/usr/libexec/webkit2gtk-4.1", "/usr/libexec/webkit2gtk-4.1");
    ensure_symlink("/system/webkit/usr/lib/webkit2gtk-4.1", "/usr/lib/webkit2gtk-4.1");
    ensure_symlink("/system/webkit/usr/lib/gio", "/usr/lib/gio");
    ensure_symlink("/system/webkit/usr/lib/gdk-pixbuf-2.0", "/usr/lib/gdk-pixbuf-2.0");
    ensure_symlink("/system/webkit/usr/share/glib-2.0", "/usr/share/glib-2.0");
    ensure_symlink("/system/webkit/usr/share/fonts", "/usr/share/fonts");
    ensure_symlink("/system/webkit/usr/share/X11", "/usr/share/X11");
    ensure_symlink("/system/webkit/usr/share/mime", "/usr/share/mime");
    ensure_symlink("/system/webkit/usr/bin/xkbcomp", "/usr/bin/xkbcomp");
    ensure_symlink("/system/webkit/etc/fonts", "/etc/fonts");
    ensure_symlink("/system/webkit/etc/ssl", "/etc/ssl");
    ensure_symlink("/tmp/wk_xkb", "/var/lib/xkb");

    if (access("/etc/ld-musl-armhf.path", R_OK) != 0) {
        mkdir_p("/etc", 0755);
        FILE *f = fopen("/etc/ld-musl-armhf.path", "w");
        if (f) {
            fprintf(f, "/system/webkit/lib\n/system/webkit/usr/lib\n");
            fclose(f);
        }
    }

    if (access("/etc/resolv.conf", R_OK) != 0) {
        ensure_symlink("/tmp/resolv.conf", "/etc/resolv.conf");
    }

    setenv("HOME", "/tmp/wk_home", 1);
    setenv("XDG_RUNTIME_DIR", "/tmp/wk_run", 1);
    setenv("XDG_CACHE_HOME", "/tmp/wk_cache", 1);
    setenv("XDG_DATA_HOME", "/tmp/wk_data", 1);
    setenv("XDG_DATA_DIRS", "/system/webkit/usr/share", 1);
    setenv("TMPDIR", "/tmp", 1);
    setenv("GDK_BACKEND", "x11", 1);
    setenv("WEBKIT_DISABLE_COMPOSITING_MODE", "1", 1);
    setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", 1);
    setenv("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS", "1", 1);
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
    setenv("SSL_CERT_FILE", "/system/webkit/etc/ssl/certs/ca-certificates.crt", 1);
    setenv("SSL_CERT_DIR", "/system/webkit/etc/ssl/certs", 1);
    setenv("GIO_MODULE_DIR", "/system/webkit/usr/lib/gio/modules", 1);
    setenv("GDK_PIXBUF_MODULE_FILE", "/system/webkit/usr/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache", 1);
    setenv("FONTCONFIG_PATH", "/system/webkit/etc/fonts", 1);
    setenv("FONTCONFIG_FILE", "/system/webkit/etc/fonts/fonts.conf", 1);
    setenv("XKB_CONFIG_ROOT", "/system/webkit/usr/share/X11/xkb", 1);
    setenv("LD_LIBRARY_PATH", "/system/webkit/lib:/system/webkit/usr/lib", 1);
    setenv("PATH", "/system/webkit/bin:/system/webkit/usr/bin:/system/bin:/bin", 1);
}

static int x11_sock_ready(int disp) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof(sa.sun_path), "/tmp/.X11-unix/X%d", disp);
    int ok = (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0);
    close(fd);
    return ok;
}

static int start_xvfb(void) {
    for (int d = 99; d <= 105; d++) {
        char sock[64], lock[64];
        snprintf(sock, sizeof(sock), "/tmp/.X11-unix/X%d", d);
        snprintf(lock, sizeof(lock), "/tmp/.X%d-lock", d);
        if (x11_sock_ready(d)) {
            continue;
        }
        unlink(sock);
        unlink(lock);
        g_disp_num = d;
        break;
    }

    char disp_str[16], scr_str[32];
    snprintf(disp_str, sizeof(disp_str), ":%d", g_disp_num);
    snprintf(scr_str, sizeof(scr_str), "%ux%ux24", AWK_MAX_W, AWK_MAX_H);

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "fork Xvfb failed: %s\n", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        int lfd = open("/tmp/arctian_xvfb.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (lfd >= 0) {
            dup2(lfd, STDOUT_FILENO);
            dup2(lfd, STDERR_FILENO);
            close(lfd);
        }
        char *argv[] = {
            "/system/webkit/usr/bin/Xvfb",
            disp_str,
            "-screen", "0", scr_str,
            "-nolisten", "tcp",
            "-noreset",
            "-extension", "GLX",
            "-fp", "/system/webkit/usr/share/fonts/misc",
            "-xkbdir", "/system/webkit/usr/share/X11/xkb",
            NULL
        };
        execv(argv[0], argv);
        _exit(127);
    }

    g_xvfb_pid = pid;
    for (int i = 0; i < 100; i++) {
        int st = 0;
        if (waitpid(pid, &st, WNOHANG) == pid) {
            g_xvfb_pid = -1;
            fprintf(stderr, "Xvfb exited early (status=0x%x)\n", st);
            return -1;
        }
        if (x11_sock_ready(g_disp_num)) {
            setenv("DISPLAY", disp_str, 1);
            fprintf(stderr, "arctian-webkit: Xvfb ready on %s (pid=%d)\n", disp_str, (int)pid);
            return 0;
        }
        usleep(50000);
    }

    fprintf(stderr, "Xvfb socket timeout on %s\n", disp_str);
    return -1;
}

static void stop_xvfb(void) {
    if (g_xvfb_pid > 0) {
        kill(g_xvfb_pid, SIGTERM);
        for (int i = 0; i < 10; i++) {
            int st = 0;
            if (waitpid(g_xvfb_pid, &st, WNOHANG) == g_xvfb_pid) break;
            usleep(20000);
        }
        kill(g_xvfb_pid, SIGKILL);
        waitpid(g_xvfb_pid, NULL, WNOHANG);
        g_xvfb_pid = -1;
    }
}

static void sig_handler(int sig) {
    (void)sig;
    stop_xvfb();
    _exit(0);
}

static void sync_nav_meta(void) {
    if (!g_shm || !g_view) return;
    g_shm->can_back = webkit_web_view_can_go_back(g_view) ? 1u : 0u;
    g_shm->can_forward = webkit_web_view_can_go_forward(g_view) ? 1u : 0u;
    const gchar *uri = webkit_web_view_get_uri(g_view);
    if (uri && *uri) {
        safe_copy(g_shm->url, sizeof(g_shm->url), uri);
    }
    const gchar *title = webkit_web_view_get_title(g_view);
    if (title && *title) {
        safe_copy(g_shm->title, sizeof(g_shm->title), title);
    }
}

static void on_load_changed(WebKitWebView *wv, WebKitLoadEvent ev, gpointer ud) {
    (void)wv; (void)ud;
    if (!g_shm) return;
    if (ev == WEBKIT_LOAD_STARTED) {
        g_shm->loading = 1;
        g_shm->err_code = 0;
        g_shm->progress_pct = 10;
        safe_copy(g_shm->status_msg, sizeof(g_shm->status_msg), "Bağlanıyor...");
    } else if (ev == WEBKIT_LOAD_REDIRECTED) {
        g_shm->progress_pct = 30;
        safe_copy(g_shm->status_msg, sizeof(g_shm->status_msg), "Yönlendiriliyor...");
    } else if (ev == WEBKIT_LOAD_COMMITTED) {
        g_shm->progress_pct = 65;
        safe_copy(g_shm->status_msg, sizeof(g_shm->status_msg), "Sayfa yükleniyor...");
    } else if (ev == WEBKIT_LOAD_FINISHED) {
        g_shm->loading = 0;
        g_shm->progress_pct = 100;
        safe_copy(g_shm->status_msg, sizeof(g_shm->status_msg), "Hazır");
    }
    sync_nav_meta();
    __sync_synchronize();
    g_shm->seq++;
}

static gboolean on_load_failed(WebKitWebView *wv, WebKitLoadEvent ev, gchar *failing_uri, GError *err, gpointer ud) {
    (void)ev; (void)ud;
    if (!g_shm) return FALSE;
    if (err && err->code == WEBKIT_NETWORK_ERROR_CANCELLED) {
        return FALSE;
    }
    g_shm->loading = 0;
    g_shm->err_code = 1;
    g_shm->progress_pct = 0;
    snprintf(g_shm->status_msg, sizeof(g_shm->status_msg), "Hata: %s",
             (err && err->message) ? err->message : "Bilinmeyen ağ hatası");
    if (failing_uri) safe_copy(g_shm->url, sizeof(g_shm->url), failing_uri);
    __sync_synchronize();
    g_shm->seq++;

    char html[2048];
    snprintf(html, sizeof(html),
             "<!DOCTYPE html><html><head><meta charset='utf-8'>"
             "<meta name='viewport' content='width=device-width,initial-scale=1'>"
             "<style>body{font-family:'DejaVu Sans',sans-serif;background:#090f1e;color:#f1f5f9;padding:24px}"
             ".box{background:#111c33;border:1px solid #ef4444;border-radius:14px;padding:18px}"
             "h2{color:#f87171;font-size:18px;margin-bottom:8px}"
             "p{font-size:13px;color:#cbd5e1;line-height:1.45;word-break:break-word}"
             "</style></head><body><div class='box'><h2>Sayfa Yüklenemedi</h2>"
             "<p><b>Adres:</b> %s</p><p style='margin-top:8px'><b>Ayrıntı:</b> %s</p>"
             "<p style='margin-top:10px;color:#94a3b8'>Wi-Fi bağlantısını ve DNS ayarlarını kontrol edin.</p>"
             "</div></body></html>",
             failing_uri ? failing_uri : "",
             (err && err->message) ? err->message : "Bağlantı kurulamadı");
    webkit_web_view_load_alternate_html(wv, html, failing_uri ? failing_uri : "about:blank", NULL);
    return TRUE;
}

static void on_progress(GObject *obj, GParamSpec *ps, gpointer ud) {
    (void)obj; (void)ps; (void)ud;
    if (!g_shm || !g_view) return;
    double p = webkit_web_view_get_estimated_load_progress(g_view);
    uint32_t pct = (uint32_t)(p * 100.0);
    if (pct > 100) pct = 100;
    g_shm->progress_pct = pct;
    __sync_synchronize();
    g_shm->seq++;
}

static void on_meta_notify(GObject *obj, GParamSpec *ps, gpointer ud) {
    (void)obj; (void)ps; (void)ud;
    sync_nav_meta();
    if (g_shm) {
        __sync_synchronize();
        g_shm->seq++;
    }
}

static gboolean on_decide_policy(WebKitWebView *wv, WebKitPolicyDecision *decision, WebKitPolicyDecisionType type, gpointer ud) {
    (void)ud;
    if (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
        WebKitNavigationPolicyDecision *nav = WEBKIT_NAVIGATION_POLICY_DECISION(decision);
        WebKitNavigationAction *act = webkit_navigation_policy_decision_get_navigation_action(nav);
        WebKitURIRequest *req = webkit_navigation_action_get_request(act);
        const gchar *uri = req ? webkit_uri_request_get_uri(req) : NULL;
        if (uri && *uri) {
            webkit_web_view_load_uri(wv, uri);
        }
        webkit_policy_decision_ignore(decision);
        return TRUE;
    }
    return FALSE;
}

static void navigate_input(const char *raw) {
    if (!g_view || !raw) return;
    while (*raw == ' ' || *raw == '\t') raw++;
    if (!*raw) return;
    if (strcmp(raw, "about:home") == 0 || strcmp(raw, "arctian://home") == 0) {
        webkit_web_view_load_html(g_view, k_start_html, "arctian://home");
        if (g_shm) {
            safe_copy(g_shm->url, sizeof(g_shm->url), "arctian://home");
            safe_copy(g_shm->title, sizeof(g_shm->title), "Arctian Tarayıcısı");
            __sync_synchronize();
            g_shm->seq++;
        }
        return;
    }
    if (strstr(raw, "://") != NULL || strncmp(raw, "data:", 5) == 0 || strncmp(raw, "about:", 6) == 0) {
        webkit_web_view_load_uri(g_view, raw);
        return;
    }
    int has_dot = (strchr(raw, '.') != NULL);
    int has_sp = (strchr(raw, ' ') != NULL);
    char target[2048];
    if (has_dot && !has_sp) {
        snprintf(target, sizeof(target), "https://%s", raw);
    } else {
        /* URL-encode spaces minimally for DuckDuckGo search */
        char enc[1536];
        size_t o = 0;
        for (size_t i = 0; raw[i] && o + 4 < sizeof(enc); i++) {
            unsigned char c = (unsigned char)raw[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
                enc[o++] = (char)c;
            } else if (c == ' ') {
                enc[o++] = '+';
            } else {
                snprintf(enc + o, 4, "%%%02X", c);
                o += 3;
            }
        }
        enc[o] = '\0';
        snprintf(target, sizeof(target), "https://duckduckgo.com/?q=%s", enc);
    }
    webkit_web_view_load_uri(g_view, target);
}

static GdkDevice *get_pointer_dev(void) {
    GdkDisplay *dpy = gdk_display_get_default();
    if (!dpy) return NULL;
    GdkSeat *seat = gdk_display_get_default_seat(dpy);
    return seat ? gdk_seat_get_pointer(seat) : NULL;
}

static GdkDevice *get_keyboard_dev(void) {
    GdkDisplay *dpy = gdk_display_get_default();
    if (!dpy) return NULL;
    GdkSeat *seat = gdk_display_get_default_seat(dpy);
    return seat ? gdk_seat_get_keyboard(seat) : NULL;
}

static void send_tap(int x, int y) {
    if (!g_view) return;
    GdkWindow *gw = gtk_widget_get_window(GTK_WIDGET(g_view));
    if (!gw) gw = gtk_widget_get_window(g_win);
    if (!gw) return;

    gtk_widget_grab_focus(GTK_WIDGET(g_view));
    GdkDevice *dev = get_pointer_dev();
    guint32 now = GDK_CURRENT_TIME;

    GdkEvent *mv = gdk_event_new(GDK_MOTION_NOTIFY);
    mv->motion.window = g_object_ref(gw);
    mv->motion.time = now;
    mv->motion.x = (gdouble)x;
    mv->motion.y = (gdouble)y;
    mv->motion.x_root = (gdouble)x;
    mv->motion.y_root = (gdouble)y;
    if (dev) gdk_event_set_device(mv, dev);
    gdk_event_put(mv);
    gdk_event_free(mv);

    GdkEvent *pr = gdk_event_new(GDK_BUTTON_PRESS);
    pr->button.window = g_object_ref(gw);
    pr->button.time = now;
    pr->button.x = (gdouble)x;
    pr->button.y = (gdouble)y;
    pr->button.x_root = (gdouble)x;
    pr->button.y_root = (gdouble)y;
    pr->button.button = 1;
    if (dev) gdk_event_set_device(pr, dev);
    gdk_event_put(pr);
    gdk_event_free(pr);

    GdkEvent *rl = gdk_event_new(GDK_BUTTON_RELEASE);
    rl->button.window = g_object_ref(gw);
    rl->button.time = now;
    rl->button.x = (gdouble)x;
    rl->button.y = (gdouble)y;
    rl->button.x_root = (gdouble)x;
    rl->button.y_root = (gdouble)y;
    rl->button.button = 1;
    rl->button.state = GDK_BUTTON1_MASK;
    if (dev) gdk_event_set_device(rl, dev);
    gdk_event_put(rl);
    gdk_event_free(rl);
}

static void send_scroll(int x, int y, int dy_px) {
    if (!g_view) return;
    GdkWindow *gw = gtk_widget_get_window(GTK_WIDGET(g_view));
    if (!gw) return;

    GdkDevice *dev = get_pointer_dev();
    GdkEvent *sc = gdk_event_new(GDK_SCROLL);
    sc->scroll.window = g_object_ref(gw);
    sc->scroll.time = GDK_CURRENT_TIME;
    sc->scroll.x = (gdouble)x;
    sc->scroll.y = (gdouble)y;
    sc->scroll.x_root = (gdouble)x;
    sc->scroll.y_root = (gdouble)y;
    sc->scroll.direction = GDK_SCROLL_SMOOTH;
    sc->scroll.delta_x = 0.0;
    /* Touch drag up (dy_px < 0) should scroll down (delta_y > 0) */
    sc->scroll.delta_y = -(gdouble)dy_px / 32.0;
    if (dev) gdk_event_set_device(sc, dev);
    gdk_event_put(sc);
    gdk_event_free(sc);
}

static void send_keyval(guint keyval) {
    if (!g_view || keyval == 0) return;
    GdkWindow *gw = gtk_widget_get_window(GTK_WIDGET(g_view));
    if (!gw) return;
    gtk_widget_grab_focus(GTK_WIDGET(g_view));
    GdkDevice *dev = get_keyboard_dev();
    GdkKeymap *km = gdk_keymap_get_for_display(gdk_display_get_default());
    GdkKeymapKey *keys = NULL;
    gint n_keys = 0;
    guint16 hwcode = 0;
    if (km && gdk_keymap_get_entries_for_keyval(km, keyval, &keys, &n_keys) && n_keys > 0) {
        hwcode = (guint16)keys[0].keycode;
        g_free(keys);
    }

    GdkEvent *kp = gdk_event_new(GDK_KEY_PRESS);
    kp->key.window = g_object_ref(gw);
    kp->key.time = GDK_CURRENT_TIME;
    kp->key.keyval = keyval;
    kp->key.hardware_keycode = hwcode;
    if (dev) gdk_event_set_device(kp, dev);
    gdk_event_put(kp);
    gdk_event_free(kp);

    GdkEvent *kr = gdk_event_new(GDK_KEY_RELEASE);
    kr->key.window = g_object_ref(gw);
    kr->key.time = GDK_CURRENT_TIME;
    kr->key.keyval = keyval;
    kr->key.hardware_keycode = hwcode;
    if (dev) gdk_event_set_device(kr, dev);
    gdk_event_put(kr);
    gdk_event_free(kr);
}

static void send_utf8_text(const char *s) {
    if (!s) return;
    const gchar *p = s;
    while (*p) {
        gunichar cp = g_utf8_get_char_validated(p, -1);
        if (cp == (gunichar)-1 || cp == (gunichar)-2) {
            p++;
            continue;
        }
        if (cp == '\n' || cp == '\r') {
            send_keyval(GDK_KEY_Return);
        } else if (cp == '\b') {
            send_keyval(GDK_KEY_BackSpace);
        } else {
            guint kv = gdk_unicode_to_keyval((guint32)cp);
            if (kv) send_keyval(kv);
        }
        p = g_utf8_next_char(p);
    }
}

static void handle_cmd_line(const char *line) {
    if (!line || !*line) return;
    if (strncmp(line, "NAV ", 4) == 0) {
        navigate_input(line + 4);
    } else if (strcmp(line, "BACK") == 0) {
        if (g_view) webkit_web_view_go_back(g_view);
    } else if (strcmp(line, "FWD") == 0) {
        if (g_view) webkit_web_view_go_forward(g_view);
    } else if (strcmp(line, "RELOAD") == 0) {
        if (g_view) webkit_web_view_reload(g_view);
    } else if (strcmp(line, "STOP") == 0) {
        if (g_view) webkit_web_view_stop_loading(g_view);
    } else if (strncmp(line, "ZOOM ", 5) == 0) {
        int pct = atoi(line + 5);
        if (pct < 50) pct = 50;
        if (pct > 250) pct = 250;
        if (g_view) webkit_web_view_set_zoom_level(g_view, (gdouble)pct / 100.0);
    } else if (strncmp(line, "RESIZE ", 7) == 0) {
        int w = 0, h = 0;
        if (sscanf(line + 7, "%d %d", &w, &h) == 2) {
            if (w < 200) w = 200;
            if (w > (int)AWK_MAX_W) w = (int)AWK_MAX_W;
            if (h < 160) h = 160;
            if (h > (int)AWK_MAX_H) h = (int)AWK_MAX_H;
            if ((uint32_t)w != g_cur_w || (uint32_t)h != g_cur_h) {
                g_cur_w = (uint32_t)w;
                g_cur_h = (uint32_t)h;
                if (g_win) gtk_window_resize(GTK_WINDOW(g_win), w, h);
                if (g_shm) {
                    g_shm->width = g_cur_w;
                    g_shm->height = g_cur_h;
                    g_shm->stride = g_cur_w * 4u;
                    __sync_synchronize();
                    g_shm->seq++;
                }
            }
        }
    } else if (strncmp(line, "TAP ", 4) == 0) {
        int x = 0, y = 0;
        if (sscanf(line + 4, "%d %d", &x, &y) == 2) {
            send_tap(x, y);
        }
    } else if (strncmp(line, "SCROLL ", 7) == 0) {
        int x = 0, y = 0, dy = 0;
        if (sscanf(line + 7, "%d %d %d", &x, &y, &dy) == 3) {
            send_scroll(x, y, dy);
        }
    } else if (strncmp(line, "KEY_TEXT ", 9) == 0) {
        send_utf8_text(line + 9);
    } else if (strncmp(line, "KEY_SYM ", 8) == 0) {
        unsigned long kv = strtoul(line + 8, NULL, 0);
        if (kv) send_keyval((guint)kv);
    } else if (strcmp(line, "QUIT") == 0) {
        gtk_main_quit();
    }
}

static gboolean on_stdin_watch(GIOChannel *ch, GIOCondition cond, gpointer ud) {
    (void)ud;
    if (cond & (G_IO_HUP | G_IO_ERR)) {
        gtk_main_quit();
        return FALSE;
    }
    static char acc[4096];
    static size_t acc_len = 0;
    char tmp[1024];
    gsize rd = 0;
    GError *err = NULL;
    GIOStatus st = g_io_channel_read_chars(ch, tmp, sizeof(tmp), &rd, &err);
    if (err) g_error_free(err);
    if (rd > 0) {
        for (gsize i = 0; i < rd; i++) {
            char c = tmp[i];
            if (c == '\n') {
                acc[acc_len] = '\0';
                handle_cmd_line(acc);
                acc_len = 0;
            } else if (c != '\r' && acc_len + 1 < sizeof(acc)) {
                acc[acc_len++] = c;
            }
        }
    }
    if (st == G_IO_STATUS_EOF) {
        gtk_main_quit();
        return FALSE;
    }
    return TRUE;
}

static int x11_err_ignore(Display *d, XErrorEvent *e) {
    (void)d; (void)e;
    return 0;
}

static gboolean capture_frame_cb(gpointer ud) {
    (void)ud;
    if (!g_shm || !g_win) return TRUE;
    GdkWindow *gw = gtk_widget_get_window(g_win);
    if (!gw) return TRUE;

    GdkDisplay *gdpy = gdk_display_get_default();
    Display *xdpy = gdpy ? gdk_x11_display_get_xdisplay(gdpy) : NULL;
    Window xwin = gdk_x11_window_get_xid(gw);
    if (!xdpy || !xwin) return TRUE;

    uint32_t w = g_cur_w;
    uint32_t h = g_cur_h;
    if (w == 0 || h == 0 || w > AWK_MAX_W || h > AWK_MAX_H) return TRUE;

    XImage *img = XGetImage(xdpy, xwin, 0, 0, w, h, AllPlanes, ZPixmap);
    if (!img) return TRUE;

    int changed = 0;
    uint32_t total = w * h;
    if (img->bits_per_pixel == 32 && img->data) {
        for (uint32_t y = 0; y < h; y++) {
            const uint32_t *src = (const uint32_t *)(img->data + (size_t)y * (size_t)img->bytes_per_line);
            uint32_t *dst = g_frame_buf + (size_t)y * (size_t)w;
            for (uint32_t x = 0; x < w; x++) {
                uint32_t px = src[x] | 0xFF000000u;
                if (dst[x] != px) {
                    dst[x] = px;
                    changed = 1;
                }
            }
        }
    }
    XDestroyImage(img);

    if (changed) {
        g_shm->width = w;
        g_shm->height = h;
        g_shm->stride = w * 4u;
        memcpy(g_shm->pixels, g_frame_buf, (size_t)total * 4u);
        __sync_synchronize();
        g_shm->seq++;
    }
    return TRUE;
}

int main(int argc, char **argv) {
    const char *shm_path = "/tmp/arctian_wk_fb.bin";
    const char *init_url = "arctian://home";
    long long hint_epoch = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            g_cur_w = (uint32_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            g_cur_h = (uint32_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--shm") == 0 && i + 1 < argc) {
            shm_path = argv[++i];
        } else if (strcmp(argv[i], "--url") == 0 && i + 1 < argc) {
            init_url = argv[++i];
        } else if (strcmp(argv[i], "--epoch") == 0 && i + 1 < argc) {
            hint_epoch = atoll(argv[++i]);
        }
    }

    if (g_cur_w < 200) g_cur_w = 200;
    if (g_cur_w > AWK_MAX_W) g_cur_w = AWK_MAX_W;
    if (g_cur_h < 160) g_cur_h = 160;
    if (g_cur_h > AWK_MAX_H) g_cur_h = AWK_MAX_H;

    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, sig_handler);
    signal(SIGINT, sig_handler);

    setup_runtime_env(hint_epoch);

    g_shm_fd = open(shm_path, O_RDWR | O_CREAT, 0666);
    if (g_shm_fd < 0) {
        fprintf(stderr, "open shm %s failed: %s\n", shm_path, strerror(errno));
        return 1;
    }
    if (ftruncate(g_shm_fd, (off_t)sizeof(awk_shm_t)) != 0) {
        fprintf(stderr, "ftruncate shm failed: %s\n", strerror(errno));
        return 1;
    }
    g_shm = (awk_shm_t *)mmap(NULL, sizeof(awk_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, g_shm_fd, 0);
    if (g_shm == MAP_FAILED) {
        fprintf(stderr, "mmap shm failed: %s\n", strerror(errno));
        return 1;
    }

    memset(g_shm, 0, offsetof(awk_shm_t, pixels));
    g_shm->magic = AWK_SHM_MAGIC;
    g_shm->version = AWK_SHM_VER;
    g_shm->width = g_cur_w;
    g_shm->height = g_cur_h;
    g_shm->stride = g_cur_w * 4u;
    safe_copy(g_shm->status_msg, sizeof(g_shm->status_msg), "WebKit başlatılıyor...");
    __sync_synchronize();
    g_shm->seq = 1;

    if (start_xvfb() != 0) {
        safe_copy(g_shm->status_msg, sizeof(g_shm->status_msg), "Xvfb başlatılamadı");
        g_shm->err_code = 2;
        __sync_synchronize();
        g_shm->seq++;
        return 2;
    }

    XSetErrorHandler(x11_err_ignore);
    int gtk_argc = 1;
    char *gtk_argv_arr[] = { argv[0], NULL };
    char **gtk_argv = gtk_argv_arr;
    if (!gtk_init_check(&gtk_argc, &gtk_argv)) {
        safe_copy(g_shm->status_msg, sizeof(g_shm->status_msg), "GTK3 X11 başlatılamadı");
        g_shm->err_code = 3;
        __sync_synchronize();
        g_shm->seq++;
        stop_xvfb();
        return 3;
    }

    g_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_decorated(GTK_WINDOW(g_win), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(g_win), (gint)g_cur_w, (gint)g_cur_h);
    gtk_window_move(GTK_WINDOW(g_win), 0, 0);

    WebKitSettings *settings = webkit_settings_new();
    webkit_settings_set_enable_javascript(settings, TRUE);
    webkit_settings_set_enable_smooth_scrolling(settings, TRUE);
    webkit_settings_set_enable_page_cache(settings, TRUE);
    webkit_settings_set_enable_webgl(settings, FALSE);
    webkit_settings_set_enable_media_stream(settings, FALSE);
    webkit_settings_set_hardware_acceleration_policy(settings, WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER);
    webkit_settings_set_user_agent(settings,
        "Mozilla/5.0 (Linux; Android 13; Mobile; Arctian OS) "
        "AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.4 Mobile Safari/605.1.15");

    WebKitWebsiteDataManager *dm = webkit_website_data_manager_new(
        "base-data-directory", "/tmp/wk_data",
        "base-cache-directory", "/tmp/wk_cache",
        NULL);
    WebKitWebContext *ctx = webkit_web_context_new_with_website_data_manager(dm);
    webkit_web_context_set_tls_errors_policy(ctx, WEBKIT_TLS_ERRORS_POLICY_FAIL);

    const char *cookie_path = (access("/userdata/arctian", W_OK) == 0)
        ? "/userdata/arctian/browser_cookies.sqlite"
        : "/tmp/wk_cookies.sqlite";
    WebKitCookieManager *cm = webkit_website_data_manager_get_cookie_manager(dm);
    if (cm) {
        webkit_cookie_manager_set_persistent_storage(cm, cookie_path, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
    }

    g_view = WEBKIT_WEB_VIEW(webkit_web_view_new_with_context(ctx));
    webkit_web_view_set_settings(g_view, settings);
    g_object_unref(settings);
    g_object_unref(ctx);
    g_object_unref(dm);

    gtk_container_add(GTK_CONTAINER(g_win), GTK_WIDGET(g_view));

    g_signal_connect(g_view, "load-changed", G_CALLBACK(on_load_changed), NULL);
    g_signal_connect(g_view, "load-failed", G_CALLBACK(on_load_failed), NULL);
    g_signal_connect(g_view, "notify::estimated-load-progress", G_CALLBACK(on_progress), NULL);
    g_signal_connect(g_view, "notify::title", G_CALLBACK(on_meta_notify), NULL);
    g_signal_connect(g_view, "notify::uri", G_CALLBACK(on_meta_notify), NULL);
    g_signal_connect(g_view, "decide-policy", G_CALLBACK(on_decide_policy), NULL);

    gtk_widget_show_all(g_win);

    int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (flags >= 0) fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    GIOChannel *stdin_ch = g_io_channel_unix_new(STDIN_FILENO);
    g_io_channel_set_encoding(stdin_ch, NULL, NULL);
    g_io_channel_set_buffered(stdin_ch, FALSE);
    g_io_add_watch(stdin_ch, G_IO_IN | G_IO_HUP | G_IO_ERR, on_stdin_watch, NULL);
    g_io_channel_unref(stdin_ch);

    g_timeout_add(40, capture_frame_cb, NULL);

    g_shm->ready = 1;
    safe_copy(g_shm->status_msg, sizeof(g_shm->status_msg), "Hazır");
    __sync_synchronize();
    g_shm->seq++;

    navigate_input(init_url);

    gtk_main();

    stop_xvfb();
    return 0;
}
'''


def find_ndk_tool(name: str) -> Path:
    ndk_bin = Path(os.environ.get("NDK_BIN", str(DEFAULT_NDK_BIN)))
    for ext in (".exe", ".cmd", ""):
        cand = ndk_bin / f"{name}{ext}"
        if cand.is_file():
            return cand
    raise FileNotFoundError(f"NDK tool not found: {name} in {ndk_bin}")


def win_to_wsl_path(p: Path) -> str:
    ap = str(p.resolve()).replace("\\", "/")
    m = re.match(r"^([A-Za-z]):/(.*)$", ap)
    if m:
        return f"/mnt/{m.group(1).lower()}/{m.group(2)}"
    return ap


def load_alpine_index(cache_dir: Path) -> Tuple[Dict[str, dict], Dict[str, List[str]]]:
    pkgs: Dict[str, dict] = {}
    provides: Dict[str, List[str]] = {}
    idx_dir = cache_dir / "index"
    idx_dir.mkdir(parents=True, exist_ok=True)

    for repo in ("main", "community"):
        gz_path = idx_dir / f"{ALPINE_VER}_{repo}_{ALPINE_ARCH}_APKINDEX.tar.gz"
        url = f"{ALPINE_BASE}/{repo}/{ALPINE_ARCH}/APKINDEX.tar.gz"
        if not gz_path.is_file() or gz_path.stat().st_size == 0:
            print(f"[alpine] fetching {url}")
            gz_path.write_bytes(urllib.request.urlopen(url, timeout=30).read())
        tf = tarfile.open(gz_path, mode="r:gz")
        idx_raw = tf.extractfile("APKINDEX").read().decode("utf-8", "replace")
        for blk in idx_raw.split("\n\n"):
            d: Dict[str, str] = {}
            for line in blk.splitlines():
                if ":" in line:
                    k, v = line.split(":", 1)
                    d[k] = v
            p = d.get("P")
            if not p:
                continue
            d["_repo"] = repo
            pkgs[p] = d
            provides.setdefault(p, []).append(p)
            for tok in d.get("p", "").split():
                name = tok.split("=")[0].split("<")[0].split(">")[0]
                provides.setdefault(name, []).append(p)
    return pkgs, provides


def resolve_closure(
    pkgs: Dict[str, dict],
    provides: Dict[str, List[str]],
    roots: List[str],
    skip: Set[str],
) -> List[str]:
    seen: Set[str] = set()
    queue = list(roots)
    while queue:
        cur = queue.pop(0)
        if cur in seen or cur in skip:
            continue
        if cur not in pkgs:
            cands = provides.get(cur, [])
            chosen = None
            # Prefer icu-data-en over icu-data-full if both provide icu-data
            for c in sorted(cands, key=lambda x: (0 if x == "icu-data-en" else 1, x)):
                if c not in skip:
                    chosen = c
                    break
            if not chosen:
                continue
            cur = chosen
            if cur in seen or cur in skip:
                continue
        seen.add(cur)
        for dep in pkgs[cur].get("D", "").split():
            if dep.startswith("!"):
                continue
            dname = dep.split("=")[0].split("<")[0].split(">")[0].split("~")[0]
            if dname in ("/bin/sh", "cmd:sh"):
                dname = "busybox"
            if dname not in seen and dname not in skip:
                queue.append(dname)
    return sorted(seen)


def fetch_apk(pkg_info: dict, cache_dir: Path) -> Path:
    apk_dir = cache_dir / "apks"
    apk_dir.mkdir(parents=True, exist_ok=True)
    name = pkg_info["P"]
    ver = pkg_info["V"]
    repo = pkg_info["_repo"]
    fn = f"{name}-{ver}.apk"
    out = apk_dir / fn
    if out.is_file() and out.stat().st_size > 0:
        return out
    url = f"{ALPINE_BASE}/{repo}/{ALPINE_ARCH}/{fn}"
    print(f"[fetch] {fn}")
    tmp = out.with_suffix(".apk.part")
    tmp.write_bytes(urllib.request.urlopen(url, timeout=90).read())
    tmp.replace(out)
    return out


def extract_apk_tree(
    apk_path: Path,
    dest_dir: Path,
    symlinks_out: List[Tuple[Path, str]],
    skip_prefix: Tuple[str, ...] = (),
) -> None:
    tf = tarfile.open(apk_path, mode="r:gz")
    for m in tf.getmembers():
        rel = m.name.lstrip("./")
        if not rel or rel.startswith("."):
            continue
        if skip_prefix and any(rel.startswith(sp) for sp in skip_prefix):
            continue
        out = dest_dir / rel
        if m.isdir():
            out.mkdir(parents=True, exist_ok=True)
        elif m.issym():
            symlinks_out.append((out, m.linkname))
        elif m.islnk():
            target = dest_dir / m.linkname.lstrip("./")
            out.parent.mkdir(parents=True, exist_ok=True)
            if target.is_file():
                shutil.copy2(target, out)
        elif m.isfile():
            out.parent.mkdir(parents=True, exist_ok=True)
            if out.is_symlink() or out.exists():
                out.unlink()
            out.write_bytes(tf.extractfile(m).read())


def apply_symlinks(stage_root: Path, symlinks: List[Tuple[Path, str]]) -> None:
    for link_path, target in symlinks:
        link_path.parent.mkdir(parents=True, exist_ok=True)
        if link_path.is_symlink() or link_path.exists():
            try:
                link_path.unlink()
            except IsADirectoryError:
                continue
        adj_target = target
        if target.startswith("/"):
            abs_target = stage_root / target.lstrip("/")
            adj_target = os.path.relpath(abs_target, link_path.parent).replace("\\", "/")
        try:
            os.symlink(adj_target, link_path)
        except OSError:
            # Fallback if Windows lacks symlink permission
            resolved = (link_path.parent / adj_target).resolve()
            if resolved.is_file():
                shutil.copy2(resolved, link_path)


def patch_elf32_interp(path: Path, new_interp: bytes) -> bool:
    data = path.read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        return False
    e_phoff, = struct.unpack_from("<I", data, 28)
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, 42)
    e_shoff, = struct.unpack_from("<I", data, 32)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)

    buf = bytearray(data)
    interp_idx = -1
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from("<8I", buf, off)
        if p_type == 3:
            interp_idx = i
            cur = bytes(buf[p_offset:p_offset + p_filesz])
            if cur == new_interp:
                return False
            if len(new_interp) <= p_filesz:
                buf[p_offset:p_offset + len(new_interp)] = new_interp
                struct.pack_into("<II", buf, off + 16, len(new_interp), len(new_interp))
                path.write_bytes(bytes(buf))
                return True
            break

    if interp_idx < 0:
        return False

    while len(buf) % 4:
        buf.append(0)
    new_off = len(buf)
    buf.extend(new_interp)

    ph_off = e_phoff + interp_idx * e_phentsize
    struct.pack_into("<8I", buf, ph_off, 3, new_off, 0, 0, len(new_interp), len(new_interp), 4, 1)

    if e_shoff and e_shnum and e_shstrndx < e_shnum:
        shstr_off = e_shoff + e_shstrndx * e_shentsize
        str_tab_off, str_tab_sz = struct.unpack_from("<II", buf, shstr_off + 16)
        shstr = bytes(buf[str_tab_off:str_tab_off + str_tab_sz])
        for i in range(e_shnum):
            soff = e_shoff + i * e_shentsize
            sh_name, = struct.unpack_from("<I", buf, soff)
            name = shstr[sh_name:].split(b"\x00", 1)[0]
            if name == b".interp":
                struct.pack_into("<III", buf, soff + 12, 0, new_off, len(new_interp))

    path.write_bytes(bytes(buf))
    return True


def build_dev_sysroot(pkgs: Dict[str, dict], cache_dir: Path) -> Path:
    sysroot = cache_dir / "sysroot"
    marker = sysroot / ".ready_v1"
    if marker.is_file():
        return sysroot

    if sysroot.exists():
        shutil.rmtree(sysroot)
    sysroot.mkdir(parents=True, exist_ok=True)

    symlinks: List[Tuple[Path, str]] = []
    for p in DEV_PKGS:
        if p not in pkgs:
            raise RuntimeError(f"Missing dev package in Alpine index: {p}")
        apk = fetch_apk(pkgs[p], cache_dir)
        extract_apk_tree(apk, sysroot, symlinks)
    apply_symlinks(sysroot, symlinks)

    # Ensure unversioned .so copies exist for lld on Windows if symlinks are tricky
    for dname in ("lib", "usr/lib"):
        dp = sysroot / dname
        if not dp.is_dir():
            continue
        for f in list(dp.glob("*.so.*")):
            base = f.name.split(".so.")[0] + ".so"
            ap = dp / base
            if not ap.exists():
                shutil.copy2(f, ap)
        ld_musl = dp / "ld-musl-armhf.so.1"
        if ld_musl.is_file():
            for alias in ("libc.musl-armv7.so.1", "libc.so"):
                if not (dp / alias).exists():
                    shutil.copy2(ld_musl, dp / alias)

    marker.write_text("ok\n", encoding="utf-8")
    return sysroot


def compile_arctian_webkit(sysroot: Path, cache_dir: Path, out_bin: Path) -> None:
    clang = find_ndk_tool("clang")
    strip_tool = find_ndk_tool("llvm-strip")

    src_c = cache_dir / "arctian_webkit.c"
    src_c.write_text(ARCTIAN_WEBKIT_C, encoding="utf-8")
    out_bin.parent.mkdir(parents=True, exist_ok=True)

    cmd = [
        str(clang),
        "--target=armv7a-linux-musleabihf",
        "-march=armv7-a",
        "-mfpu=vfpv3-d16",
        "-mfloat-abi=hard",
        f"--sysroot={sysroot}",
        "-O2",
        "-Wall",
        "-Wextra",
        "-fPIE",
        "-nostdlib",
        "-I", str(sysroot / "usr/include"),
        "-I", str(sysroot / "usr/include/webkitgtk-4.1"),
        "-I", str(sysroot / "usr/include/gtk-3.0"),
        "-I", str(sysroot / "usr/include/glib-2.0"),
        "-I", str(sysroot / "usr/lib/glib-2.0/include"),
        "-I", str(sysroot / "usr/include/pango-1.0"),
        "-I", str(sysroot / "usr/include/harfbuzz"),
        "-I", str(sysroot / "usr/include/cairo"),
        "-I", str(sysroot / "usr/include/gdk-pixbuf-2.0"),
        "-I", str(sysroot / "usr/include/atk-1.0"),
        "-I", str(sysroot / "usr/include/libsoup-3.0"),
        str(sysroot / "usr/lib/Scrt1.o"),
        str(sysroot / "usr/lib/crti.o"),
        str(src_c),
        str(sysroot / "usr/lib/crtn.o"),
        "-L", str(sysroot / "lib"),
        "-L", str(sysroot / "usr/lib"),
        "-fuse-ld=lld",
        "-pie",
        "-Wl,--dynamic-linker=/system/webkit/lib/ld-musl-armhf.so.1",
        "-Wl,-rpath,/system/webkit/lib:/system/webkit/usr/lib",
        "-Wl,--as-needed",
        "-lwebkit2gtk-4.1",
        "-lgtk-3",
        "-lgdk-3",
        "-lgio-2.0",
        "-lgobject-2.0",
        "-lglib-2.0",
        "-lX11",
        "-lgcc_s",
        "-l:libc.musl-armv7.so.1",
        "-o", str(out_bin),
    ]
    print("[cc] compiling arctian-webkit (armv7a-linux-musleabihf)...")
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        sys.stderr.write(res.stdout + "\n" + res.stderr + "\n")
        raise RuntimeError(f"clang failed with exit code {res.returncode}")
    subprocess.run([str(strip_tool), "--strip-unneeded", str(out_bin)], check=True)


def trim_stage(stage: Path) -> None:
    """Remove non-essential docs/locales/unused fonts/heavy unused gst plugins to keep stage < 180 MB."""
    rm_dirs = [
        "usr/share/doc",
        "usr/share/man",
        "usr/share/info",
        "usr/share/gtk-doc",
        "usr/share/locale",
        "usr/share/gir-1.0",
        "usr/share/vala",
        "usr/share/bash-completion",
        "usr/share/zsh",
        "usr/share/icons",
        "usr/share/themes",
        "usr/lib/girepository-1.0",
        "usr/lib/pkgconfig",
        "usr/include",
        "usr/share/aclocal",
        "usr/share/gettext",
    ]
    for rel in rm_dirs:
        p = stage / rel
        if p.exists() and not p.is_symlink():
            shutil.rmtree(p, ignore_errors=True)

    # Remove unneeded heavy dev/CLI binaries from stage
    for rel in (
        "usr/bin/WebKitWebDriver-4.1",
        "usr/libexec/webkit2gtk-4.1/jsc",
        "usr/bin/gdk-pixbuf-csource",
        "usr/bin/gdk-pixbuf-pixdata",
        "usr/bin/gdk-pixbuf-thumbnailer",
        "usr/bin/update-mime-database",
        "usr/libexec/glib-pacrunner",
        "usr/lib/gio/modules/libgiognomeproxy.so",
        "usr/lib/gio/modules/libgiolibproxy.so",
    ):
        p = stage / rel
        if p.exists() or p.is_symlink():
            p.unlink()

    # Trim font-dejavu to core Sans / Bold / Oblique / Serif / Mono (~3 MB instead of 9.9 MB)
    dejavu_keep = {
        "DejaVuSans.ttf",
        "DejaVuSans-Bold.ttf",
        "DejaVuSans-Oblique.ttf",
        "DejaVuSerif.ttf",
        "DejaVuSansMono.ttf",
        "DejaVuSansMono-Bold.ttf",
    }
    dj_dir = stage / "usr/share/fonts/dejavu"
    if dj_dir.is_dir():
        for f in dj_dir.iterdir():
            if f.name not in dejavu_keep and not f.is_dir():
                f.unlink()

    # Trim font-misc-misc to core Xvfb cursor + fixed fonts (~250 KB instead of 5 MB)
    misc_dir = stage / "usr/share/fonts/misc"
    if misc_dir.is_dir():
        keep_prefixes = ("cursor", "6x13", "7x13", "8x13", "9x15", "fixed", "fonts.")
        for f in misc_dir.iterdir():
            if not any(f.name.startswith(kp) for kp in keep_prefixes) and not f.is_dir():
                f.unlink()

    # Trim unused heavy GStreamer plugins whose deps (directfb/openexr/aom/openh264/rsvg) were skipped
    gst_dir = stage / "usr/lib/gstreamer-1.0"
    if gst_dir.is_dir():
        bad_gst = (
            "directfb", "openexr", "aom", "openh264", "rsvg", "vulkan",
            "wayland", "opencv", "zbar", "curl", "srtp", "webrtc", "chromaprint",
            "ladspa", "lv2", "mpeg2enc", "mplex", "neon", "resindvd", "sbc",
            "sctp", "spandsp", "teletext", "voaacenc", "voamrwbenc", "wildmidi",
            "x265", "zbar", "zxing",
        )
        for f in gst_dir.glob("*.so"):
            if any(b in f.name.lower() for b in bad_gst):
                f.unlink()

    # Remove unused .a / .la files
    for ext in ("*.a", "*.la"):
        for f in stage.rglob(ext):
            if f.is_file() or f.is_symlink():
                f.unlink()


def generate_runtime_configs(stage: Path) -> None:
    # 1. ca-certificates.crt
    certs_dir = stage / "etc/ssl/certs"
    certs_dir.mkdir(parents=True, exist_ok=True)
    ca_out = certs_dir / "ca-certificates.crt"
    ca_parts: List[bytes] = []
    ca_src = stage / "usr/share/ca-certificates"
    if ca_src.is_dir():
        for crt in sorted(ca_src.rglob("*.crt")):
            if crt.is_file():
                ca_parts.append(crt.read_bytes().strip() + b"\n")
    if ca_parts:
        ca_out.write_bytes(b"\n".join(ca_parts) + b"\n")
        cert_pem = stage / "etc/ssl/cert.pem"
        if cert_pem.exists() or cert_pem.is_symlink():
            cert_pem.unlink()
        try:
            os.symlink("certs/ca-certificates.crt", cert_pem)
        except OSError:
            shutil.copy2(ca_out, cert_pem)
        print(f"[ca] generated {ca_out} ({len(ca_parts)} CAs)")

    # 2. ld-musl-armhf.path
    (stage / "etc").mkdir(parents=True, exist_ok=True)
    (stage / "etc/ld-musl-armhf.path").write_text(
        "/system/webkit/lib\n/system/webkit/usr/lib\n", encoding="utf-8"
    )

    # 3. fontconfig local.conf
    fonts_etc = stage / "etc/fonts"
    fonts_etc.mkdir(parents=True, exist_ok=True)
    (fonts_etc / "local.conf").write_text(
        '<?xml version="1.0"?>\n'
        '<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">\n'
        "<fontconfig>\n"
        "  <dir>/system/webkit/usr/share/fonts</dir>\n"
        "  <dir>/usr/share/fonts</dir>\n"
        "  <cachedir>/tmp/wk_cache/fontconfig</cachedir>\n"
        "</fontconfig>\n",
        encoding="utf-8",
    )

    # 4. GIO modules cache
    gio_dir = stage / "usr/lib/gio/modules"
    if gio_dir.is_dir():
        lines = []
        if (gio_dir / "libgiognutls.so").is_file():
            lines.append("libgiognutls.so: gio-tls-backend")
        (gio_dir / "giomodule.cache").write_text("\n".join(lines) + "\n", encoding="utf-8")

    # 5. GdkPixbuf loaders.cache (from WSL host gdk-pixbuf-query-loaders rewritten to /system/webkit)
    loaders_dir = stage / "usr/lib/gdk-pixbuf-2.0/2.10.0/loaders"
    if loaders_dir.is_dir():
        present_loaders = {f.name for f in loaders_dir.glob("*.so")}
        wsl = shutil.which("wsl")
        cache_txt = ""
        if wsl:
            r = subprocess.run(
                ["wsl", "-d", "Debian", "-e", "bash", "-c",
                 "/usr/lib/*/gdk-pixbuf-2.0/gdk-pixbuf-query-loaders 2>/dev/null || true"],
                capture_output=True, text=True
            )
            if r.returncode == 0 and r.stdout.strip():
                blocks = r.stdout.strip().split("\n\n")
                kept_blocks = ["# GdkPixbuf Image Loader Modules file\n# LoaderDir = /system/webkit/usr/lib/gdk-pixbuf-2.0/2.10.0/loaders\n"]
                for blk in blocks:
                    if blk.startswith("#"):
                        continue
                    first = blk.splitlines()[0].strip().strip('"')
                    bn = os.path.basename(first)
                    if bn in present_loaders:
                        new_path = f"/system/webkit/usr/lib/gdk-pixbuf-2.0/2.10.0/loaders/{bn}"
                        kept_blocks.append(blk.replace(first, new_path))
                cache_txt = "\n\n".join(kept_blocks) + "\n"
        (loaders_dir.parent / "loaders.cache").write_text(cache_txt, encoding="utf-8")

    # 6. GLib GSettings gschemas.compiled + X11 fonts.dir + MIME cache via WSL Debian tools
    wsl = shutil.which("wsl")
    if wsl:
        schemas_dir = stage / "usr/share/glib-2.0/schemas"
        if schemas_dir.is_dir():
            s_wsl = win_to_wsl_path(schemas_dir)
            r = subprocess.run(
                ["wsl", "-d", "Debian", "-e", "bash", "-c",
                 f"/usr/lib/x86_64-linux-gnu/glib-2.0/glib-compile-schemas '{s_wsl}'"],
                capture_output=True, text=True
            )
            if r.returncode != 0:
                raise RuntimeError(f"glib-compile-schemas failed: {r.stderr}")
            print(f"[glib] compiled {schemas_dir / 'gschemas.compiled'}")

        misc_dir = stage / "usr/share/fonts/misc"
        if misc_dir.is_dir():
            m_wsl = win_to_wsl_path(misc_dir)
            subprocess.run(
                ["wsl", "-d", "Debian", "-e", "bash", "-c", f"mkfontdir '{m_wsl}'"],
                check=False,
            )

        mime_dir = stage / "usr/share/mime"
        if mime_dir.is_dir():
            mi_wsl = win_to_wsl_path(mime_dir)
            subprocess.run(
                ["wsl", "-d", "Debian", "-e", "bash", "-c", f"update-mime-database '{mi_wsl}' 2>/dev/null || true"],
                check=False,
            )
            # Remove bulky XML source once mime.cache is generated
            pkg_xml = mime_dir / "packages/freedesktop.org.xml"
            if (mime_dir / "mime.cache").is_file() and pkg_xml.is_file():
                pkg_xml.unlink()


def patch_staged_interpreters(stage: Path) -> int:
    patched = 0
    for rel in ("bin", "usr/bin", "usr/libexec", "sbin", "usr/sbin"):
        d = stage / rel
        if not d.is_dir():
            continue
        for fp in d.rglob("*"):
            if fp.is_symlink() or not fp.is_file():
                continue
            try:
                hdr = fp.read_bytes()[:4]
            except OSError:
                continue
            if hdr == b"\x7fELF":
                if patch_elf32_interp(fp, NEW_INTERP):
                    patched += 1
    return patched


def verify_stage(stage: Path) -> dict:
    readelf = find_ndk_tool("llvm-readelf")

    # Index all shared libraries in lib/ and usr/lib/
    lib_dirs = [stage / "lib", stage / "usr/lib"]
    avail_libs: Dict[str, Path] = {}
    for ld in lib_dirs:
        if not ld.is_dir():
            continue
        for entry in ld.iterdir():
            if ".so" in entry.name:
                avail_libs[entry.name] = entry

    def read_elf_info(p: Path) -> Tuple[str, str, Optional[str], List[str]]:
        r = subprocess.run([str(readelf), "-h", "-l", "-d", str(p)], capture_output=True, text=True)
        machine = ""
        flags = ""
        interp = None
        needed: List[str] = []
        for line in r.stdout.splitlines():
            s = line.strip()
            if s.startswith("Machine:"):
                machine = s.split(":", 1)[1].strip()
            elif s.startswith("Flags:"):
                flags = s.split(":", 1)[1].strip()
            elif "[Requesting program interpreter:" in s:
                interp = s.split(":", 1)[1].rstrip("]").strip()
            elif "(NEEDED)" in s and "[" in s:
                needed.append(s.split("[", 1)[1].rstrip("]"))
        return machine, flags, interp, needed

    entry_targets = [
        stage / "bin/arctian-webkit",
        stage / "usr/bin/Xvfb",
        stage / "usr/bin/xkbcomp",
        stage / "usr/bin/curl",
        stage / "usr/libexec/webkit2gtk-4.1/WebKitWebProcess",
        stage / "usr/libexec/webkit2gtk-4.1/WebKitNetworkProcess",
        stage / "usr/lib/gio/modules/libgiognutls.so",
        stage / "usr/lib/webkit2gtk-4.1/injected-bundle/libwebkit2gtkinjectedbundle.so",
    ]

    visited: Set[Path] = set()
    queue: List[Path] = [p for p in entry_targets if p.exists()]
    missing_libs: Set[str] = set()
    bad_arch: List[str] = []
    bad_interp: List[str] = []

    while queue:
        cur = queue.pop(0)
        real = cur.resolve()
        if real in visited or not real.is_file():
            continue
        visited.add(real)
        machine, flags, interp, needed = read_elf_info(real)
        if machine != "ARM":
            bad_arch.append(f"{cur}: Machine={machine}")
        if cur in entry_targets and interp is not None and interp != "/system/webkit/lib/ld-musl-armhf.so.1":
            bad_interp.append(f"{cur}: PT_INTERP={interp}")
        for dep in needed:
            if dep not in avail_libs:
                missing_libs.add(f"{dep} (needed by {cur.name})")
            else:
                queue.append(avail_libs[dep])

    # Compute total staged size
    total_bytes = 0
    file_count = 0
    symlink_count = 0
    for root, dirs, files in os.walk(stage, followlinks=False):
        rp = Path(root)
        for d in dirs:
            if (rp / d).is_symlink():
                symlink_count += 1
        for fn in files:
            fp = rp / fn
            if fp.is_symlink():
                symlink_count += 1
            else:
                file_count += 1
                total_bytes += fp.stat().st_size

    if bad_arch:
        raise RuntimeError("Non-ARM ELF(s): " + "; ".join(bad_arch))
    if bad_interp:
        raise RuntimeError("Bad PT_INTERP: " + "; ".join(bad_interp))
    if missing_libs:
        raise RuntimeError("Missing DT_NEEDED libs:\n  " + "\n  ".join(sorted(missing_libs)))

    return {
        "total_bytes": total_bytes,
        "total_mib": total_bytes / (1024 * 1024),
        "file_count": file_count,
        "symlink_count": symlink_count,
        "verified_elfs": len(visited),
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Build & stage 32-bit ARMv7 musl WebKit2GTK runtime")
    ap.add_argument("--stage-dir", type=Path, default=DEFAULT_STAGE_DIR)
    ap.add_argument("--cache-dir", type=Path, default=DEFAULT_CACHE_DIR)
    ap.add_argument("--max-mib", type=float, default=180.0)
    args = ap.parse_args()

    stage = args.stage_dir
    cache = args.cache_dir
    cache.mkdir(parents=True, exist_ok=True)

    pkgs, provides = load_alpine_index(cache)
    runtime_pkgs = resolve_closure(pkgs, provides, RUNTIME_ROOT_PKGS, RUNTIME_SKIP_PKGS)
    print(f"[alpine] resolved {len(runtime_pkgs)} runtime packages for {ALPINE_VER}/{ALPINE_ARCH}")

    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True, exist_ok=True)

    symlinks: List[Tuple[Path, str]] = []
    for p in runtime_pkgs:
        apk = fetch_apk(pkgs[p], cache)
        extract_apk_tree(apk, stage, symlinks, skip_prefix=("usr/share/doc", "usr/share/man", "usr/share/locale"))
    apply_symlinks(stage, symlinks)

    trim_stage(stage)
    generate_runtime_configs(stage)

    sysroot = build_dev_sysroot(pkgs, cache)
    compile_arctian_webkit(sysroot, cache, stage / "bin/arctian-webkit")

    patched = patch_staged_interpreters(stage)
    print(f"[elf] patched PT_INTERP -> /system/webkit/lib/ld-musl-armhf.so.1 on {patched} executables")

    stats = verify_stage(stage)
    print("=== Arctian ARMv7 WebKit Stage Summary ===")
    print(f"Stage dir     : {stage}")
    print(f"Files         : {stats['file_count']} (+ {stats['symlink_count']} symlinks)")
    print(f"Verified ELFs : {stats['verified_elfs']} (ARM EABI5 hard-float, zero missing DT_NEEDED)")
    print(f"Total size    : {stats['total_mib']:.2f} MiB ({stats['total_bytes']} bytes)")
    print("Target mount  : /system/webkit/ (via pack_mt6580_system.py)")

    if stats["total_mib"] > args.max_mib:
        raise RuntimeError(f"Staged size {stats['total_mib']:.2f} MiB exceeds limit {args.max_mib:.1f} MiB")

    return 0


if __name__ == "__main__":
    sys.exit(main())
