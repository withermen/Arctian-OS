/*
 * Arctian OS Hardware & Syscall Diagnostic Tool (aarch64 / x86_64)
 *
 * Pure C11, freestanding, zero external libraries. Uses direct Linux-ABI
 * syscall wrappers compatible with both:
 *   - Arctian AArch64 EL0 (arch/aarch64/el0_posix.c)
 *   - Arctian x86_64 Ring-3 POSIX (kernel_plus/posix/)
 */

#include <stddef.h>
#include <stdint.h>

/* ---- Architecture-specific syscall ABI ---- */

#if defined(__aarch64__)

#define ARCH_NAME "aarch64"

#define NR_unlinkat       35
#define NR_openat         56
#define NR_close          57
#define NR_lseek          62
#define NR_read           63
#define NR_write          64
#define NR_writev         66
#define NR_fstat          80
#define NR_exit_group     94
#define NR_clock_gettime  113
#define NR_uname          160
#define NR_getpid         172
#define NR_getuid         174
#define NR_geteuid        175
#define NR_getgid         176
#define NR_getegid        177
#define NR_gettid         178
#define NR_brk            214
#define NR_munmap         215
#define NR_mmap           222
#define NR_mprotect       226
#define NR_getrandom      278
#define NR_ioctl          29

static inline long sc0(long nr) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0");
    __asm__ volatile("svc #0" : "=r"(x0) : "r"(x8) : "memory");
    return x0;
}

static inline long sc1(long nr, long a0) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
    return x0;
}

static inline long sc2(long nr, long a0, long a1) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x8) : "memory");
    return x0;
}

static inline long sc3(long nr, long a0, long a1, long a2) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x8) : "memory");
    return x0;
}

static inline long sc4(long nr, long a0, long a1, long a2, long a3) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x1), "r"(x2), "r"(x3), "r"(x8)
                     : "memory");
    return x0;
}

static inline long sc6(long nr, long a0, long a1, long a2, long a3, long a4, long a5) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    register long x4 __asm__("x4") = a4;
    register long x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8)
                     : "memory");
    return x0;
}

#elif defined(__x86_64__)

#define ARCH_NAME "x86_64"

#define NR_read           0
#define NR_write          1
#define NR_close          3
#define NR_fstat          5
#define NR_lseek          8
#define NR_mmap           9
#define NR_mprotect       10
#define NR_munmap         11
#define NR_brk            12
#define NR_ioctl          16
#define NR_writev         20
#define NR_getpid         39
#define NR_uname          63
#define NR_getuid         102
#define NR_getgid         104
#define NR_geteuid        107
#define NR_getegid        108
#define NR_gettid         186
#define NR_clock_gettime  228
#define NR_exit_group     231
#define NR_openat         257
#define NR_unlinkat       263
#define NR_getrandom      318

#define NR_arctian_gfx_create  500
#define NR_arctian_gfx_present 501
#define NR_arctian_gfx_destroy 504

static inline long sc0(long nr) {
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline long sc1(long nr, long a0) {
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline long sc2(long nr, long a0, long a1) {
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline long sc3(long nr, long a0, long a1, long a2) {
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1), "d"(a2)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline long sc4(long nr, long a0, long a1, long a2, long a3) {
    long ret;
    register long r10 __asm__("r10") = a3;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1), "d"(a2), "r"(r10)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline long sc6(long nr, long a0, long a1, long a2, long a3, long a4, long a5) {
    long ret;
    register long r10 __asm__("r10") = a3;
    register long r8  __asm__("r8")  = a4;
    register long r9  __asm__("r9")  = a5;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1), "d"(a2), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return ret;
}

#else
#error "Unsupported architecture: expected aarch64 or x86_64"
#endif

/* ---- Linux ABI structs & constants ---- */

#define AT_FDCWD        (-100)
#define O_RDONLY        0
#define O_WRONLY        1
#define O_RDWR          2
#define O_CREAT         0100
#define O_TRUNC         01000

#define PROT_NONE       0x0
#define PROT_READ       0x1
#define PROT_WRITE      0x2

#define MAP_SHARED      0x01
#define MAP_PRIVATE     0x02
#define MAP_ANONYMOUS   0x20

#define CLOCK_MONOTONIC 1
#define TIOCGWINSZ      0x5413UL

#define ERR_ENOENT      2
#define ERR_EACCES      13
#define ERR_ENOSYS      38

struct diag_utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
};

struct diag_timespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

struct diag_iovec {
    const void *iov_base;
    uint64_t    iov_len;
};

struct diag_winsize {
    uint16_t ws_row;
    uint16_t ws_col;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;
};

static inline int is_sys_err(long r) {
    return (unsigned long)r >= (unsigned long)-4095L;
}

static inline int sys_errno(long r) {
    return is_sys_err(r) ? (int)(-r) : 0;
}

/* ---- Freestanding string & formatting helpers ---- */

static size_t c_strlen(const char *s) {
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static int c_strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static void c_memset(void *dst, int val, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) d[i] = (uint8_t)val;
}

static const char *errno_str(int e) {
    switch (e) {
        case 0:  return "OK";
        case 1:  return "EPERM";
        case 2:  return "ENOENT";
        case 5:  return "EIO";
        case 9:  return "EBADF";
        case 12: return "ENOMEM";
        case 13: return "EACCES";
        case 14: return "EFAULT";
        case 17: return "EEXIST";
        case 19: return "ENODEV";
        case 22: return "EINVAL";
        case 25: return "ENOTTY";
        case 28: return "ENOSPC";
        case 30: return "EROFS";
        case 38: return "ENOSYS";
        default: return "ERR";
    }
}

/* ---- Buffered report + console output ---- */

#define REPORT_CAP 16384

static char   g_report[REPORT_CAP];
static size_t g_report_len = 0;
static int    g_use_ansi   = 1;
static int    g_try_gui    = 0;

static int g_pass = 0;
static int g_warn = 0;
static int g_fail = 0;

static void write_fd_all(int fd, const char *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        long w = sc3(NR_write, fd, (long)(buf + off), (long)(len - off));
        if (w <= 0) break;
        off += (size_t)w;
    }
}

static void out_raw(const char *s) {
    write_fd_all(1, s, c_strlen(s));
}

static void rep_append(const char *s, size_t len) {
    for (size_t i = 0; i < len && g_report_len + 1 < REPORT_CAP; i++) {
        g_report[g_report_len++] = s[i];
    }
    g_report[g_report_len] = '\0';
}

static void emit_text(const char *s) {
    size_t len = c_strlen(s);
    rep_append(s, len);
    write_fd_all(1, s, len);
}

static void emit_ansi(const char *ansi_seq) {
    if (g_use_ansi) {
        out_raw(ansi_seq);
    }
}

static void emit_badge(const char *tag) {
    if (c_strcmp(tag, "PASS") == 0) {
        emit_ansi("\033[1;32m");
        out_raw("[PASS]");
        emit_ansi("\033[0m");
        rep_append("[PASS]", 6);
        g_pass++;
    } else if (c_strcmp(tag, "WARN") == 0) {
        emit_ansi("\033[1;33m");
        out_raw("[WARN]");
        emit_ansi("\033[0m");
        rep_append("[WARN]", 6);
        g_warn++;
    } else if (c_strcmp(tag, "FAIL") == 0) {
        emit_ansi("\033[1;31m");
        out_raw("[FAIL]");
        emit_ansi("\033[0m");
        rep_append("[FAIL]", 6);
        g_fail++;
    } else {
        emit_ansi("\033[1;36m");
        out_raw("[INFO]");
        emit_ansi("\033[0m");
        rep_append("[INFO]", 6);
    }
}

static void fmt_u64(char *buf, uint64_t v) {
    char tmp[24];
    int n = 0;
    if (v == 0) {
        buf[0] = '0';
        buf[1] = '\0';
        return;
    }
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    }
    for (int i = 0; i < n; i++) {
        buf[i] = tmp[n - 1 - i];
    }
    buf[n] = '\0';
}

static void emit_u64(uint64_t v) {
    char buf[24];
    fmt_u64(buf, v);
    emit_text(buf);
}

static void emit_i64(int64_t v) {
    if (v < 0) {
        emit_text("-");
        uint64_t uv = (uint64_t)(-(v + 1)) + 1ULL;
        emit_u64(uv);
    } else {
        emit_u64((uint64_t)v);
    }
}

static void emit_hex64(uint64_t v) {
    static const char hex[] = "0123456789abcdef";
    char buf[19];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 16; i++) {
        buf[2 + i] = hex[(v >> ((15 - i) * 4)) & 0xFU];
    }
    buf[18] = '\0';
    emit_text(buf);
}

static void emit_hex_bytes(const uint8_t *b, size_t n) {
    static const char hex[] = "0123456789abcdef";
    char pair[3];
    pair[2] = '\0';
    for (size_t i = 0; i < n; i++) {
        pair[0] = hex[(b[i] >> 4) & 0xFU];
        pair[1] = hex[b[i] & 0xFU];
        emit_text(pair);
    }
}

static void emit_nsec9(int64_t ns) {
    char buf[10];
    uint64_t v = (ns < 0) ? 0ULL : (uint64_t)ns;
    for (int i = 8; i >= 0; i--) {
        buf[i] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    }
    buf[9] = '\0';
    emit_text(buf);
}

static void emit_errno_detail(long r) {
    int e = sys_errno(r);
    emit_text("ret=");
    emit_i64(r);
    emit_text(" errno=");
    emit_i64(e);
    emit_text(" (");
    emit_text(errno_str(e));
    emit_text(")");
}

/* ---- Diagnostic Tests ---- */

static void print_banner(void) {
    emit_ansi("\033[1;36m");
    emit_text("+------------------------------------------------------------------+\n");
    emit_text("|           Arctian OS Sistem & Donanim Tani Araci                 |\n");
    emit_text("|      Arch: " ARCH_NAME "  |  Static Ring-3 ELF64 Diagnostic v1.0       |\n");
    emit_text("+------------------------------------------------------------------+\n");
    emit_ansi("\033[0m");
}

static void probe_console_and_fb(void) {
    struct diag_winsize ws;
    c_memset(&ws, 0, sizeof(ws));
    long rc = sc3(NR_ioctl, 1, (long)TIOCGWINSZ, (long)&ws);
    emit_badge("INFO");
    emit_text(" console  : ");
    if (!is_sys_err(rc)) {
        emit_text("TIOCGWINSZ rows=");
        emit_u64(ws.ws_row);
        emit_text(" cols=");
        emit_u64(ws.ws_col);
        emit_text(" px=");
        emit_u64(ws.ws_xpixel);
        emit_text("x");
        emit_u64(ws.ws_ypixel);
        emit_text("\n");
    } else {
        emit_text("TIOCGWINSZ unavailable (");
        emit_errno_detail(rc);
        emit_text(")\n");
    }

    /* Optional framebuffer probe (/dev/fb0 read-only) */
    long fb_fd = sc4(NR_openat, AT_FDCWD, (long)"/dev/fb0", O_RDONLY, 0);
    if (!is_sys_err(fb_fd)) {
        sc1(NR_close, fb_fd);
        emit_badge("INFO");
        emit_text(" fb_hook  : /dev/fb0 detected (available)\n");
    }

#if defined(__x86_64__)
    if (g_try_gui) {
        long wfd = sc4(NR_arctian_gfx_create, (long)"Arctian Diag", 480, 180, 0);
        if (!is_sys_err(wfd)) {
            size_t fbsz = 480u * 180u * 4u;
            long fb = sc6(NR_mmap, 0, (long)fbsz, PROT_READ | PROT_WRITE, MAP_SHARED, (int)wfd, 0);
            if (!is_sys_err(fb)) {
                uint32_t *px = (uint32_t *)(uintptr_t)fb;
                for (size_t i = 0; i < 480u * 180u; i++) {
                    px[i] = 0xFF181B22u;
                }
                uint32_t bar = (g_fail == 0) ? 0xFF10B981u : 0xFFEF4444u;
                for (size_t y = 12; y < 28; y++) {
                    for (size_t x = 16; x < 464; x++) {
                        px[y * 480u + x] = bar;
                    }
                }
                sc6(NR_arctian_gfx_present, wfd, 0, 0, 480, 180, 0);
                sc2(NR_munmap, fb, (long)fbsz);
            }
            sc1(NR_arctian_gfx_destroy, wfd);
            emit_badge("INFO");
            emit_text(" gfx_hook : Arctian Ring-3 GFX window rendered & closed\n");
        } else {
            emit_badge("INFO");
            emit_text(" gfx_hook : Arctian GFX unavailable (");
            emit_errno_detail(wfd);
            emit_text(")\n");
        }
    }
#endif
}

static void test_uname(void) {
    struct diag_utsname u;
    c_memset(&u, 0, sizeof(u));
    long r = sc1(NR_uname, (long)&u);
    if (is_sys_err(r) || u.sysname[0] == '\0' || u.machine[0] == '\0') {
        emit_badge("FAIL");
        emit_text(" uname    : ");
        emit_errno_detail(r);
        emit_text("\n");
        return;
    }
    u.sysname[64] = '\0';
    u.nodename[64] = '\0';
    u.release[64] = '\0';
    u.version[64] = '\0';
    u.machine[64] = '\0';

    emit_badge("PASS");
    emit_text(" uname    : sysname=");
    emit_text(u.sysname);
    emit_text(" nodename=");
    emit_text(u.nodename);
    emit_text(" release=");
    emit_text(u.release);
    emit_text(" version=\"");
    emit_text(u.version);
    emit_text("\" machine=");
    emit_text(u.machine);
    emit_text("\n");
}

static void test_ids(void) {
    long pid  = sc0(NR_getpid);
    long tid  = sc0(NR_gettid);
    long uid  = sc0(NR_getuid);
    long euid = sc0(NR_geteuid);
    long gid  = sc0(NR_getgid);
    long egid = sc0(NR_getegid);

    if (is_sys_err(pid) || is_sys_err(tid) || is_sys_err(uid) ||
        is_sys_err(euid) || is_sys_err(gid) || is_sys_err(egid) ||
        pid <= 0 || tid <= 0) {
        emit_badge("FAIL");
        emit_text(" proc_ids : pid=");
        emit_i64(pid);
        emit_text(" tid=");
        emit_i64(tid);
        emit_text(" uid=");
        emit_i64(uid);
        emit_text(" euid=");
        emit_i64(euid);
        emit_text(" gid=");
        emit_i64(gid);
        emit_text(" egid=");
        emit_i64(egid);
        emit_text("\n");
        return;
    }

    emit_badge("PASS");
    emit_text(" proc_ids : pid=");
    emit_i64(pid);
    emit_text(" tid=");
    emit_i64(tid);
    emit_text(" uid=");
    emit_i64(uid);
    emit_text(" euid=");
    emit_i64(euid);
    emit_text(" gid=");
    emit_i64(gid);
    emit_text(" egid=");
    emit_i64(egid);
    emit_text("\n");
}

static void test_memory(void) {
    /* 1. brk query & grow by 4096 bytes */
    long brk0 = sc1(NR_brk, 0);
    if (is_sys_err(brk0) || brk0 <= 0) {
        emit_badge("FAIL");
        emit_text(" memory   : brk(0) failed ");
        emit_errno_detail(brk0);
        emit_text("\n");
        return;
    }
    long brk1 = sc1(NR_brk, brk0 + 4096L);
    if (is_sys_err(brk1) || brk1 != brk0 + 4096L) {
        emit_badge("FAIL");
        emit_text(" memory   : brk grow failed brk0=");
        emit_hex64((uint64_t)brk0);
        emit_text(" brk1=");
        emit_hex64((uint64_t)brk1);
        emit_text("\n");
        return;
    }
    volatile uint64_t *brk_ptr = (volatile uint64_t *)(uintptr_t)brk0;
    *brk_ptr = 0xCAFEBABE12345678ULL;
    if (*brk_ptr != 0xCAFEBABE12345678ULL) {
        emit_badge("FAIL");
        emit_text(" memory   : brk write/readback mismatch\n");
        return;
    }
    long brk_q = sc1(NR_brk, 0);
    if (brk_q != brk1) {
        emit_badge("FAIL");
        emit_text(" memory   : brk(0) re-query mismatch\n");
        return;
    }

    /* 2. mmap anonymous 64 KB RW */
    const size_t map_len = 65536u;
    long map_r = sc6(NR_mmap, 0, (long)map_len, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (is_sys_err(map_r) || map_r == 0) {
        emit_badge("FAIL");
        emit_text(" memory   : mmap(64KB) failed ");
        emit_errno_detail(map_r);
        emit_text("\n");
        return;
    }

    volatile uint64_t *buf = (volatile uint64_t *)(uintptr_t)map_r;
    const size_t nwords = map_len / sizeof(uint64_t);
    for (size_t i = 0; i < nwords; i++) {
        buf[i] = 0xA55A000000000000ULL ^ ((uint64_t)i * 0x9E3779B97F4A7C15ULL);
    }
    for (size_t i = 0; i < nwords; i++) {
        uint64_t exp = 0xA55A000000000000ULL ^ ((uint64_t)i * 0x9E3779B97F4A7C15ULL);
        if (buf[i] != exp) {
            emit_badge("FAIL");
            emit_text(" memory   : mmap pattern verify mismatch at word ");
            emit_u64(i);
            emit_text("\n");
            sc2(NR_munmap, map_r, (long)map_len);
            return;
        }
    }

    /* 3. mprotect RO -> read verify -> mprotect RW -> write verify */
    long mp_ro = sc3(NR_mprotect, map_r, (long)map_len, PROT_READ);
    if (is_sys_err(mp_ro)) {
        emit_badge("FAIL");
        emit_text(" memory   : mprotect(PROT_READ) failed ");
        emit_errno_detail(mp_ro);
        emit_text("\n");
        sc2(NR_munmap, map_r, (long)map_len);
        return;
    }
    for (size_t i = 0; i < nwords; i += 512) {
        uint64_t exp = 0xA55A000000000000ULL ^ ((uint64_t)i * 0x9E3779B97F4A7C15ULL);
        if (buf[i] != exp) {
            emit_badge("FAIL");
            emit_text(" memory   : mprotect RO read verify mismatch\n");
            sc2(NR_munmap, map_r, (long)map_len);
            return;
        }
    }

    long mp_rw = sc3(NR_mprotect, map_r, (long)map_len, PROT_READ | PROT_WRITE);
    if (is_sys_err(mp_rw)) {
        emit_badge("FAIL");
        emit_text(" memory   : mprotect(PROT_READ|PROT_WRITE) failed ");
        emit_errno_detail(mp_rw);
        emit_text("\n");
        sc2(NR_munmap, map_r, (long)map_len);
        return;
    }
    buf[0] = ~buf[0];
    buf[nwords / 2] = ~buf[nwords / 2];
    buf[nwords - 1] = ~buf[nwords - 1];
    uint64_t exp_mid = ~(0xA55A000000000000ULL ^ ((uint64_t)(nwords / 2) * 0x9E3779B97F4A7C15ULL));
    uint64_t exp_end = ~(0xA55A000000000000ULL ^ ((uint64_t)(nwords - 1) * 0x9E3779B97F4A7C15ULL));
    if (buf[0] != (~0xA55A000000000000ULL) ||
        buf[nwords / 2] != exp_mid ||
        buf[nwords - 1] != exp_end) {
        emit_badge("FAIL");
        emit_text(" memory   : mprotect RW write-back mismatch\n");
        sc2(NR_munmap, map_r, (long)map_len);
        return;
    }

    /* 4. munmap */
    long um = sc2(NR_munmap, map_r, (long)map_len);
    if (is_sys_err(um)) {
        emit_badge("FAIL");
        emit_text(" memory   : munmap failed ");
        emit_errno_detail(um);
        emit_text("\n");
        return;
    }

    emit_badge("PASS");
    emit_text(" memory   : brk=");
    emit_hex64((uint64_t)brk0);
    emit_text("->");
    emit_hex64((uint64_t)brk1);
    emit_text(" mmap64K=");
    emit_hex64((uint64_t)map_r);
    emit_text(" mprotect(RO/RW)+munmap OK\n");
}

static void test_timer(void) {
    struct diag_timespec ts0, ts1;
    c_memset(&ts0, 0, sizeof(ts0));
    c_memset(&ts1, 0, sizeof(ts1));

    long r0 = sc2(NR_clock_gettime, CLOCK_MONOTONIC, (long)&ts0);
    if (is_sys_err(r0)) {
        emit_badge("FAIL");
        emit_text(" timer    : clock_gettime(CLOCK_MONOTONIC) failed ");
        emit_errno_detail(r0);
        emit_text("\n");
        return;
    }
    if (ts0.tv_nsec < 0 || ts0.tv_nsec >= 1000000000LL) {
        emit_badge("FAIL");
        emit_text(" timer    : invalid tv_nsec=");
        emit_i64(ts0.tv_nsec);
        emit_text("\n");
        return;
    }

    /* Bounded spin until monotonic clock advances (handles both ns and 1ms ticks) */
    int64_t delta_ns = 0;
    long r1 = 0;
    for (uint32_t iter = 0; iter < 15000000U; iter++) {
        __asm__ volatile("" ::: "memory");
        if ((iter & 0xFFFU) == 0xFFFU) {
            r1 = sc2(NR_clock_gettime, CLOCK_MONOTONIC, (long)&ts1);
            if (is_sys_err(r1)) break;
            delta_ns = (ts1.tv_sec - ts0.tv_sec) * 1000000000LL + (ts1.tv_nsec - ts0.tv_nsec);
            if (delta_ns != 0) break;
        }
    }
    if (!is_sys_err(r1) && delta_ns == 0) {
        r1 = sc2(NR_clock_gettime, CLOCK_MONOTONIC, (long)&ts1);
        if (!is_sys_err(r1)) {
            delta_ns = (ts1.tv_sec - ts0.tv_sec) * 1000000000LL + (ts1.tv_nsec - ts0.tv_nsec);
        }
    }

    if (is_sys_err(r1)) {
        emit_badge("FAIL");
        emit_text(" timer    : second clock_gettime failed ");
        emit_errno_detail(r1);
        emit_text("\n");
        return;
    }
    if (ts1.tv_nsec < 0 || ts1.tv_nsec >= 1000000000LL || delta_ns < 0) {
        emit_badge("FAIL");
        emit_text(" timer    : non-monotonic delta_ns=");
        emit_i64(delta_ns);
        emit_text("\n");
        return;
    }

    if (delta_ns > 0) {
        emit_badge("PASS");
    } else {
        emit_badge("WARN");
    }
    emit_text(" timer    : t0=");
    emit_i64(ts0.tv_sec);
    emit_text(".");
    emit_nsec9(ts0.tv_nsec);
    emit_text("s t1=");
    emit_i64(ts1.tv_sec);
    emit_text(".");
    emit_nsec9(ts1.tv_nsec);
    emit_text("s delta_ns=");
    emit_i64(delta_ns);
    emit_text("\n");
}

static void test_entropy(void) {
    uint8_t rnd[32];
    c_memset(rnd, 0, sizeof(rnd));

    long r = sc3(NR_getrandom, (long)rnd, (long)sizeof(rnd), 0);
    if (is_sys_err(r) || r != (long)sizeof(rnd)) {
        emit_badge("FAIL");
        emit_text(" entropy  : getrandom(32) failed ");
        emit_errno_detail(r);
        emit_text("\n");
        return;
    }

    uint8_t seen[256];
    c_memset(seen, 0, sizeof(seen));
    uint8_t or_all = 0;
    int unique = 0;
    for (size_t i = 0; i < sizeof(rnd); i++) {
        or_all |= rnd[i];
        if (!seen[rnd[i]]) {
            seen[rnd[i]] = 1;
            unique++;
        }
    }

    if (or_all == 0 || unique <= 1) {
        emit_badge("FAIL");
        emit_text(" entropy  : getrandom returned constant/zero data (unique=");
        emit_i64(unique);
        emit_text(")\n");
        return;
    }

    if (unique < 8) {
        emit_badge("WARN");
    } else {
        emit_badge("PASS");
    }
    emit_text(" entropy  : getrandom(32) unique=");
    emit_i64(unique);
    emit_text("/32 bytes=");
    emit_hex_bytes(rnd, sizeof(rnd));
    emit_text("\n");
}

static void test_writev(void) {
    static const char seg0[] = "  [iov] ";
    static const char seg1[] = "writev ";
    static const char seg2[] = "scatter-gather ";
    static const char seg3[] = "4-segment payload\n";

    struct diag_iovec iov[4] = {
        { seg0, (uint64_t)(sizeof(seg0) - 1u) },
        { seg1, (uint64_t)(sizeof(seg1) - 1u) },
        { seg2, (uint64_t)(sizeof(seg2) - 1u) },
        { seg3, (uint64_t)(sizeof(seg3) - 1u) },
    };
    size_t expected = (sizeof(seg0) - 1u) + (sizeof(seg1) - 1u) +
                      (sizeof(seg2) - 1u) + (sizeof(seg3) - 1u);

    long w = sc3(NR_writev, 1, (long)iov, 4);
    if (is_sys_err(w) || (size_t)w != expected) {
        emit_badge("FAIL");
        emit_text(" writev   : ");
        emit_errno_detail(w);
        emit_text(" expected=");
        emit_u64(expected);
        emit_text("\n");
        return;
    }

    rep_append(seg0, sizeof(seg0) - 1u);
    rep_append(seg1, sizeof(seg1) - 1u);
    rep_append(seg2, sizeof(seg2) - 1u);
    rep_append(seg3, sizeof(seg3) - 1u);

    emit_badge("PASS");
    emit_text(" writev   : 4 iovecs written=");
    emit_i64(w);
    emit_text(" bytes\n");
}

struct vfs_candidate {
    const char *probe_path;
    const char *report_path;
};

static int read_file_all(int fd, char *dst, size_t cap, long *err_out) {
    size_t total = 0;
    while (total < cap) {
        long r = sc3(NR_read, fd, (long)(dst + total), (long)(cap - total));
        if (is_sys_err(r)) {
            if (err_out) *err_out = r;
            return -1;
        }
        if (r == 0) break;
        total += (size_t)r;
    }
    return (int)total;
}

static void test_vfs_and_write_report(void) {
    static const struct vfs_candidate cands[3] = {
        { "/tmp/.rpi_diag_probe.tmp", "/tmp/rpi_diag_report.txt" },
        { "./.rpi_diag_probe.tmp",   "./rpi_diag_report.txt"   },
        { "C:/.rpi_diag_probe.tmp",  "C:/rpi_diag_report.txt"  },
    };
    static const char probe_data[] = "ARCTIAN_VFS_PROBE_v1\n";
    const size_t probe_len = sizeof(probe_data) - 1u;

    const char *chosen_report = NULL;
    long open_errs[3] = { 0, 0, 0 };
    int unlink_ok = 0;
    long unlink_err = 0;

    for (int i = 0; i < 3; i++) {
        long fd = sc4(NR_openat, AT_FDCWD, (long)cands[i].probe_path,
                      O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (is_sys_err(fd)) {
            open_errs[i] = fd;
            continue;
        }
        long wr = sc3(NR_write, fd, (long)probe_data, (long)probe_len);
        sc1(NR_close, fd);
        if (is_sys_err(wr) || (size_t)wr != probe_len) {
            open_errs[i] = is_sys_err(wr) ? wr : -5L;
            sc3(NR_unlinkat, AT_FDCWD, (long)cands[i].probe_path, 0);
            continue;
        }

        long rfd = sc4(NR_openat, AT_FDCWD, (long)cands[i].probe_path, O_RDONLY, 0);
        if (is_sys_err(rfd)) {
            open_errs[i] = rfd;
            sc3(NR_unlinkat, AT_FDCWD, (long)cands[i].probe_path, 0);
            continue;
        }
        char pbuf[64];
        c_memset(pbuf, 0, sizeof(pbuf));
        long rerr = 0;
        int rlen = read_file_all((int)rfd, pbuf, sizeof(pbuf), &rerr);
        sc1(NR_close, rfd);
        if (rlen != (int)probe_len || c_strcmp(pbuf, probe_data) != 0) {
            open_errs[i] = rerr ? rerr : -5L;
            sc3(NR_unlinkat, AT_FDCWD, (long)cands[i].probe_path, 0);
            continue;
        }

        long u = sc3(NR_unlinkat, AT_FDCWD, (long)cands[i].probe_path, 0);
        if (is_sys_err(u)) {
            unlink_ok = 0;
            unlink_err = u;
        } else {
            long chk = sc4(NR_openat, AT_FDCWD, (long)cands[i].probe_path, O_RDONLY, 0);
            if (!is_sys_err(chk)) {
                sc1(NR_close, chk);
                unlink_ok = 0;
                unlink_err = -17L; /* EEXIST */
            } else {
                unlink_ok = 1;
            }
        }
        chosen_report = cands[i].report_path;
        break;
    }

    if (!chosen_report) {
        emit_badge("WARN");
        emit_text(" vfs_rw   : writable VFS path unavailable (/tmp ");
        emit_errno_detail(open_errs[0]);
        emit_text("; . ");
        emit_errno_detail(open_errs[1]);
        emit_text("; C:/ ");
        emit_errno_detail(open_errs[2]);
        emit_text(")\n");

        emit_text("--------------------------------------------------------------------\n");
        emit_text("SUMMARY: PASS=");
        emit_i64(g_pass);
        emit_text(" WARN=");
        emit_i64(g_warn);
        emit_text(" FAIL=");
        emit_i64(g_fail);
        emit_text(" | report_path=(none)\n");
        return;
    }

    if (unlink_ok) {
        emit_badge("PASS");
    } else {
        emit_badge("WARN");
    }
    emit_text(" vfs_rw   : write+read+verify OK at ");
    emit_text(chosen_report);
    if (unlink_ok) {
        emit_text(" (probe unlink OK)\n");
    } else {
        emit_text(" (probe unlink ");
        emit_errno_detail(unlink_err);
        emit_text(")\n");
    }

    emit_text("--------------------------------------------------------------------\n");
    emit_text("SUMMARY: PASS=");
    emit_i64(g_pass);
    emit_text(" WARN=");
    emit_i64(g_warn);
    emit_text(" FAIL=");
    emit_i64(g_fail);
    emit_text(" | report_path=");
    emit_text(chosen_report);
    emit_text("\n");

    /* Write full structured report to chosen_report and verify read-back */
    long wfd = sc4(NR_openat, AT_FDCWD, (long)chosen_report,
                   O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (is_sys_err(wfd)) {
        emit_badge("FAIL");
        emit_text(" report   : failed to open ");
        emit_text(chosen_report);
        emit_text(" ");
        emit_errno_detail(wfd);
        emit_text("\n");
        return;
    }

    size_t woff = 0;
    while (woff < g_report_len) {
        long w = sc3(NR_write, wfd, (long)(g_report + woff), (long)(g_report_len - woff));
        if (w <= 0) {
            sc1(NR_close, wfd);
            emit_badge("FAIL");
            emit_text(" report   : write failed ");
            emit_errno_detail(w);
            emit_text("\n");
            return;
        }
        woff += (size_t)w;
    }
    sc1(NR_close, wfd);

    static char verify_buf[REPORT_CAP];
    long rfd = sc4(NR_openat, AT_FDCWD, (long)chosen_report, O_RDONLY, 0);
    if (is_sys_err(rfd)) {
        emit_badge("FAIL");
        emit_text(" report   : verify reopen failed ");
        emit_errno_detail(rfd);
        emit_text("\n");
        return;
    }
    long rerr = 0;
    int rlen = read_file_all((int)rfd, verify_buf, sizeof(verify_buf), &rerr);
    sc1(NR_close, rfd);

    if (rlen < 0 || (size_t)rlen != g_report_len) {
        emit_badge("FAIL");
        emit_text(" report   : verify length mismatch got=");
        emit_i64(rlen);
        emit_text(" expected=");
        emit_u64(g_report_len);
        emit_text("\n");
        return;
    }
    for (size_t i = 0; i < g_report_len; i++) {
        if (verify_buf[i] != g_report[i]) {
            emit_badge("FAIL");
            emit_text(" report   : verify byte mismatch at offset ");
            emit_u64(i);
            emit_text("\n");
            return;
        }
    }

    out_raw("Report written and verified: ");
    out_raw(chosen_report);
    out_raw(" (");
    {
        char sz[24];
        fmt_u64(sz, (uint64_t)g_report_len);
        out_raw(sz);
    }
    out_raw(" bytes)\n");
}

int rpi_diag_main(long argc, char **argv) {
    for (long i = 1; i < argc; i++) {
        if (!argv || !argv[i]) continue;
        if (c_strcmp(argv[i], "--no-color") == 0) {
            g_use_ansi = 0;
        } else if (c_strcmp(argv[i], "--gui") == 0) {
            g_try_gui = 1;
        }
    }

    print_banner();
    probe_console_and_fb();
    test_uname();
    test_ids();
    test_memory();
    test_timer();
    test_entropy();
    test_writev();
    test_vfs_and_write_report();

    return (g_fail == 0) ? 0 : 1;
}

#if defined(__aarch64__)
__asm__(
    ".section .text.startup, \"ax\"\n"
    ".global _start\n"
    "_start:\n"
    "    ldr x0, [sp]\n"
    "    add x1, sp, #8\n"
    "    mov x29, #0\n"
    "    mov x30, #0\n"
    "    bl  rpi_diag_main\n"
    "    mov x8, #94\n"
    "    svc #0\n"
    "1:  b   1b\n"
);
#elif defined(__x86_64__)
__asm__(
    ".section .text.startup, \"ax\"\n"
    ".global _start\n"
    "_start:\n"
    "    mov (%rsp), %rdi\n"
    "    lea 8(%rsp), %rsi\n"
    "    xor %rbp, %rbp\n"
    "    and $-16, %rsp\n"
    "    call rpi_diag_main\n"
    "    mov %rax, %rdi\n"
    "    mov $231, %rax\n"
    "    syscall\n"
    "1:  hlt\n"
    "    jmp 1b\n"
);
#endif
