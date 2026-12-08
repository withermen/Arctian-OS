/* Arctian OS Ring-3 WebView Demo & Headless Self-Test */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "arctian/webview.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char DEMO_HTML[] =
    "<!DOCTYPE html>\n"
    "<html lang=\"tr\">\n"
    "<head>\n"
    "  <meta charset=\"utf-8\">\n"
    "  <title>Arctian WebView Demo</title>\n"
    "  <style>\n"
    "    body { margin: 0; font-family: sans-serif; background: #0b1220; color: #e2e8f0; display: flex; flex-direction: column; align-items: center; justify-content: center; height: 100vh; }\n"
    "    .card { background: #131f35; border: 1px solid #2dd4bf55; border-radius: 14px; padding: 28px 36px; max-width: 640px; box-shadow: 0 18px 40px rgba(0,0,0,0.45); }\n"
    "    h1 { margin: 0 0 10px; color: #38bdf8; font-size: 24px; }\n"
    "    p { color: #cbd5e1; line-height: 1.5; }\n"
    "    canvas { display: block; margin-top: 16px; border-radius: 8px; border: 1px solid #334155; background: #020617; }\n"
    "  </style>\n"
    "</head>\n"
    "<body>\n"
    "  <div class=\"card\">\n"
    "    <h1>Arctian Ring-3 WebView API</h1>\n"
    "    <p>Gecko / Firefox 161.0.1 + Wayland + Software WebRender + WebGL viewport.</p>\n"
    "    <canvas id=\"c\" width=\"560\" height=\"180\"></canvas>\n"
    "  </div>\n"
    "  <script>\n"
    "    const cv = document.getElementById('c');\n"
    "    const gl = cv.getContext('webgl') || cv.getContext('2d');\n"
    "    if (gl && gl.clearColor) {\n"
    "      let t = 0;\n"
    "      function tick() {\n"
    "        t += 0.02;\n"
    "        gl.clearColor(0.05 + 0.04 * Math.sin(t), 0.14, 0.28 + 0.08 * Math.cos(t), 1.0);\n"
    "        gl.clear(gl.COLOR_BUFFER_BIT);\n"
    "        requestAnimationFrame(tick);\n"
    "      }\n"
    "      tick();\n"
    "    }\n"
    "  </script>\n"
    "</body>\n"
    "</html>\n";

static int read_text_file(const char *path, char *buf, size_t buf_sz) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    size_t total = 0;
    while (total + 1 < buf_sz) {
        ssize_t n = read(fd, buf + total, buf_sz - 1 - total);
        if (n <= 0) break;
        total += (size_t)n;
    }
    close(fd);
    buf[total] = '\0';
    return (int)total;
}

static int file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static int run_headless_test(void) {
    setenv("ARCTIAN_WEBVIEW_HEADLESS", "1", 1);

    const char *prof_id = "headless_demo";
    const char *prof_dir = "/tmp/arctian_wv/headless_demo";
    const char *user_js = "/tmp/arctian_wv/headless_demo/user.js";
    const char *user_css = "/tmp/arctian_wv/headless_demo/chrome/userChrome.css";
    const char *html_file = "/tmp/arctian_wv/headless_demo/index.html";

    const char *initial_html = "<html><body><h1>Initial</h1></body></html>";
    arctian_webview_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.html = initial_html;
    opts.html_len = strlen(initial_html);
    opts.title = "Headless WebView Test";
    opts.profile_id = prof_id;
    opts.width = 1024;
    opts.height = 680;
    opts.app_mode = 1;
    opts.enable_webgl = 1;

    arctian_webview_t *wv = arctian_webview_create(&opts);
    if (!wv) {
        fprintf(stderr, "headless-test: arctian_webview_create failed\n");
        return 1;
    }

    char buf[4096];
    if (read_text_file(user_js, buf, sizeof(buf)) <= 0) {
        fprintf(stderr, "headless-test: missing user.js\n");
        arctian_webview_destroy(wv);
        return 1;
    }
    if (!strstr(buf, "webgl.force-enabled\", true") ||
        !strstr(buf, "gfx.webrender.software\", true") ||
        !strstr(buf, "toolkit.legacyUserProfileCustomizations.stylesheets\", true") ||
        !strstr(buf, "MOZ_ENABLE_WAYLAND=1") ||
        !strstr(buf, "LIBGL_ALWAYS_SOFTWARE=1")) {
        fprintf(stderr, "headless-test: user.js missing required WebGL/Wayland prefs\n");
        arctian_webview_destroy(wv);
        return 1;
    }

    if (read_text_file(user_css, buf, sizeof(buf)) <= 0 ||
        !strstr(buf, "#TabsToolbar") || !strstr(buf, "#nav-bar")) {
        fprintf(stderr, "headless-test: missing or invalid userChrome.css in app_mode=1\n");
        arctian_webview_destroy(wv);
        return 1;
    }

    if (read_text_file(html_file, buf, sizeof(buf)) <= 0 ||
        strcmp(buf, initial_html) != 0) {
        fprintf(stderr, "headless-test: initial index.html mismatch\n");
        arctian_webview_destroy(wv);
        return 1;
    }

    arctian_webview_state_t st = arctian_webview_poll(wv);
    if (st != ARCTIAN_WV_READY) {
        fprintf(stderr, "headless-test: expected READY after create+poll, got %d\n", (int)st);
        arctian_webview_destroy(wv);
        return 1;
    }

    const char *updated_html = "<html><body><h1>Updated HTML</h1></body></html>";
    if (arctian_webview_load_html(wv, updated_html, strlen(updated_html)) != 0) {
        fprintf(stderr, "headless-test: arctian_webview_load_html failed\n");
        arctian_webview_destroy(wv);
        return 1;
    }
    if (read_text_file(html_file, buf, sizeof(buf)) <= 0 ||
        strcmp(buf, updated_html) != 0) {
        fprintf(stderr, "headless-test: updated index.html mismatch\n");
        arctian_webview_destroy(wv);
        return 1;
    }
    if (arctian_webview_poll(wv) != ARCTIAN_WV_READY) {
        fprintf(stderr, "headless-test: expected READY after load_html+poll\n");
        arctian_webview_destroy(wv);
        return 1;
    }

    if (arctian_webview_navigate(wv, "https://example.org/arctian") != 0) {
        fprintf(stderr, "headless-test: arctian_webview_navigate failed\n");
        arctian_webview_destroy(wv);
        return 1;
    }
    if (arctian_webview_wait(wv) != 0) {
        fprintf(stderr, "headless-test: arctian_webview_wait failed\n");
        arctian_webview_destroy(wv);
        return 1;
    }

    arctian_webview_destroy(wv);
    if (file_exists(prof_dir)) {
        fprintf(stderr, "headless-test: profile dir not cleaned up after destroy\n");
        return 1;
    }

    /* Verify app_mode=0 omits userChrome.css and open_url works cleanly */
    arctian_webview_opts_t browser_opts;
    memset(&browser_opts, 0, sizeof(browser_opts));
    browser_opts.url = "https://arctian.local";
    browser_opts.profile_id = "headless_browser";
    browser_opts.app_mode = 0;
    browser_opts.enable_webgl = 1;

    arctian_webview_t *bwv = arctian_webview_create(&browser_opts);
    if (!bwv) {
        fprintf(stderr, "headless-test: browser mode create failed\n");
        return 1;
    }
    if (file_exists("/tmp/arctian_wv/headless_browser/chrome/userChrome.css")) {
        fprintf(stderr, "headless-test: userChrome.css should not exist when app_mode=0\n");
        arctian_webview_destroy(bwv);
        return 1;
    }
    arctian_webview_destroy(bwv);

    if (arctian_webview_open_url("https://arctian.local/docs", "Docs", 1) != 0) {
        fprintf(stderr, "headless-test: arctian_webview_open_url failed\n");
        return 1;
    }

    printf("[webview_demo --headless-test] create/load_html/navigate/poll/wait/destroy/open_url: ALL CHECKS PASSED\n");
    return 0;
}

int main(int argc, char **argv) {
    const char *url = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--headless-test") == 0) {
            return run_headless_test();
        }
        if (argv[i][0] != '-' && !url) {
            url = argv[i];
        }
    }

    arctian_webview_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    if (url) {
        opts.url = url;
    } else {
        opts.html = DEMO_HTML;
        opts.html_len = sizeof(DEMO_HTML) - 1u;
    }
    opts.title = "Arctian WebView Demo";
    opts.width = 1080;
    opts.height = 720;
    opts.app_mode = 1;
    opts.enable_webgl = 1;

    arctian_webview_t *wv = arctian_webview_create(&opts);
    if (!wv) {
        fprintf(stderr, "webview_demo: failed to start WebView\n");
        return 1;
    }

    int rc = arctian_webview_wait(wv);
    arctian_webview_destroy(wv);
    return (rc == 0) ? 0 : 1;
}
