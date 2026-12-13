/* Tiny AArch64 EL0 (Ring-3) ELF64 selftest binary
 * Build: aarch64-linux-gnu-gcc -nostdlib -static -Os -ffreestanding \
 *        -fno-asynchronous-unwind-tables -fno-stack-protector \
 *        -Wl,-Ttext-segment=0x40000000 -Wl,-z,max-page-size=4096 -Wl,--build-id=none -s \
 *        -o el0_hello.elf el0_hello.c
 */
#include <stdint.h>

struct linux_utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
};

struct linux_timespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

struct linux_iovec {
    const void *iov_base;
    uint64_t    iov_len;
};

static inline long sys1(long nr, long a0) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
    return x0;
}

static inline long sys2(long nr, long a0, long a1) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x8) : "memory");
    return x0;
}

static inline long sys3(long nr, long a0, long a1, long a2) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x8) : "memory");
    return x0;
}

static inline long sys6(long nr, long a0, long a1, long a2, long a3, long a4, long a5) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    register long x4 __asm__("x4") = a4;
    register long x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8) : "memory");
    return x0;
}

static int str_eq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static long cstr_len(const char *s) {
    long n = 0;
    while (s[n]) n++;
    return n;
}

static void write_str(const char *s) {
    sys3(64 /* write */, 1, (long)s, cstr_len(s));
}

void el0_main(long argc, char **argv) {
    write_str("[el0] hello from AArch64 Ring-3!\n");

    if (argc < 1 || !argv || !str_eq(argv[0], "/bin/el0_selftest")) {
        sys1(94 /* exit_group */, 1);
    }

    /* Walk envp & auxv to verify AT_PAGESZ == 4096 */
    char **p = argv + argc + 1;
    while (*p) {
        p++;
    }
    uint64_t *auxv = (uint64_t *)(p + 1);
    uint64_t pagesz = 0;
    for (int i = 0; auxv[i] != 0; i += 2) {
        if (auxv[i] == 6 /* AT_PAGESZ */) {
            pagesz = auxv[i + 1];
            break;
        }
    }
    if (pagesz != 4096ULL) {
        sys1(94, 12);
    }

    struct linux_utsname u;
    if (sys1(160 /* uname */, (long)&u) != 0) {
        sys1(94, 2);
    }
    if (!str_eq(u.sysname, "Arctian") || !str_eq(u.machine, "aarch64")) {
        sys1(94, 3);
    }

    const char *p1 = "[el0] uname: sysname=";
    const char *p2 = " machine=";
    const char *p3 = "\n";
    struct linux_iovec iov[5] = {
        { p1, (uint64_t)cstr_len(p1) },
        { u.sysname, (uint64_t)cstr_len(u.sysname) },
        { p2, (uint64_t)cstr_len(p2) },
        { u.machine, (uint64_t)cstr_len(u.machine) },
        { p3, 1 }
    };
    if (sys3(66 /* writev */, 1, (long)iov, 5) <= 0) {
        sys1(94, 13);
    }

    /* Verify brk, mmap, munmap, clock_gettime, getrandom, getpid, -ENOSYS */
    long pid = sys1(172 /* getpid */, 0);
    long cur_brk = sys1(214 /* brk */, 0);
    long new_brk = sys1(214 /* brk */, cur_brk + 4096);
    if (pid <= 0 || cur_brk == 0 || new_brk != cur_brk + 4096) {
        sys1(94, 4);
    }
    *(volatile uint32_t *)cur_brk = 0xCAFEBABEU;
    if (*(volatile uint32_t *)cur_brk != 0xCAFEBABEU) {
        sys1(94, 5);
    }

    long map_addr = sys6(222 /* mmap */, 0, 4096, 3 /* RW */, 0x22 /* PRIVATE|ANON */, -1, 0);
    if (map_addr <= 0) {
        sys1(94, 6);
    }
    *(volatile uint64_t *)map_addr = 0x1122334455667788ULL;
    if (*(volatile uint64_t *)map_addr != 0x1122334455667788ULL) {
        sys1(94, 7);
    }
    if (sys2(215 /* munmap */, map_addr, 4096) != 0) {
        sys1(94, 8);
    }

    struct linux_timespec ts;
    if (sys2(113 /* clock_gettime */, 1 /* CLOCK_MONOTONIC */, (long)&ts) != 0) {
        sys1(94, 9);
    }

    uint64_t rnd = 0;
    if (sys3(278 /* getrandom */, (long)&rnd, sizeof(rnd), 0) != (long)sizeof(rnd)) {
        sys1(94, 10);
    }

    if (sys1(999, 0) != -38 /* -ENOSYS */) {
        sys1(94, 11);
    }

    sys1(94 /* exit_group */, 0);
    while (1) {}
}

__asm__(
    ".section .text.startup, \"ax\"\n"
    ".global _start\n"
    "_start:\n"
    "    ldr x0, [sp]\n"
    "    add x1, sp, #8\n"
    "    mov x29, #0\n"
    "    mov x30, #0\n"
    "    bl  el0_main\n"
    "    mov x8, #94\n"
    "    svc #0\n"
    "1:  b   1b\n"
);
