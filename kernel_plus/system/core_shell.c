/**
 * Arctian Core Headless Shell (UI/LVGL-free)
 *
 * Interactive serial (COM1) + VGA console shell launched when the desktop
 * module is not present, proving Arctian OS core works independently of UI.
 */
#include "core_shell.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "afs.h"
#include "alloc.h"
#include "asi.h"
#include "clock.h"
#include "cpu.h"
#include "ipv4.h"
#include "kernel.h"
#include "keyboard.h"
#include "net.h"
#include "paging.h"
#include "posix.h"
#include "proc.h"
#include "sched.h"
#include "serial.h"
#include "wlf.h"
#include "wlf_user.h"

extern asi_t *g_asi;
extern uint16_t *terminal_buffer;
extern void system_reboot(void);
extern void system_shutdown(void);

#define SHELL_LINE_MAX 256
#define SHELL_MAX_ARGS 16

/* ---- Output helpers (serial + VGA console) ---- */

static void shell_putc(char c) {
    serial_putc(c);
    terminal_putchar(c);
}

static void shell_puts(const char *s) {
    if (!s) return;
    serial_puts(s);
    terminal_writestring(s);
}

static void fmt_uint(char *buf, size_t cap, size_t *pos,
                     unsigned long long val, int base, int width, bool upper) {
    char tmp[32];
    int i = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

    do {
        tmp[i++] = digits[val % (unsigned)base];
        val /= (unsigned)base;
    } while (val && i < (int)sizeof(tmp));

    while (i < width && i < (int)sizeof(tmp))
        tmp[i++] = '0';

    while (i > 0) {
        if (*pos + 1 < cap) buf[*pos] = tmp[i - 1];
        (*pos)++;
        i--;
    }
}

static void shell_printf(const char *fmt, ...) {
    char buf[512];
    size_t pos = 0;
    va_list ap;
    va_start(ap, fmt);

    while (*fmt) {
        if (*fmt != '%') {
            if (pos + 1 < sizeof(buf)) buf[pos] = *fmt;
            pos++;
            fmt++;
            continue;
        }
        fmt++;
        if (*fmt == '%') {
            if (pos + 1 < sizeof(buf)) buf[pos] = '%';
            pos++;
            fmt++;
            continue;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        int lng = 0;
        while (*fmt == 'l') {
            lng++;
            fmt++;
        }
        char spec = *fmt ? *fmt++ : '\0';
        switch (spec) {
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                while (*s) {
                    if (pos + 1 < sizeof(buf)) buf[pos] = *s;
                    pos++;
                    s++;
                }
                break;
            }
            case 'c': {
                char c = (char)va_arg(ap, int);
                if (pos + 1 < sizeof(buf)) buf[pos] = c;
                pos++;
                break;
            }
            case 'd': {
                long long v = (lng >= 2) ? va_arg(ap, long long)
                            : (lng == 1) ? (long long)va_arg(ap, long)
                                         : (long long)va_arg(ap, int);
                if (v < 0) {
                    if (pos + 1 < sizeof(buf)) buf[pos] = '-';
                    pos++;
                    v = -v;
                }
                fmt_uint(buf, sizeof(buf), &pos, (unsigned long long)v, 10, width, false);
                break;
            }
            case 'u': {
                unsigned long long v = (lng >= 2) ? va_arg(ap, unsigned long long)
                                     : (lng == 1) ? (unsigned long long)va_arg(ap, unsigned long)
                                                  : (unsigned long long)va_arg(ap, unsigned int);
                fmt_uint(buf, sizeof(buf), &pos, v, 10, width, false);
                break;
            }
            case 'x':
            case 'X': {
                unsigned long long v = (lng >= 2) ? va_arg(ap, unsigned long long)
                                     : (lng == 1) ? (unsigned long long)va_arg(ap, unsigned long)
                                                  : (unsigned long long)va_arg(ap, unsigned int);
                fmt_uint(buf, sizeof(buf), &pos, v, 16, width, spec == 'X');
                break;
            }
            default:
                if (pos + 1 < sizeof(buf)) buf[pos] = '%';
                pos++;
                if (spec && pos + 1 < sizeof(buf)) buf[pos] = spec;
                if (spec) pos++;
                break;
        }
    }

    va_end(ap);
    if (pos >= sizeof(buf)) pos = sizeof(buf) - 1;
    buf[pos] = '\0';
    shell_puts(buf);
}

/* ---- Path & line helpers ---- */

static void normalize_path(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (!in || !in[0]) {
        const char *root = AFS_USER_ROOT;
        size_t i = 0;
        while (root[i] && i + 1 < cap) { out[i] = root[i]; i++; }
        out[i] = '\0';
        return;
    }

    /* Keep explicit drive prefixes such as C:/... or D:/... */
    if (((in[0] >= 'A' && in[0] <= 'Z') || (in[0] >= 'a' && in[0] <= 'z')) && in[1] == ':') {
        size_t i = 0;
        while (in[i] && i + 1 < cap) { out[i] = in[i]; i++; }
        out[i] = '\0';
        return;
    }

    /* Map "/foo" or "foo" onto C:/foo */
    const char *p = in;
    while (*p == '/') p++;
    size_t pos = 0;
    if (pos + 3 < cap) {
        out[pos++] = 'C';
        out[pos++] = ':';
        out[pos++] = '/';
    }
    while (*p && pos + 1 < cap) out[pos++] = *p++;
    out[pos] = '\0';
}

static int read_line(char *buf, int cap) {
    int len = 0;
    for (;;) {
        int c = -1;
        if (serial_has_char()) {
            c = serial_getchar();
        } else {
            keyboard_poll();
            c = keyboard_pop();
        }

        if (c < 0) {
            sched_sleep_ms(10);
            continue;
        }

        if (c == '\r' || c == '\n') {
            shell_puts("\n");
            buf[len] = '\0';
            return len;
        }

        if (c == '\b' || c == 0x7F) {
            if (len > 0) {
                len--;
                shell_puts("\b \b");
            }
            continue;
        }

        if (c >= 0x20 && c < 0x7F && len + 1 < cap) {
            buf[len++] = (char)c;
            shell_putc((char)c);
        }
    }
}

static int split_args(char *line, char *argv[], int max_args) {
    int argc = 0;
    char *p = line;
    while (*p && argc < max_args) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = '\0';
    }
    return argc;
}

/* ---- Shell commands ---- */

static void cmd_help(void) {
    shell_puts(
        "Arctian Core Headless Shell Commands:\n"
        "  help           - Show this command list\n"
        "  uname          - Show kernel, version, architecture, and CPU info\n"
        "  uptime         - Show system uptime and scheduler ticks\n"
        "  mem            - Show kernel heap and physical memory usage\n"
        "  ps             - List scheduler tasks and processes\n"
        "  ls [path]      - List directory contents (default: C:/)\n"
        "  cat <path>     - Print file contents\n"
        "  mkdir <path>   - Create directory\n"
        "  rm <path>      - Remove file or empty directory\n"
        "  net            - Show network interface, MAC, and IP configuration\n"
        "  exec <path>    - Execute an ELF64 or WLF userland binary\n"
        "  reboot         - Flush storage and reboot the machine\n"
        "  halt           - Flush storage and halt the CPU\n"
    );
}

static void cmd_uname(void) {
    const cpu_info_t *ci = cpu_info();
    shell_printf("%s %s x86_64 (build %s %s, cpus=%u/%u)\n",
                 ARCTIAN_NAME,
                 KERNEL_VERSION_STRING,
                 KERNEL_BUILD_DATE,
                 KERNEL_BUILD_TIME,
                 ci ? (unsigned)ci->cores : 1u,
                 ci ? (unsigned)ci->logical : 1u);
}

static void cmd_uptime(void) {
    uint64_t ms = clock_uptime_ms();
    uint64_t total_sec = ms / 1000ull;
    uint64_t days = total_sec / 86400ull;
    uint64_t hours = (total_sec % 86400ull) / 3600ull;
    uint64_t mins = (total_sec % 3600ull) / 60ull;
    uint64_t secs = total_sec % 60ull;
    uint64_t rem_ms = ms % 1000ull;

    shell_printf("uptime: %llud %02llu:%02llu:%02llu.%03llu (%llu ms), sched_ticks=%u\n",
                 days, hours, mins, secs, rem_ms, ms,
                 (unsigned)sched_total_ticks());
}

static void cmd_mem(void) {
    size_t used = kmalloc_used();
    size_t total = kmalloc_total();
    size_t mapped = kmalloc_heap_mapped();
    vmm_meminfo_t vi;
    vmm_mem_info(&vi);

    shell_printf("heap: used=%llu B (%llu KB) / total=%llu B (%llu KB), mapped=%llu KB\n",
                 (unsigned long long)used,
                 (unsigned long long)(used / 1024u),
                 (unsigned long long)total,
                 (unsigned long long)(total / 1024u),
                 (unsigned long long)(mapped / 1024u));
    shell_printf("phys: used=%llu MB / total=%llu MB, free=%llu MB (frames %llu/%llu)\n",
                 (unsigned long long)(vi.used_bytes / (1024ull * 1024ull)),
                 (unsigned long long)(vi.total_bytes / (1024ull * 1024ull)),
                 (unsigned long long)(vi.free_bytes / (1024ull * 1024ull)),
                 (unsigned long long)vi.frames_used,
                 (unsigned long long)vi.frames_total);
}

static const char *task_state_str(int st) {
    switch (st) {
        case TASK_READY:   return "READY";
        case TASK_RUNNING: return "RUNNING";
        case TASK_BLOCKED: return "BLOCKED";
        case TASK_DONE:    return "DONE";
        case TASK_CARRY:   return "CARRY";
        case TASK_FROZEN:  return "FROZEN";
        default:           return "UNUSED";
    }
}

static void cmd_ps(void) {
    int count = sched_task_count();
    int cap = sched_capacity();
    shell_printf("Scheduler tasks: %d / %d\n", count, cap);
    shell_puts("  TID  STATE    TICKS     NAME\n");
    for (int tid = 0; tid < cap; tid++) {
        int st = sched_state(tid);
        if (st == TASK_UNUSED) continue;
        shell_printf("  %3d  %-7s  %8u  %s\n",
                     tid,
                     task_state_str(st),
                     (unsigned)sched_task_ticks(tid),
                     sched_task_name(tid));
    }

    int pc = proc_count();
    if (pc > 0) {
        shell_printf("Kernel processes (%d):\n", pc);
        for (int i = 0; i < PROC_MAX; i++) {
            int pid = 0, st = 0, ppid = 0, code = 0;
            char name[48];
            if (proc_info(i, &pid, name, (int)sizeof(name), &st, &ppid, &code) == 0) {
                shell_printf("  pid=%d ppid=%d state=%d code=%d name=%s\n",
                             pid, ppid, st, code, name);
            }
        }
    }
}

static void cmd_ls(const char *arg) {
    char path[AFS_PATH_MAX];
    normalize_path(arg, path, sizeof(path));

    int count = (g_asi && g_asi->fs && g_asi->fs->count_dir)
                ? g_asi->fs->count_dir(path)
                : afs_count_dir(path);
    if (count < 0) {
        shell_printf("ls: cannot access '%s'\n", path);
        return;
    }

    shell_printf("Listing %s (%d entries):\n", path, count);
    for (int i = 0; i < count; i++) {
        char entry[AFS_PATH_MAX];
        int is_dir = 0;
        int rc = (g_asi && g_asi->fs && g_asi->fs->list_dir)
                 ? g_asi->fs->list_dir(path, i, entry, (int)sizeof(entry), &is_dir)
                 : afs_list_dir(path, i, entry, (int)sizeof(entry), &is_dir);
        if (rc != 0) break;

        if (is_dir) {
            shell_printf("  <DIR>  %s/\n", entry);
        } else {
            char full[AFS_PATH_MAX];
            size_t pl = strlen(path);
            size_t el = strlen(entry);
            size_t fp = 0;
            for (size_t k = 0; k < pl && fp + 1 < sizeof(full); k++) full[fp++] = path[k];
            if (fp > 0 && full[fp - 1] != '/' && fp + 1 < sizeof(full)) full[fp++] = '/';
            for (size_t k = 0; k < el && fp + 1 < sizeof(full); k++) full[fp++] = entry[k];
            full[fp] = '\0';

            asi_stat_t st;
            uint32_t sz = 0;
            if (g_asi && g_asi->fs && g_asi->fs->stat && g_asi->fs->stat(full, &st) == 0)
                sz = st.size;
            else if (afs_stat(full, &st) == 0)
                sz = st.size;
            shell_printf("  %8u  %s\n", (unsigned)sz, entry);
        }
    }
}

static void cmd_cat(const char *arg) {
    if (!arg || !arg[0]) {
        shell_puts("usage: cat <path>\n");
        return;
    }
    char path[AFS_PATH_MAX];
    normalize_path(arg, path, sizeof(path));

    void *h = afs_find_handle(path);
    if (!h) {
        if (g_asi && g_asi->fs && g_asi->fs->read_path) {
            asi_stat_t st;
            if (g_asi->fs->stat && g_asi->fs->stat(path, &st) == 0 && !st.is_dir) {
                uint32_t cap = st.size > 0 ? st.size : 1u;
                if (cap > 256u * 1024u) cap = 256u * 1024u;
                char *buf = (char *)kmalloc(cap + 1u);
                if (!buf) { shell_puts("cat: out of memory\n"); return; }
                uint32_t n = g_asi->fs->read_path(path, buf, cap);
                for (uint32_t i = 0; i < n; i++) shell_putc(buf[i]);
                if (n > 0 && buf[n - 1] != '\n') shell_putc('\n');
                kfree(buf);
                return;
            }
        }
        shell_printf("cat: '%s': not found\n", path);
        return;
    }

    asi_stat_t st;
    if (afs_stat_handle(h, &st) != 0 || st.is_dir) {
        shell_printf("cat: '%s': is a directory or unreadable\n", path);
        return;
    }

    char chunk[256];
    uint32_t off = 0;
    char last = '\n';
    while (off < st.size) {
        uint32_t want = st.size - off;
        if (want > sizeof(chunk)) want = sizeof(chunk);
        uint32_t got = afs_read_at(h, chunk, want, off);
        if (got == 0) break;
        for (uint32_t i = 0; i < got; i++) {
            shell_putc(chunk[i]);
            last = chunk[i];
        }
        off += got;
    }
    if (st.size > 0 && last != '\n') shell_putc('\n');
}

static void cmd_mkdir(const char *arg) {
    if (!arg || !arg[0]) {
        shell_puts("usage: mkdir <path>\n");
        return;
    }
    char path[AFS_PATH_MAX];
    normalize_path(arg, path, sizeof(path));

    int rc = (g_asi && g_asi->fs && g_asi->fs->mkdir)
             ? g_asi->fs->mkdir(path)
             : afs_ensure_dir(path);
    if (rc == 0) {
        afs_flush();
        shell_printf("mkdir: created '%s'\n", path);
    } else {
        shell_printf("mkdir: failed '%s' (rc=%d)\n", path, rc);
    }
}

static void cmd_rm(const char *arg) {
    if (!arg || !arg[0]) {
        shell_puts("usage: rm <path>\n");
        return;
    }
    char path[AFS_PATH_MAX];
    normalize_path(arg, path, sizeof(path));

    int rc = (g_asi && g_asi->fs && g_asi->fs->remove)
             ? g_asi->fs->remove(path)
             : afs_remove(path);
    if (rc == 0) {
        afs_flush();
        shell_printf("rm: removed '%s'\n", path);
    } else {
        shell_printf("rm: failed '%s' (rc=%d)\n", path, rc);
    }
}

static void cmd_net(void) {
    const uint8_t *mac = net_get_mac();
    bool ready = net_is_ready();
    bool link = net_link_up();

    shell_printf("net: ready=%s link=%s driver=%d\n",
                 ready ? "yes" : "no",
                 link ? "up" : "down",
                 net_driver_type());
    if (mac) {
        shell_printf("  mac:     %02x:%02x:%02x:%02x:%02x:%02x\n",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    } else {
        shell_puts("  mac:     (none)\n");
    }
    shell_printf("  ip:      %u.%u.%u.%u (%s)\n",
                 ipv4_config.src_ip[0], ipv4_config.src_ip[1],
                 ipv4_config.src_ip[2], ipv4_config.src_ip[3],
                 ipv4_config.configured ? "configured" : "default/unconfigured");
    shell_printf("  mask:    %u.%u.%u.%u\n",
                 ipv4_config.subnet_mask[0], ipv4_config.subnet_mask[1],
                 ipv4_config.subnet_mask[2], ipv4_config.subnet_mask[3]);
    shell_printf("  gateway: %u.%u.%u.%u\n",
                 ipv4_config.gateway[0], ipv4_config.gateway[1],
                 ipv4_config.gateway[2], ipv4_config.gateway[3]);
    shell_printf("  dns:     %u.%u.%u.%u\n",
                 ipv4_config.dns_server[0], ipv4_config.dns_server[1],
                 ipv4_config.dns_server[2], ipv4_config.dns_server[3]);
}

static void cmd_exec(int argc, char *argv[]) {
    if (argc < 2 || !argv[1][0]) {
        shell_puts("usage: exec <path> [args...]\n");
        return;
    }
    char path[AFS_PATH_MAX];
    normalize_path(argv[1], path, sizeof(path));

    int rc = posix_spawn_elf_path(path, &argv[1], argc - 1);
    if (rc > 0) {
        int code = 0;
        posix_wait_pid_kernel(rc, &code);
        shell_printf("exec: pid=%d exited with code %d\n", rc, code);
        return;
    }
    if (rc == 0) {
        shell_printf("exec: '%s' launched asynchronously\n", path);
        return;
    }

    /* Fall back to native WLF container execution if not ELF/Ring3-ELF */
    if (rc == -ENOEXEC) {
        void *h = afs_find_handle(path);
        asi_stat_t st;
        if (h && afs_stat_handle(h, &st) == 0 && !st.is_dir && st.size >= WLF_HEADER_SIZE) {
            uint8_t *img = (uint8_t *)kmalloc(st.size);
            if (!img) {
                shell_puts("exec: out of memory\n");
                return;
            }
            if (afs_read_at(h, img, st.size, 0) == st.size) {
                uint32_t magic = (uint32_t)img[0] | ((uint32_t)img[1] << 8) |
                                 ((uint32_t)img[2] << 16) | ((uint32_t)img[3] << 24);
                if (magic == WLF_MAGIC) {
                    wlf_user_t u;
                    if (wlf_user_start(img, st.size, &u)) {
                        int wrc = wlf_user_run(&u);
                        shell_printf("exec (wlf): exited with code %d\n", wrc);
                    } else {
                        shell_printf("exec (wlf): load failed (status=%d)\n", (int)u.status);
                    }
                    kfree(img);
                    return;
                }
            }
            kfree(img);
        }
    }

    shell_printf("exec: failed '%s' (rc=%d)\n", path, rc);
}

/* ---- Entry point ---- */

void core_headless_shell(void) {
    if (!terminal_buffer) {
        terminal_initialize();
    }

    shell_puts("\n");
    shell_puts("================================================\n");
    shell_printf("  Arctian Core %s (Headless Mode - No Desktop)\n", KERNEL_VERSION_STRING);
    shell_puts("  Type 'help' for available commands.\n");
    shell_puts("================================================\n");

    char line[SHELL_LINE_MAX];
    char *argv[SHELL_MAX_ARGS];

    for (;;) {
        shell_puts("arctian-core> ");
        read_line(line, (int)sizeof(line));

        int argc = split_args(line, argv, SHELL_MAX_ARGS);
        if (argc == 0) continue;

        const char *cmd = argv[0];
        if (strcmp(cmd, "help") == 0) {
            cmd_help();
        } else if (strcmp(cmd, "uname") == 0) {
            cmd_uname();
        } else if (strcmp(cmd, "uptime") == 0) {
            cmd_uptime();
        } else if (strcmp(cmd, "mem") == 0) {
            cmd_mem();
        } else if (strcmp(cmd, "ps") == 0) {
            cmd_ps();
        } else if (strcmp(cmd, "ls") == 0) {
            cmd_ls(argc > 1 ? argv[1] : AFS_USER_ROOT);
        } else if (strcmp(cmd, "cat") == 0) {
            cmd_cat(argc > 1 ? argv[1] : 0);
        } else if (strcmp(cmd, "mkdir") == 0) {
            cmd_mkdir(argc > 1 ? argv[1] : 0);
        } else if (strcmp(cmd, "rm") == 0) {
            cmd_rm(argc > 1 ? argv[1] : 0);
        } else if (strcmp(cmd, "net") == 0) {
            cmd_net();
        } else if (strcmp(cmd, "exec") == 0) {
            cmd_exec(argc, argv);
        } else if (strcmp(cmd, "reboot") == 0) {
            shell_puts("Flushing storage and rebooting...\n");
            afs_flush();
            system_reboot();
        } else if (strcmp(cmd, "halt") == 0) {
            shell_puts("Flushing storage and halting CPU...\n");
            afs_flush();
            for (;;) __asm__ volatile("cli; hlt");
        } else if (strcmp(cmd, "shutdown") == 0 || strcmp(cmd, "poweroff") == 0) {
            shell_puts("Flushing storage and shutting down...\n");
            afs_flush();
            system_shutdown();
        } else {
            shell_printf("Unknown command: '%s' (type 'help')\n", cmd);
        }
    }
}
