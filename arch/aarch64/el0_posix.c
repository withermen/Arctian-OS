#include "arch.h"
#include "el0_posix.h"
#include "el0_selftest_elf.h"

/* ARMv8-A 4KB granule Stage-1 descriptors (matches mmu.c MAIR/TCR) */
#define PAGE_DESC_BLOCK   0x1ULL
#define PAGE_DESC_TABLE   0x3ULL
#define PAGE_DESC_PAGE    0x3ULL

#define PAGE_ATTR_IDX0    (0ULL << 2)   /* Normal WB (MAIR Attr0 = 0xFF) */
#define PAGE_AP_EL1_RW    (0ULL << 6)   /* AP[2:1] = 0b00: EL1 RW, EL0 none */
#define PAGE_AP_EL0_RW    (1ULL << 6)   /* AP[2:1] = 0b01: EL1 RW, EL0 RW   */
#define PAGE_AP_EL1_RO    (2ULL << 6)   /* AP[2:1] = 0b10: EL1 RO, EL0 none */
#define PAGE_AP_EL0_RO    (3ULL << 6)   /* AP[2:1] = 0b11: EL1 RO, EL0 RO   */
#define PAGE_AP_MASK      (3ULL << 6)
#define PAGE_SH_INNER     (3ULL << 8)
#define PAGE_AF           (1ULL << 10)
#define PAGE_PXN          (1ULL << 53)
#define PAGE_UXN          (1ULL << 54)
#define PAGE_PA_MASK      0x0000FFFFFFFFF000ULL

#define PAGE_SIZE         4096ULL
#define PAGE_MASK         (PAGE_SIZE - 1ULL)

/* User virtual address layout (disjoint from kernel 0x80000..0x3FFFFFFF & MMIO >= 0xC0000000) */
#define USER_SPACE_BASE   0x40000000ULL
#define USER_MMAP_BASE    0x60000000ULL
#define USER_MMAP_LIMIT   0x7FE00000ULL
#define USER_STACK_SIZE   (1024ULL * 1024ULL) /* 1 MiB */
#define USER_STACK_TOP    0x80000000ULL
#define USER_STACK_BOTTOM (USER_STACK_TOP - USER_STACK_SIZE)
#define USER_BRK_MAX_SPAN (64ULL * 1024ULL * 1024ULL)

/* Linux mmap flags / prot */
#define EL0_PROT_READ     0x1
#define EL0_PROT_WRITE    0x2
#define EL0_PROT_EXEC     0x4
#define EL0_MAP_FIXED     0x10
#define EL0_MAP_ANONYMOUS 0x20

/* Linux AT_FDCWD / ioctl / clock / stat */
#define EL0_AT_FDCWD      (-100)
#define EL0_TIOCGWINSZ    0x5413UL
#define EL0_MAX_FDS       32
#define EL0_ALLOC_CAP     128

extern uint8_t __kernel_start[];
extern uint8_t __heap_end[];

typedef struct el0_alloc_chunk {
    void *raw_ptrs[EL0_ALLOC_CAP];
    size_t count;
    struct el0_alloc_chunk *next;
} el0_alloc_chunk_t;

typedef enum {
    EL0_FD_NONE = 0,
    EL0_FD_STDIN,
    EL0_FD_STDOUT,
    EL0_FD_STDERR,
    EL0_FD_DEV_NULL,
    EL0_FD_DEV_ZERO,
    EL0_FD_DEV_URANDOM
} el0_fd_kind_t;

typedef struct {
    el0_fd_kind_t kind;
    int           flags;
    uint64_t      offset;
} el0_fd_t;

typedef struct {
    uint64_t          *l1;
    el0_alloc_chunk_t *allocs;
    uint64_t           brk_start;
    uint64_t           brk_cur;
    uint64_t           mmap_next;
    uint64_t           clear_child_tid;
    uint64_t           prng_state;
    el0_fd_t           fds[EL0_MAX_FDS];
} el0_vm_t;

/* Linux AArch64 struct new_utsname (390 bytes) */
typedef struct {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
} el0_utsname_t;

_Static_assert(sizeof(el0_utsname_t) == 390, "utsname size mismatch");

/* Linux AArch64 struct stat (128 bytes) */
typedef struct {
    uint64_t st_dev;
    uint64_t st_ino;
    uint32_t st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_rdev;
    uint64_t __pad1;
    int64_t  st_size;
    int32_t  st_blksize;
    int32_t  __pad2;
    int64_t  st_blocks;
    int64_t  st_atime_sec;
    int64_t  st_atime_nsec;
    int64_t  st_mtime_sec;
    int64_t  st_mtime_nsec;
    int64_t  st_ctime_sec;
    int64_t  st_ctime_nsec;
    uint32_t __unused[2];
} el0_stat_t;

_Static_assert(sizeof(el0_stat_t) == 128, "el0_stat_t size mismatch");

typedef struct {
    int64_t tv_sec;
    int64_t tv_nsec;
} el0_timespec_t;

typedef struct {
    uint64_t iov_base;
    uint64_t iov_len;
} el0_iovec_t;

typedef struct {
    uint16_t ws_row;
    uint16_t ws_col;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;
} el0_winsize_t;

static el0_vm_t *g_current_vm = NULL;

static inline uint64_t align_up_4k(uint64_t v) {
    return (v + PAGE_MASK) & ~PAGE_MASK;
}

static inline void tlb_flush_all(void) {
    __asm__ volatile(
        "dsb ish\n"
        "tlbi vmalle1\n"
        "dsb ish\n"
        "isb\n"
        ::: "memory"
    );
}

static void kstrncpy_safe(char *dst, const char *src, size_t max_len) {
    if (max_len == 0) {
        return;
    }
    size_t i = 0;
    while (i + 1 < max_len && src && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint64_t vm_next_rand(el0_vm_t *vm) {
    uint64_t x = vm->prng_state;
    if (x == 0) {
        x = timer_ticks() ^ 0x9E3779B97F4A7C15ULL;
    }
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    vm->prng_state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static int vm_track_raw(el0_vm_t *vm, void *raw) {
    el0_alloc_chunk_t *c = vm->allocs;
    if (!c || c->count >= EL0_ALLOC_CAP) {
        el0_alloc_chunk_t *nc = (el0_alloc_chunk_t *)kmalloc(sizeof(el0_alloc_chunk_t));
        if (!nc) {
            return 0;
        }
        nc->count = 0;
        nc->next = c;
        vm->allocs = nc;
        c = nc;
    }
    c->raw_ptrs[c->count++] = raw;
    return 1;
}

static void *vm_alloc_page_4k(el0_vm_t *vm) {
    void *raw = kmalloc(PAGE_SIZE + PAGE_SIZE);
    if (!raw) {
        return NULL;
    }
    if (!vm_track_raw(vm, raw)) {
        kfree(raw);
        return NULL;
    }
    uintptr_t aligned = ((uintptr_t)raw + PAGE_MASK) & ~(uintptr_t)PAGE_MASK;
    kmemset((void *)aligned, 0, PAGE_SIZE);
    return (void *)aligned;
}

static void vm_destroy(el0_vm_t *vm) {
    el0_alloc_chunk_t *c = vm->allocs;
    while (c) {
        el0_alloc_chunk_t *nxt = c->next;
        for (size_t i = 0; i < c->count; i++) {
            kfree(c->raw_ptrs[i]);
        }
        kfree(c);
        c = nxt;
    }
    vm->allocs = NULL;
    vm->l1 = NULL;
}

static int vm_init(el0_vm_t *vm) {
    kmemset(vm, 0, sizeof(*vm));
    vm->prng_state = timer_ticks() ^ 0xA55A5AA5F00DBABEU;
    if (vm->prng_state == 0) {
        vm->prng_state = 0x123456789ABCDEF0ULL;
    }

    vm->l1 = (uint64_t *)vm_alloc_page_4k(vm);
    if (!vm->l1) {
        return -EL0_ENOMEM;
    }

    /* Clone kernel TTBR0_EL1 mappings as EL1-only (UXN=1, AP=0b00) so SVC handlers
     * can access kernel code, stack, heap, FB, and MMIO while EL0 cannot. */
    uint64_t kern_ttbr0 = 0;
    __asm__ volatile("mrs %0, ttbr0_el1" : "=r"(kern_ttbr0));
    const uint64_t *kern_l1 = (const uint64_t *)(uintptr_t)(kern_ttbr0 & PAGE_PA_MASK);

    /* L1[0]: 0x00000000 .. 0x3FFFFFFF (clone L2 table, enforce UXN) */
    if ((kern_l1[0] & 3ULL) == PAGE_DESC_TABLE) {
        uint64_t *l2_0 = (uint64_t *)vm_alloc_page_4k(vm);
        if (!l2_0) {
            vm_destroy(vm);
            return -EL0_ENOMEM;
        }
        const uint64_t *kl2_0 = (const uint64_t *)(uintptr_t)(kern_l1[0] & PAGE_PA_MASK);
        for (size_t i = 0; i < 512; i++) {
            l2_0[i] = kl2_0[i] ? (kl2_0[i] | PAGE_UXN) : 0ULL;
        }
        vm->l1[0] = (uint64_t)(uintptr_t)l2_0 | PAGE_DESC_TABLE;
    } else {
        vm->l1[0] = kern_l1[0] | PAGE_UXN;
    }

    /* L1[1], L1[2]: reserved clean for EL0 user space (0x40000000 .. 0xBFFFFFFF) */
    vm->l1[1] = 0ULL;
    vm->l1[2] = 0ULL;

    /* L1[3]: 0xC0000000 .. 0xFFFFFFFF (kernel high RAM + BCM2711 peripherals, EL1-only) */
    if ((kern_l1[3] & 3ULL) == PAGE_DESC_TABLE) {
        uint64_t *l2_3 = (uint64_t *)vm_alloc_page_4k(vm);
        if (!l2_3) {
            vm_destroy(vm);
            return -EL0_ENOMEM;
        }
        const uint64_t *kl2_3 = (const uint64_t *)(uintptr_t)(kern_l1[3] & PAGE_PA_MASK);
        for (size_t i = 0; i < 512; i++) {
            l2_3[i] = kl2_3[i] ? (kl2_3[i] | PAGE_UXN) : 0ULL;
        }
        vm->l1[3] = (uint64_t)(uintptr_t)l2_3 | PAGE_DESC_TABLE;
    } else {
        vm->l1[3] = kern_l1[3] | PAGE_UXN;
    }

    /* L1[24]: 0x600000000 .. 0x63FFFFFFF (PCIe RC, already PXN|UXN EL1-only) */
    vm->l1[24] = kern_l1[24];

    /* Standard file descriptors */
    vm->fds[0].kind = EL0_FD_STDIN;
    vm->fds[1].kind = EL0_FD_STDOUT;
    vm->fds[2].kind = EL0_FD_STDERR;
    return 0;
}

static uint64_t *vm_get_or_create_l3_slot(el0_vm_t *vm, uint64_t va, int create) {
    uint64_t l1_idx = (va >> 30) & 0x1FFULL;
    uint64_t l2_idx = (va >> 21) & 0x1FFULL;
    uint64_t l3_idx = (va >> 12) & 0x1FFULL;

    if (l1_idx >= 512ULL) {
        return NULL;
    }

    uint64_t l1_ent = vm->l1[l1_idx];
    if (l1_ent == 0ULL) {
        if (!create) {
            return NULL;
        }
        uint64_t *l2 = (uint64_t *)vm_alloc_page_4k(vm);
        if (!l2) {
            return NULL;
        }
        l1_ent = (uint64_t)(uintptr_t)l2 | PAGE_DESC_TABLE;
        vm->l1[l1_idx] = l1_ent;
    } else if ((l1_ent & 3ULL) != PAGE_DESC_TABLE) {
        return NULL;
    }

    uint64_t *l2 = (uint64_t *)(uintptr_t)(l1_ent & PAGE_PA_MASK);
    uint64_t l2_ent = l2[l2_idx];
    if (l2_ent == 0ULL) {
        if (!create) {
            return NULL;
        }
        uint64_t *l3 = (uint64_t *)vm_alloc_page_4k(vm);
        if (!l3) {
            return NULL;
        }
        l2_ent = (uint64_t)(uintptr_t)l3 | PAGE_DESC_TABLE;
        l2[l2_idx] = l2_ent;
    } else if ((l2_ent & 3ULL) == PAGE_DESC_BLOCK) {
        if (!create) {
            return NULL;
        }
        /* Split 2MB block into 512 x 4KB L3 pages preserving attributes */
        uint64_t *l3 = (uint64_t *)vm_alloc_page_4k(vm);
        if (!l3) {
            return NULL;
        }
        uint64_t base_pa = l2_ent & 0x0000FFFFFFE00000ULL;
        uint64_t attrs   = (l2_ent & ~0x0000FFFFFFFFFFFFULL) | (l2_ent & 0xFFCU);
        for (uint64_t i = 0; i < 512ULL; i++) {
            l3[i] = (base_pa + i * PAGE_SIZE) | attrs | PAGE_DESC_PAGE;
        }
        l2_ent = (uint64_t)(uintptr_t)l3 | PAGE_DESC_TABLE;
        l2[l2_idx] = l2_ent;
    } else if ((l2_ent & 3ULL) != PAGE_DESC_TABLE) {
        return NULL;
    }

    uint64_t *l3 = (uint64_t *)(uintptr_t)(l2_ent & PAGE_PA_MASK);
    return &l3[l3_idx];
}

static void *vm_map_user_page(el0_vm_t *vm, uint64_t va, int writable, int executable) {
    uint64_t *slot = vm_get_or_create_l3_slot(vm, va, 1);
    if (!slot) {
        return NULL;
    }

    /* If already mapped (e.g. overlapping PT_LOAD boundary), merge permissions */
    if ((*slot & 3ULL) == PAGE_DESC_PAGE && (*slot & PAGE_AP_EL0_RW) != 0ULL) {
        uint64_t cur = *slot;
        if (writable) {
            cur = (cur & ~PAGE_AP_MASK) | PAGE_AP_EL0_RW;
        }
        if (executable) {
            cur &= ~PAGE_UXN;
        }
        *slot = cur;
        return (void *)(uintptr_t)(cur & PAGE_PA_MASK);
    }

    void *page = vm_alloc_page_4k(vm);
    if (!page) {
        return NULL;
    }

    uint64_t desc = (uint64_t)(uintptr_t)page | PAGE_ATTR_IDX0 | PAGE_SH_INNER |
                    PAGE_AF | PAGE_PXN | PAGE_DESC_PAGE;
    desc |= writable ? PAGE_AP_EL0_RW : PAGE_AP_EL0_RO;
    if (!executable) {
        desc |= PAGE_UXN;
    }
    *slot = desc;
    return page;
}

static uintptr_t vm_translate_user(el0_vm_t *vm, uint64_t uaddr, int write_access) {
    if (!vm || !vm->l1) {
        return 0;
    }
    uint64_t *slot = vm_get_or_create_l3_slot(vm, uaddr, 0);
    if (!slot) {
        return 0;
    }
    uint64_t desc = *slot;
    if ((desc & 3ULL) != PAGE_DESC_PAGE) {
        return 0;
    }
    /* AP[1] (bit 6) must be 1 for EL0 access */
    if ((desc & (1ULL << 6)) == 0ULL) {
        return 0;
    }
    /* For write, AP[2] (bit 7) must be 0 (AP = 0b01) */
    if (write_access && (desc & (1ULL << 7)) != 0ULL) {
        return 0;
    }
    return (uintptr_t)((desc & PAGE_PA_MASK) | (uaddr & PAGE_MASK));
}

static int el0_copy_from_user(el0_vm_t *vm, void *kdst, uint64_t usrc, size_t len) {
    uint8_t *dst = (uint8_t *)kdst;
    size_t done = 0;
    while (done < len) {
        uint64_t va = usrc + done;
        uintptr_t pa = vm_translate_user(vm, va, 0);
        if (!pa) {
            return -EL0_EFAULT;
        }
        size_t chunk = (size_t)(PAGE_SIZE - (va & PAGE_MASK));
        if (chunk > len - done) {
            chunk = len - done;
        }
        kmemcpy(dst + done, (const void *)pa, chunk);
        done += chunk;
    }
    return 0;
}

static int el0_copy_to_user(el0_vm_t *vm, uint64_t udst, const void *ksrc, size_t len) {
    const uint8_t *src = (const uint8_t *)ksrc;
    size_t done = 0;
    while (done < len) {
        uint64_t va = udst + done;
        uintptr_t pa = vm_translate_user(vm, va, 1);
        if (!pa) {
            return -EL0_EFAULT;
        }
        size_t chunk = (size_t)(PAGE_SIZE - (va & PAGE_MASK));
        if (chunk > len - done) {
            chunk = len - done;
        }
        kmemcpy((void *)pa, src + done, chunk);
        done += chunk;
    }
    return 0;
}

static int el0_copy_str_from_user(el0_vm_t *vm, char *kdst, uint64_t usrc, size_t max_len) {
    if (max_len == 0) {
        return -EL0_EINVAL;
    }
    for (size_t i = 0; i < max_len; i++) {
        uint8_t ch = 0;
        int rc = el0_copy_from_user(vm, &ch, usrc + i, 1);
        if (rc < 0) {
            return rc;
        }
        kdst[i] = (char)ch;
        if (ch == '\0') {
            return (int)i;
        }
    }
    kdst[max_len - 1] = '\0';
    return -EL0_EINVAL;
}

/* --- Syscall Implementations --- */

static void emit_console_buf(const char *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        uart_putc(buf[i]);
        hdmi_putc(buf[i]);
    }
}

static int64_t sys_write_fd(el0_vm_t *vm, int fd, uint64_t ubuf, size_t count) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    el0_fd_kind_t kind = vm->fds[fd].kind;
    if (kind == EL0_FD_DEV_NULL || kind == EL0_FD_DEV_ZERO) {
        return (int64_t)count;
    }
    if (kind != EL0_FD_STDOUT && kind != EL0_FD_STDERR) {
        return -EL0_EBADF;
    }
    if (count == 0) {
        return 0;
    }

    char kbuf[256];
    size_t done = 0;
    while (done < count) {
        size_t chunk = count - done;
        if (chunk > sizeof(kbuf)) {
            chunk = sizeof(kbuf);
        }
        if (el0_copy_from_user(vm, kbuf, ubuf + done, chunk) < 0) {
            return (done > 0) ? (int64_t)done : -EL0_EFAULT;
        }
        emit_console_buf(kbuf, chunk);
        done += chunk;
    }
    return (int64_t)done;
}

static int64_t sys_writev(el0_vm_t *vm, int fd, uint64_t uiov, int iovcnt) {
    if (iovcnt < 0 || iovcnt > 1024) {
        return -EL0_EINVAL;
    }
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    int64_t total = 0;
    for (int i = 0; i < iovcnt; i++) {
        el0_iovec_t iov;
        if (el0_copy_from_user(vm, &iov, uiov + (uint64_t)i * sizeof(iov), sizeof(iov)) < 0) {
            return (total > 0) ? total : -EL0_EFAULT;
        }
        if (iov.iov_len == 0) {
            continue;
        }
        int64_t w = sys_write_fd(vm, fd, iov.iov_base, (size_t)iov.iov_len);
        if (w < 0) {
            return (total > 0) ? total : w;
        }
        total += w;
    }
    return total;
}

static int64_t sys_read_fd(el0_vm_t *vm, int fd, uint64_t ubuf, size_t count) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    el0_fd_kind_t kind = vm->fds[fd].kind;
    if (count == 0) {
        return 0;
    }
    if (kind == EL0_FD_DEV_NULL) {
        return 0;
    }
    if (kind == EL0_FD_DEV_ZERO) {
        uint8_t z[256];
        kmemset(z, 0, sizeof(z));
        size_t done = 0;
        while (done < count) {
            size_t chunk = (count - done > sizeof(z)) ? sizeof(z) : (count - done);
            if (el0_copy_to_user(vm, ubuf + done, z, chunk) < 0) {
                return -EL0_EFAULT;
            }
            done += chunk;
        }
        return (int64_t)done;
    }
    if (kind == EL0_FD_DEV_URANDOM) {
        uint8_t rbuf[256];
        size_t done = 0;
        while (done < count) {
            size_t chunk = (count - done > sizeof(rbuf)) ? sizeof(rbuf) : (count - done);
            for (size_t i = 0; i < chunk; i += 8) {
                uint64_t r = vm_next_rand(vm);
                size_t rem = chunk - i;
                kmemcpy(rbuf + i, &r, rem < 8 ? rem : 8);
            }
            if (el0_copy_to_user(vm, ubuf + done, rbuf, chunk) < 0) {
                return -EL0_EFAULT;
            }
            done += chunk;
        }
        return (int64_t)done;
    }
    if (kind == EL0_FD_STDIN) {
        size_t got = 0;
        char ch = 0;
        while (got < count && uart_try_getc(&ch)) {
            if (el0_copy_to_user(vm, ubuf + got, &ch, 1) < 0) {
                return -EL0_EFAULT;
            }
            got++;
        }
        return (int64_t)got;
    }
    return -EL0_EBADF;
}

static el0_fd_kind_t lookup_dev_path(const char *path) {
    if (kstrcmp(path, "/dev/null") == 0) {
        return EL0_FD_DEV_NULL;
    }
    if (kstrcmp(path, "/dev/zero") == 0) {
        return EL0_FD_DEV_ZERO;
    }
    if (kstrcmp(path, "/dev/urandom") == 0 || kstrcmp(path, "/dev/random") == 0) {
        return EL0_FD_DEV_URANDOM;
    }
    if (kstrcmp(path, "/dev/tty") == 0 || kstrcmp(path, "/dev/console") == 0) {
        return EL0_FD_STDOUT;
    }
    return EL0_FD_NONE;
}

static int64_t sys_openat(el0_vm_t *vm, int dirfd, uint64_t upath, int flags, int mode) {
    (void)dirfd;
    (void)mode;
    char path[256];
    if (el0_copy_str_from_user(vm, path, upath, sizeof(path)) < 0) {
        return -EL0_EFAULT;
    }
    el0_fd_kind_t kind = lookup_dev_path(path);
    if (kind == EL0_FD_NONE) {
        return -EL0_ENOENT;
    }
    for (int fd = 3; fd < EL0_MAX_FDS; fd++) {
        if (vm->fds[fd].kind == EL0_FD_NONE) {
            vm->fds[fd].kind   = kind;
            vm->fds[fd].flags  = flags;
            vm->fds[fd].offset = 0;
            return fd;
        }
    }
    return -EL0_ENOMEM;
}

static int64_t sys_close(el0_vm_t *vm, int fd) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (fd >= 3) {
        vm->fds[fd].kind = EL0_FD_NONE;
    }
    return 0;
}

static void fill_chr_stat(el0_stat_t *st, uint64_t ino) {
    kmemset(st, 0, sizeof(*st));
    st->st_dev     = 1;
    st->st_ino     = ino;
    st->st_mode    = 0020666U; /* S_IFCHR | 0666 */
    st->st_nlink   = 1;
    st->st_blksize = 4096;
}

static int64_t sys_fstat(el0_vm_t *vm, int fd, uint64_t ustat) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    el0_stat_t st;
    fill_chr_stat(&st, (uint64_t)(fd + 1));
    return el0_copy_to_user(vm, ustat, &st, sizeof(st));
}

static int64_t sys_newfstatat(el0_vm_t *vm, int dirfd, uint64_t upath, uint64_t ustat, int flags) {
    (void)dirfd;
    (void)flags;
    char path[256];
    if (el0_copy_str_from_user(vm, path, upath, sizeof(path)) < 0) {
        return -EL0_EFAULT;
    }
    if (lookup_dev_path(path) == EL0_FD_NONE) {
        return -EL0_ENOENT;
    }
    el0_stat_t st;
    fill_chr_stat(&st, 10);
    return el0_copy_to_user(vm, ustat, &st, sizeof(st));
}

static int64_t sys_lseek(el0_vm_t *vm, int fd, int64_t offset, int whence) {
    (void)offset;
    (void)whence;
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    return -EL0_ESPIPE;
}

static int64_t sys_brk(el0_vm_t *vm, uint64_t addr) {
    if (addr == 0ULL) {
        return (int64_t)vm->brk_cur;
    }
    if (addr < vm->brk_start || addr > vm->brk_start + USER_BRK_MAX_SPAN || addr >= vm->mmap_next) {
        return (int64_t)vm->brk_cur;
    }
    uint64_t old_end = align_up_4k(vm->brk_cur);
    uint64_t new_end = align_up_4k(addr);
    if (new_end > old_end) {
        for (uint64_t va = old_end; va < new_end; va += PAGE_SIZE) {
            if (!vm_map_user_page(vm, va, 1, 0)) {
                return (int64_t)vm->brk_cur;
            }
        }
        tlb_flush_all();
    }
    vm->brk_cur = addr;
    return (int64_t)vm->brk_cur;
}

static int64_t sys_mmap(el0_vm_t *vm, uint64_t addr, uint64_t len, int prot, int flags, int fd, int64_t off) {
    (void)fd;
    (void)off;
    if (len == 0ULL) {
        return -EL0_EINVAL;
    }
    if ((flags & EL0_MAP_ANONYMOUS) == 0 && fd != -1) {
        return -EL0_EINVAL;
    }

    uint64_t aligned_len = align_up_4k(len);
    uint64_t base = 0ULL;
    if ((flags & EL0_MAP_FIXED) != 0) {
        if ((addr & PAGE_MASK) != 0ULL || addr < USER_SPACE_BASE || addr + aligned_len > USER_STACK_BOTTOM) {
            return -EL0_EINVAL;
        }
        base = addr;
    } else {
        if (vm->mmap_next + aligned_len > USER_MMAP_LIMIT) {
            return -EL0_ENOMEM;
        }
        base = vm->mmap_next;
        vm->mmap_next += aligned_len;
    }

    int writable   = (prot & EL0_PROT_WRITE) != 0;
    int executable = (prot & EL0_PROT_EXEC)  != 0;
    for (uint64_t off_va = 0; off_va < aligned_len; off_va += PAGE_SIZE) {
        if (!vm_map_user_page(vm, base + off_va, writable, executable)) {
            return -EL0_ENOMEM;
        }
    }
    tlb_flush_all();
    return (int64_t)base;
}

static int64_t sys_munmap(el0_vm_t *vm, uint64_t addr, uint64_t len) {
    if ((addr & PAGE_MASK) != 0ULL || len == 0ULL) {
        return -EL0_EINVAL;
    }
    uint64_t aligned_len = align_up_4k(len);
    for (uint64_t off_va = 0; off_va < aligned_len; off_va += PAGE_SIZE) {
        uint64_t *slot = vm_get_or_create_l3_slot(vm, addr + off_va, 0);
        if (slot && (*slot & 3ULL) == PAGE_DESC_PAGE && (*slot & (1ULL << 6)) != 0ULL) {
            *slot = 0ULL;
        }
    }
    tlb_flush_all();
    return 0;
}

static int64_t sys_mprotect(el0_vm_t *vm, uint64_t addr, uint64_t len, int prot) {
    if ((addr & PAGE_MASK) != 0ULL) {
        return -EL0_EINVAL;
    }
    if (len == 0ULL) {
        return 0;
    }
    uint64_t aligned_len = align_up_4k(len);
    int writable   = (prot & EL0_PROT_WRITE) != 0;
    int executable = (prot & EL0_PROT_EXEC)  != 0;

    for (uint64_t off_va = 0; off_va < aligned_len; off_va += PAGE_SIZE) {
        uint64_t *slot = vm_get_or_create_l3_slot(vm, addr + off_va, 0);
        if (!slot || (*slot & 3ULL) != PAGE_DESC_PAGE || (*slot & (1ULL << 6)) == 0ULL) {
            continue;
        }
        uint64_t desc = *slot;
        desc = (desc & ~PAGE_AP_MASK) | (writable ? PAGE_AP_EL0_RW : PAGE_AP_EL0_RO);
        if (executable) {
            desc &= ~PAGE_UXN;
        } else {
            desc |= PAGE_UXN;
        }
        *slot = desc;
    }
    tlb_flush_all();
    return 0;
}

static int64_t sys_uname(el0_vm_t *vm, uint64_t ubuf) {
    el0_utsname_t uts;
    kmemset(&uts, 0, sizeof(uts));
    kstrncpy_safe(uts.sysname,    "Arctian",            sizeof(uts.sysname));
    kstrncpy_safe(uts.nodename,   "rpi4",               sizeof(uts.nodename));
    kstrncpy_safe(uts.release,    "1.5.0",              sizeof(uts.release));
    kstrncpy_safe(uts.version,    "Arctian AArch64 EL0", sizeof(uts.version));
    kstrncpy_safe(uts.machine,    "aarch64",            sizeof(uts.machine));
    kstrncpy_safe(uts.domainname, "(none)",             sizeof(uts.domainname));
    return el0_copy_to_user(vm, ubuf, &uts, sizeof(uts));
}

static int64_t sys_clock_gettime(el0_vm_t *vm, int clk_id, uint64_t utp) {
    (void)clk_id;
    uint64_t freq = timer_freq();
    if (freq == 0ULL) {
        freq = 54000000ULL;
    }
    uint64_t ticks = timer_ticks();
    el0_timespec_t ts;
    ts.tv_sec  = (int64_t)(ticks / freq);
    ts.tv_nsec = (int64_t)(((ticks % freq) * 1000000000ULL) / freq);
    return el0_copy_to_user(vm, utp, &ts, sizeof(ts));
}

static int64_t sys_getrandom(el0_vm_t *vm, uint64_t ubuf, size_t len, unsigned int flags) {
    (void)flags;
    if (len == 0) {
        return 0;
    }
    uint8_t tmp[256];
    size_t done = 0;
    while (done < len) {
        size_t chunk = (len - done > sizeof(tmp)) ? sizeof(tmp) : (len - done);
        for (size_t i = 0; i < chunk; i += 8) {
            uint64_t r = vm_next_rand(vm);
            size_t rem = chunk - i;
            kmemcpy(tmp + i, &r, rem < 8 ? rem : 8);
        }
        if (el0_copy_to_user(vm, ubuf + done, tmp, chunk) < 0) {
            return -EL0_EFAULT;
        }
        done += chunk;
    }
    return (int64_t)done;
}

static int64_t sys_ioctl(el0_vm_t *vm, int fd, uint64_t req, uint64_t arg) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (req == EL0_TIOCGWINSZ &&
        (vm->fds[fd].kind == EL0_FD_STDIN ||
         vm->fds[fd].kind == EL0_FD_STDOUT ||
         vm->fds[fd].kind == EL0_FD_STDERR)) {
        el0_winsize_t ws = { 40, 150, 1280, 720 };
        if (el0_copy_to_user(vm, arg, &ws, sizeof(ws)) < 0) {
            return -EL0_EFAULT;
        }
        return 0;
    }
    return -EL0_ENOTTY;
}

/* --- EL0 Synchronous Exception & Syscall Trap Dispatcher --- */

void arm64_el0_sync_handler(pt_regs_arm64_t *regs) {
    uint64_t esr = 0, far = 0;
    __asm__ volatile("mrs %0, esr_el1" : "=r"(esr));
    __asm__ volatile("mrs %0, far_el1" : "=r"(far));

    uint32_t ec = (uint32_t)((esr >> 26) & 0x3FU);
    if (ec != 0x15U) {
        rpi4_printf("[el0] fault ec=0x%02x far=0x%016lx elr=0x%016lx (esr=0x%08lx sp=0x%016lx)\n",
                    ec, far, regs->elr_el1, esr, regs->sp_el0);
        arm64_exit_el0(-EL0_EFAULT);
    }

    el0_vm_t *vm = g_current_vm;
    if (!vm) {
        rpi4_printf("[el0] fault: SVC with no active VM (elr=0x%016lx)\n", regs->elr_el1);
        arm64_exit_el0(-EL0_EFAULT);
    }

    uint64_t nr = regs->regs[8];
    uint64_t a0 = regs->regs[0];
    uint64_t a1 = regs->regs[1];
    uint64_t a2 = regs->regs[2];
    uint64_t a3 = regs->regs[3];
    uint64_t a4 = regs->regs[4];
    uint64_t a5 = regs->regs[5];

    int64_t ret = -EL0_ENOSYS;
    switch (nr) {
        case NR_read:
            ret = sys_read_fd(vm, (int)a0, a1, (size_t)a2);
            break;
        case NR_write:
            ret = sys_write_fd(vm, (int)a0, a1, (size_t)a2);
            break;
        case NR_writev:
            ret = sys_writev(vm, (int)a0, a1, (int)a2);
            break;
        case NR_openat:
            ret = sys_openat(vm, (int)a0, a1, (int)a2, (int)a3);
            break;
        case NR_close:
            ret = sys_close(vm, (int)a0);
            break;
        case NR_fstat:
            ret = sys_fstat(vm, (int)a0, a1);
            break;
        case NR_newfstatat:
            ret = sys_newfstatat(vm, (int)a0, a1, a2, (int)a3);
            break;
        case NR_lseek:
            ret = sys_lseek(vm, (int)a0, (int64_t)a1, (int)a2);
            break;
        case NR_brk:
            ret = sys_brk(vm, a0);
            break;
        case NR_mmap:
            ret = sys_mmap(vm, a0, a1, (int)a2, (int)a3, (int)a4, (int64_t)a5);
            break;
        case NR_munmap:
            ret = sys_munmap(vm, a0, a1);
            break;
        case NR_mprotect:
            ret = sys_mprotect(vm, a0, a1, (int)a2);
            break;
        case NR_exit:
        case NR_exit_group:
            arm64_exit_el0((int)(int32_t)a0);
            break;
        case NR_getpid:
        case NR_gettid:
            ret = 1;
            break;
        case NR_getuid:
        case NR_geteuid:
        case NR_getgid:
        case NR_getegid:
            ret = 0;
            break;
        case NR_set_tid_address:
            vm->clear_child_tid = a0;
            ret = 1;
            break;
        case NR_uname:
            ret = sys_uname(vm, a0);
            break;
        case NR_clock_gettime:
            ret = sys_clock_gettime(vm, (int)a0, a1);
            break;
        case NR_getrandom:
            ret = sys_getrandom(vm, a0, (size_t)a1, (unsigned int)a2);
            break;
        case NR_rt_sigaction:
        case NR_rt_sigprocmask:
            if (nr == NR_rt_sigprocmask && a2 != 0ULL) {
                uint64_t zero = 0ULL;
                if (el0_copy_to_user(vm, a2, &zero, sizeof(zero)) < 0) {
                    ret = -EL0_EFAULT;
                    break;
                }
            }
            ret = 0;
            break;
        case NR_ioctl:
            ret = sys_ioctl(vm, (int)a0, a1, a2);
            break;
        default:
            ret = -EL0_ENOSYS;
            break;
    }

    regs->regs[0] = (uint64_t)ret;
}

/* --- ELF64 Loader & Initial Linux AArch64 Stack Setup --- */

static int validate_elf64(const void *elf_data, uint64_t elf_size) {
    if (!elf_data || elf_size < sizeof(el0_elf64_ehdr_t)) {
        return -EL0_EINVAL;
    }
    const el0_elf64_ehdr_t *eh = (const el0_elf64_ehdr_t *)elf_data;
    if (eh->e_ident[0] != 0x7FU || eh->e_ident[1] != 'E' ||
        eh->e_ident[2] != 'L'   || eh->e_ident[3] != 'F') {
        return -EL0_EINVAL;
    }
    if (eh->e_ident[EL0_EI_CLASS] != EL0_ELFCLASS64 ||
        eh->e_ident[EL0_EI_DATA]  != EL0_ELFDATA2LSB) {
        return -EL0_EINVAL;
    }
    if (eh->e_machine != EL0_EM_AARCH64) {
        return -EL0_EINVAL;
    }
    if (eh->e_type != EL0_ET_EXEC && eh->e_type != EL0_ET_DYN) {
        return -EL0_EINVAL;
    }
    if (eh->e_phentsize != sizeof(el0_elf64_phdr_t) || eh->e_phnum == 0) {
        return -EL0_EINVAL;
    }
    if (eh->e_phoff > elf_size ||
        (uint64_t)eh->e_phnum * sizeof(el0_elf64_phdr_t) > elf_size - eh->e_phoff) {
        return -EL0_EINVAL;
    }
    return 0;
}

static int segment_overlaps_kernel(uint64_t start, uint64_t end) {
    uintptr_t kstart = (uintptr_t)__kernel_start;
    uintptr_t kend   = (uintptr_t)__heap_end;
    if (end <= start) {
        return 1;
    }
    if (start < (uint64_t)kend && end > (uint64_t)kstart) {
        return 1;
    }
    /* VideoCore / HDMI framebuffer window */
    if (start < 0x40000000ULL && end > 0x3C000000ULL) {
        return 1;
    }
    /* High RAM & MMIO */
    if (end > 0xC0000000ULL) {
        return 1;
    }
    return 0;
}

static int push_bytes_to_user_stack(el0_vm_t *vm, uint64_t *sp, const void *data, size_t len) {
    *sp -= len;
    return el0_copy_to_user(vm, *sp, data, len);
}

static int push_u64_to_user_stack(el0_vm_t *vm, uint64_t *sp, uint64_t val) {
    *sp -= 8ULL;
    return el0_copy_to_user(vm, *sp, &val, sizeof(val));
}

int arm64_elf64_load_and_run(const void *elf_data, uint64_t elf_size, const char **argv, int argc) {
    if (validate_elf64(elf_data, elf_size) < 0) {
        rpi4_printf("[el0] invalid ELF64 AArch64 image\n");
        return -EL0_EINVAL;
    }

    const uint8_t *raw = (const uint8_t *)elf_data;
    const el0_elf64_ehdr_t *eh = (const el0_elf64_ehdr_t *)elf_data;
    const el0_elf64_phdr_t *phdrs = (const el0_elf64_phdr_t *)(raw + eh->e_phoff);

    el0_vm_t vm;
    if (vm_init(&vm) < 0) {
        rpi4_printf("[el0] failed to allocate user page tables\n");
        return -EL0_ENOMEM;
    }

    /* Determine load bias (PIE ET_DYN -> 0x40000000+; ET_EXEC -> 0) */
    uint64_t min_vaddr = ~0ULL;
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        if (phdrs[i].p_type == EL0_PT_LOAD && phdrs[i].p_memsz > 0ULL) {
            if (phdrs[i].p_vaddr < min_vaddr) {
                min_vaddr = phdrs[i].p_vaddr;
            }
        }
    }
    if (min_vaddr == ~0ULL) {
        vm_destroy(&vm);
        return -EL0_EINVAL;
    }

    uint64_t load_bias = 0ULL;
    if (eh->e_type == EL0_ET_DYN) {
        load_bias = USER_SPACE_BASE - (min_vaddr & ~PAGE_MASK);
    }

    uint64_t max_brk = USER_SPACE_BASE;
    uint64_t phdr_va = 0ULL;

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const el0_elf64_phdr_t *ph = &phdrs[i];
        if (ph->p_type == EL0_PT_PHDR) {
            phdr_va = ph->p_vaddr + load_bias;
            continue;
        }
        if (ph->p_type != EL0_PT_LOAD || ph->p_memsz == 0ULL) {
            continue;
        }
        if (ph->p_filesz > ph->p_memsz || ph->p_offset > elf_size ||
            ph->p_filesz > elf_size - ph->p_offset) {
            vm_destroy(&vm);
            return -EL0_EINVAL;
        }

        uint64_t seg_start  = ph->p_vaddr + load_bias;
        uint64_t seg_end    = seg_start + ph->p_memsz;
        uint64_t page_start = seg_start & ~PAGE_MASK;
        uint64_t page_end   = align_up_4k(seg_end);

        if (segment_overlaps_kernel(page_start, page_end)) {
            rpi4_printf("[el0] segment 0x%08lx..0x%08lx overlaps kernel/MMIO\n",
                        page_start, page_end);
            vm_destroy(&vm);
            return -EL0_EINVAL;
        }

        int writable   = (ph->p_flags & EL0_PF_W) != 0U;
        int executable = (ph->p_flags & EL0_PF_X) != 0U;

        for (uint64_t va = page_start; va < page_end; va += PAGE_SIZE) {
            void *pa = vm_map_user_page(&vm, va, writable, executable);
            if (!pa) {
                vm_destroy(&vm);
                return -EL0_ENOMEM;
            }
        }

        /* Copy file bytes directly into physical pages mapped at [seg_start, seg_start + filesz) */
        uint64_t copied = 0ULL;
        while (copied < ph->p_filesz) {
            uint64_t va = seg_start + copied;
            uint64_t *slot = vm_get_or_create_l3_slot(&vm, va, 0);
            if (!slot) {
                vm_destroy(&vm);
                return -EL0_EFAULT;
            }
            uintptr_t pa = (uintptr_t)((*slot & PAGE_PA_MASK) | (va & PAGE_MASK));
            uint64_t chunk = PAGE_SIZE - (va & PAGE_MASK);
            if (chunk > ph->p_filesz - copied) {
                chunk = ph->p_filesz - copied;
            }
            kmemcpy((void *)pa, raw + ph->p_offset + copied, (size_t)chunk);
            copied += chunk;
        }

        /* Flush D-cache to PoC and prepare for I-cache coherency */
        for (uint64_t va = page_start; va < page_end; va += PAGE_SIZE) {
            uint64_t *slot = vm_get_or_create_l3_slot(&vm, va, 0);
            if (slot) {
                dcache_clean_inv((const void *)(uintptr_t)(*slot & PAGE_PA_MASK), PAGE_SIZE);
            }
        }

        if (phdr_va == 0ULL &&
            eh->e_phoff >= ph->p_offset &&
            eh->e_phoff + (uint64_t)eh->e_phnum * sizeof(el0_elf64_phdr_t) <= ph->p_offset + ph->p_filesz) {
            phdr_va = seg_start + (eh->e_phoff - ph->p_offset);
        }

        if (page_end > max_brk) {
            max_brk = page_end;
        }
    }

    /* Map 1 MiB user stack at [USER_STACK_BOTTOM, USER_STACK_TOP) */
    for (uint64_t va = USER_STACK_BOTTOM; va < USER_STACK_TOP; va += PAGE_SIZE) {
        if (!vm_map_user_page(&vm, va, 1, 0)) {
            vm_destroy(&vm);
            return -EL0_ENOMEM;
        }
    }

    vm.brk_start = max_brk;
    vm.brk_cur   = max_brk;
    uint64_t mmap_min = (max_brk + 0xFFFFULL) & ~0xFFFFULL;
    vm.mmap_next = (mmap_min > USER_MMAP_BASE) ? mmap_min : USER_MMAP_BASE;

    /* Populate Linux ELF64 initial stack (strings, random, auxv, envp, argv, argc) */
    if (argc < 0) {
        argc = 0;
    }
    if (argc > 32) {
        argc = 32;
    }

    uint64_t sp = USER_STACK_TOP;
    uint64_t rand_bytes[2] = { vm_next_rand(&vm), vm_next_rand(&vm) };
    if (push_bytes_to_user_stack(&vm, &sp, rand_bytes, sizeof(rand_bytes)) < 0) {
        vm_destroy(&vm);
        return -EL0_EFAULT;
    }
    uint64_t rand_va = sp;

    static const char *default_envp[] = { "OS=Arctian", "ARCH=aarch64", "PATH=/bin" };
    const int envc = (int)(sizeof(default_envp) / sizeof(default_envp[0]));
    uint64_t envp_va[4];
    for (int i = envc - 1; i >= 0; i--) {
        size_t slen = kstrlen(default_envp[i]) + 1U;
        if (push_bytes_to_user_stack(&vm, &sp, default_envp[i], slen) < 0) {
            vm_destroy(&vm);
            return -EL0_EFAULT;
        }
        envp_va[i] = sp;
    }

    uint64_t argv_va[32];
    for (int i = argc - 1; i >= 0; i--) {
        const char *arg_s = (argv && argv[i]) ? argv[i] : "";
        size_t slen = kstrlen(arg_s) + 1U;
        if (push_bytes_to_user_stack(&vm, &sp, arg_s, slen) < 0) {
            vm_destroy(&vm);
            return -EL0_EFAULT;
        }
        argv_va[i] = sp;
    }

    sp &= ~0xFULL;

    uint64_t entry = eh->e_entry + load_bias;
    typedef struct { uint64_t type; uint64_t val; } aux_ent_t;
    const aux_ent_t auxv[] = {
        { EL0_AT_PHDR,   phdr_va },
        { EL0_AT_PHENT,  eh->e_phentsize },
        { EL0_AT_PHNUM,  eh->e_phnum },
        { EL0_AT_PAGESZ, PAGE_SIZE },
        { EL0_AT_ENTRY,  entry },
        { EL0_AT_UID,    0ULL },
        { EL0_AT_EUID,   0ULL },
        { EL0_AT_GID,    0ULL },
        { EL0_AT_EGID,   0ULL },
        { EL0_AT_CLKTCK, 100ULL },
        { EL0_AT_RANDOM, rand_va },
        { EL0_AT_EXECFN, (argc > 0) ? argv_va[0] : 0ULL },
        { EL0_AT_NULL,   0ULL }
    };
    const int auxc = (int)(sizeof(auxv) / sizeof(auxv[0]));

    /* Ensure final SP (pointing to argc) is 16-byte aligned */
    int total_slots = 1 + (argc + 1) + (envc + 1) + (auxc * 2);
    if ((total_slots & 1) != 0) {
        if (push_u64_to_user_stack(&vm, &sp, 0ULL) < 0) {
            vm_destroy(&vm);
            return -EL0_EFAULT;
        }
    }

    for (int i = auxc - 1; i >= 0; i--) {
        if (push_u64_to_user_stack(&vm, &sp, auxv[i].val) < 0 ||
            push_u64_to_user_stack(&vm, &sp, auxv[i].type) < 0) {
            vm_destroy(&vm);
            return -EL0_EFAULT;
        }
    }

    if (push_u64_to_user_stack(&vm, &sp, 0ULL) < 0) {
        vm_destroy(&vm);
        return -EL0_EFAULT;
    }
    for (int i = envc - 1; i >= 0; i--) {
        if (push_u64_to_user_stack(&vm, &sp, envp_va[i]) < 0) {
            vm_destroy(&vm);
            return -EL0_EFAULT;
        }
    }

    if (push_u64_to_user_stack(&vm, &sp, 0ULL) < 0) {
        vm_destroy(&vm);
        return -EL0_EFAULT;
    }
    for (int i = argc - 1; i >= 0; i--) {
        if (push_u64_to_user_stack(&vm, &sp, argv_va[i]) < 0) {
            vm_destroy(&vm);
            return -EL0_EFAULT;
        }
    }

    if (push_u64_to_user_stack(&vm, &sp, (uint64_t)argc) < 0) {
        vm_destroy(&vm);
        return -EL0_EFAULT;
    }

    g_current_vm = &vm;
    int status = arm64_enter_el0(entry, sp, (uint64_t)(uintptr_t)vm.l1);
    g_current_vm = NULL;

    vm_destroy(&vm);
    return status;
}

int el0_posix_selftest(void) {
    const char *argv[] = { "/bin/el0_selftest" };
    rpi4_printf("[el0] Running AArch64 EL0 Ring-3 ELF64 selftest (%u bytes)...\n",
                g_el0_selftest_elf_len);
    int rc = arm64_elf64_load_and_run(g_el0_selftest_elf,
                                      (uint64_t)g_el0_selftest_elf_len,
                                      argv, 1);
    rpi4_printf("[el0] EL0 selftest returned cleanly to EL1 (exit_group=%d)\n", rc);
    return rc;
}
