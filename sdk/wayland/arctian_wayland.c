/*
 * Arctian Wayland Compositor (Ring-3 standalone wire-protocol server)
 *
 * Bridges standard Wayland clients (weston-simple-shm, gtk3-demo, Firefox
 * MOZ_ENABLE_WAYLAND=1) to Arctian OS Ring-3 posix_gfx windows (syscalls 500..508).
 *
 * Supports --headless-test for host/WSL wire-protocol verification without
 * invoking Arctian kernel syscalls.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <arctian/gfx.h>

/* ---- Constants & Limits ---- */

#define WL_DISPLAY_ID            1u
#define WL_MAX_CLIENTS           32
#define WL_RECV_BUF_CAP          (64u * 1024u)
#define WL_SEND_BUF_CAP          (64u * 1024u)
#define WL_FD_QUEUE_CAP          128
#define WL_INIT_OBJ_CAP          512
#define WL_MAX_FRAME_CBS         64
#define WL_DEFAULT_OUT_W         1280
#define WL_DEFAULT_OUT_H         720
#define WL_MOBILE_PORTRAIT_W     480
#define WL_MOBILE_PORTRAIT_H     800

static int32_t wl_output_default_w(void) {
    const char *ew = getenv("ARCTIAN_WAYLAND_W");
    if (ew && atoi(ew) > 0) return (int32_t)atoi(ew);
    const char *mo = getenv("ARCTIAN_MOBILE_ORIENTATION");
    if (mo && strcmp(mo, "landscape") == 0) return WL_MOBILE_PORTRAIT_H;
    if (mo && strcmp(mo, "portrait") == 0) return WL_MOBILE_PORTRAIT_W;
    const char *mp = getenv("ARCTIAN_MOBILE_PORTRAIT");
    if (mp && strcmp(mp, "1") == 0) return WL_MOBILE_PORTRAIT_W;
    if (mp && strcmp(mp, "0") == 0) return WL_MOBILE_PORTRAIT_H;
    return WL_DEFAULT_OUT_W;
}

static int32_t wl_output_default_h(void) {
    const char *eh = getenv("ARCTIAN_WAYLAND_H");
    if (eh && atoi(eh) > 0) return (int32_t)atoi(eh);
    const char *mo = getenv("ARCTIAN_MOBILE_ORIENTATION");
    if (mo && strcmp(mo, "landscape") == 0) return WL_MOBILE_PORTRAIT_W;
    if (mo && strcmp(mo, "portrait") == 0) return WL_MOBILE_PORTRAIT_H;
    const char *mp = getenv("ARCTIAN_MOBILE_PORTRAIT");
    if (mp && strcmp(mp, "1") == 0) return WL_MOBILE_PORTRAIT_H;
    if (mp && strcmp(mp, "0") == 0) return WL_MOBILE_PORTRAIT_W;
    return WL_DEFAULT_OUT_H;
}

/* Wayland protocol enums */
#define WL_SHM_FORMAT_ARGB8888   0u
#define WL_SHM_FORMAT_XRGB8888   1u

#define WL_SEAT_CAP_POINTER      1u
#define WL_SEAT_CAP_KEYBOARD     2u

#define WL_POINTER_BTN_RELEASED  0u
#define WL_POINTER_BTN_PRESSED   1u
#define WL_POINTER_AXIS_VERTICAL 0u
#define WL_POINTER_AXIS_SRC_WHEEL 0u

#define WL_KEY_RELEASED          0u
#define WL_KEY_PRESSED           1u
#define WL_KEYMAP_FORMAT_XKB_V1  1u

#define WL_OUTPUT_MODE_CURRENT   1u
#define WL_OUTPUT_MODE_PREFERRED 2u

#define XDG_STATE_MAXIMIZED      1u
#define XDG_STATE_FULLSCREEN     2u
#define XDG_STATE_RESIZING       3u
#define XDG_STATE_ACTIVATED      4u

/* Linux evdev mouse buttons */
#define EVDEV_BTN_LEFT           0x110u
#define EVDEV_BTN_RIGHT          0x111u
#define EVDEV_BTN_MIDDLE         0x112u

/* Object types */
typedef enum {
    OBJ_NONE = 0,
    OBJ_DISPLAY,
    OBJ_REGISTRY,
    OBJ_COMPOSITOR,
    OBJ_SURFACE,
    OBJ_REGION,
    OBJ_SHM,
    OBJ_SHM_POOL,
    OBJ_BUFFER,
    OBJ_XDG_WM_BASE,
    OBJ_XDG_POSITIONER,
    OBJ_XDG_SURFACE,
    OBJ_XDG_TOPLEVEL,
    OBJ_XDG_POPUP,
    OBJ_SEAT,
    OBJ_POINTER,
    OBJ_KEYBOARD,
    OBJ_TOUCH,
    OBJ_OUTPUT,
    OBJ_DATA_DEVICE_MANAGER,
    OBJ_DATA_DEVICE,
    OBJ_DATA_SOURCE,
    OBJ_SUBCOMPOSITOR,
    OBJ_SUBSURFACE,
    OBJ_CALLBACK
} wl_obj_type_t;

typedef struct wl_client wl_client_t;

typedef struct {
    uint32_t      id;
    wl_obj_type_t type;
    uint32_t      version;
    void         *data;
} wl_obj_t;

typedef struct {
    int     fd;
    size_t  size;
    void   *map;
    int     refcount;
} wl_shm_pool_t;

typedef struct {
    wl_shm_pool_t *pool;
    int32_t        offset;
    int32_t        width;
    int32_t        height;
    int32_t        stride;
    uint32_t       format;
    uint32_t       obj_id;
} wl_buffer_t;

typedef struct {
    int32_t  x, y, w, h;
    int32_t  anchor_x, anchor_y, anchor_w, anchor_h;
    uint32_t anchor;
    uint32_t gravity;
    uint32_t constraint;
    int32_t  off_x, off_y;
} xdg_positioner_t;

typedef struct wl_surface wl_surface_t;

typedef struct {
    uint32_t      obj_id;
    uint32_t      xdg_surface_id;
    uint32_t      surface_id;
    char          title[128];
    char          app_id[128];
    int           win_fd;
    uint32_t     *fb;
    uint32_t      win_w;
    uint32_t      win_h;
    int           maximized;
    int           fullscreen;
    int           closed;
} xdg_toplevel_t;

typedef struct {
    uint32_t obj_id;
    uint32_t xdg_surface_id;
    uint32_t surface_id;
    uint32_t parent_xdg_surface_id;
    int32_t  x, y, w, h;
} xdg_popup_t;

typedef struct {
    uint32_t        obj_id;
    uint32_t        surface_id;
    uint32_t        role; /* OBJ_NONE, OBJ_XDG_TOPLEVEL, OBJ_XDG_POPUP */
    xdg_toplevel_t *toplevel;
    xdg_popup_t    *popup;
    int             initial_configure_sent;
    uint32_t        last_configure_serial;
    int32_t         geom_x, geom_y, geom_w, geom_h;
} xdg_surface_t;

typedef struct {
    uint32_t obj_id;
    uint32_t surface_id;
    uint32_t parent_surface_id;
    int32_t  pos_x;
    int32_t  pos_y;
    int      sync;
} wl_subsurface_t;

struct wl_surface {
    uint32_t         obj_id;
    uint32_t         current_buffer_id;
    uint32_t         pending_buffer_id;
    int              pending_attach;
    int32_t          pending_dx;
    int32_t          pending_dy;
    int              has_damage;
    int              has_committed_buf;
    int32_t          dmg_x0, dmg_y0, dmg_x1, dmg_y1;
    int32_t          buffer_scale;
    uint32_t         frame_cbs[WL_MAX_FRAME_CBS];
    size_t           frame_cb_count;
    xdg_surface_t   *xdg;
    wl_subsurface_t *sub;
    int              entered_output;
};

struct wl_client {
    int       fd;
    int       alive;

    uint8_t  *rbuf;
    size_t    rlen;
    size_t    rcap;

    uint8_t  *sbuf;
    size_t    slen;
    size_t    scap;

    int       fdq[WL_FD_QUEUE_CAP];
    size_t    fdq_head;
    size_t    fdq_count;

    wl_obj_t *objs;
    size_t    obj_cap;

    uint32_t  output_ids[8];
    size_t    output_count;
    uint32_t  seat_ids[8];
    uint32_t  seat_vers[8];
    size_t    seat_count;
    uint32_t  pointer_ids[8];
    uint32_t  pointer_vers[8];
    size_t    pointer_count;
    uint32_t  keyboard_ids[8];
    uint32_t  keyboard_vers[8];
    size_t    keyboard_count;

    uint32_t  kbd_focus_surface;
    uint32_t  ptr_focus_surface;
    uint32_t  last_xkb_mods;
};

typedef struct {
    int          headless;
    int          exit_on_disconnect;
    int          verbose;
    int          listen_fd;
    char         socket_path[256];
    wl_client_t  clients[WL_MAX_CLIENTS];
    uint32_t     next_serial;
    int          keymap_fd;
    size_t       keymap_size;
} compositor_t;

static compositor_t g_comp;
static volatile sig_atomic_t g_running = 1;

/* ---- Minimal Valid US XKB Keymap ---- */

static const char g_xkb_keymap_str[] =
"xkb_keymap {\n"
"xkb_keycodes \"evdev\" {\n"
"    minimum = 8;\n"
"    maximum = 255;\n"
"    <ESC> = 9;\n"
"    <AE01> = 10; <AE02> = 11; <AE03> = 12; <AE04> = 13; <AE05> = 14;\n"
"    <AE06> = 15; <AE07> = 16; <AE08> = 17; <AE09> = 18; <AE10> = 19;\n"
"    <AE11> = 20; <AE12> = 21; <BKSP> = 22; <TAB> = 23;\n"
"    <AD01> = 24; <AD02> = 25; <AD03> = 26; <AD04> = 27; <AD05> = 28;\n"
"    <AD06> = 29; <AD07> = 30; <AD08> = 31; <AD09> = 32; <AD10> = 33;\n"
"    <AD11> = 34; <AD12> = 35; <RTRN> = 36; <LCTL> = 37;\n"
"    <AC01> = 38; <AC02> = 39; <AC03> = 40; <AC04> = 41; <AC05> = 42;\n"
"    <AC06> = 43; <AC07> = 44; <AC08> = 45; <AC09> = 46; <AC10> = 47;\n"
"    <AC11> = 48; <TLDE> = 49; <LFSH> = 50; <BKSL> = 51;\n"
"    <AB01> = 52; <AB02> = 53; <AB03> = 54; <AB04> = 55; <AB05> = 56;\n"
"    <AB06> = 57; <AB07> = 58; <AB08> = 59; <AB09> = 60; <AB10> = 61;\n"
"    <RTSH> = 62; <LALT> = 64; <SPCE> = 65; <CAPS> = 66;\n"
"    <FK01> = 67; <FK02> = 68; <FK03> = 69; <FK04> = 70; <FK05> = 71;\n"
"    <FK06> = 72; <FK07> = 73; <FK08> = 74; <FK09> = 75; <FK10> = 76;\n"
"    <HOME> = 110; <UP> = 111; <PGUP> = 112;\n"
"    <LEFT> = 113; <RGHT> = 114; <END> = 115;\n"
"    <DOWN> = 116; <PGDN> = 117; <INS> = 118; <DELE> = 119;\n"
"};\n"
"xkb_types \"minimal\" {\n"
"    virtual_modifiers NumLock,Alt;\n"
"    type \"ONE_LEVEL\" {\n"
"        modifiers= none;\n"
"        level_name[Level1]= \"Any\";\n"
"    };\n"
"    type \"TWO_LEVEL\" {\n"
"        modifiers= Shift;\n"
"        map[Shift]= Level2;\n"
"        level_name[Level1]= \"Base\";\n"
"        level_name[Level2]= \"Shift\";\n"
"    };\n"
"    type \"ALPHABETIC\" {\n"
"        modifiers= Shift+Lock;\n"
"        map[Shift]= Level2;\n"
"        map[Lock]= Level2;\n"
"        level_name[Level1]= \"Base\";\n"
"        level_name[Level2]= \"Caps\";\n"
"    };\n"
"};\n"
"xkb_compatibility \"minimal\" {\n"
"    virtual_modifiers NumLock,Alt;\n"
"    interpret.useModMapMods= AnyLevel;\n"
"    interpret.repeat= False;\n"
"    interpret Shift_L+AnyOf(all) {\n"
"        action= SetMods(modifiers=Shift);\n"
"    };\n"
"    interpret Shift_R+AnyOf(all) {\n"
"        action= SetMods(modifiers=Shift);\n"
"    };\n"
"    interpret Control_L+AnyOf(all) {\n"
"        action= SetMods(modifiers=Control);\n"
"    };\n"
"    interpret Alt_L+AnyOf(all) {\n"
"        action= SetMods(modifiers=Mod1);\n"
"    };\n"
"    interpret Caps_Lock+AnyOf(all) {\n"
"        action= LockMods(modifiers=Lock);\n"
"    };\n"
"};\n"
"xkb_symbols \"us\" {\n"
"    name[group1]=\"English (US)\";\n"
"    key <ESC>  { [ Escape ] };\n"
"    key <AE01> { [ 1, exclam ] };\n"
"    key <AE02> { [ 2, at ] };\n"
"    key <AE03> { [ 3, numbersign ] };\n"
"    key <AE04> { [ 4, dollar ] };\n"
"    key <AE05> { [ 5, percent ] };\n"
"    key <AE06> { [ 6, asciicircum ] };\n"
"    key <AE07> { [ 7, ampersand ] };\n"
"    key <AE08> { [ 8, asterisk ] };\n"
"    key <AE09> { [ 9, parenleft ] };\n"
"    key <AE10> { [ 0, parenright ] };\n"
"    key <AE11> { [ minus, underscore ] };\n"
"    key <AE12> { [ equal, plus ] };\n"
"    key <BKSP> { [ BackSpace ] };\n"
"    key <TAB>  { [ Tab, ISO_Left_Tab ] };\n"
"    key <AD01> { [ q, Q ] };\n"
"    key <AD02> { [ w, W ] };\n"
"    key <AD03> { [ e, E ] };\n"
"    key <AD04> { [ r, R ] };\n"
"    key <AD05> { [ t, T ] };\n"
"    key <AD06> { [ y, Y ] };\n"
"    key <AD07> { [ u, U ] };\n"
"    key <AD08> { [ i, I ] };\n"
"    key <AD09> { [ o, O ] };\n"
"    key <AD10> { [ p, P ] };\n"
"    key <AD11> { [ bracketleft, braceleft ] };\n"
"    key <AD12> { [ bracketright, braceright ] };\n"
"    key <RTRN> { [ Return ] };\n"
"    key <LCTL> { [ Control_L ] };\n"
"    key <AC01> { [ a, A ] };\n"
"    key <AC02> { [ s, S ] };\n"
"    key <AC03> { [ d, D ] };\n"
"    key <AC04> { [ f, F ] };\n"
"    key <AC05> { [ g, G ] };\n"
"    key <AC06> { [ h, H ] };\n"
"    key <AC07> { [ j, J ] };\n"
"    key <AC08> { [ k, K ] };\n"
"    key <AC09> { [ l, L ] };\n"
"    key <AC10> { [ semicolon, colon ] };\n"
"    key <AC11> { [ apostrophe, quotedbl ] };\n"
"    key <TLDE> { [ grave, asciitilde ] };\n"
"    key <LFSH> { [ Shift_L ] };\n"
"    key <BKSL> { [ backslash, bar ] };\n"
"    key <AB01> { [ z, Z ] };\n"
"    key <AB02> { [ x, X ] };\n"
"    key <AB03> { [ c, C ] };\n"
"    key <AB04> { [ v, V ] };\n"
"    key <AB05> { [ b, B ] };\n"
"    key <AB06> { [ n, N ] };\n"
"    key <AB07> { [ m, M ] };\n"
"    key <AB08> { [ comma, less ] };\n"
"    key <AB09> { [ period, greater ] };\n"
"    key <AB10> { [ slash, question ] };\n"
"    key <RTSH> { [ Shift_R ] };\n"
"    key <LALT> { [ Alt_L ] };\n"
"    key <SPCE> { [ space ] };\n"
"    key <CAPS> { [ Caps_Lock ] };\n"
"    key <FK01> { [ F1 ] }; key <FK02> { [ F2 ] }; key <FK03> { [ F3 ] };\n"
"    key <FK04> { [ F4 ] }; key <FK05> { [ F5 ] }; key <FK06> { [ F6 ] };\n"
"    key <FK07> { [ F7 ] }; key <FK08> { [ F8 ] }; key <FK09> { [ F9 ] };\n"
"    key <FK10> { [ F10 ] };\n"
"    key <HOME> { [ Home ] };\n"
"    key <UP>   { [ Up ] };\n"
"    key <PGUP> { [ Prior ] };\n"
"    key <LEFT> { [ Left ] };\n"
"    key <RGHT> { [ Right ] };\n"
"    key <END>  { [ End ] };\n"
"    key <DOWN> { [ Down ] };\n"
"    key <PGDN> { [ Next ] };\n"
"    key <INS>  { [ Insert ] };\n"
"    key <DELE> { [ Delete ] };\n"
"    modifier_map Shift   { <LFSH>, <RTSH> };\n"
"    modifier_map Lock    { <CAPS> };\n"
"    modifier_map Control { <LCTL> };\n"
"    modifier_map Mod1    { <LALT> };\n"
"};\n"
"};\n";

/* ---- Helpers ---- */

static void on_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static uint32_t now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000L));
}

static uint32_t next_serial(void) {
    g_comp.next_serial++;
    if (g_comp.next_serial == 0) g_comp.next_serial = 1;
    return g_comp.next_serial;
}

static int set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void mkdir_p(const char *dir, mode_t mode) {
    char tmp[256];
    size_t len = strlen(dir);
    if (len == 0 || len >= sizeof(tmp)) return;
    memcpy(tmp, dir, len + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, mode);
            *p = '/';
        }
    }
    mkdir(tmp, mode);
}

static int create_keymap_memfd(size_t *out_size) {
    size_t sz = sizeof(g_xkb_keymap_str); /* includes NUL terminator */
    int fd = memfd_create("arctian-xkb-keymap", MFD_CLOEXEC);
    if (fd < 0) {
        if (!g_comp.headless) {
            fd = arctian_shm_create(sz);
        }
        if (fd < 0) {
            char tmpl[] = "/tmp/arctian-xkb-XXXXXX";
            fd = mkstemp(tmpl);
            if (fd >= 0) unlink(tmpl);
        }
    }
    if (fd < 0) return -1;

    if (ftruncate(fd, (off_t)sz) < 0) {
        /* arctian_shm_create may already be sized; ignore EINVAL on special fds */
    }
    size_t off = 0;
    while (off < sz) {
        ssize_t w = write(fd, g_xkb_keymap_str + off, sz - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        off += (size_t)w;
    }
    lseek(fd, 0, SEEK_SET);
    *out_size = sz;
    return fd;
}

static int32_t wl_fixed_from_int(int32_t v) {
    return v * 256;
}

static uint32_t align4(uint32_t v) {
    return (v + 3u) & ~3u;
}

/* ---- Wire Buffer Serialization ---- */

typedef struct {
    uint8_t  data[4096];
    uint32_t len;
    int      fd;
    int      has_fd;
} wl_msg_builder_t;

static void msg_init(wl_msg_builder_t *b) {
    b->len = 8;
    b->fd = -1;
    b->has_fd = 0;
}

static int msg_put_u32(wl_msg_builder_t *b, uint32_t v) {
    if (b->len + 4u > sizeof(b->data)) return -1;
    memcpy(b->data + b->len, &v, 4);
    b->len += 4u;
    return 0;
}

static int msg_put_i32(wl_msg_builder_t *b, int32_t v) {
    return msg_put_u32(b, (uint32_t)v);
}

static int msg_put_str(wl_msg_builder_t *b, const char *s) {
    if (!s) return msg_put_u32(b, 0u);
    uint32_t slen = (uint32_t)strlen(s) + 1u;
    uint32_t plen = align4(slen);
    if (b->len + 4u + plen > sizeof(b->data)) return -1;
    msg_put_u32(b, slen);
    memset(b->data + b->len, 0, plen);
    memcpy(b->data + b->len, s, slen);
    b->len += plen;
    return 0;
}

static int msg_put_array(wl_msg_builder_t *b, const void *ptr, uint32_t nbytes) {
    uint32_t plen = align4(nbytes);
    if (b->len + 4u + plen > sizeof(b->data)) return -1;
    msg_put_u32(b, nbytes);
    if (nbytes > 0) {
        memset(b->data + b->len, 0, plen);
        memcpy(b->data + b->len, ptr, nbytes);
        b->len += plen;
    }
    return 0;
}

static int client_send_fd_immediate(wl_client_t *c, const void *buf, size_t len, int fd);

static int client_queue_bytes(wl_client_t *c, const void *buf, size_t len) {
    if (!c->alive) return -1;
    if (c->slen + len > c->scap) {
        size_t ncap = c->scap ? c->scap * 2u : WL_SEND_BUF_CAP;
        while (ncap < c->slen + len) ncap *= 2u;
        uint8_t *nb = realloc(c->sbuf, ncap);
        if (!nb) return -1;
        c->sbuf = nb;
        c->scap = ncap;
    }
    memcpy(c->sbuf + c->slen, buf, len);
    c->slen += len;
    return 0;
}

static int client_flush_send(wl_client_t *c) {
    while (c->slen > 0 && c->alive) {
        ssize_t w = send(c->fd, c->sbuf, c->slen, MSG_NOSIGNAL);
        if (w > 0) {
            size_t uw = (size_t)w;
            if (uw < c->slen) {
                memmove(c->sbuf, c->sbuf + uw, c->slen - uw);
            }
            c->slen -= uw;
        } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            c->alive = 0;
            return -1;
        }
    }
    return 0;
}

static int client_send_fd_immediate(wl_client_t *c, const void *buf, size_t len, int fd) {
    /* Flush any pending plain bytes first so wire stream ordering stays exact */
    while (c->slen > 0 && c->alive) {
        if (client_flush_send(c) < 0) return -1;
        if (c->slen > 0) {
            struct pollfd pfd = { .fd = c->fd, .events = POLLOUT };
            poll(&pfd, 1, 50);
        }
    }
    if (!c->alive) return -1;

    struct iovec iov = { .iov_base = (void *)(uintptr_t)buf, .iov_len = len };
    char cbuf[CMSG_SPACE(sizeof(int))];
    memset(cbuf, 0, sizeof(cbuf));
    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf;
    msg.msg_controllen = sizeof(cbuf);

    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cmsg), &fd, sizeof(int));

    for (;;) {
        ssize_t w = sendmsg(c->fd, &msg, MSG_NOSIGNAL);
        if (w >= 0) {
            size_t uw = (size_t)w;
            if (uw < len) {
                return client_queue_bytes(c, (const uint8_t *)buf + uw, len - uw);
            }
            return 0;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            struct pollfd pfd = { .fd = c->fd, .events = POLLOUT };
            if (poll(&pfd, 1, 100) <= 0) {
                return -1;
            }
            continue;
        }
        c->alive = 0;
        return -1;
    }
}

static void msg_send(wl_client_t *c, wl_msg_builder_t *b, uint32_t obj_id, uint16_t opcode) {
    uint32_t w0 = obj_id;
    uint32_t w1 = ((b->len & 0xFFFFu) << 16) | (uint32_t)opcode;
    memcpy(b->data, &w0, 4);
    memcpy(b->data + 4, &w1, 4);
    if (b->has_fd) {
        client_send_fd_immediate(c, b->data, b->len, b->fd);
    } else {
        client_queue_bytes(c, b->data, b->len);
    }
}

/* ---- Wire Deserialization Helpers ---- */

typedef struct {
    const uint8_t *p;
    size_t         rem;
    int            err;
} wl_reader_t;

static uint32_t rd_u32(wl_reader_t *r) {
    if (r->rem < 4u) { r->err = 1; return 0; }
    uint32_t v;
    memcpy(&v, r->p, 4);
    r->p += 4u;
    r->rem -= 4u;
    return v;
}

static int32_t rd_i32(wl_reader_t *r) {
    return (int32_t)rd_u32(r);
}

static const char *rd_str(wl_reader_t *r, uint32_t *out_len) {
    uint32_t len = rd_u32(r);
    if (r->err) return NULL;
    if (len == 0) {
        if (out_len) *out_len = 0;
        return NULL;
    }
    uint32_t plen = align4(len);
    if (r->rem < plen) { r->err = 1; return NULL; }
    const char *s = (const char *)r->p;
    r->p += plen;
    r->rem -= plen;
    if (out_len) *out_len = len;
    return s;
}

static int fdq_pop(wl_client_t *c) {
    if (c->fdq_count == 0) return -1;
    int fd = c->fdq[c->fdq_head];
    c->fdq_head = (c->fdq_head + 1u) % WL_FD_QUEUE_CAP;
    c->fdq_count--;
    return fd;
}

static void fdq_push(wl_client_t *c, int fd) {
    if (c->fdq_count >= WL_FD_QUEUE_CAP) {
        close(fd);
        return;
    }
    size_t tail = (c->fdq_head + c->fdq_count) % WL_FD_QUEUE_CAP;
    c->fdq[tail] = fd;
    c->fdq_count++;
}

/* ---- Object Table & Lifecycle ---- */

static wl_obj_t *client_get_obj(wl_client_t *c, uint32_t id) {
    if (id == 0 || id >= c->obj_cap) return NULL;
    if (c->objs[id].type == OBJ_NONE) return NULL;
    return &c->objs[id];
}

static wl_obj_t *client_alloc_obj(wl_client_t *c, uint32_t id, wl_obj_type_t type, uint32_t ver, void *data) {
    if (id == 0 || id >= 65536u) return NULL;
    if (id >= c->obj_cap) {
        size_t ncap = c->obj_cap ? c->obj_cap : WL_INIT_OBJ_CAP;
        while (ncap <= id) ncap *= 2u;
        wl_obj_t *n = realloc(c->objs, ncap * sizeof(wl_obj_t));
        if (!n) return NULL;
        memset(n + c->obj_cap, 0, (ncap - c->obj_cap) * sizeof(wl_obj_t));
        c->objs = n;
        c->obj_cap = ncap;
    }
    wl_obj_t *o = &c->objs[id];
    o->id = id;
    o->type = type;
    o->version = ver;
    o->data = data;
    return o;
}

static void pool_unref(wl_shm_pool_t *pool) {
    if (!pool) return;
    pool->refcount--;
    if (pool->refcount <= 0) {
        if (pool->map && pool->map != MAP_FAILED && pool->size > 0) {
            munmap(pool->map, pool->size);
        }
        if (pool->fd >= 0) close(pool->fd);
        free(pool);
    }
}

static void toplevel_destroy_win(xdg_toplevel_t *tl) {
    if (!tl) return;
    if (!g_comp.headless) {
        if (tl->fb && tl->win_w > 0 && tl->win_h > 0) {
            munmap(tl->fb, (size_t)tl->win_w * (size_t)tl->win_h * 4u);
        }
        if (tl->win_fd >= 0) {
            arctian_gfx_destroy(tl->win_fd);
        }
    } else {
        free(tl->fb);
    }
    tl->fb = NULL;
    tl->win_fd = -1;
}

static void client_free_obj_data(wl_client_t *c, wl_obj_t *o) {
    if (!o || o->type == OBJ_NONE) return;
    switch (o->type) {
        case OBJ_SHM_POOL:
            pool_unref((wl_shm_pool_t *)o->data);
            break;
        case OBJ_BUFFER: {
            wl_buffer_t *buf = (wl_buffer_t *)o->data;
            if (buf) {
                pool_unref(buf->pool);
                free(buf);
            }
            break;
        }
        case OBJ_XDG_TOPLEVEL: {
            xdg_toplevel_t *tl = (xdg_toplevel_t *)o->data;
            if (tl) {
                wl_obj_t *xo = client_get_obj(c, tl->xdg_surface_id);
                if (xo && xo->type == OBJ_XDG_SURFACE && xo->data) {
                    xdg_surface_t *xs = (xdg_surface_t *)xo->data;
                    if (xs->toplevel == tl) xs->toplevel = NULL;
                }
                toplevel_destroy_win(tl);
                free(tl);
            }
            break;
        }
        case OBJ_XDG_POPUP: {
            xdg_popup_t *pp = (xdg_popup_t *)o->data;
            if (pp) {
                wl_obj_t *xo = client_get_obj(c, pp->xdg_surface_id);
                if (xo && xo->type == OBJ_XDG_SURFACE && xo->data) {
                    xdg_surface_t *xs = (xdg_surface_t *)xo->data;
                    if (xs->popup == pp) xs->popup = NULL;
                }
                free(pp);
            }
            break;
        }
        case OBJ_XDG_SURFACE: {
            xdg_surface_t *xs = (xdg_surface_t *)o->data;
            if (xs) {
                wl_obj_t *so = client_get_obj(c, xs->surface_id);
                if (so && so->type == OBJ_SURFACE && so->data) {
                    wl_surface_t *surf = (wl_surface_t *)so->data;
                    if (surf->xdg == xs) surf->xdg = NULL;
                }
                free(xs);
            }
            break;
        }
        case OBJ_SUBSURFACE: {
            wl_subsurface_t *sub = (wl_subsurface_t *)o->data;
            if (sub) {
                wl_obj_t *so = client_get_obj(c, sub->surface_id);
                if (so && so->type == OBJ_SURFACE && so->data) {
                    wl_surface_t *surf = (wl_surface_t *)so->data;
                    if (surf->sub == sub) surf->sub = NULL;
                }
                free(sub);
            }
            break;
        }
        case OBJ_SURFACE: {
            wl_surface_t *surf = (wl_surface_t *)o->data;
            if (surf) {
                if (c->kbd_focus_surface == o->id) c->kbd_focus_surface = 0;
                if (c->ptr_focus_surface == o->id) c->ptr_focus_surface = 0;
                free(surf);
            }
            break;
        }
        case OBJ_XDG_POSITIONER:
            free(o->data);
            break;
        default:
            break;
    }
    o->type = OBJ_NONE;
    o->data = NULL;
}

static void send_display_delete_id(wl_client_t *c, uint32_t id) {
    wl_msg_builder_t b;
    msg_init(&b);
    msg_put_u32(&b, id);
    msg_send(c, &b, WL_DISPLAY_ID, 1u); /* wl_display::delete_id = 1 */
}

static void send_display_error(wl_client_t *c, uint32_t obj_id, uint32_t code, const char *msg) {
    wl_msg_builder_t b;
    msg_init(&b);
    msg_put_u32(&b, obj_id);
    msg_put_u32(&b, code);
    msg_put_str(&b, msg);
    msg_send(c, &b, WL_DISPLAY_ID, 0u); /* wl_display::error = 0 */
}

static void client_destroy_obj(wl_client_t *c, uint32_t id, int send_delete) {
    wl_obj_t *o = client_get_obj(c, id);
    if (!o) return;
    client_free_obj_data(c, o);
    if (send_delete) {
        send_display_delete_id(c, id);
    }
}

/* ---- Protocol Event Senders ---- */

static void send_callback_done_and_delete(wl_client_t *c, uint32_t cb_id, uint32_t data) {
    wl_msg_builder_t b;
    msg_init(&b);
    msg_put_u32(&b, data);
    msg_send(c, &b, cb_id, 0u); /* wl_callback::done = 0 */
    client_destroy_obj(c, cb_id, 1);
}

static void send_buffer_release(wl_client_t *c, uint32_t buf_id) {
    wl_msg_builder_t b;
    msg_init(&b);
    msg_send(c, &b, buf_id, 0u); /* wl_buffer::release = 0 */
}

static void send_xdg_toplevel_configure(wl_client_t *c, xdg_toplevel_t *tl, int32_t w, int32_t h) {
    uint32_t states[3];
    uint32_t n = 0;
    if (tl->maximized)  states[n++] = XDG_STATE_MAXIMIZED;
    if (tl->fullscreen) states[n++] = XDG_STATE_FULLSCREEN;
    states[n++] = XDG_STATE_ACTIVATED;

    wl_msg_builder_t b;
    msg_init(&b);
    msg_put_i32(&b, w);
    msg_put_i32(&b, h);
    msg_put_array(&b, states, n * (uint32_t)sizeof(uint32_t));
    msg_send(c, &b, tl->obj_id, 0u); /* xdg_toplevel::configure = 0 */
}

static void send_xdg_popup_configure(wl_client_t *c, xdg_popup_t *pp) {
    wl_msg_builder_t b;
    msg_init(&b);
    msg_put_i32(&b, pp->x);
    msg_put_i32(&b, pp->y);
    msg_put_i32(&b, pp->w);
    msg_put_i32(&b, pp->h);
    msg_send(c, &b, pp->obj_id, 0u); /* xdg_popup::configure = 0 */
}

static void send_xdg_surface_configure(wl_client_t *c, xdg_surface_t *xs, uint32_t serial) {
    xs->last_configure_serial = serial;
    wl_msg_builder_t b;
    msg_init(&b);
    msg_put_u32(&b, serial);
    msg_send(c, &b, xs->obj_id, 0u); /* xdg_surface::configure = 0 */
}

static void send_xdg_toplevel_close(wl_client_t *c, xdg_toplevel_t *tl) {
    wl_msg_builder_t b;
    msg_init(&b);
    msg_send(c, &b, tl->obj_id, 1u); /* xdg_toplevel::close = 1 */
}

static void send_registry_globals(wl_client_t *c, uint32_t reg_id) {
    static const struct {
        uint32_t    name;
        const char *iface;
        uint32_t    version;
    } globals[] = {
        { 1u, "wl_compositor",          4u },
        { 2u, "wl_shm",                 1u },
        { 3u, "xdg_wm_base",            2u },
        { 4u, "wl_seat",                5u },
        { 5u, "wl_output",              2u },
        { 6u, "wl_data_device_manager", 3u },
        { 7u, "wl_subcompositor",       1u },
    };
    for (size_t i = 0; i < sizeof(globals) / sizeof(globals[0]); i++) {
        wl_msg_builder_t b;
        msg_init(&b);
        msg_put_u32(&b, globals[i].name);
        msg_put_str(&b, globals[i].iface);
        msg_put_u32(&b, globals[i].version);
        msg_send(c, &b, reg_id, 0u); /* wl_registry::global = 0 */
    }
}

static void send_shm_formats(wl_client_t *c, uint32_t shm_id) {
    uint32_t fmts[2] = { WL_SHM_FORMAT_ARGB8888, WL_SHM_FORMAT_XRGB8888 };
    for (size_t i = 0; i < 2; i++) {
        wl_msg_builder_t b;
        msg_init(&b);
        msg_put_u32(&b, fmts[i]);
        msg_send(c, &b, shm_id, 0u); /* wl_shm::format = 0 */
    }
}

static void send_output_info(wl_client_t *c, uint32_t out_id, uint32_t ver) {
    wl_msg_builder_t b;

    int32_t out_w = wl_output_default_w();
    int32_t out_h = wl_output_default_h();
    int32_t phys_w = (out_h > out_w) ? 72 : 338;
    int32_t phys_h = (out_h > out_w) ? 120 : 190;

    msg_init(&b);
    msg_put_i32(&b, 0);
    msg_put_i32(&b, 0);
    msg_put_i32(&b, phys_w);
    msg_put_i32(&b, phys_h);
    msg_put_i32(&b, 0); /* subpixel unknown */
    msg_put_str(&b, "Arctian");
    msg_put_str(&b, "Arctian Display");
    msg_put_i32(&b, 0); /* transform normal */
    msg_send(c, &b, out_id, 0u); /* wl_output::geometry = 0 */

    msg_init(&b);
    msg_put_u32(&b, WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED);
    msg_put_i32(&b, out_w);
    msg_put_i32(&b, out_h);
    msg_put_i32(&b, 60000);
    msg_send(c, &b, out_id, 1u); /* wl_output::mode = 1 */

    if (ver >= 2u) {
        msg_init(&b);
        msg_put_i32(&b, 1);
        msg_send(c, &b, out_id, 3u); /* wl_output::scale = 3 */

        msg_init(&b);
        msg_send(c, &b, out_id, 2u); /* wl_output::done = 2 */
    }
}

static void send_seat_info(wl_client_t *c, uint32_t seat_id, uint32_t ver) {
    wl_msg_builder_t b;
    msg_init(&b);
    msg_put_u32(&b, WL_SEAT_CAP_POINTER | WL_SEAT_CAP_KEYBOARD);
    msg_send(c, &b, seat_id, 0u); /* wl_seat::capabilities = 0 */

    if (ver >= 2u) {
        msg_init(&b);
        msg_put_str(&b, "seat0");
        msg_send(c, &b, seat_id, 1u); /* wl_seat::name = 1 */
    }
}

static void send_pointer_frame(wl_client_t *c, uint32_t ptr_id, uint32_t ver) {
    if (ver < 5u) return;
    wl_msg_builder_t b;
    msg_init(&b);
    msg_send(c, &b, ptr_id, 5u); /* wl_pointer::frame = 5 */
}

static void send_pointer_enter_all(wl_client_t *c, uint32_t surf_id, int32_t x, int32_t y) {
    if (c->ptr_focus_surface == surf_id) return;
    uint32_t serial = next_serial();
    for (size_t i = 0; i < c->pointer_count; i++) {
        uint32_t pid = c->pointer_ids[i];
        uint32_t pver = c->pointer_vers[i];
        if (!client_get_obj(c, pid)) continue;
        if (c->ptr_focus_surface != 0) {
            wl_msg_builder_t lb;
            msg_init(&lb);
            msg_put_u32(&lb, serial);
            msg_put_u32(&lb, c->ptr_focus_surface);
            msg_send(c, &lb, pid, 1u); /* wl_pointer::leave = 1 */
        }
        wl_msg_builder_t b;
        msg_init(&b);
        msg_put_u32(&b, serial);
        msg_put_u32(&b, surf_id);
        msg_put_i32(&b, wl_fixed_from_int(x));
        msg_put_i32(&b, wl_fixed_from_int(y));
        msg_send(c, &b, pid, 0u); /* wl_pointer::enter = 0 */
        send_pointer_frame(c, pid, pver);
    }
    c->ptr_focus_surface = surf_id;
}

static void send_keyboard_enter_all(wl_client_t *c, uint32_t surf_id) {
    if (c->kbd_focus_surface == surf_id) return;
    uint32_t serial = next_serial();
    for (size_t i = 0; i < c->keyboard_count; i++) {
        uint32_t kid = c->keyboard_ids[i];
        if (!client_get_obj(c, kid)) continue;
        if (c->kbd_focus_surface != 0) {
            wl_msg_builder_t lb;
            msg_init(&lb);
            msg_put_u32(&lb, serial);
            msg_put_u32(&lb, c->kbd_focus_surface);
            msg_send(c, &lb, kid, 2u); /* wl_keyboard::leave = 2 */
        }
        wl_msg_builder_t b;
        msg_init(&b);
        msg_put_u32(&b, serial);
        msg_put_u32(&b, surf_id);
        msg_put_array(&b, NULL, 0u);
        msg_send(c, &b, kid, 1u); /* wl_keyboard::enter = 1 */

        wl_msg_builder_t mb;
        msg_init(&mb);
        msg_put_u32(&mb, serial);
        msg_put_u32(&mb, c->last_xkb_mods);
        msg_put_u32(&mb, 0u);
        msg_put_u32(&mb, 0u);
        msg_put_u32(&mb, 0u);
        msg_send(c, &mb, kid, 4u); /* wl_keyboard::modifiers = 4 */
    }
    c->kbd_focus_surface = surf_id;
}

static void send_keyboard_init(wl_client_t *c, uint32_t kbd_id, uint32_t ver) {
    if (g_comp.keymap_fd >= 0) {
        wl_msg_builder_t b;
        msg_init(&b);
        msg_put_u32(&b, WL_KEYMAP_FORMAT_XKB_V1);
        msg_put_u32(&b, (uint32_t)g_comp.keymap_size);
        b.fd = g_comp.keymap_fd;
        b.has_fd = 1;
        msg_send(c, &b, kbd_id, 0u); /* wl_keyboard::keymap = 0 */
    }
    if (ver >= 4u) {
        wl_msg_builder_t b;
        msg_init(&b);
        msg_put_i32(&b, 25);
        msg_put_i32(&b, 400);
        msg_send(c, &b, kbd_id, 5u); /* wl_keyboard::repeat_info = 5 */
    }
    if (c->kbd_focus_surface != 0) {
        uint32_t serial = next_serial();
        wl_msg_builder_t b;
        msg_init(&b);
        msg_put_u32(&b, serial);
        msg_put_u32(&b, c->kbd_focus_surface);
        msg_put_array(&b, NULL, 0u);
        msg_send(c, &b, kbd_id, 1u); /* wl_keyboard::enter = 1 */
    }
}

/* ---- Surface -> Arctian posix_gfx Rendering ---- */

static xdg_toplevel_t *find_target_toplevel(wl_client_t *c, wl_surface_t *surf,
                                            int32_t *out_ox, int32_t *out_oy) {
    int32_t ox = 0, oy = 0;
    wl_surface_t *cur = surf;
    for (int depth = 0; depth < 16 && cur; depth++) {
        if (cur->xdg) {
            if (cur->xdg->role == OBJ_XDG_TOPLEVEL && cur->xdg->toplevel) {
                *out_ox = ox;
                *out_oy = oy;
                return cur->xdg->toplevel;
            }
            if (cur->xdg->role == OBJ_XDG_POPUP && cur->xdg->popup) {
                ox += cur->xdg->popup->x;
                oy += cur->xdg->popup->y;
                wl_obj_t *pxo = client_get_obj(c, cur->xdg->popup->parent_xdg_surface_id);
                if (pxo && pxo->type == OBJ_XDG_SURFACE && pxo->data) {
                    xdg_surface_t *pxs = (xdg_surface_t *)pxo->data;
                    wl_obj_t *pso = client_get_obj(c, pxs->surface_id);
                    cur = (pso && pso->type == OBJ_SURFACE) ? (wl_surface_t *)pso->data : NULL;
                    continue;
                }
                break;
            }
        }
        if (cur->sub) {
            ox += cur->sub->pos_x;
            oy += cur->sub->pos_y;
            wl_obj_t *pso = client_get_obj(c, cur->sub->parent_surface_id);
            cur = (pso && pso->type == OBJ_SURFACE) ? (wl_surface_t *)pso->data : NULL;
            continue;
        }
        break;
    }
    return NULL;
}

static int ensure_toplevel_window(xdg_toplevel_t *tl, uint32_t w, uint32_t h, int *out_fresh) {
    if (out_fresh) *out_fresh = 0;
    if (w == 0 || h == 0 || w > 4096u || h > 4096u) return -1;

    if (g_comp.headless) {
        if (!tl->fb || tl->win_w != w || tl->win_h != h) {
            uint32_t *nfb = realloc(tl->fb, (size_t)w * (size_t)h * 4u);
            if (!nfb) return -1;
            tl->fb = nfb;
            tl->win_w = w;
            tl->win_h = h;
            if (out_fresh) *out_fresh = 1;
        }
        return 0;
    }

    if (tl->win_fd < 0) {
        const char *title = tl->title[0] ? tl->title : (tl->app_id[0] ? tl->app_id : "Wayland");
        uint32_t flags = tl->maximized ? ARCTIAN_GFX_FLAG_MAXIMIZED : 0u;
        int wfd = arctian_gfx_create(title, w, h, flags);
        if (wfd < 0) return -1;
        uint32_t *fb = arctian_gfx_mmap(wfd, w, h);
        if (!fb) {
            arctian_gfx_destroy(wfd);
            return -1;
        }
        tl->win_fd = wfd;
        tl->fb = fb;
        tl->win_w = w;
        tl->win_h = h;
        if (out_fresh) *out_fresh = 1;
        return 0;
    }

    if (tl->win_w != w || tl->win_h != h) {
        if (tl->fb && tl->win_w > 0 && tl->win_h > 0) {
            munmap(tl->fb, (size_t)tl->win_w * (size_t)tl->win_h * 4u);
            tl->fb = NULL;
        }
        if (arctian_gfx_resize(tl->win_fd, w, h) < 0) return -1;
        uint32_t *fb = arctian_gfx_mmap(tl->win_fd, w, h);
        if (!fb) return -1;
        tl->fb = fb;
        tl->win_w = w;
        tl->win_h = h;
        if (out_fresh) *out_fresh = 1;
    }
    return 0;
}

static void blit_shm_to_fb(const wl_buffer_t *buf, uint32_t *dst_fb,
                           uint32_t dst_w, uint32_t dst_h,
                           int32_t off_x, int32_t off_y,
                           int32_t dmg_x0, int32_t dmg_y0,
                           int32_t dmg_x1, int32_t dmg_y1,
                           int32_t *out_px, int32_t *out_py,
                           int32_t *out_pw, int32_t *out_ph) {
    if (!buf || !buf->pool || !buf->pool->map || !dst_fb) return;
    if (buf->width <= 0 || buf->height <= 0 || buf->stride <= 0 || buf->offset < 0) return;

    size_t req_bytes = (size_t)buf->offset + (size_t)buf->height * (size_t)buf->stride;
    if (req_bytes > buf->pool->size) return;

    if (dmg_x0 < 0) dmg_x0 = 0;
    if (dmg_y0 < 0) dmg_y0 = 0;
    if (dmg_x1 > buf->width) dmg_x1 = buf->width;
    if (dmg_y1 > buf->height) dmg_y1 = buf->height;
    if (dmg_x1 <= dmg_x0 || dmg_y1 <= dmg_y0) return;

    int64_t x0_64 = (int64_t)off_x + (int64_t)dmg_x0;
    int64_t y0_64 = (int64_t)off_y + (int64_t)dmg_y0;
    int64_t x1_64 = (int64_t)off_x + (int64_t)dmg_x1;
    int64_t y1_64 = (int64_t)off_y + (int64_t)dmg_y1;
    if (x0_64 < 0) x0_64 = 0;
    if (y0_64 < 0) y0_64 = 0;
    if (x1_64 > (int64_t)dst_w) x1_64 = (int64_t)dst_w;
    if (y1_64 > (int64_t)dst_h) y1_64 = (int64_t)dst_h;
    if (x1_64 <= x0_64 || y1_64 <= y0_64) return;

    int32_t x0 = (int32_t)x0_64;
    int32_t y0 = (int32_t)y0_64;
    int32_t x1 = (int32_t)x1_64;
    int32_t y1 = (int32_t)y1_64;
    int32_t count = x1 - x0;
    int32_t sx_start = x0 - off_x;

    const uint8_t *src_base = (const uint8_t *)buf->pool->map + buf->offset;
    int force_opaque = (buf->format == WL_SHM_FORMAT_XRGB8888);

    if (!force_opaque && x0 == 0 && count == (int32_t)dst_w &&
        sx_start == 0 && (size_t)buf->stride == (size_t)dst_w * 4u) {
        const uint8_t *s0 = src_base + (size_t)(y0 - off_y) * (size_t)buf->stride;
        memcpy(dst_fb + (size_t)y0 * (size_t)dst_w, s0,
               (size_t)(y1 - y0) * (size_t)dst_w * 4u);
    } else {
        for (int32_t dy = y0; dy < y1; dy++) {
            int32_t sy = dy - off_y;
            const uint32_t *srow = (const uint32_t *)(const void *)(src_base + (size_t)sy * (size_t)buf->stride);
            uint32_t *drow = dst_fb + (size_t)dy * (size_t)dst_w;
            if (force_opaque) {
                const uint32_t *sp = srow + sx_start;
                uint32_t *dp = drow + x0;
                int32_t n = count;
                if (n > 0 && (((uintptr_t)dp & 7u) != 0)) {
                    *dp++ = *sp++ | 0xFF000000u;
                    n--;
                }
                while (n >= 2) {
                    uint64_t v;
                    memcpy(&v, sp, 8);
                    v |= 0xFF000000FF000000ULL;
                    memcpy(dp, &v, 8);
                    sp += 2;
                    dp += 2;
                    n -= 2;
                }
                if (n > 0) {
                    *dp = *sp | 0xFF000000u;
                }
            } else {
                memcpy(drow + x0, srow + sx_start, (size_t)count * 4u);
            }
        }
    }

    *out_px = x0;
    *out_py = y0;
    *out_pw = count;
    *out_ph = y1 - y0;
}

static void surface_commit(wl_client_t *c, wl_surface_t *surf) {
    int attached = surf->pending_attach;
    if (surf->pending_attach) {
        surf->current_buffer_id = surf->pending_buffer_id;
        surf->pending_attach = 0;
        if (surf->current_buffer_id == 0)
            surf->has_committed_buf = 0;
    }

    if (surf->xdg && !surf->xdg->initial_configure_sent) {
        uint32_t serial = next_serial();
        if (surf->xdg->role == OBJ_XDG_TOPLEVEL && surf->xdg->toplevel) {
            send_xdg_toplevel_configure(c, surf->xdg->toplevel, 0, 0);
            send_xdg_surface_configure(c, surf->xdg, serial);
            surf->xdg->initial_configure_sent = 1;
        } else if (surf->xdg->role == OBJ_XDG_POPUP && surf->xdg->popup) {
            send_xdg_popup_configure(c, surf->xdg->popup);
            send_xdg_surface_configure(c, surf->xdg, serial);
            surf->xdg->initial_configure_sent = 1;
        }
    }

    if (surf->current_buffer_id != 0) {
        wl_obj_t *bo = client_get_obj(c, surf->current_buffer_id);
        wl_buffer_t *buf = (bo && bo->type == OBJ_BUFFER) ? (wl_buffer_t *)bo->data : NULL;
        if (buf && buf->width > 0 && buf->height > 0) {
            int32_t ox = 0, oy = 0;
            xdg_toplevel_t *tl = find_target_toplevel(c, surf, &ox, &oy);
            if (tl) {
                int ok = 0;
                int fresh_fb = 0;
                if (surf->xdg && surf->xdg->toplevel == tl) {
                    ok = (ensure_toplevel_window(tl, (uint32_t)buf->width, (uint32_t)buf->height, &fresh_fb) == 0);
                } else {
                    ok = (tl->fb != NULL);
                }
                if (ok) {
                    int32_t bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
                    if (fresh_fb || (attached && !surf->has_committed_buf && !surf->has_damage)) {
                        bx0 = 0;
                        by0 = 0;
                        bx1 = buf->width;
                        by1 = buf->height;
                    } else if (surf->has_damage) {
                        bx0 = surf->dmg_x0;
                        by0 = surf->dmg_y0;
                        bx1 = surf->dmg_x1;
                        by1 = surf->dmg_y1;
                    }
                    if (bx1 > bx0 && by1 > by0) {
                        int32_t px = 0, py = 0, pw = 0, ph = 0;
                        blit_shm_to_fb(buf, tl->fb, tl->win_w, tl->win_h, ox, oy,
                                       bx0, by0, bx1, by1, &px, &py, &pw, &ph);
                        if (pw > 0 && ph > 0 && !g_comp.headless && tl->win_fd >= 0) {
                            arctian_gfx_present(tl->win_fd, px, py, pw, ph);
                        }
                    }
                    surf->has_committed_buf = 1;
                }
                if (!surf->entered_output && c->output_count > 0) {
                    wl_msg_builder_t eb;
                    msg_init(&eb);
                    msg_put_u32(&eb, c->output_ids[0]);
                    msg_send(c, &eb, surf->obj_id, 0u); /* wl_surface::enter = 0 */
                    surf->entered_output = 1;
                }
                if (surf->xdg && surf->xdg->toplevel == tl) {
                    send_pointer_enter_all(c, surf->obj_id, 0, 0);
                    send_keyboard_enter_all(c, surf->obj_id);
                }
            }
            send_buffer_release(c, surf->current_buffer_id);
        }
    }

    uint32_t ms = now_ms();
    for (size_t i = 0; i < surf->frame_cb_count; i++) {
        send_callback_done_and_delete(c, surf->frame_cbs[i], ms);
    }
    surf->frame_cb_count = 0;
    surf->has_damage = 0;
}

/* ---- Request Dispatchers ---- */

static void handle_display_req(wl_client_t *c, uint16_t op, wl_reader_t *r) {
    if (op == 0u) { /* sync(new_id callback) */
        uint32_t cb_id = rd_u32(r);
        if (r->err) return;
        client_alloc_obj(c, cb_id, OBJ_CALLBACK, 1u, NULL);
        send_callback_done_and_delete(c, cb_id, next_serial());
    } else if (op == 1u) { /* get_registry(new_id registry) */
        uint32_t reg_id = rd_u32(r);
        if (r->err) return;
        client_alloc_obj(c, reg_id, OBJ_REGISTRY, 1u, NULL);
        send_registry_globals(c, reg_id);
    }
}

static void handle_registry_req(wl_client_t *c, uint16_t op, wl_reader_t *r) {
    if (op != 0u) return; /* bind */
    uint32_t name = rd_u32(r);
    const char *iface = rd_str(r, NULL);
    uint32_t ver = rd_u32(r);
    uint32_t new_id = rd_u32(r);
    if (r->err || !iface) return;
    (void)name;

    if (strcmp(iface, "wl_compositor") == 0) {
        client_alloc_obj(c, new_id, OBJ_COMPOSITOR, ver, NULL);
    } else if (strcmp(iface, "wl_shm") == 0) {
        client_alloc_obj(c, new_id, OBJ_SHM, ver, NULL);
        send_shm_formats(c, new_id);
    } else if (strcmp(iface, "xdg_wm_base") == 0) {
        client_alloc_obj(c, new_id, OBJ_XDG_WM_BASE, ver, NULL);
    } else if (strcmp(iface, "wl_seat") == 0) {
        client_alloc_obj(c, new_id, OBJ_SEAT, ver, NULL);
        if (c->seat_count < 8) {
            c->seat_ids[c->seat_count] = new_id;
            c->seat_vers[c->seat_count] = ver;
            c->seat_count++;
        }
        send_seat_info(c, new_id, ver);
    } else if (strcmp(iface, "wl_output") == 0) {
        client_alloc_obj(c, new_id, OBJ_OUTPUT, ver, NULL);
        if (c->output_count < 8) c->output_ids[c->output_count++] = new_id;
        send_output_info(c, new_id, ver);
    } else if (strcmp(iface, "wl_data_device_manager") == 0) {
        client_alloc_obj(c, new_id, OBJ_DATA_DEVICE_MANAGER, ver, NULL);
    } else if (strcmp(iface, "wl_subcompositor") == 0) {
        client_alloc_obj(c, new_id, OBJ_SUBCOMPOSITOR, ver, NULL);
    }
}

static void handle_compositor_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    uint32_t new_id = rd_u32(r);
    if (r->err) return;
    if (op == 0u) { /* create_surface */
        wl_surface_t *s = calloc(1, sizeof(*s));
        if (!s) return;
        s->obj_id = new_id;
        s->buffer_scale = 1;
        client_alloc_obj(c, new_id, OBJ_SURFACE, o->version, s);
    } else if (op == 1u) { /* create_region */
        client_alloc_obj(c, new_id, OBJ_REGION, o->version, NULL);
    }
}

static void handle_surface_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    wl_surface_t *s = (wl_surface_t *)o->data;
    if (!s) return;
    switch (op) {
        case 0u: /* destroy */
            client_destroy_obj(c, o->id, 1);
            break;
        case 1u: /* attach(buffer, x, y) */
            s->pending_buffer_id = rd_u32(r);
            s->pending_dx = rd_i32(r);
            s->pending_dy = rd_i32(r);
            if (!r->err) s->pending_attach = 1;
            break;
        case 2u: /* damage(x, y, w, h) */
        case 9u: { /* damage_buffer(x, y, w, h) */
            int32_t x = rd_i32(r), y = rd_i32(r), w = rd_i32(r), h = rd_i32(r);
            if (!r->err && w > 0 && h > 0) {
                int64_t scale = (op == 2u && s->buffer_scale > 1) ? (int64_t)s->buffer_scale : 1;
                int64_t x0 = (int64_t)x * scale;
                int64_t y0 = (int64_t)y * scale;
                int64_t x1 = ((int64_t)x + (int64_t)w) * scale;
                int64_t y1 = ((int64_t)y + (int64_t)h) * scale;
                if (x0 < 0) x0 = 0;
                if (y0 < 0) y0 = 0;
                if (x1 > 0x7FFFFFFFLL) x1 = 0x7FFFFFFFLL;
                if (y1 > 0x7FFFFFFFLL) y1 = 0x7FFFFFFFLL;
                if (x1 > x0 && y1 > y0) {
                    if (!s->has_damage) {
                        s->dmg_x0 = (int32_t)x0;
                        s->dmg_y0 = (int32_t)y0;
                        s->dmg_x1 = (int32_t)x1;
                        s->dmg_y1 = (int32_t)y1;
                        s->has_damage = 1;
                    } else {
                        if ((int32_t)x0 < s->dmg_x0) s->dmg_x0 = (int32_t)x0;
                        if ((int32_t)y0 < s->dmg_y0) s->dmg_y0 = (int32_t)y0;
                        if ((int32_t)x1 > s->dmg_x1) s->dmg_x1 = (int32_t)x1;
                        if ((int32_t)y1 > s->dmg_y1) s->dmg_y1 = (int32_t)y1;
                    }
                }
            }
            break;
        }
        case 3u: { /* frame(new_id callback) */
            uint32_t cb_id = rd_u32(r);
            if (r->err) break;
            client_alloc_obj(c, cb_id, OBJ_CALLBACK, 1u, NULL);
            if (s->frame_cb_count < WL_MAX_FRAME_CBS) {
                s->frame_cbs[s->frame_cb_count++] = cb_id;
            } else {
                send_callback_done_and_delete(c, cb_id, now_ms());
            }
            break;
        }
        case 6u: /* commit */
            surface_commit(c, s);
            break;
        case 8u: /* set_buffer_scale */
            s->buffer_scale = rd_i32(r);
            if (s->buffer_scale <= 0) s->buffer_scale = 1;
            break;
        default:
            break;
    }
}

static void handle_shm_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    (void)o;
    if (op != 0u) return; /* create_pool(id, fd, size) */
    uint32_t pool_id = rd_u32(r);
    int32_t size = rd_i32(r);
    int fd = fdq_pop(c);
    if (r->err || fd < 0 || size <= 0) {
        if (fd >= 0) close(fd);
        send_display_error(c, o->id, 2u, "invalid shm pool fd/size");
        return;
    }
    void *map = mmap(NULL, (size_t)size, PROT_READ, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        close(fd);
        send_display_error(c, o->id, 2u, "mmap shm pool failed");
        return;
    }
    wl_shm_pool_t *pool = calloc(1, sizeof(*pool));
    if (!pool) {
        munmap(map, (size_t)size);
        close(fd);
        return;
    }
    pool->fd = fd;
    pool->size = (size_t)size;
    pool->map = map;
    pool->refcount = 1;
    client_alloc_obj(c, pool_id, OBJ_SHM_POOL, 1u, pool);
}

static void handle_shm_pool_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    wl_shm_pool_t *pool = (wl_shm_pool_t *)o->data;
    if (!pool) return;
    if (op == 0u) { /* create_buffer(id, offset, width, height, stride, format) */
        uint32_t buf_id = rd_u32(r);
        int32_t offset = rd_i32(r);
        int32_t width = rd_i32(r);
        int32_t height = rd_i32(r);
        int32_t stride = rd_i32(r);
        uint32_t format = rd_u32(r);
        if (r->err) return;
        wl_buffer_t *buf = calloc(1, sizeof(*buf));
        if (!buf) return;
        pool->refcount++;
        buf->pool = pool;
        buf->offset = offset;
        buf->width = width;
        buf->height = height;
        buf->stride = stride;
        buf->format = format;
        buf->obj_id = buf_id;
        client_alloc_obj(c, buf_id, OBJ_BUFFER, 1u, buf);
    } else if (op == 1u) { /* destroy */
        client_destroy_obj(c, o->id, 1);
    } else if (op == 2u) { /* resize(size) */
        int32_t nsize = rd_i32(r);
        if (r->err || nsize <= 0) return;
        void *nmap = mmap(NULL, (size_t)nsize, PROT_READ, MAP_SHARED, pool->fd, 0);
        if (nmap != MAP_FAILED) {
            if (pool->map && pool->map != MAP_FAILED) munmap(pool->map, pool->size);
            pool->map = nmap;
            pool->size = (size_t)nsize;
        }
    }
}

static void handle_xdg_wm_base_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    switch (op) {
        case 0u: /* destroy */
            client_destroy_obj(c, o->id, 1);
            break;
        case 1u: { /* create_positioner(id) */
            uint32_t pos_id = rd_u32(r);
            if (r->err) return;
            xdg_positioner_t *pos = calloc(1, sizeof(*pos));
            if (pos) client_alloc_obj(c, pos_id, OBJ_XDG_POSITIONER, o->version, pos);
            break;
        }
        case 2u: { /* get_xdg_surface(id, surface) */
            uint32_t xs_id = rd_u32(r);
            uint32_t surf_id = rd_u32(r);
            if (r->err) return;
            wl_obj_t *so = client_get_obj(c, surf_id);
            if (!so || so->type != OBJ_SURFACE || !so->data) break;
            wl_surface_t *surf = (wl_surface_t *)so->data;
            xdg_surface_t *xs = calloc(1, sizeof(*xs));
            if (!xs) break;
            xs->obj_id = xs_id;
            xs->surface_id = surf_id;
            surf->xdg = xs;
            client_alloc_obj(c, xs_id, OBJ_XDG_SURFACE, o->version, xs);
            break;
        }
        case 3u: /* pong(serial) */
            (void)rd_u32(r);
            break;
        default:
            break;
    }
}

static void handle_xdg_positioner_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    xdg_positioner_t *p = (xdg_positioner_t *)o->data;
    if (!p) return;
    switch (op) {
        case 0u: client_destroy_obj(c, o->id, 1); break;
        case 1u: p->w = rd_i32(r); p->h = rd_i32(r); break;
        case 2u:
            p->anchor_x = rd_i32(r); p->anchor_y = rd_i32(r);
            p->anchor_w = rd_i32(r); p->anchor_h = rd_i32(r);
            break;
        case 3u: p->anchor = rd_u32(r); break;
        case 4u: p->gravity = rd_u32(r); break;
        case 5u: p->constraint = rd_u32(r); break;
        case 6u: p->off_x = rd_i32(r); p->off_y = rd_i32(r); break;
        default: break;
    }
}

static void handle_xdg_surface_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    xdg_surface_t *xs = (xdg_surface_t *)o->data;
    if (!xs) return;
    switch (op) {
        case 0u: /* destroy */
            client_destroy_obj(c, o->id, 1);
            break;
        case 1u: { /* get_toplevel(id) */
            uint32_t tl_id = rd_u32(r);
            if (r->err) return;
            xdg_toplevel_t *tl = calloc(1, sizeof(*tl));
            if (!tl) return;
            tl->obj_id = tl_id;
            tl->xdg_surface_id = o->id;
            tl->surface_id = xs->surface_id;
            tl->win_fd = -1;
            xs->role = OBJ_XDG_TOPLEVEL;
            xs->toplevel = tl;
            client_alloc_obj(c, tl_id, OBJ_XDG_TOPLEVEL, o->version, tl);
            break;
        }
        case 2u: { /* get_popup(id, parent, positioner) */
            uint32_t pp_id = rd_u32(r);
            uint32_t parent_id = rd_u32(r);
            uint32_t pos_id = rd_u32(r);
            if (r->err) return;
            xdg_popup_t *pp = calloc(1, sizeof(*pp));
            if (!pp) return;
            pp->obj_id = pp_id;
            pp->xdg_surface_id = o->id;
            pp->surface_id = xs->surface_id;
            pp->parent_xdg_surface_id = parent_id;
            wl_obj_t *po = client_get_obj(c, pos_id);
            if (po && po->type == OBJ_XDG_POSITIONER && po->data) {
                xdg_positioner_t *pos = (xdg_positioner_t *)po->data;
                pp->x = pos->anchor_x + pos->off_x;
                pp->y = pos->anchor_y + pos->off_y;
                pp->w = pos->w > 0 ? pos->w : 200;
                pp->h = pos->h > 0 ? pos->h : 200;
            } else {
                pp->w = 200;
                pp->h = 200;
            }
            xs->role = OBJ_XDG_POPUP;
            xs->popup = pp;
            client_alloc_obj(c, pp_id, OBJ_XDG_POPUP, o->version, pp);
            break;
        }
        case 3u: /* set_window_geometry(x, y, w, h) */
            xs->geom_x = rd_i32(r);
            xs->geom_y = rd_i32(r);
            xs->geom_w = rd_i32(r);
            xs->geom_h = rd_i32(r);
            break;
        case 4u: /* ack_configure(serial) */
            (void)rd_u32(r);
            break;
        default:
            break;
    }
}

static void handle_xdg_toplevel_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    xdg_toplevel_t *tl = (xdg_toplevel_t *)o->data;
    if (!tl) return;
    switch (op) {
        case 0u: /* destroy */
            client_destroy_obj(c, o->id, 1);
            break;
        case 2u: { /* set_title */
            const char *s = rd_str(r, NULL);
            if (s) snprintf(tl->title, sizeof(tl->title), "%s", s);
            break;
        }
        case 3u: { /* set_app_id */
            const char *s = rd_str(r, NULL);
            if (s) snprintf(tl->app_id, sizeof(tl->app_id), "%s", s);
            break;
        }
        case 9u: { /* set_maximized */
            tl->maximized = 1;
            if (!g_comp.headless && tl->win_fd >= 0) {
                arctian_gfx_set_flags(tl->win_fd, ARCTIAN_GFX_FLAG_MAXIMIZED);
            }
            wl_obj_t *xo = client_get_obj(c, tl->xdg_surface_id);
            if (xo && xo->type == OBJ_XDG_SURFACE && xo->data) {
                send_xdg_toplevel_configure(c, tl, wl_output_default_w(), wl_output_default_h());
                send_xdg_surface_configure(c, (xdg_surface_t *)xo->data, next_serial());
            }
            break;
        }
        case 10u: { /* unset_maximized */
            tl->maximized = 0;
            if (!g_comp.headless && tl->win_fd >= 0) {
                arctian_gfx_set_flags(tl->win_fd, 0u);
            }
            wl_obj_t *xo = client_get_obj(c, tl->xdg_surface_id);
            if (xo && xo->type == OBJ_XDG_SURFACE && xo->data) {
                send_xdg_toplevel_configure(c, tl, 0, 0);
                send_xdg_surface_configure(c, (xdg_surface_t *)xo->data, next_serial());
            }
            break;
        }
        case 11u: { /* set_fullscreen */
            tl->fullscreen = 1;
            wl_obj_t *xo = client_get_obj(c, tl->xdg_surface_id);
            if (xo && xo->type == OBJ_XDG_SURFACE && xo->data) {
                send_xdg_toplevel_configure(c, tl, wl_output_default_w(), wl_output_default_h());
                send_xdg_surface_configure(c, (xdg_surface_t *)xo->data, next_serial());
            }
            break;
        }
        case 12u: { /* unset_fullscreen */
            tl->fullscreen = 0;
            wl_obj_t *xo = client_get_obj(c, tl->xdg_surface_id);
            if (xo && xo->type == OBJ_XDG_SURFACE && xo->data) {
                send_xdg_toplevel_configure(c, tl, 0, 0);
                send_xdg_surface_configure(c, (xdg_surface_t *)xo->data, next_serial());
            }
            break;
        }
        default:
            break;
    }
}

static void handle_seat_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    if (op == 0u) { /* get_pointer */
        uint32_t id = rd_u32(r);
        if (r->err) return;
        client_alloc_obj(c, id, OBJ_POINTER, o->version, NULL);
        if (c->pointer_count < 8) {
            c->pointer_ids[c->pointer_count] = id;
            c->pointer_vers[c->pointer_count] = o->version;
            c->pointer_count++;
        }
    } else if (op == 1u) { /* get_keyboard */
        uint32_t id = rd_u32(r);
        if (r->err) return;
        client_alloc_obj(c, id, OBJ_KEYBOARD, o->version, NULL);
        if (c->keyboard_count < 8) {
            c->keyboard_ids[c->keyboard_count] = id;
            c->keyboard_vers[c->keyboard_count] = o->version;
            c->keyboard_count++;
        }
        send_keyboard_init(c, id, o->version);
    } else if (op == 2u) { /* get_touch */
        uint32_t id = rd_u32(r);
        if (!r->err) client_alloc_obj(c, id, OBJ_TOUCH, o->version, NULL);
    } else if (op == 3u) { /* release */
        client_destroy_obj(c, o->id, 1);
    }
}

static void handle_subcompositor_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    if (op == 0u) {
        client_destroy_obj(c, o->id, 1);
    } else if (op == 1u) { /* get_subsurface(id, surface, parent) */
        uint32_t sub_id = rd_u32(r);
        uint32_t surf_id = rd_u32(r);
        uint32_t parent_id = rd_u32(r);
        if (r->err) return;
        wl_obj_t *so = client_get_obj(c, surf_id);
        if (!so || so->type != OBJ_SURFACE || !so->data) return;
        wl_subsurface_t *sub = calloc(1, sizeof(*sub));
        if (!sub) return;
        sub->obj_id = sub_id;
        sub->surface_id = surf_id;
        sub->parent_surface_id = parent_id;
        ((wl_surface_t *)so->data)->sub = sub;
        client_alloc_obj(c, sub_id, OBJ_SUBSURFACE, o->version, sub);
    }
}

static void handle_subsurface_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    wl_subsurface_t *sub = (wl_subsurface_t *)o->data;
    if (!sub) return;
    if (op == 0u) {
        client_destroy_obj(c, o->id, 1);
    } else if (op == 1u) { /* set_position(x, y) */
        sub->pos_x = rd_i32(r);
        sub->pos_y = rd_i32(r);
    } else if (op == 4u) {
        sub->sync = 1;
    } else if (op == 5u) {
        sub->sync = 0;
    }
}

static void handle_data_device_mgr_req(wl_client_t *c, wl_obj_t *o, uint16_t op, wl_reader_t *r) {
    if (op == 0u) { /* create_data_source(id) */
        uint32_t id = rd_u32(r);
        if (!r->err) client_alloc_obj(c, id, OBJ_DATA_SOURCE, o->version, NULL);
    } else if (op == 1u) { /* get_data_device(id, seat) */
        uint32_t id = rd_u32(r);
        (void)rd_u32(r);
        if (!r->err) client_alloc_obj(c, id, OBJ_DATA_DEVICE, o->version, NULL);
    }
}

static void dispatch_message(wl_client_t *c, uint32_t obj_id, uint16_t opcode,
                             const uint8_t *payload, size_t plen) {
    wl_obj_t *o = client_get_obj(c, obj_id);
    if (!o) return;
    wl_reader_t r = { .p = payload, .rem = plen, .err = 0 };

    switch (o->type) {
        case OBJ_DISPLAY:             handle_display_req(c, opcode, &r); break;
        case OBJ_REGISTRY:            handle_registry_req(c, opcode, &r); break;
        case OBJ_COMPOSITOR:          handle_compositor_req(c, o, opcode, &r); break;
        case OBJ_SURFACE:             handle_surface_req(c, o, opcode, &r); break;
        case OBJ_REGION:              if (opcode == 0u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_SHM:                 handle_shm_req(c, o, opcode, &r); break;
        case OBJ_SHM_POOL:            handle_shm_pool_req(c, o, opcode, &r); break;
        case OBJ_BUFFER:              if (opcode == 0u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_XDG_WM_BASE:         handle_xdg_wm_base_req(c, o, opcode, &r); break;
        case OBJ_XDG_POSITIONER:      handle_xdg_positioner_req(c, o, opcode, &r); break;
        case OBJ_XDG_SURFACE:         handle_xdg_surface_req(c, o, opcode, &r); break;
        case OBJ_XDG_TOPLEVEL:        handle_xdg_toplevel_req(c, o, opcode, &r); break;
        case OBJ_XDG_POPUP:           if (opcode == 0u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_SEAT:                handle_seat_req(c, o, opcode, &r); break;
        case OBJ_POINTER:             if (opcode == 1u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_KEYBOARD:            if (opcode == 0u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_TOUCH:               if (opcode == 0u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_OUTPUT:              if (opcode == 0u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_DATA_DEVICE_MANAGER: handle_data_device_mgr_req(c, o, opcode, &r); break;
        case OBJ_DATA_DEVICE:         if (opcode == 2u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_DATA_SOURCE:         if (opcode == 1u) client_destroy_obj(c, o->id, 1); break;
        case OBJ_SUBCOMPOSITOR:       handle_subcompositor_req(c, o, opcode, &r); break;
        case OBJ_SUBSURFACE:          handle_subsurface_req(c, o, opcode, &r); break;
        default:                      break;
    }
}

/* ---- Arctian Input -> Wayland Translation ---- */

static uint32_t arctian_key_to_evdev(uint32_t k) {
    static const uint32_t digit_codes[10] = { 11u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u };
    static const uint32_t alpha_codes[26] = {
        30u, 48u, 46u, 32u, 18u, 33u, 34u, 35u, 23u, 36u, 37u, 38u, 50u,
        49u, 24u, 25u, 16u, 19u, 31u, 20u, 22u, 47u, 17u, 45u, 21u, 44u
    };
    switch (k) {
        case 2u:   return 102u; /* HOME */
        case 3u:   return 107u; /* END */
        case 8u:   return 14u;  /* BACKSPACE */
        case 9u:   return 15u;  /* TAB */
        case 10u:
        case 13u:  return 28u;  /* ENTER */
        case 17u:  return 103u; /* UP */
        case 18u:  return 108u; /* DOWN */
        case 19u:  return 106u; /* RIGHT */
        case 20u:  return 105u; /* LEFT */
        case 27u:  return 1u;   /* ESC */
        case 127u: return 111u; /* DELETE */
        case ' ':  return 57u;  /* SPACE */
        case '-':  case '_': return 12u;
        case '=':  case '+': return 13u;
        case '[':  case '{': return 26u;
        case ']':  case '}': return 27u;
        case ';':  case ':': return 39u;
        case '\'': case '"': return 40u;
        case '`':  case '~': return 41u;
        case '\\': case '|': return 43u;
        case ',':  case '<': return 51u;
        case '.':  case '>': return 52u;
        case '/':  case '?': return 53u;
        case '!': return 2u;  case '@': return 3u;  case '#': return 4u;
        case '$': return 5u;  case '%': return 6u;  case '^': return 7u;
        case '&': return 8u;  case '*': return 9u;  case '(': return 10u;
        case ')': return 11u;
        default:
            if (k >= '0' && k <= '9') return digit_codes[k - '0'];
            if (k >= 'a' && k <= 'z') return alpha_codes[k - 'a'];
            if (k >= 'A' && k <= 'Z') return alpha_codes[k - 'A'];
            return 0u;
    }
}

static uint32_t arctian_mods_to_xkb(uint32_t amods) {
    uint32_t m = 0;
    if (amods & ARCTIAN_MOD_SHIFT) m |= 1u; /* XKB Shift */
    if (amods & ARCTIAN_MOD_CTRL)  m |= 4u; /* XKB Control */
    if (amods & ARCTIAN_MOD_ALT)   m |= 8u; /* XKB Mod1 (Alt) */
    return m;
}

static void pump_arctian_events_for_client(wl_client_t *c) {
    if (g_comp.headless || !c->alive) return;

    for (size_t oi = 1; oi < c->obj_cap; oi++) {
        if (c->objs[oi].type != OBJ_XDG_TOPLEVEL || !c->objs[oi].data) continue;
        xdg_toplevel_t *tl = (xdg_toplevel_t *)c->objs[oi].data;
        if (tl->win_fd < 0) continue;

        for (int n = 0; n < 64; n++) {
            arctian_gfx_event_t aev;
            memset(&aev, 0, sizeof(aev));
            int rc = arctian_gfx_poll(tl->win_fd, &aev, 0);
            if (rc <= 0 || aev.type == ARCTIAN_EV_NONE) break;

            uint32_t ms = now_ms();
            switch (aev.type) {
                case ARCTIAN_EV_CLOSE:
                    tl->closed = 1;
                    send_xdg_toplevel_close(c, tl);
                    break;

                case ARCTIAN_EV_RESIZE:
                    if (aev.x > 0 && aev.y > 0) {
                        wl_obj_t *xo = client_get_obj(c, tl->xdg_surface_id);
                        if (xo && xo->type == OBJ_XDG_SURFACE && xo->data) {
                            send_xdg_toplevel_configure(c, tl, aev.x, aev.y);
                            send_xdg_surface_configure(c, (xdg_surface_t *)xo->data, next_serial());
                        }
                    }
                    break;

                case ARCTIAN_EV_MOUSE_MOVE:
                    send_pointer_enter_all(c, tl->surface_id, aev.x, aev.y);
                    for (size_t i = 0; i < c->pointer_count; i++) {
                        uint32_t pid = c->pointer_ids[i];
                        if (!client_get_obj(c, pid)) continue;
                        wl_msg_builder_t b;
                        msg_init(&b);
                        msg_put_u32(&b, ms);
                        msg_put_i32(&b, wl_fixed_from_int(aev.x));
                        msg_put_i32(&b, wl_fixed_from_int(aev.y));
                        msg_send(c, &b, pid, 2u); /* wl_pointer::motion = 2 */
                        send_pointer_frame(c, pid, c->pointer_vers[i]);
                    }
                    break;

                case ARCTIAN_EV_MOUSE_DOWN:
                case ARCTIAN_EV_MOUSE_UP: {
                    uint32_t btn = 0;
                    if (aev.delta == 1) btn = EVDEV_BTN_LEFT;
                    else if (aev.delta == 2) btn = EVDEV_BTN_RIGHT;
                    else if (aev.delta == 3) btn = EVDEV_BTN_MIDDLE;
                    if (btn == 0) break;

                    send_pointer_enter_all(c, tl->surface_id, aev.x, aev.y);
                    send_keyboard_enter_all(c, tl->surface_id);
                    uint32_t serial = next_serial();
                    uint32_t state = (aev.type == ARCTIAN_EV_MOUSE_DOWN)
                                     ? WL_POINTER_BTN_PRESSED : WL_POINTER_BTN_RELEASED;
                    for (size_t i = 0; i < c->pointer_count; i++) {
                        uint32_t pid = c->pointer_ids[i];
                        if (!client_get_obj(c, pid)) continue;
                        wl_msg_builder_t b;
                        msg_init(&b);
                        msg_put_u32(&b, serial);
                        msg_put_u32(&b, ms);
                        msg_put_u32(&b, btn);
                        msg_put_u32(&b, state);
                        msg_send(c, &b, pid, 3u); /* wl_pointer::button = 3 */
                        send_pointer_frame(c, pid, c->pointer_vers[i]);
                    }
                    break;
                }

                case ARCTIAN_EV_MOUSE_WHEEL: {
                    int32_t step = -aev.delta;
                    for (size_t i = 0; i < c->pointer_count; i++) {
                        uint32_t pid = c->pointer_ids[i];
                        uint32_t pver = c->pointer_vers[i];
                        if (!client_get_obj(c, pid)) continue;
                        if (pver >= 5u) {
                            wl_msg_builder_t sb;
                            msg_init(&sb);
                            msg_put_u32(&sb, WL_POINTER_AXIS_SRC_WHEEL);
                            msg_send(c, &sb, pid, 6u); /* wl_pointer::axis_source = 6 */
                        }
                        wl_msg_builder_t b;
                        msg_init(&b);
                        msg_put_u32(&b, ms);
                        msg_put_u32(&b, WL_POINTER_AXIS_VERTICAL);
                        msg_put_i32(&b, wl_fixed_from_int(step * 15));
                        msg_send(c, &b, pid, 4u); /* wl_pointer::axis = 4 */
                        if (pver >= 5u) {
                            wl_msg_builder_t db;
                            msg_init(&db);
                            msg_put_u32(&db, WL_POINTER_AXIS_VERTICAL);
                            msg_put_i32(&db, step);
                            msg_send(c, &db, pid, 8u); /* wl_pointer::axis_discrete = 8 */
                            send_pointer_frame(c, pid, pver);
                        }
                    }
                    break;
                }

                case ARCTIAN_EV_KEY_DOWN:
                case ARCTIAN_EV_KEY_UP: {
                    uint32_t evcode = arctian_key_to_evdev(aev.key);
                    uint32_t xmods = arctian_mods_to_xkb(aev.mods);
                    send_keyboard_enter_all(c, tl->surface_id);
                    if (evcode != 0) {
                        uint32_t serial = next_serial();
                        uint32_t state = (aev.type == ARCTIAN_EV_KEY_DOWN)
                                         ? WL_KEY_PRESSED : WL_KEY_RELEASED;
                        for (size_t i = 0; i < c->keyboard_count; i++) {
                            uint32_t kid = c->keyboard_ids[i];
                            if (!client_get_obj(c, kid)) continue;
                            wl_msg_builder_t b;
                            msg_init(&b);
                            msg_put_u32(&b, serial);
                            msg_put_u32(&b, ms);
                            msg_put_u32(&b, evcode);
                            msg_put_u32(&b, state);
                            msg_send(c, &b, kid, 3u); /* wl_keyboard::key = 3 */
                        }
                    }
                    if (xmods != c->last_xkb_mods) {
                        uint32_t serial = next_serial();
                        c->last_xkb_mods = xmods;
                        for (size_t i = 0; i < c->keyboard_count; i++) {
                            uint32_t kid = c->keyboard_ids[i];
                            if (!client_get_obj(c, kid)) continue;
                            wl_msg_builder_t mb;
                            msg_init(&mb);
                            msg_put_u32(&mb, serial);
                            msg_put_u32(&mb, xmods);
                            msg_put_u32(&mb, 0u);
                            msg_put_u32(&mb, 0u);
                            msg_put_u32(&mb, 0u);
                            msg_send(c, &mb, kid, 4u); /* wl_keyboard::modifiers = 4 */
                        }
                    }
                    break;
                }

                default:
                    break;
            }
        }
    }
}

/* ---- Client Connection Handling ---- */

static int client_accept(int lfd) {
    int cfd = accept(lfd, NULL, NULL);
    if (cfd < 0) return -1;
    set_nonblock(cfd);

    for (int i = 0; i < WL_MAX_CLIENTS; i++) {
        if (!g_comp.clients[i].alive) {
            wl_client_t *c = &g_comp.clients[i];
            memset(c, 0, sizeof(*c));
            c->fd = cfd;
            c->alive = 1;
            c->rcap = WL_RECV_BUF_CAP;
            c->rbuf = malloc(c->rcap);
            c->scap = WL_SEND_BUF_CAP;
            c->sbuf = malloc(c->scap);
            if (!c->rbuf || !c->sbuf) {
                free(c->rbuf);
                free(c->sbuf);
                close(cfd);
                c->alive = 0;
                return -1;
            }
            client_alloc_obj(c, WL_DISPLAY_ID, OBJ_DISPLAY, 1u, NULL);
            return 0;
        }
    }
    close(cfd);
    return -1;
}

static void client_disconnect(wl_client_t *c) {
    if (!c->alive && c->fd < 0) return;
    /* Destroy roles/buffers/pools before surfaces cleanly */
    static const wl_obj_type_t order[] = {
        OBJ_XDG_TOPLEVEL, OBJ_XDG_POPUP, OBJ_XDG_SURFACE, OBJ_XDG_POSITIONER,
        OBJ_SUBSURFACE, OBJ_SURFACE, OBJ_BUFFER, OBJ_SHM_POOL
    };
    for (size_t k = 0; k < sizeof(order) / sizeof(order[0]); k++) {
        for (size_t i = 0; i < c->obj_cap; i++) {
            if (c->objs[i].type == order[k]) {
                client_free_obj_data(c, &c->objs[i]);
            }
        }
    }
    for (size_t i = 0; i < c->obj_cap; i++) {
        if (c->objs[i].type != OBJ_NONE) client_free_obj_data(c, &c->objs[i]);
    }
    free(c->objs);
    free(c->rbuf);
    free(c->sbuf);
    while (c->fdq_count > 0) {
        int fd = fdq_pop(c);
        if (fd >= 0) close(fd);
    }
    if (c->fd >= 0) close(c->fd);
    memset(c, 0, sizeof(*c));
    c->fd = -1;
}

static void client_read_and_dispatch(wl_client_t *c) {
    for (;;) {
        if (c->rlen + 4096u > c->rcap) {
            size_t ncap = c->rcap * 2u;
            uint8_t *nb = realloc(c->rbuf, ncap);
            if (!nb) { c->alive = 0; return; }
            c->rbuf = nb;
            c->rcap = ncap;
        }

        struct iovec iov = {
            .iov_base = c->rbuf + c->rlen,
            .iov_len = c->rcap - c->rlen
        };
        char cbuf[CMSG_SPACE(sizeof(int) * 16)];
        struct msghdr msg;
        memset(&msg, 0, sizeof(msg));
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = cbuf;
        msg.msg_controllen = sizeof(cbuf);

        ssize_t n = recvmsg(c->fd, &msg, 0);
        if (n > 0) {
            c->rlen += (size_t)n;
            for (struct cmsghdr *cm = CMSG_FIRSTHDR(&msg); cm; cm = CMSG_NXTHDR(&msg, cm)) {
                if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
                    size_t nfds = (cm->cmsg_len - CMSG_LEN(0)) / sizeof(int);
                    const int *fds = (const int *)CMSG_DATA(cm);
                    for (size_t i = 0; i < nfds; i++) {
                        fdq_push(c, fds[i]);
                    }
                }
            }
        } else if (n == 0) {
            c->alive = 0;
            break;
        } else {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            c->alive = 0;
            break;
        }
    }

    size_t pos = 0;
    while (c->alive && c->rlen - pos >= 8u) {
        uint32_t obj_id, word1;
        memcpy(&obj_id, c->rbuf + pos, 4);
        memcpy(&word1, c->rbuf + pos + 4, 4);
        uint16_t size = (uint16_t)(word1 >> 16);
        uint16_t opcode = (uint16_t)(word1 & 0xFFFFu);
        if (size < 8u || (size & 3u) != 0u) {
            c->alive = 0;
            break;
        }
        if (c->rlen - pos < size) break;
        dispatch_message(c, obj_id, opcode, c->rbuf + pos + 8u, (size_t)size - 8u);
        pos += size;
    }
    if (pos > 0) {
        if (pos < c->rlen) memmove(c->rbuf, c->rbuf + pos, c->rlen - pos);
        c->rlen -= pos;
    }
}

/* ---- Socket Setup & Main Loop ---- */

static void resolve_socket_path(const char *override_path) {
    if (override_path && override_path[0]) {
        snprintf(g_comp.socket_path, sizeof(g_comp.socket_path), "%s", override_path);
        return;
    }
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    const char *disp = getenv("WAYLAND_DISPLAY");
    if (!xdg || !xdg[0]) xdg = "/run/user/1000";
    if (!disp || !disp[0]) disp = "wayland-0";
    if (disp[0] == '/') {
        snprintf(g_comp.socket_path, sizeof(g_comp.socket_path), "%s", disp);
    } else {
        snprintf(g_comp.socket_path, sizeof(g_comp.socket_path), "%s/%s", xdg, disp);
    }
}

static int setup_listen_socket(const char *path) {
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        mkdir_p(dir, 0700);
    }

    unlink(path);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    chmod(path, 0660);
    if (listen(fd, 16) < 0) {
        close(fd);
        return -1;
    }
    set_nonblock(fd);
    return fd;
}

static void print_usage(const char *argv0) {
    fprintf(stderr,
        "Usage: %s [--socket PATH] [--headless-test] [--exit-on-disconnect] [--verbose]\n",
        argv0);
}

int main(int argc, char **argv) {
    const char *socket_override = NULL;
    memset(&g_comp, 0, sizeof(g_comp));
    g_comp.listen_fd = -1;
    g_comp.keymap_fd = -1;
    for (int i = 0; i < WL_MAX_CLIENTS; i++) g_comp.clients[i].fd = -1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--headless-test") == 0) {
            g_comp.headless = 1;
        } else if (strcmp(argv[i], "--exit-on-disconnect") == 0) {
            g_comp.exit_on_disconnect = 1;
        } else if (strcmp(argv[i], "--verbose") == 0 || strcmp(argv[i], "-v") == 0) {
            g_comp.verbose = 1;
        } else if ((strcmp(argv[i], "--socket") == 0 || strcmp(argv[i], "-s") == 0) && i + 1 < argc) {
            socket_override = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    resolve_socket_path(socket_override);
    g_comp.keymap_fd = create_keymap_memfd(&g_comp.keymap_size);
    g_comp.listen_fd = setup_listen_socket(g_comp.socket_path);
    if (g_comp.listen_fd < 0) {
        fprintf(stderr, "arctian-wayland: failed to listen on %s: %s\n",
                g_comp.socket_path, strerror(errno));
        return 1;
    }

    if (g_comp.verbose || g_comp.headless) {
        printf("arctian-wayland: listening on %s (headless=%d)\n",
               g_comp.socket_path, g_comp.headless);
        fflush(stdout);
    }

    int had_client = 0;
    while (g_running) {
        struct pollfd pfds[1 + WL_MAX_CLIENTS];
        int map_idx[1 + WL_MAX_CLIENTS];
        nfds_t nfds = 0;

        pfds[nfds].fd = g_comp.listen_fd;
        pfds[nfds].events = POLLIN;
        pfds[nfds].revents = 0;
        map_idx[nfds] = -1;
        nfds++;

        int active_clients = 0;
        for (int i = 0; i < WL_MAX_CLIENTS; i++) {
            wl_client_t *c = &g_comp.clients[i];
            if (!c->alive) continue;
            active_clients++;
            pfds[nfds].fd = c->fd;
            pfds[nfds].events = POLLIN | (c->slen > 0 ? POLLOUT : 0);
            pfds[nfds].revents = 0;
            map_idx[nfds] = i;
            nfds++;
        }

        if (g_comp.exit_on_disconnect && had_client && active_clients == 0) {
            break;
        }

        int timeout_ms = (active_clients > 0 && !g_comp.headless) ? 8 : 50;
        int rc = poll(pfds, nfds, timeout_ms);
        if (rc < 0 && errno != EINTR) break;

        if (rc > 0 && (pfds[0].revents & POLLIN)) {
            while (client_accept(g_comp.listen_fd) == 0) {
                had_client = 1;
            }
        }

        for (nfds_t k = 1; k < nfds; k++) {
            wl_client_t *c = &g_comp.clients[map_idx[k]];
            if (!c->alive) continue;
            if (pfds[k].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                if (pfds[k].revents & POLLIN) client_read_and_dispatch(c);
                c->alive = 0;
            } else {
                if (pfds[k].revents & POLLIN) client_read_and_dispatch(c);
                if (c->alive) pump_arctian_events_for_client(c);
                if (c->alive && c->slen > 0) client_flush_send(c);
            }
            if (!c->alive) {
                client_disconnect(c);
            }
        }
    }

    for (int i = 0; i < WL_MAX_CLIENTS; i++) {
        if (g_comp.clients[i].alive || g_comp.clients[i].fd >= 0) {
            client_disconnect(&g_comp.clients[i]);
        }
    }
    if (g_comp.listen_fd >= 0) close(g_comp.listen_fd);
    if (g_comp.keymap_fd >= 0) close(g_comp.keymap_fd);
    unlink(g_comp.socket_path);
    return 0;
}
