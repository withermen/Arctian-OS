/* Ring-3 HTML App Launcher (Static-PIE ELF64) for Arctian OS
 *
 * Launches standalone HTML5/WebGL apps packaged with tools/html2wlf.py:
 *   1. Locates the embedded "ARCHTML1" trailer in its own .wlf container
 *      (checking argv[0], /proc/self/exe, /apps/<id>.wlf, C:/apps/<id>.wlf).
 *   2. Extracts HTML bytes to /tmp/htmlapps/<id>/index.html.
 *   3. Creates an isolated Firefox profile at /tmp/htmlapps/<id>/profile
 *      with user.js (WebGL, Software WebRender, userChrome, localStorage,
 *      autoplay, telemetry/first-run disabled) and chrome/userChrome.css
 *      (hiding #TabsToolbar and #nav-bar for a clean frameless app window).
 *   4. Ensures /opt/firefox/usr/lib/firefox/firefox exists (runs
 *      /apps/firefox.wlf --extract-only if needed).
 *   5. Starts /opt/firefox/usr/bin/arctian-wayland (or /apps/arctian-wayland.wlf)
 *      if /run/user/1000/wayland-0 is not active.
 *   6. Sets Wayland/Firefox environment variables and execve's Firefox on
 *      file:///tmp/htmlapps/<id>/index.html.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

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

#define WAYLAND_RUNTIME_DIR  "/run/user/1000"
#define WAYLAND_SOCKET_NAME  "wayland-0"
#define WAYLAND_SOCKET_PATH  WAYLAND_RUNTIME_DIR "/" WAYLAND_SOCKET_NAME

#define OPT_FIREFOX_DIR      "/opt/firefox"
#define FIREFOX_HOME_DIR     OPT_FIREFOX_DIR "/home"
#define BUNDLED_WAYLAND_BIN  OPT_FIREFOX_DIR "/usr/bin/arctian-wayland"
#define FALLBACK_WAYLAND     "/apps/arctian-wayland.wlf"
#define FALLBACK_WAYLAND_C   "C:/apps/arctian-wayland.wlf"
#define FIREFOX_BIN          OPT_FIREFOX_DIR "/usr/lib/firefox/firefox"

#define BUNDLED_LD_MUSL      OPT_FIREFOX_DIR "/lib/ld-musl-x86_64.so.1"
#define SYSTEM_LD_MUSL       "/lib/ld-musl-x86_64.so.1"
#define SYSTEM_LIBC_MUSL     "/lib/libc.musl-x86_64.so.1"
#define BUNDLED_LD_PATH_CFG  OPT_FIREFOX_DIR "/etc/ld-musl-x86_64.path"
#define SYSTEM_LD_PATH_CFG   "/etc/ld-musl-x86_64.path"

#define HTMLAPPS_ROOT        "/tmp/htmlapps"

#define ARCHTML_MAGIC        "ARCHTML1"
#define WLF_SIG_MAGIC        "ASG1"
#define WLF_SIG_TRAILER_SZ   260u /* "ASG1" (4) + RSA-2048 (256) */

#define STREAM_CHUNK_SZ      (64u * 1024u)
#define STREAM_CHUNK_FALLBK  (16u * 1024u)
#define MAX_META_BYTES       (64u * 1024u)

typedef struct __attribute__((packed)) {
    uint64_t html_offset;
    uint64_t html_size;
    uint64_t meta_offset;
    uint64_t meta_size;
    char     magic[8];
} archtml_footer_t;

_Static_assert(sizeof(archtml_footer_t) == 40, "archtml_footer_t must be 40 bytes");

typedef struct {
    char id[64];
    char title[128];
} html_meta_t;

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

static int write_text_file(const char *path, const char *text, mode_t mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) {
        return -1;
    }
    int rc = write_full(fd, text, strlen(text));
    close(fd);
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

/* ---- ARCHTML1 Trailer Locator & Metadata Parser ---- */

static int try_read_footer_at(int fd, uint64_t off, uint64_t file_size,
                              archtml_footer_t *ft_out) {
    archtml_footer_t ft;
    if (pread_full(fd, &ft, sizeof(ft), off) != (ssize_t)sizeof(ft)) {
        return 0;
    }
    if (memcmp(ft.magic, ARCHTML_MAGIC, 8) != 0) {
        return 0;
    }
    if (ft.html_size == 0 || ft.html_offset > file_size ||
        ft.html_size > file_size - ft.html_offset) {
        return 0;
    }
    if (ft.meta_size > MAX_META_BYTES || ft.meta_offset > file_size ||
        ft.meta_size > file_size - ft.meta_offset) {
        return 0;
    }
    *ft_out = ft;
    return 1;
}

static int find_embedded_html(int fd, archtml_footer_t *ft_out) {
    off_t end = lseek(fd, 0, SEEK_END);
    if (end < (off_t)sizeof(archtml_footer_t)) {
        return 0;
    }
    uint64_t file_size = (uint64_t)end;

    /* Signed .wlf places ASG1 + 256B RSA-2048 signature at EOF */
    if (file_size >= (uint64_t)(WLF_SIG_TRAILER_SZ + sizeof(archtml_footer_t))) {
        char sig_magic[4];
        if (pread_full(fd, sig_magic, 4, file_size - WLF_SIG_TRAILER_SZ) == 4 &&
            memcmp(sig_magic, WLF_SIG_MAGIC, 4) == 0) {
            if (try_read_footer_at(fd,
                                     file_size - WLF_SIG_TRAILER_SZ - sizeof(archtml_footer_t),
                                     file_size, ft_out)) {
                return 1;
            }
        }
    }

    /* Unsigned .wlf / raw combined image places ARCHTML1 footer directly at EOF */
    return try_read_footer_at(fd, file_size - sizeof(archtml_footer_t),
                              file_size, ft_out);
}

static int ends_with_ci(const char *s, const char *suffix) {
    size_t sl = strlen(s);
    size_t sufl = strlen(suffix);
    if (sl < sufl) return 0;
    const char *p = s + (sl - sufl);
    for (size_t i = 0; i < sufl; i++) {
        char a = p[i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static int open_self_wlf(int argc, char **argv, const char *explicit_path,
                         archtml_footer_t *ft_out) {
    const char *fixed[4];
    int nf = 0;

    if (explicit_path && explicit_path[0]) {
        fixed[nf++] = explicit_path;
    }
    if (argc > 0 && argv && argv[0] && argv[0][0]) {
        fixed[nf++] = argv[0];
    }
    fixed[nf++] = "/proc/self/exe";

    for (int i = 0; i < nf; i++) {
        int fd = open(fixed[i], O_RDONLY);
        if (fd < 0) continue;
        if (find_embedded_html(fd, ft_out)) {
            return fd;
        }
        close(fd);
    }

    /* Fallback: derive /apps/<name>.wlf and C:/apps/<name>.wlf from argv[0] */
    if (argc > 0 && argv && argv[0] && argv[0][0]) {
        const char *slash = strrchr(argv[0], '/');
        const char *bslash = strrchr(argv[0], '\\');
        const char *base = argv[0];
        if (slash && slash[1]) base = slash + 1;
        if (bslash && bslash > base && bslash[1]) base = bslash + 1;

        static const char *dirs[] = {
            "/apps", "C:/apps", "/indirilenler", "/belgeler"
        };
        const char *ext = ends_with_ci(base, ".wlf") ? "" : ".wlf";
        for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
            char cand[512];
            int n = snprintf(cand, sizeof(cand), "%s/%s%s", dirs[i], base, ext);
            if (n <= 0 || (size_t)n >= sizeof(cand)) continue;
            int fd = open(cand, O_RDONLY);
            if (fd < 0) continue;
            if (find_embedded_html(fd, ft_out)) {
                return fd;
            }
            close(fd);
        }
    }

    return -1;
}

static void sanitize_id(const char *raw, char *out, size_t out_sz) {
    size_t j = 0;
    if (raw) {
        for (size_t i = 0; raw[i] && j + 1 < out_sz; i++) {
            char c = raw[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_') {
                out[j++] = c;
            }
        }
    }
    if (j == 0) {
        snprintf(out, out_sz, "htmlapp");
    } else {
        out[j] = '\0';
    }
}

static void parse_metadata(int fd, const archtml_footer_t *ft,
                           const char *argv0, html_meta_t *meta) {
    memset(meta, 0, sizeof(*meta));

    if (ft->meta_size > 0) {
        char *buf = (char *)malloc((size_t)ft->meta_size + 1u);
        if (buf) {
            ssize_t got = pread_full(fd, buf, (size_t)ft->meta_size, ft->meta_offset);
            if (got > 0) {
                buf[got] = '\0';
                char *p = buf;
                while (*p) {
                    char *nl = p;
                    while (*nl && *nl != '\n' && *nl != '\r') nl++;
                    char saved = *nl;
                    *nl = '\0';

                    char *eq = strchr(p, '=');
                    if (eq) {
                        *eq = '\0';
                        const char *k = p;
                        const char *v = eq + 1;
                        if (strcmp(k, "id") == 0) {
                            sanitize_id(v, meta->id, sizeof(meta->id));
                        } else if (strcmp(k, "title") == 0) {
                            snprintf(meta->title, sizeof(meta->title), "%s", v);
                        }
                    }

                    p = nl;
                    if (saved != '\0') {
                        p++;
                        while (*p == '\n' || *p == '\r') p++;
                    }
                }
            }
            free(buf);
        }
    }

    if (meta->id[0] == '\0') {
        const char *base = (argv0 && argv0[0]) ? argv0 : "htmlapp";
        const char *sl = strrchr(base, '/');
        if (sl && sl[1]) base = sl + 1;
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%s", base);
        char *dot = strrchr(tmp, '.');
        if (dot) *dot = '\0';
        sanitize_id(tmp, meta->id, sizeof(meta->id));
    }
    if (meta->title[0] == '\0') {
        snprintf(meta->title, sizeof(meta->title), "%s", meta->id);
    }
}

/* ---- HTML Extraction & Isolated Firefox Profile ---- */

static int extract_html_payload(int fd, const archtml_footer_t *ft,
                                const char *html_path) {
    int out_fd = open(html_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out_fd < 0) {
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
        unlink(html_path);
        return -1;
    }

    if (lseek(fd, (off_t)ft->html_offset, SEEK_SET) < 0) {
        free(buf);
        close(out_fd);
        unlink(html_path);
        return -1;
    }

    uint64_t remaining = ft->html_size;
    int err = 0;
    while (remaining > 0) {
        size_t want = buf_sz;
        if ((uint64_t)want > remaining) {
            want = (size_t)remaining;
        }
        ssize_t got = read(fd, buf, want);
        if (got < 0) {
            if (errno == EINTR) continue;
            err = 1;
            break;
        }
        if (got == 0) {
            err = 1;
            break;
        }
        if (write_full(out_fd, buf, (size_t)got) != 0) {
            err = 1;
            break;
        }
        remaining -= (uint64_t)got;
    }

    free(buf);
    close(out_fd);
    if (err) {
        unlink(html_path);
        return -1;
    }
    return 0;
}

static int prepare_firefox_profile(const char *profile_dir) {
    char chrome_dir[512];
    char user_js_path[512];
    char user_chrome_path[512];

    if (ensure_dir(profile_dir, 0755) != 0) return -1;
    if (snprintf(chrome_dir, sizeof(chrome_dir), "%s/chrome", profile_dir) >= (int)sizeof(chrome_dir)) {
        return -1;
    }
    if (ensure_dir(chrome_dir, 0755) != 0) return -1;

    if (snprintf(user_js_path, sizeof(user_js_path), "%s/user.js", profile_dir) >= (int)sizeof(user_js_path) ||
        snprintf(user_chrome_path, sizeof(user_chrome_path), "%s/userChrome.css", chrome_dir) >= (int)sizeof(user_chrome_path)) {
        return -1;
    }

    static const char user_js[] =
        "user_pref(\"webgl.force-enabled\", true);\n"
        "user_pref(\"webgl.disabled\", false);\n"
        "user_pref(\"gfx.webrender.software\", true);\n"
        "user_pref(\"toolkit.legacyUserProfileCustomizations.stylesheets\", true);\n"
        "user_pref(\"dom.storage.enabled\", true);\n"
        "user_pref(\"media.autoplay.default\", 0);\n"
        "user_pref(\"privacy.file_unique_origin\", false);\n"
        "user_pref(\"browser.startup.homepage_override.mstone\", \"ignore\");\n"
        "user_pref(\"startup.homepage_welcome_url\", \"\");\n"
        "user_pref(\"startup.homepage_welcome_url.additional\", \"\");\n"
        "user_pref(\"startup.homepage_override_url\", \"\");\n"
        "user_pref(\"browser.aboutwelcome.enabled\", false);\n"
        "user_pref(\"browser.shell.checkDefaultBrowser\", false);\n"
        "user_pref(\"browser.startup.firstrunSkipsHomepage\", true);\n"
        "user_pref(\"browser.tabs.warnOnClose\", false);\n"
        "user_pref(\"browser.sessionstore.resume_from_crash\", false);\n"
        "user_pref(\"datareporting.healthreport.uploadEnabled\", false);\n"
        "user_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\n"
        "user_pref(\"toolkit.telemetry.enabled\", false);\n"
        "user_pref(\"toolkit.telemetry.unified\", false);\n"
        "user_pref(\"toolkit.telemetry.archive.enabled\", false);\n"
        "user_pref(\"app.normandy.enabled\", false);\n"
        "user_pref(\"app.shield.optoutstudies.enabled\", false);\n"
        "user_pref(\"extensions.pocket.enabled\", false);\n";

    static const char user_chrome[] =
        "#TabsToolbar,\n"
        "#nav-bar,\n"
        "#PersonalToolbar,\n"
        "#toolbar-menubar {\n"
        "  visibility: collapse !important;\n"
        "  display: none !important;\n"
        "}\n"
        "#navigator-toolbox {\n"
        "  border: none !important;\n"
        "  min-height: 0 !important;\n"
        "  height: 0 !important;\n"
        "}\n";

    if (write_text_file(user_js_path, user_js, 0644) != 0) return -1;
    if (write_text_file(user_chrome_path, user_chrome, 0644) != 0) return -1;
    return 0;
}

/* ---- Firefox Runtime, Musl Loader & Wayland Compositor ---- */

static void ensure_musl_loader(void) {
    struct stat st;
    ensure_dir("/lib", 0755);

    if (stat(SYSTEM_LD_MUSL, &st) != 0 && stat(BUNDLED_LD_MUSL, &st) == 0) {
        copy_file(BUNDLED_LD_MUSL, SYSTEM_LD_MUSL, 0755);
    }
    if (stat(SYSTEM_LIBC_MUSL, &st) != 0 && stat(SYSTEM_LD_MUSL, &st) == 0) {
        if (symlink(SYSTEM_LD_MUSL, SYSTEM_LIBC_MUSL) != 0) {
            copy_file(BUNDLED_LD_MUSL, SYSTEM_LIBC_MUSL, 0755);
        }
    }
    if (stat(SYSTEM_LD_PATH_CFG, &st) != 0 && stat(BUNDLED_LD_PATH_CFG, &st) == 0) {
        ensure_dir("/etc", 0755);
        copy_file(BUNDLED_LD_PATH_CFG, SYSTEM_LD_PATH_CFG, 0644);
    }
}

static int ensure_firefox_runtime(void) {
    struct stat st;
    if (stat(FIREFOX_BIN, &st) == 0) {
        ensure_musl_loader();
        return 0;
    }

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "[html_runner] fork() failed: %s\n", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        char *fx_argv1[] = { "/apps/firefox.wlf", "--extract-only", NULL };
        execve("/apps/firefox.wlf", fx_argv1, environ);
        char *fx_argv2[] = { "C:/apps/firefox.wlf", "--extract-only", NULL };
        execve("C:/apps/firefox.wlf", fx_argv2, environ);
        _exit(127);
    }

    int status = 0;
    for (;;) {
        pid_t w = waitpid(pid, &status, 0);
        if (w < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "[html_runner] waitpid() failed: %s\n", strerror(errno));
            return -1;
        }
        break;
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "[html_runner] firefox.wlf --extract-only exited abnormally\n");
        return -1;
    }
    if (stat(FIREFOX_BIN, &st) != 0) {
        fprintf(stderr, "[html_runner] %s still missing after extraction\n", FIREFOX_BIN);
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
    } else if (stat(FALLBACK_WAYLAND, &st) == 0) {
        comp_bin = FALLBACK_WAYLAND;
    } else if (stat(FALLBACK_WAYLAND_C, &st) == 0) {
        comp_bin = FALLBACK_WAYLAND_C;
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
}

int main(int argc, char **argv) {
    int extract_only = 0;
    const char *explicit_path = NULL;
    if (argc >= 2 && strcmp(argv[1], "--extract-only") == 0) {
        extract_only = 1;
        if (argc >= 3 && argv[2] && argv[2][0]) {
            explicit_path = argv[2];
        }
    }

    archtml_footer_t ft;
    int self_fd = open_self_wlf(argc, argv, explicit_path, &ft);
    if (self_fd < 0) {
        fprintf(stderr, "[html_runner] ARCHTML1 trailer not found!\n");
        return 1;
    }

    html_meta_t meta;
    parse_metadata(self_fd, &ft, (argc > 0) ? argv[0] : NULL, &meta);

    ensure_dir("/tmp", 0777);
    ensure_dir(HTMLAPPS_ROOT, 0755);

    char app_dir[256];
    char html_path[320];
    char profile_dir[320];
    char file_url[352];

    if (snprintf(app_dir, sizeof(app_dir), "%s/%s", HTMLAPPS_ROOT, meta.id) >= (int)sizeof(app_dir) ||
        snprintf(html_path, sizeof(html_path), "%s/index.html", app_dir) >= (int)sizeof(html_path) ||
        snprintf(profile_dir, sizeof(profile_dir), "%s/profile", app_dir) >= (int)sizeof(profile_dir) ||
        snprintf(file_url, sizeof(file_url), "file://%s", html_path) >= (int)sizeof(file_url)) {
        close(self_fd);
        fprintf(stderr, "[html_runner] app id too long\n");
        return 1;
    }

    if (ensure_dir(app_dir, 0755) != 0) {
        close(self_fd);
        fprintf(stderr, "[html_runner] mkdir(%s): %s\n", app_dir, strerror(errno));
        return 1;
    }

    if (extract_html_payload(self_fd, &ft, html_path) != 0) {
        close(self_fd);
        fprintf(stderr, "[html_runner] failed to extract HTML to %s\n", html_path);
        return 1;
    }
    close(self_fd);

    if (prepare_firefox_profile(profile_dir) != 0) {
        fprintf(stderr, "[html_runner] failed to create Firefox profile at %s\n", profile_dir);
        return 1;
    }

    if (extract_only) {
        printf("[html_runner] OK id=%s title=%s html_bytes=%llu out=%s\n",
               meta.id, meta.title, (unsigned long long)ft.html_size, html_path);
        return 0;
    }

    ensure_dir(WAYLAND_RUNTIME_DIR, 0700);
    ensure_dir("/dev/shm", 0777);

    if (ensure_firefox_runtime() != 0) {
        return 1;
    }

    ensure_dir(FIREFOX_HOME_DIR, 0755);
    set_firefox_env();
    start_wayland_compositor_if_needed();

    char *ff_argv[] = {
        (char *)FIREFOX_BIN,
        "--no-remote",
        "--profile",
        profile_dir,
        file_url,
        NULL
    };

    execve(FIREFOX_BIN, ff_argv, environ);
    fprintf(stderr, "[html_runner] execve(%s) failed: %s\n",
            FIREFOX_BIN, strerror(errno));
    return 127;
}
