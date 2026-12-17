#include "arch.h"
#include "el0_posix.h"
#include "el0_selftest_elf.h"
#include "wlf.h"
#include "tcp.h"
#include "udp.h"
#include "dns.h"
#include "ipv4.h"

extern void arm64_net_coop_poll(void);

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
#define PAGE_SW_USER      (1ULL << 55)  /* Software bit: page owned by EL0 */
#define PAGE_SW_SHARED    (1ULL << 56)  /* Software bit: shared gfx/shm page */
#define PAGE_PA_MASK      0x0000FFFFFFFFF000ULL

#define PAGE_SIZE         4096ULL
#define PAGE_MASK         (PAGE_SIZE - 1ULL)

/* User virtual address layout (disjoint from kernel 0x80000..0x3FFFFFFF & MMIO >= 0xC0000000) */
#define MAIN_PIE_BASE     0x40000000ULL
#define INTERP_BASE       0x50000000ULL
#define USER_SPACE_BASE   MAIN_PIE_BASE
#define USER_MMAP_BASE    0x60000000ULL
#define USER_MMAP_LIMIT   0x7FE00000ULL
#define USER_STACK_SIZE   (1024ULL * 1024ULL) /* 1 MiB */
#define USER_STACK_TOP    0x80000000ULL
#define USER_STACK_BOTTOM (USER_STACK_TOP - USER_STACK_SIZE)
#define USER_BRK_MAX_SPAN (64ULL * 1024ULL * 1024ULL)

/* Linux mmap flags / prot / madvise */
#define EL0_PROT_NONE     0x0
#define EL0_PROT_READ     0x1
#define EL0_PROT_WRITE    0x2
#define EL0_PROT_EXEC     0x4
#define EL0_MAP_SHARED    0x01
#define EL0_MAP_PRIVATE   0x02
#define EL0_MAP_FIXED     0x10
#define EL0_MAP_ANONYMOUS 0x20
#define EL0_MADV_DONTNEED 4
#define EL0_MADV_FREE     8

/* Linux AT_FDCWD / fcntl / ioctl / poll / epoll / futex / prctl */
#define EL0_AT_FDCWD       (-100)
#define EL0_TIOCGWINSZ     0x5413UL
#define EL0_MAX_FDS        128
#define EL0_ALLOC_CAP      128
#define EL0_PIPE_CAP       4096U
#define EL0_EPOLL_MAX_EV   32

#define EL0_F_DUPFD         0
#define EL0_F_GETFD         1
#define EL0_F_SETFD         2
#define EL0_F_GETFL         3
#define EL0_F_SETFL         4
#define EL0_F_DUPFD_CLOEXEC 1030
#define EL0_F_ADD_SEALS     1033
#define EL0_F_GET_SEALS     1034

#define EL0_MFD_CLOEXEC       0x0001U
#define EL0_MFD_ALLOW_SEALING 0x0002U
#define EL0_EFD_SEMAPHORE     0x0001U

#define EL0_POLLIN         0x001
#define EL0_POLLOUT        0x004
#define EL0_POLLERR        0x008
#define EL0_POLLHUP        0x010
#define EL0_POLLNVAL       0x020

#define EL0_EPOLL_CTL_ADD  1
#define EL0_EPOLL_CTL_DEL  2
#define EL0_EPOLL_CTL_MOD  3

#define EL0_FUTEX_WAIT        0
#define EL0_FUTEX_WAKE        1
#define EL0_FUTEX_REQUEUE     3
#define EL0_FUTEX_CMP_REQUEUE 4
#define EL0_FUTEX_WAIT_BITSET 9
#define EL0_FUTEX_WAKE_BITSET 10

#define EL0_PR_GET_DUMPABLE     3
#define EL0_PR_SET_DUMPABLE     4
#define EL0_PR_SET_NAME         15
#define EL0_PR_GET_NAME         16
#define EL0_PR_SET_NO_NEW_PRIVS 38
#define EL0_PR_GET_NO_NEW_PRIVS 39
#define EL0_PR_SET_VMA          0x53564d41UL

#define EL0_SS_ONSTACK     1
#define EL0_SS_DISABLE     2

#define EL0_AF_UNIX        1
#define EL0_AF_INET        2
#define EL0_AF_INET6       10
#define EL0_AF_NETLINK     16

extern uint8_t __kernel_start[];
extern uint8_t __heap_end[];

typedef struct el0_alloc_chunk {
    void *raw_ptrs[EL0_ALLOC_CAP];
    size_t count;
    struct el0_alloc_chunk *next;
} el0_alloc_chunk_t;

typedef struct {
    int      refs;
    uint32_t seals;
    char     path[128];
} el0_memfd_t;

typedef struct {
    uint8_t  buf[EL0_PIPE_CAP];
    uint32_t rpos;
    uint32_t wpos;
    uint32_t len;
    int      readers;
    int      writers;
} el0_pipe_t;

typedef struct {
    int      refs;
    int      semaphore;
    uint64_t val;
} el0_eventfd_t;

typedef struct {
    int      used;
    int      fd;
    uint32_t events;
    uint64_t data;
} el0_epoll_entry_t;

typedef struct {
    int               refs;
    el0_epoll_entry_t entries[EL0_EPOLL_MAX_EV];
} el0_epoll_t;

#define EL0_UDP_QUEUE_CAP 8
#define EL0_UDP_PKT_MAX   1500
#define EL0_UDP_SOCK_MAX  16

typedef struct {
    uint16_t head;
    uint16_t count;
    uint16_t len[EL0_UDP_QUEUE_CAP];
    uint16_t sport[EL0_UDP_QUEUE_CAP];
    uint8_t  sip[EL0_UDP_QUEUE_CAP][4];
    uint8_t  buf[EL0_UDP_QUEUE_CAP][EL0_UDP_PKT_MAX];
} el0_udp_rx_t;

typedef struct {
    int           refs;
    int           domain;
    int           type;
    int           protocol;
    int           connected;
    int           connecting;
    int           bound;
    int           listening;
    int           shutdown_rd;
    int           shutdown_wr;
    el0_pipe_t   *rx;
    el0_pipe_t   *tx;
    int           tcp_conn;
    uint8_t       local_ip[4];
    uint8_t       peer_ip[4];
    uint16_t      local_port;
    uint16_t      peer_port;
    int           dns_nat_active;
    uint8_t       dns_nat_real_ip[4];
    el0_udp_rx_t *udp_rx;
} el0_socket_t;

typedef enum {
    EL0_FD_NONE = 0,
    EL0_FD_STDIN,
    EL0_FD_STDOUT,
    EL0_FD_STDERR,
    EL0_FD_DEV_NULL,
    EL0_FD_DEV_ZERO,
    EL0_FD_DEV_URANDOM,
    EL0_FD_VFS_FILE,
    EL0_FD_VFS_DIR,
    EL0_FD_MEMFD,
    EL0_FD_PIPE_READ,
    EL0_FD_PIPE_WRITE,
    EL0_FD_EVENTFD,
    EL0_FD_EPOLL,
    EL0_FD_SOCKET,
    EL0_FD_GFX
} el0_fd_kind_t;

typedef struct {
    int refs;
    int win_id;
} el0_gfx_fd_t;

typedef struct {
    el0_fd_kind_t kind;
    int           flags;
    int           fd_flags;
    uint64_t      offset;
    char          path[128];
    void         *priv;
} el0_fd_t;

/* Linux AArch64 sigaltstack (24 bytes) */
typedef struct {
    uint64_t ss_sp;
    int32_t  ss_flags;
    int32_t  _pad;
    uint64_t ss_size;
} el0_stack_t;

_Static_assert(sizeof(el0_stack_t) == 24, "el0_stack_t size mismatch");

typedef enum {
    EL0_THREAD_RUNNABLE = 0,
    EL0_THREAD_FUTEX_WAIT,
    EL0_THREAD_NANOSLEEP
} el0_thread_sleep_t;

typedef struct {
    int                used;
    int                exited;
    int                tid;                 /* >= 1 */
    pt_regs_arm64_t    regs;
    uint64_t           qregs[64];           /* Saved q0..q31 (512 bytes above pt_regs_arm64_t) */
    uint64_t           tpidr_el0;
    uint64_t           clear_child_tid;
    uint64_t           robust_list_head;
    uint64_t           robust_list_len;
    uint64_t           waiting_futex_uaddr;
    uint64_t           waiting_futex_pa;
    uint32_t           futex_bitset;
    uint64_t           wake_deadline_us;
    uint64_t           nanosleep_urem;
    int                has_deadline;
    int                futex_woken;
    el0_thread_sleep_t sleep_reason;
    el0_stack_t        sig_stack;
    char               comm[16];
} el0_thread_t;

typedef struct {
    uint64_t          *l1;
    el0_alloc_chunk_t *allocs;
    uint64_t           brk_start;
    uint64_t           brk_cur;
    uint64_t           brk_limit;
    uint64_t           mmap_next;
    uint64_t           prng_state;
    uint32_t           next_memfd_id;
    char               cwd[128];
    char               exec_path[128];
    el0_fd_t           fds[EL0_MAX_FDS];
    el0_thread_t       threads[EL0_MAX_THREADS];
    int                current_thread;
    int                next_tid;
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
    int64_t  tv_sec;
    uint32_t tv_nsec;
    int32_t  __reserved;
} el0_statx_ts_t;

/* Linux AArch64 struct statx (256 bytes) */
typedef struct {
    uint32_t       stx_mask;
    uint32_t       stx_blksize;
    uint64_t       stx_attributes;
    uint32_t       stx_nlink;
    uint32_t       stx_uid;
    uint32_t       stx_gid;
    uint16_t       stx_mode;
    uint16_t       __spare0[1];
    uint64_t       stx_ino;
    uint64_t       stx_size;
    uint64_t       stx_blocks;
    uint64_t       stx_attributes_mask;
    el0_statx_ts_t stx_atime;
    el0_statx_ts_t stx_btime;
    el0_statx_ts_t stx_ctime;
    el0_statx_ts_t stx_mtime;
    uint32_t       stx_rdev_major;
    uint32_t       stx_rdev_minor;
    uint32_t       stx_dev_major;
    uint32_t       stx_dev_minor;
    uint64_t       stx_mnt_id;
    uint32_t       stx_dio_mem_align;
    uint32_t       stx_dio_offset_align;
    uint64_t       stx_subvol;
    uint32_t       stx_atomic_write_unit_min;
    uint32_t       stx_atomic_write_unit_max;
    uint32_t       stx_atomic_write_segments_max;
    uint32_t       __spare1[1];
    uint64_t       __spare3[9];
} el0_statx_t;

_Static_assert(sizeof(el0_statx_t) == 256, "el0_statx_t size mismatch");

/* Linux AArch64 struct sysinfo (112 bytes) */
typedef struct {
    int64_t  uptime;
    uint64_t loads[3];
    uint64_t totalram;
    uint64_t freeram;
    uint64_t sharedram;
    uint64_t bufferram;
    uint64_t totalswap;
    uint64_t freeswap;
    uint16_t procs;
    uint16_t pad;
    uint32_t _pad2;
    uint64_t totalhigh;
    uint64_t freehigh;
    uint32_t mem_unit;
    uint32_t _pad3;
} el0_sysinfo_t;

_Static_assert(sizeof(el0_sysinfo_t) == 112, "el0_sysinfo_t size mismatch");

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

typedef struct {
    int32_t fd;
    int16_t events;
    int16_t revents;
} el0_pollfd_t;

_Static_assert(sizeof(el0_pollfd_t) == 8, "el0_pollfd_t size mismatch");

typedef struct {
    uint32_t events;
    uint32_t _pad;
    uint64_t data;
} el0_epoll_event_t;

_Static_assert(sizeof(el0_epoll_event_t) == 16, "el0_epoll_event_t size mismatch");

typedef struct {
    uint64_t msg_name;
    uint32_t msg_namelen;
    uint32_t _pad0;
    uint64_t msg_iov;
    uint64_t msg_iovlen;
    uint64_t msg_control;
    uint64_t msg_controllen;
    int32_t  msg_flags;
    int32_t  _pad1;
} el0_msghdr_t;

_Static_assert(sizeof(el0_msghdr_t) == 56, "el0_msghdr_t size mismatch");

typedef struct {
    uint16_t sin_family;
    uint16_t sin_port;
    uint8_t  sin_addr[4];
    uint8_t  sin_zero[8];
} el0_sockaddr_in_t;

_Static_assert(sizeof(el0_sockaddr_in_t) == 16, "el0_sockaddr_in_t size mismatch");

typedef struct {
    uint64_t load_bias;
    uint64_t phdr_va;
    uint64_t entry;
    uint64_t min_va;
    uint64_t max_va;
    char     interp_path[256];
    int      has_interp;
} el0_elf_loaded_t;

static el0_vm_t *g_current_vm = NULL;
static el0_socket_t *g_el0_udp_socks[EL0_UDP_SOCK_MAX];
static uint16_t g_el0_udp_next_port = 50000;

int arm64_el0_is_active(void) {
    return g_current_vm != NULL;
}

static inline uint16_t el0_be16(uint16_t v) {
    return (uint16_t)((v >> 8) | (v << 8));
}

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

static void close_fd_slot(el0_vm_t *vm, int fd);

static void vm_destroy(el0_vm_t *vm) {
    if (!vm) {
        return;
    }
    for (int fd = 0; fd < EL0_MAX_FDS; fd++) {
        if (vm->fds[fd].kind != EL0_FD_NONE) {
            close_fd_slot(vm, fd);
        }
    }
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
    vm->next_memfd_id = 1;
    kstrncpy_safe(vm->cwd, "/", sizeof(vm->cwd));
    vm->current_thread = 0;
    vm->next_tid = 2;
    vm->threads[0].used = 1;
    vm->threads[0].exited = 0;
    vm->threads[0].tid = 1;
    vm->threads[0].sleep_reason = EL0_THREAD_RUNNABLE;
    vm->threads[0].sig_stack.ss_flags = EL0_SS_DISABLE;
    kstrncpy_safe(vm->threads[0].comm, "el0", sizeof(vm->threads[0].comm));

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

static uint64_t build_user_pte_attrs(int writable, int executable, int accessible) {
    uint64_t attrs = PAGE_ATTR_IDX0 | PAGE_SH_INNER | PAGE_AF |
                     PAGE_PXN | PAGE_SW_USER | PAGE_DESC_PAGE;
    if (!accessible) {
        attrs |= PAGE_AP_EL1_RO | PAGE_UXN;
    } else {
        attrs |= writable ? PAGE_AP_EL0_RW : PAGE_AP_EL0_RO;
        if (!executable) {
            attrs |= PAGE_UXN;
        }
    }
    return attrs;
}

static void *vm_map_user_page_opts(el0_vm_t *vm, uint64_t va,
                                   int writable, int executable,
                                   int accessible, int replace_existing) {
    uint64_t *slot = vm_get_or_create_l3_slot(vm, va, 1);
    if (!slot) {
        return NULL;
    }

    if ((*slot & 3ULL) == PAGE_DESC_PAGE &&
        (*slot & PAGE_SW_USER) != 0ULL && (*slot & PAGE_SW_SHARED) == 0ULL) {
        void *existing = (void *)(uintptr_t)(*slot & PAGE_PA_MASK);
        if (replace_existing) {
            kmemset(existing, 0, PAGE_SIZE);
            *slot = (uint64_t)(uintptr_t)existing | build_user_pte_attrs(writable, executable, accessible);
        } else {
            uint64_t cur = *slot;
            if (accessible) {
                if ((cur & PAGE_AP_MASK) == PAGE_AP_EL1_RO) {
                    cur = (cur & ~PAGE_AP_MASK) | (writable ? PAGE_AP_EL0_RW : PAGE_AP_EL0_RO);
                } else if (writable) {
                    cur = (cur & ~PAGE_AP_MASK) | PAGE_AP_EL0_RW;
                }
                if (executable) {
                    cur &= ~PAGE_UXN;
                }
            }
            *slot = cur;
        }
        return existing;
    }

    void *page = vm_alloc_page_4k(vm);
    if (!page) {
        return NULL;
    }

    *slot = (uint64_t)(uintptr_t)page | build_user_pte_attrs(writable, executable, accessible);
    return page;
}

static void *vm_map_user_page(el0_vm_t *vm, uint64_t va, int writable, int executable) {
    return vm_map_user_page_opts(vm, va, writable, executable, 1, 0);
}

static int vm_map_shared_page(el0_vm_t *vm, uint64_t va, uint64_t pa,
                              int writable, int executable, int accessible) {
    uint64_t *slot = vm_get_or_create_l3_slot(vm, va, 1);
    if (!slot) {
        return 0;
    }
    uint64_t attrs = build_user_pte_attrs(writable, executable, accessible) | PAGE_SW_SHARED;
    *slot = (pa & PAGE_PA_MASK) | attrs;
    return 1;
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

/* --- Path & FD Helpers --- */

static int path_is_abs_or_drive(const char *p) {
    if (!p || !p[0]) return 0;
    if (p[0] == '/') return 1;
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') {
        return 1;
    }
    return 0;
}

static void normalize_posix_path(const char *in, char *out, size_t cap) {
    if (!out || cap < 2) {
        return;
    }
    const char *p = in ? in : "/";
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') {
        p += 2;
    }

    size_t len = 0;
    out[len++] = '/';
    out[len] = '\0';

    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *seg = p;
        size_t slen = 0;
        while (p[slen] && p[slen] != '/') slen++;
        p += slen;

        if (slen == 1 && seg[0] == '.') {
            continue;
        }
        if (slen == 2 && seg[0] == '.' && seg[1] == '.') {
            if (len > 1) {
                len--;
                while (len > 1 && out[len - 1] != '/') len--;
                if (len > 1 && out[len - 1] == '/') len--;
                out[len] = '\0';
            }
            continue;
        }
        if (len > 1 && len + 1 < cap) {
            out[len++] = '/';
        }
        for (size_t i = 0; i < slen && len + 1 < cap; i++) {
            out[len++] = seg[i];
        }
        out[len] = '\0';
    }
    if (len == 0) {
        out[0] = '/';
        out[1] = '\0';
    }
}

static int vm_resolve_path(el0_vm_t *vm, int dirfd, uint64_t upath,
                           char *out, size_t out_cap, int *is_empty_out) {
    char raw[256];
    int slen = el0_copy_str_from_user(vm, raw, upath, sizeof(raw));
    if (slen < 0) {
        return slen;
    }
    if (is_empty_out) {
        *is_empty_out = (raw[0] == '\0') ? 1 : 0;
    }
    if (raw[0] == '\0') {
        out[0] = '\0';
        return 0;
    }
    if (path_is_abs_or_drive(raw)) {
        normalize_posix_path(raw, out, out_cap);
        return 0;
    }

    const char *base = NULL;
    if (dirfd == EL0_AT_FDCWD) {
        base = vm->cwd;
    } else if (dirfd >= 0 && dirfd < EL0_MAX_FDS &&
               (vm->fds[dirfd].kind == EL0_FD_VFS_DIR || vm->fds[dirfd].kind == EL0_FD_VFS_FILE)) {
        if (vm->fds[dirfd].kind != EL0_FD_VFS_DIR) {
            return -EL0_ENOTDIR;
        }
        base = vm->fds[dirfd].path;
    } else {
        return -EL0_EBADF;
    }

    char joined[384];
    size_t pos = 0;
    for (size_t i = 0; base[i] && pos + 2 < sizeof(joined); i++) {
        joined[pos++] = base[i];
    }
    if (pos == 0 || joined[pos - 1] != '/') {
        joined[pos++] = '/';
    }
    for (size_t i = 0; raw[i] && pos + 1 < sizeof(joined); i++) {
        joined[pos++] = raw[i];
    }
    joined[pos] = '\0';
    normalize_posix_path(joined, out, out_cap);
    return 0;
}

static int alloc_fd_from(el0_vm_t *vm, int min_fd) {
    if (min_fd < 0) {
        min_fd = 0;
    }
    for (int fd = min_fd; fd < EL0_MAX_FDS; fd++) {
        if (vm->fds[fd].kind == EL0_FD_NONE) {
            return fd;
        }
    }
    return -EL0_EMFILE;
}

static void pipe_retain(el0_pipe_t *p, int is_write) {
    if (!p) return;
    if (is_write) p->writers++;
    else          p->readers++;
}

static void pipe_release(el0_pipe_t *p, int is_write) {
    if (!p) return;
    if (is_write) {
        if (p->writers > 0) p->writers--;
    } else {
        if (p->readers > 0) p->readers--;
    }
    if (p->readers <= 0 && p->writers <= 0) {
        kfree(p);
    }
}

static void retain_fd_priv(const el0_fd_t *f) {
    if (!f->priv) return;
    switch (f->kind) {
        case EL0_FD_MEMFD:
            ((el0_memfd_t *)f->priv)->refs++;
            break;
        case EL0_FD_PIPE_READ:
            pipe_retain((el0_pipe_t *)f->priv, 0);
            break;
        case EL0_FD_PIPE_WRITE:
            pipe_retain((el0_pipe_t *)f->priv, 1);
            break;
        case EL0_FD_EVENTFD:
            ((el0_eventfd_t *)f->priv)->refs++;
            break;
        case EL0_FD_EPOLL:
            ((el0_epoll_t *)f->priv)->refs++;
            break;
        case EL0_FD_SOCKET: {
            el0_socket_t *sk = (el0_socket_t *)f->priv;
            sk->refs++;
            break;
        }
        case EL0_FD_GFX:
            ((el0_gfx_fd_t *)f->priv)->refs++;
            break;
        default:
            break;
    }
}

static int el0_udp_port_in_use(uint16_t port, const el0_socket_t *self) {
    for (int i = 0; i < EL0_UDP_SOCK_MAX; i++) {
        if (g_el0_udp_socks[i] && g_el0_udp_socks[i] != self &&
            g_el0_udp_socks[i]->local_port == port) {
            return 1;
        }
    }
    return 0;
}

static void el0_udp_rx_handler(const uint8_t src_ip[4], uint16_t src_port,
                               uint16_t dst_port, const uint8_t *data, uint16_t len) {
    for (int i = 0; i < EL0_UDP_SOCK_MAX; i++) {
        el0_socket_t *sk = g_el0_udp_socks[i];
        if (!sk || !sk->udp_rx || sk->local_port != dst_port) {
            continue;
        }
        if (sk->connected) {
            int match = (sk->peer_port == src_port);
            for (int k = 0; k < 4 && match; k++) {
                uint8_t expect = sk->dns_nat_active ? sk->dns_nat_real_ip[k] : sk->peer_ip[k];
                if (src_ip[k] != expect) {
                    match = 0;
                }
            }
            if (!match) {
                continue;
            }
        }
        el0_udp_rx_t *q = sk->udp_rx;
        if (q->count >= EL0_UDP_QUEUE_CAP) {
            q->head = (uint16_t)((q->head + 1U) % EL0_UDP_QUEUE_CAP);
            q->count--;
        }
        uint16_t slot = (uint16_t)((q->head + q->count) % EL0_UDP_QUEUE_CAP);
        uint16_t n = (len > EL0_UDP_PKT_MAX) ? EL0_UDP_PKT_MAX : len;
        if (n > 0U && data) {
            kmemcpy(q->buf[slot], data, n);
        }
        q->len[slot] = n;
        q->sport[slot] = src_port;
        for (int k = 0; k < 4; k++) {
            q->sip[slot][k] = src_ip[k];
        }
        q->count++;
        return;
    }
}

static int el0_udp_bind_port(el0_socket_t *sk, uint16_t port) {
    if (!sk || !sk->udp_rx) {
        return -EL0_EINVAL;
    }
    if (sk->bound && sk->local_port != 0U) {
        return (port == 0U || port == sk->local_port) ? 0 : -EL0_EINVAL;
    }
    if (port == 0U) {
        for (int tries = 0; tries < 15000; tries++) {
            uint16_t cand = g_el0_udp_next_port++;
            if (g_el0_udp_next_port < 50000U || g_el0_udp_next_port > 65000U) {
                g_el0_udp_next_port = 50000U;
            }
            if (!el0_udp_port_in_use(cand, sk)) {
                port = cand;
                break;
            }
        }
        if (port == 0U) {
            return -EL0_EADDRINUSE;
        }
    } else if (el0_udp_port_in_use(port, sk)) {
        return -EL0_EADDRINUSE;
    }

    int slot = -1;
    for (int i = 0; i < EL0_UDP_SOCK_MAX; i++) {
        if (g_el0_udp_socks[i] == sk) {
            slot = i;
            break;
        }
        if (!g_el0_udp_socks[i] && slot < 0) {
            slot = i;
        }
    }
    if (slot < 0) {
        return -EL0_EMFILE;
    }
    g_el0_udp_socks[slot] = sk;
    sk->local_port = port;
    sk->bound = 1;
    udp_bind(port, el0_udp_rx_handler);
    return 0;
}

static void el0_udp_unbind_sock(el0_socket_t *sk) {
    if (!sk) return;
    uint16_t port = sk->local_port;
    for (int i = 0; i < EL0_UDP_SOCK_MAX; i++) {
        if (g_el0_udp_socks[i] == sk) {
            g_el0_udp_socks[i] = NULL;
        }
    }
    if (port != 0U && !el0_udp_port_in_use(port, sk)) {
        udp_unbind(port, el0_udp_rx_handler);
    }
}

static int64_t inet_socket_send(el0_vm_t *vm, int fd, el0_socket_t *sk,
                                uint64_t ubuf, size_t len, int flags,
                                uint64_t udest, uint32_t addrlen) {
    (void)flags;
    (void)fd;
    if (sk->shutdown_wr) {
        return -EL0_EPIPE;
    }
    if (sk->type == EL0_SOCK_STREAM) {
        if (sk->connecting && sk->tcp_conn >= 0) {
            arm64_net_coop_poll();
            int st = tcp_state(sk->tcp_conn);
            if (st == TCP_STATE_ESTABLISHED) {
                sk->connecting = 0;
                sk->connected = 1;
            } else if (st == TCP_STATE_SYN_SENT || st == TCP_STATE_SYN_RECEIVED) {
                return -EL0_EAGAIN;
            } else {
                sk->connecting = 0;
                return -EL0_EPIPE;
            }
        }
        if (!sk->connected || sk->tcp_conn < 0) {
            return -EL0_EPIPE;
        }
        if (len == 0) {
            return 0;
        }
        uint8_t kbuf[1460];
        size_t sent = 0;
        while (sent < len) {
            size_t chunk = len - sent;
            if (chunk > sizeof(kbuf)) {
                chunk = sizeof(kbuf);
            }
            if (el0_copy_from_user(vm, kbuf, ubuf + sent, chunk) < 0) {
                return (sent > 0) ? (int64_t)sent : -EL0_EFAULT;
            }
            if (!tcp_send(sk->tcp_conn, kbuf, (uint32_t)chunk)) {
                return (sent > 0) ? (int64_t)sent : -EL0_EPIPE;
            }
            sent += chunk;
        }
        return (int64_t)sent;
    }
    if (sk->type == EL0_SOCK_DGRAM) {
        uint8_t dst_ip[4];
        uint16_t dst_port = 0;
        if (udest != 0ULL) {
            if (addrlen < sizeof(el0_sockaddr_in_t)) {
                return -EL0_EINVAL;
            }
            el0_sockaddr_in_t sin;
            if (el0_copy_from_user(vm, &sin, udest, sizeof(sin)) < 0) {
                return -EL0_EFAULT;
            }
            if (sin.sin_family != EL0_AF_INET) {
                return -EL0_EAFNOSUPPORT;
            }
            kmemcpy(dst_ip, sin.sin_addr, 4);
            dst_port = el0_be16(sin.sin_port);
        } else {
            if (!sk->connected) {
                return -EL0_EDESTADDRREQ;
            }
            kmemcpy(dst_ip, sk->peer_ip, 4);
            dst_port = sk->peer_port;
        }
        if (dst_port == 0U) {
            return -EL0_EINVAL;
        }
        if (len > 1400U) {
            return -EL0_EMSGSIZE;
        }
        if (!ipv4_config.configured) {
            return -EL0_ENETUNREACH;
        }
        if (!sk->bound) {
            int brc = el0_udp_bind_port(sk, 0U);
            if (brc < 0) {
                return brc;
            }
            kmemcpy(sk->local_ip, ipv4_config.src_ip, 4);
        }
        if (dst_port == DNS_PORT &&
            dst_ip[0] == 127 && dst_ip[1] == 0 && dst_ip[2] == 0 && dst_ip[3] == 1 &&
            (ipv4_config.dns_server[0] | ipv4_config.dns_server[1] |
             ipv4_config.dns_server[2] | ipv4_config.dns_server[3]) != 0) {
            kmemcpy(dst_ip, ipv4_config.dns_server, 4);
            kmemcpy(sk->dns_nat_real_ip, ipv4_config.dns_server, 4);
            sk->dns_nat_active = 1;
        }
        uint8_t kbuf[1400];
        if (len > 0U && el0_copy_from_user(vm, kbuf, ubuf, len) < 0) {
            return -EL0_EFAULT;
        }
        if (!udp_send(dst_ip, sk->local_port, dst_port, kbuf, (uint16_t)len)) {
            return -EL0_ENETUNREACH;
        }
        return (int64_t)len;
    }
    return -EL0_EOPNOTSUPP;
}

static int64_t inet_socket_recv(el0_vm_t *vm, int fd, el0_socket_t *sk,
                                uint64_t ubuf, size_t len, int flags,
                                uint64_t usrc, uint64_t uaddrlen) {
    if (sk->shutdown_rd) {
        return 0;
    }
    if (len == 0) {
        return 0;
    }
    int nonblock = ((vm->fds[fd].flags & EL0_O_NONBLOCK) != 0) ||
                   ((flags & EL0_MSG_DONTWAIT) != 0);
    arm64_net_coop_poll();

    if (sk->type == EL0_SOCK_STREAM) {
        if (sk->connecting && sk->tcp_conn >= 0) {
            int st = tcp_state(sk->tcp_conn);
            if (st == TCP_STATE_ESTABLISHED) {
                sk->connecting = 0;
                sk->connected = 1;
            } else if (st == TCP_STATE_SYN_SENT || st == TCP_STATE_SYN_RECEIVED) {
                if (nonblock) {
                    return -EL0_EAGAIN;
                }
            } else {
                sk->connecting = 0;
                return -EL0_ECONNRESET;
            }
        }
        if ((!sk->connected && !sk->connecting) || sk->tcp_conn < 0) {
            return -EL0_ENOTCONN;
        }

        uint8_t kbuf[1460];
        size_t want = (len > sizeof(kbuf)) ? sizeof(kbuf) : len;
        uint64_t deadline = timer_uptime_ms() + 5000ULL;
        for (;;) {
            arm64_net_coop_poll();
            if (sk->connecting) {
                int cst = tcp_state(sk->tcp_conn);
                if (cst == TCP_STATE_ESTABLISHED) {
                    sk->connecting = 0;
                    sk->connected = 1;
                } else if (cst == TCP_STATE_CLOSED || cst < 0) {
                    sk->connecting = 0;
                    return -EL0_ECONNRESET;
                }
            }
            if (!sk->connecting) {
                int r = tcp_receive(sk->tcp_conn, kbuf, (uint32_t)want);
                if (r > 0) {
                    if (el0_copy_to_user(vm, ubuf, kbuf, (size_t)r) < 0) {
                        return -EL0_EFAULT;
                    }
                    if (usrc != 0ULL && uaddrlen != 0ULL) {
                        uint32_t slen = 0;
                        if (el0_copy_from_user(vm, &slen, uaddrlen, sizeof(slen)) < 0) {
                            return -EL0_EFAULT;
                        }
                        el0_sockaddr_in_t sin;
                        kmemset(&sin, 0, sizeof(sin));
                        sin.sin_family = EL0_AF_INET;
                        sin.sin_port   = el0_be16(sk->peer_port);
                        kmemcpy(sin.sin_addr, sk->peer_ip, 4);
                        uint32_t copy_n = (slen < (uint32_t)sizeof(sin)) ? slen : (uint32_t)sizeof(sin);
                        if (copy_n > 0U && el0_copy_to_user(vm, usrc, &sin, copy_n) < 0) {
                            return -EL0_EFAULT;
                        }
                        uint32_t actual = (uint32_t)sizeof(sin);
                        if (el0_copy_to_user(vm, uaddrlen, &actual, sizeof(actual)) < 0) {
                            return -EL0_EFAULT;
                        }
                    }
                    return (int64_t)r;
                }
                int st = tcp_state(sk->tcp_conn);
                if (r < 0 || st == TCP_STATE_CLOSE_WAIT || st == TCP_STATE_LAST_ACK ||
                    st == TCP_STATE_CLOSING || st == TCP_STATE_TIME_WAIT ||
                    st == TCP_STATE_CLOSED || st < 0) {
                    return 0;
                }
            }
            if (nonblock || timer_uptime_ms() >= deadline) {
                return -EL0_EAGAIN;
            }
            udelay(1000);
        }
    }

    if (sk->type == EL0_SOCK_DGRAM) {
        if (!sk->udp_rx) {
            return -EL0_EAGAIN;
        }
        uint64_t deadline = timer_uptime_ms() + 2000ULL;
        while (sk->udp_rx->count == 0U) {
            arm64_net_coop_poll();
            if (sk->udp_rx->count > 0U) {
                break;
            }
            if (nonblock || timer_uptime_ms() >= deadline) {
                return -EL0_EAGAIN;
            }
            udelay(1000);
        }
        el0_udp_rx_t *q = sk->udp_rx;
        uint16_t slot = q->head;
        uint16_t pkt_len = q->len[slot];
        size_t copy_len = (len < (size_t)pkt_len) ? len : (size_t)pkt_len;
        if (copy_len > 0U && el0_copy_to_user(vm, ubuf, q->buf[slot], copy_len) < 0) {
            return -EL0_EFAULT;
        }
        if (usrc != 0ULL && uaddrlen != 0ULL) {
            uint32_t slen = 0;
            if (el0_copy_from_user(vm, &slen, uaddrlen, sizeof(slen)) < 0) {
                return -EL0_EFAULT;
            }
            el0_sockaddr_in_t sin;
            kmemset(&sin, 0, sizeof(sin));
            sin.sin_family = EL0_AF_INET;
            sin.sin_port   = el0_be16(q->sport[slot]);
            if (sk->dns_nat_active && q->sport[slot] == DNS_PORT &&
                q->sip[slot][0] == sk->dns_nat_real_ip[0] &&
                q->sip[slot][1] == sk->dns_nat_real_ip[1] &&
                q->sip[slot][2] == sk->dns_nat_real_ip[2] &&
                q->sip[slot][3] == sk->dns_nat_real_ip[3]) {
                sin.sin_addr[0] = 127;
                sin.sin_addr[1] = 0;
                sin.sin_addr[2] = 0;
                sin.sin_addr[3] = 1;
            } else {
                kmemcpy(sin.sin_addr, q->sip[slot], 4);
            }
            uint32_t copy_n = (slen < (uint32_t)sizeof(sin)) ? slen : (uint32_t)sizeof(sin);
            if (copy_n > 0U && el0_copy_to_user(vm, usrc, &sin, copy_n) < 0) {
                return -EL0_EFAULT;
            }
            uint32_t actual = (uint32_t)sizeof(sin);
            if (el0_copy_to_user(vm, uaddrlen, &actual, sizeof(actual)) < 0) {
                return -EL0_EFAULT;
            }
        }
        q->head = (uint16_t)((q->head + 1U) % EL0_UDP_QUEUE_CAP);
        q->count--;
        return (int64_t)copy_len;
    }
    return -EL0_EOPNOTSUPP;
}

static void close_fd_slot(el0_vm_t *vm, int fd) {
    el0_fd_t *f = &vm->fds[fd];
    if (f->priv) {
        switch (f->kind) {
            case EL0_FD_MEMFD: {
                el0_memfd_t *mf = (el0_memfd_t *)f->priv;
                if (--mf->refs <= 0) {
                    arm64_vfs_unlink(mf->path, 0);
                    kfree(mf);
                }
                break;
            }
            case EL0_FD_PIPE_READ:
                pipe_release((el0_pipe_t *)f->priv, 0);
                break;
            case EL0_FD_PIPE_WRITE:
                pipe_release((el0_pipe_t *)f->priv, 1);
                break;
            case EL0_FD_EVENTFD: {
                el0_eventfd_t *ef = (el0_eventfd_t *)f->priv;
                if (--ef->refs <= 0) {
                    kfree(ef);
                }
                break;
            }
            case EL0_FD_EPOLL: {
                el0_epoll_t *ep = (el0_epoll_t *)f->priv;
                if (--ep->refs <= 0) {
                    kfree(ep);
                }
                break;
            }
            case EL0_FD_SOCKET: {
                el0_socket_t *sk = (el0_socket_t *)f->priv;
                if (--sk->refs <= 0) {
                    if (sk->domain == EL0_AF_INET) {
                        if (sk->type == EL0_SOCK_STREAM && sk->tcp_conn >= 0) {
                            if (!tcp_close(sk->tcp_conn)) {
                                tcp_abort(sk->tcp_conn);
                            }
                            sk->tcp_conn = -1;
                        } else if (sk->type == EL0_SOCK_DGRAM) {
                            el0_udp_unbind_sock(sk);
                            if (sk->udp_rx) {
                                kfree(sk->udp_rx);
                                sk->udp_rx = NULL;
                            }
                        }
                    } else {
                        pipe_release(sk->rx, 0);
                        pipe_release(sk->tx, 1);
                    }
                    kfree(sk);
                }
                break;
            }
            case EL0_FD_GFX: {
                el0_gfx_fd_t *gh = (el0_gfx_fd_t *)f->priv;
                if (--gh->refs <= 0) {
                    arm64_gfx_win_close(gh->win_id);
                    kfree(gh);
                }
                break;
            }
            default:
                break;
        }
    }
    kmemset(f, 0, sizeof(*f));
}

static int64_t pipe_read_buf(el0_pipe_t *p, uint8_t *dst, size_t count, int nonblock) {
    if (!p) return -EL0_EBADF;
    if (count == 0) return 0;
    if (p->len == 0) {
        if (p->writers <= 0) {
            return 0; /* EOF */
        }
        (void)nonblock;
        return -EL0_EAGAIN;
    }
    size_t n = (count < p->len) ? count : (size_t)p->len;
    for (size_t i = 0; i < n; i++) {
        dst[i] = p->buf[p->rpos];
        p->rpos = (p->rpos + 1U) % EL0_PIPE_CAP;
    }
    p->len -= (uint32_t)n;
    return (int64_t)n;
}

static int64_t pipe_write_buf(el0_pipe_t *p, const uint8_t *src, size_t count, int nonblock) {
    if (!p) return -EL0_EBADF;
    if (p->readers <= 0) {
        return -EL0_EPIPE;
    }
    if (count == 0) return 0;
    uint32_t avail = EL0_PIPE_CAP - p->len;
    if (avail == 0) {
        (void)nonblock;
        return -EL0_EAGAIN;
    }
    size_t n = (count < avail) ? count : (size_t)avail;
    for (size_t i = 0; i < n; i++) {
        p->buf[p->wpos] = src[i];
        p->wpos = (p->wpos + 1U) % EL0_PIPE_CAP;
    }
    p->len += (uint32_t)n;
    return (int64_t)n;
}

/* --- Syscall Implementations --- */

#define EL0_LOG_CAP 16384U
static char     g_el0_log[EL0_LOG_CAP];
static uint32_t g_el0_log_head = 0;

static void el0_log_putc(char c) {
    g_el0_log[g_el0_log_head % EL0_LOG_CAP] = c;
    g_el0_log_head++;
}

static void el0_log_puts(const char *s) {
    if (!s) return;
    while (*s) el0_log_putc(*s++);
}

uint32_t arm64_el0_log_pos(void) {
    return g_el0_log_head;
}

uint32_t arm64_el0_log_read_since(uint32_t start_pos, char *out, uint32_t cap) {
    if (!out || cap == 0U) return 0U;
    uint32_t head = g_el0_log_head;
    uint32_t avail = head - start_pos;
    if (avail > EL0_LOG_CAP) {
        start_pos = head - EL0_LOG_CAP;
        avail = EL0_LOG_CAP;
    }
    uint32_t n = (avail < cap - 1U) ? avail : (cap - 1U);
    for (uint32_t i = 0; i < n; i++) {
        out[i] = g_el0_log[(start_pos + i) % EL0_LOG_CAP];
    }
    out[n] = '\0';
    return n;
}

static void emit_console_buf(const char *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        uart_putc(buf[i]);
        hdmi_putc(buf[i]);
        mobile_fb_putc(buf[i]);
        el0_log_putc(buf[i]);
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
    if (kind == EL0_FD_PIPE_WRITE || (kind == EL0_FD_SOCKET && vm->fds[fd].priv)) {
        el0_pipe_t *pipe = NULL;
        if (kind == EL0_FD_PIPE_WRITE) {
            pipe = (el0_pipe_t *)vm->fds[fd].priv;
        } else {
            el0_socket_t *sk = (el0_socket_t *)vm->fds[fd].priv;
            if (sk->domain == EL0_AF_INET) {
                return inet_socket_send(vm, fd, sk, ubuf, count, 0, 0ULL, 0U);
            }
            if (!sk->connected || sk->shutdown_wr || !sk->tx) {
                return -EL0_EPIPE;
            }
            pipe = sk->tx;
        }
        if (count == 0) return 0;
        uint8_t kbuf[256];
        size_t chunk = (count > sizeof(kbuf)) ? sizeof(kbuf) : count;
        if (el0_copy_from_user(vm, kbuf, ubuf, chunk) < 0) {
            return -EL0_EFAULT;
        }
        return pipe_write_buf(pipe, kbuf, chunk, (vm->fds[fd].flags & EL0_O_NONBLOCK) != 0);
    }
    if (kind == EL0_FD_EVENTFD) {
        if (count < sizeof(uint64_t)) {
            return -EL0_EINVAL;
        }
        uint64_t add = 0;
        if (el0_copy_from_user(vm, &add, ubuf, sizeof(add)) < 0) {
            return -EL0_EFAULT;
        }
        if (add == ~0ULL) {
            return -EL0_EINVAL;
        }
        el0_eventfd_t *ef = (el0_eventfd_t *)vm->fds[fd].priv;
        if (ef->val > (~0ULL - 1ULL) - add) {
            return -EL0_EAGAIN;
        }
        ef->val += add;
        return (int64_t)sizeof(uint64_t);
    }
    if (kind == EL0_FD_VFS_FILE || kind == EL0_FD_MEMFD) {
        if ((vm->fds[fd].flags & EL0_O_ACCMODE) == EL0_O_RDONLY) {
            return -EL0_EBADF;
        }
        if (count == 0) {
            return 0;
        }
        if ((vm->fds[fd].flags & EL0_O_APPEND) != 0) {
            uint32_t sz = 0;
            if (arm64_vfs_stat(vm->fds[fd].path, &sz, NULL) == 0) {
                vm->fds[fd].offset = (uint64_t)sz;
            }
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
            int64_t w = arm64_vfs_pwrite(vm->fds[fd].path, vm->fds[fd].offset, kbuf, chunk);
            if (w < 0) {
                return (done > 0) ? (int64_t)done : w;
            }
            vm->fds[fd].offset += (uint64_t)w;
            done += (size_t)w;
        }
        return (int64_t)done;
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
    if (kind == EL0_FD_VFS_DIR) {
        return -EL0_EISDIR;
    }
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
    if (kind == EL0_FD_PIPE_READ || (kind == EL0_FD_SOCKET && vm->fds[fd].priv)) {
        el0_pipe_t *pipe = NULL;
        if (kind == EL0_FD_PIPE_READ) {
            pipe = (el0_pipe_t *)vm->fds[fd].priv;
        } else {
            el0_socket_t *sk = (el0_socket_t *)vm->fds[fd].priv;
            if (sk->domain == EL0_AF_INET) {
                return inet_socket_recv(vm, fd, sk, ubuf, count, 0, 0ULL, 0ULL);
            }
            if (!sk->connected) {
                return -EL0_ENOTCONN;
            }
            if (sk->shutdown_rd) {
                return 0;
            }
            pipe = sk->rx;
        }
        uint8_t kbuf[256];
        size_t chunk = (count > sizeof(kbuf)) ? sizeof(kbuf) : count;
        int64_t r = pipe_read_buf(pipe, kbuf, chunk, (vm->fds[fd].flags & EL0_O_NONBLOCK) != 0);
        if (r > 0 && el0_copy_to_user(vm, ubuf, kbuf, (size_t)r) < 0) {
            return -EL0_EFAULT;
        }
        return r;
    }
    if (kind == EL0_FD_EVENTFD) {
        if (count < sizeof(uint64_t)) {
            return -EL0_EINVAL;
        }
        el0_eventfd_t *ef = (el0_eventfd_t *)vm->fds[fd].priv;
        if (ef->val == 0ULL) {
            return -EL0_EAGAIN;
        }
        uint64_t out = ef->semaphore ? 1ULL : ef->val;
        if (el0_copy_to_user(vm, ubuf, &out, sizeof(out)) < 0) {
            return -EL0_EFAULT;
        }
        if (ef->semaphore) {
            ef->val -= 1ULL;
        } else {
            ef->val = 0ULL;
        }
        return (int64_t)sizeof(uint64_t);
    }
    if (kind == EL0_FD_VFS_FILE || kind == EL0_FD_MEMFD) {
        if ((vm->fds[fd].flags & EL0_O_ACCMODE) == EL0_O_WRONLY) {
            return -EL0_EBADF;
        }
        char kbuf[256];
        size_t done = 0;
        while (done < count) {
            size_t chunk = count - done;
            if (chunk > sizeof(kbuf)) {
                chunk = sizeof(kbuf);
            }
            int64_t r = arm64_vfs_pread(vm->fds[fd].path, vm->fds[fd].offset, kbuf, chunk);
            if (r < 0) {
                return (done > 0) ? (int64_t)done : r;
            }
            if (r == 0) {
                break;
            }
            if (el0_copy_to_user(vm, ubuf + done, kbuf, (size_t)r) < 0) {
                return (done > 0) ? (int64_t)done : -EL0_EFAULT;
            }
            vm->fds[fd].offset += (uint64_t)r;
            done += (size_t)r;
            if ((size_t)r < chunk) {
                break;
            }
        }
        return (int64_t)done;
    }
    if (kind == EL0_FD_GFX && vm->fds[fd].priv) {
        if (count < sizeof(arctian_gfx_event_t)) {
            return -EL0_EINVAL;
        }
        el0_gfx_fd_t *gh = (el0_gfx_fd_t *)vm->fds[fd].priv;
        arctian_gfx_event_t evs[16];
        size_t max_ev = count / sizeof(arctian_gfx_event_t);
        if (max_ev > 16U) max_ev = 16U;
        int64_t n_ev = arm64_gfx_win_read_events(gh->win_id, evs, max_ev,
                                                 (vm->fds[fd].flags & EL0_O_NONBLOCK) != 0);
        if (n_ev <= 0) return n_ev;
        size_t bytes = (size_t)n_ev * sizeof(arctian_gfx_event_t);
        if (el0_copy_to_user(vm, ubuf, evs, bytes) < 0) {
            return -EL0_EFAULT;
        }
        return (int64_t)bytes;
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

static int64_t sys_readv(el0_vm_t *vm, int fd, uint64_t uiov, int iovcnt) {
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
        int64_t r = sys_read_fd(vm, fd, iov.iov_base, (size_t)iov.iov_len);
        if (r < 0) {
            return (total > 0) ? total : r;
        }
        total += r;
        if ((uint64_t)r < iov.iov_len) {
            break;
        }
    }
    return total;
}

static int64_t sys_pread64(el0_vm_t *vm, int fd, uint64_t ubuf, size_t count, int64_t offset) {
    if (offset < 0) return -EL0_EINVAL;
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) return -EL0_EBADF;
    if (vm->fds[fd].kind != EL0_FD_VFS_FILE && vm->fds[fd].kind != EL0_FD_MEMFD) {
        return -EL0_ESPIPE;
    }
    if ((vm->fds[fd].flags & EL0_O_ACCMODE) == EL0_O_WRONLY) return -EL0_EBADF;
    char kbuf[256];
    size_t done = 0;
    while (done < count) {
        size_t chunk = count - done;
        if (chunk > sizeof(kbuf)) chunk = sizeof(kbuf);
        int64_t r = arm64_vfs_pread(vm->fds[fd].path, (uint64_t)offset + done, kbuf, chunk);
        if (r < 0) return (done > 0) ? (int64_t)done : r;
        if (r == 0) break;
        if (el0_copy_to_user(vm, ubuf + done, kbuf, (size_t)r) < 0) {
            return (done > 0) ? (int64_t)done : -EL0_EFAULT;
        }
        done += (size_t)r;
        if ((size_t)r < chunk) break;
    }
    return (int64_t)done;
}

static int64_t sys_pwrite64(el0_vm_t *vm, int fd, uint64_t ubuf, size_t count, int64_t offset) {
    if (offset < 0) return -EL0_EINVAL;
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) return -EL0_EBADF;
    if (vm->fds[fd].kind != EL0_FD_VFS_FILE && vm->fds[fd].kind != EL0_FD_MEMFD) {
        return -EL0_ESPIPE;
    }
    if ((vm->fds[fd].flags & EL0_O_ACCMODE) == EL0_O_RDONLY) return -EL0_EBADF;
    char kbuf[256];
    size_t done = 0;
    while (done < count) {
        size_t chunk = count - done;
        if (chunk > sizeof(kbuf)) chunk = sizeof(kbuf);
        if (el0_copy_from_user(vm, kbuf, ubuf + done, chunk) < 0) {
            return (done > 0) ? (int64_t)done : -EL0_EFAULT;
        }
        int64_t w = arm64_vfs_pwrite(vm->fds[fd].path, (uint64_t)offset + done, kbuf, chunk);
        if (w < 0) return (done > 0) ? (int64_t)done : w;
        done += (size_t)w;
    }
    return (int64_t)done;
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
    (void)mode;
    char path[256];
    int is_empty = 0;
    int rrc = vm_resolve_path(vm, dirfd, upath, path, sizeof(path), &is_empty);
    if (rrc < 0) {
        return rrc;
    }
    if (is_empty) {
        return -EL0_ENOENT;
    }

    int free_fd = alloc_fd_from(vm, 3);
    if (free_fd < 0) {
        return free_fd;
    }

    el0_fd_kind_t dev_kind = lookup_dev_path(path);
    if (dev_kind != EL0_FD_NONE) {
        if ((flags & EL0_O_DIRECTORY) != 0) {
            return -EL0_ENOTDIR;
        }
        vm->fds[free_fd].kind     = dev_kind;
        vm->fds[free_fd].flags    = flags & ~EL0_O_CLOEXEC;
        vm->fds[free_fd].fd_flags = (flags & EL0_O_CLOEXEC) ? EL0_FD_CLOEXEC : 0;
        vm->fds[free_fd].offset   = 0;
        vm->fds[free_fd].path[0]  = '\0';
        vm->fds[free_fd].priv     = NULL;
        return free_fd;
    }

    uint32_t sz = 0;
    int is_dir = 0;
    if (arm64_vfs_stat(path, &sz, &is_dir) == 0 && is_dir) {
        if ((flags & EL0_O_ACCMODE) != EL0_O_RDONLY && (flags & EL0_O_PATH) == 0) {
            return -EL0_EISDIR;
        }
        vm->fds[free_fd].kind     = EL0_FD_VFS_DIR;
        vm->fds[free_fd].flags    = flags & ~EL0_O_CLOEXEC;
        vm->fds[free_fd].fd_flags = (flags & EL0_O_CLOEXEC) ? EL0_FD_CLOEXEC : 0;
        vm->fds[free_fd].offset   = 0;
        kstrncpy_safe(vm->fds[free_fd].path, path, sizeof(vm->fds[free_fd].path));
        vm->fds[free_fd].priv     = NULL;
        return free_fd;
    }

    if ((flags & EL0_O_DIRECTORY) != 0) {
        /* If file exists, ENOTDIR; otherwise ENOENT */
        return (arm64_vfs_stat(path, &sz, &is_dir) == 0) ? -EL0_ENOTDIR : -EL0_ENOENT;
    }

    char norm[128];
    int rc = arm64_vfs_open_file(path, flags, norm, sizeof(norm));
    if (rc < 0) {
        return rc;
    }

    uint64_t init_off = 0;
    if ((flags & EL0_O_APPEND) != 0) {
        if (arm64_vfs_stat(norm, &sz, NULL) == 0) {
            init_off = (uint64_t)sz;
        }
    }

    vm->fds[free_fd].kind     = EL0_FD_VFS_FILE;
    vm->fds[free_fd].flags    = flags & ~EL0_O_CLOEXEC;
    vm->fds[free_fd].fd_flags = (flags & EL0_O_CLOEXEC) ? EL0_FD_CLOEXEC : 0;
    vm->fds[free_fd].offset   = init_off;
    kstrncpy_safe(vm->fds[free_fd].path, norm, sizeof(vm->fds[free_fd].path));
    vm->fds[free_fd].priv     = NULL;
    return free_fd;
}

static int64_t sys_close(el0_vm_t *vm, int fd) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    close_fd_slot(vm, fd);
    return 0;
}

static int64_t dup_fd_into(el0_vm_t *vm, int oldfd, int newfd, int cloexec) {
    if (oldfd < 0 || oldfd >= EL0_MAX_FDS || vm->fds[oldfd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (newfd < 0 || newfd >= EL0_MAX_FDS) {
        return -EL0_EBADF;
    }
    if (vm->fds[newfd].kind != EL0_FD_NONE) {
        close_fd_slot(vm, newfd);
    }
    vm->fds[newfd] = vm->fds[oldfd];
    vm->fds[newfd].fd_flags = cloexec ? EL0_FD_CLOEXEC : 0;
    retain_fd_priv(&vm->fds[newfd]);
    return newfd;
}

static int64_t sys_dup(el0_vm_t *vm, int oldfd) {
    if (oldfd < 0 || oldfd >= EL0_MAX_FDS || vm->fds[oldfd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    int newfd = alloc_fd_from(vm, 0);
    if (newfd < 0) {
        return newfd;
    }
    return dup_fd_into(vm, oldfd, newfd, 0);
}

static int64_t sys_dup3(el0_vm_t *vm, int oldfd, int newfd, int flags) {
    if (oldfd == newfd) {
        return -EL0_EINVAL;
    }
    if ((flags & ~EL0_O_CLOEXEC) != 0) {
        return -EL0_EINVAL;
    }
    return dup_fd_into(vm, oldfd, newfd, (flags & EL0_O_CLOEXEC) != 0);
}

static int64_t sys_fcntl(el0_vm_t *vm, int fd, int cmd, uint64_t arg) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    switch (cmd) {
        case EL0_F_DUPFD:
        case EL0_F_DUPFD_CLOEXEC: {
            int min_fd = (int)arg;
            if (min_fd < 0 || min_fd >= EL0_MAX_FDS) {
                return -EL0_EINVAL;
            }
            int newfd = alloc_fd_from(vm, min_fd);
            if (newfd < 0) {
                return newfd;
            }
            return dup_fd_into(vm, fd, newfd, cmd == EL0_F_DUPFD_CLOEXEC);
        }
        case EL0_F_GETFD:
            return vm->fds[fd].fd_flags;
        case EL0_F_SETFD:
            vm->fds[fd].fd_flags = (int)(arg & EL0_FD_CLOEXEC);
            return 0;
        case EL0_F_GETFL:
            return vm->fds[fd].flags;
        case EL0_F_SETFL: {
            int mask = EL0_O_APPEND | EL0_O_NONBLOCK;
            vm->fds[fd].flags = (vm->fds[fd].flags & ~mask) | ((int)arg & mask);
            return 0;
        }
        case EL0_F_ADD_SEALS: {
            if (vm->fds[fd].kind != EL0_FD_MEMFD || !vm->fds[fd].priv) {
                return -EL0_EINVAL;
            }
            el0_memfd_t *mf = (el0_memfd_t *)vm->fds[fd].priv;
            mf->seals |= (uint32_t)arg;
            return 0;
        }
        case EL0_F_GET_SEALS: {
            if (vm->fds[fd].kind != EL0_FD_MEMFD || !vm->fds[fd].priv) {
                return -EL0_EINVAL;
            }
            el0_memfd_t *mf = (el0_memfd_t *)vm->fds[fd].priv;
            return (int64_t)mf->seals;
        }
        default:
            return -EL0_EINVAL;
    }
}

static void fill_chr_stat(el0_stat_t *st, uint64_t ino) {
    kmemset(st, 0, sizeof(*st));
    st->st_dev     = 1;
    st->st_ino     = ino;
    st->st_mode    = 0020666U; /* S_IFCHR | 0666 */
    st->st_nlink   = 1;
    st->st_blksize = 4096;
}

static void fill_vfs_stat(el0_stat_t *st, uint64_t ino, uint32_t size, int is_dir) {
    kmemset(st, 0, sizeof(*st));
    st->st_dev     = 2;
    st->st_ino     = ino;
    st->st_mode    = is_dir ? 0040755U : 0100644U;
    st->st_nlink   = 1;
    st->st_size    = (int64_t)size;
    st->st_blksize = 4096;
    st->st_blocks  = (int64_t)(((uint64_t)size + 511ULL) / 512ULL);
}

static void fill_pipe_stat(el0_stat_t *st, uint64_t ino, uint32_t mode) {
    kmemset(st, 0, sizeof(*st));
    st->st_dev     = 3;
    st->st_ino     = ino;
    st->st_mode    = mode;
    st->st_nlink   = 1;
    st->st_blksize = 4096;
}

static int stat_fd_internal(el0_vm_t *vm, int fd, el0_stat_t *st) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    el0_fd_kind_t kind = vm->fds[fd].kind;
    if (kind == EL0_FD_VFS_FILE || kind == EL0_FD_VFS_DIR || kind == EL0_FD_MEMFD) {
        uint32_t sz = 0;
        int is_dir = 0;
        int rc = arm64_vfs_stat(vm->fds[fd].path, &sz, &is_dir);
        if (rc < 0) {
            return rc;
        }
        fill_vfs_stat(st, (uint64_t)(fd + 100), sz, is_dir);
    } else if (kind == EL0_FD_PIPE_READ || kind == EL0_FD_PIPE_WRITE) {
        fill_pipe_stat(st, (uint64_t)(fd + 200), 0010600U); /* S_IFIFO | 0600 */
    } else if (kind == EL0_FD_SOCKET) {
        fill_pipe_stat(st, (uint64_t)(fd + 300), 0140777U); /* S_IFSOCK | 0777 */
    } else {
        fill_chr_stat(st, (uint64_t)(fd + 1));
    }
    return 0;
}

static int64_t sys_fstat(el0_vm_t *vm, int fd, uint64_t ustat) {
    el0_stat_t st;
    int rc = stat_fd_internal(vm, fd, &st);
    if (rc < 0) {
        return rc;
    }
    return el0_copy_to_user(vm, ustat, &st, sizeof(st));
}

static int64_t sys_newfstatat(el0_vm_t *vm, int dirfd, uint64_t upath, uint64_t ustat, int flags) {
    char path[256];
    int is_empty = 0;
    int rrc = vm_resolve_path(vm, dirfd, upath, path, sizeof(path), &is_empty);
    if (rrc < 0) {
        return rrc;
    }
    if ((flags & EL0_AT_EMPTY_PATH) != 0 && is_empty) {
        return sys_fstat(vm, dirfd, ustat);
    }
    if (is_empty) {
        return -EL0_ENOENT;
    }

    el0_stat_t st;
    if (lookup_dev_path(path) != EL0_FD_NONE) {
        fill_chr_stat(&st, 10);
        return el0_copy_to_user(vm, ustat, &st, sizeof(st));
    }
    uint32_t sz = 0;
    int is_dir = 0;
    int rc = arm64_vfs_stat(path, &sz, &is_dir);
    if (rc < 0) {
        return rc;
    }
    fill_vfs_stat(&st, 100, sz, is_dir);
    return el0_copy_to_user(vm, ustat, &st, sizeof(st));
}

static int64_t sys_statx(el0_vm_t *vm, int dirfd, uint64_t upath, int flags,
                         unsigned int mask, uint64_t ustatx) {
    (void)mask;
    el0_stat_t st;
    char path[256];
    int is_empty = 0;
    int rrc = vm_resolve_path(vm, dirfd, upath, path, sizeof(path), &is_empty);
    if (rrc < 0) {
        return rrc;
    }
    if ((flags & EL0_AT_EMPTY_PATH) != 0 && is_empty) {
        int rc = stat_fd_internal(vm, dirfd, &st);
        if (rc < 0) return rc;
    } else if (is_empty) {
        return -EL0_ENOENT;
    } else if (lookup_dev_path(path) != EL0_FD_NONE) {
        fill_chr_stat(&st, 10);
    } else {
        uint32_t sz = 0;
        int is_dir = 0;
        int rc = arm64_vfs_stat(path, &sz, &is_dir);
        if (rc < 0) return rc;
        fill_vfs_stat(&st, 100, sz, is_dir);
    }

    el0_statx_t sx;
    kmemset(&sx, 0, sizeof(sx));
    sx.stx_mask      = 0x07FFU; /* STATX_BASIC_STATS */
    sx.stx_blksize   = (uint32_t)st.st_blksize;
    sx.stx_nlink     = st.st_nlink;
    sx.stx_uid       = st.st_uid;
    sx.stx_gid       = st.st_gid;
    sx.stx_mode      = (uint16_t)st.st_mode;
    sx.stx_ino       = st.st_ino;
    sx.stx_size      = (uint64_t)st.st_size;
    sx.stx_blocks    = (uint64_t)st.st_blocks;
    sx.stx_dev_major = (uint32_t)st.st_dev;
    return el0_copy_to_user(vm, ustatx, &sx, sizeof(sx));
}

static int64_t sys_unlinkat(el0_vm_t *vm, int dirfd, uint64_t upath, int flags) {
    char path[256];
    int is_empty = 0;
    int rrc = vm_resolve_path(vm, dirfd, upath, path, sizeof(path), &is_empty);
    if (rrc < 0) {
        return rrc;
    }
    if (is_empty) {
        return -EL0_ENOENT;
    }
    if (lookup_dev_path(path) != EL0_FD_NONE) {
        return -EL0_EPERM;
    }
    return arm64_vfs_unlink(path, flags);
}

static int64_t sys_mkdirat(el0_vm_t *vm, int dirfd, uint64_t upath, int mode) {
    (void)mode;
    char path[256];
    int is_empty = 0;
    int rrc = vm_resolve_path(vm, dirfd, upath, path, sizeof(path), &is_empty);
    if (rrc < 0) {
        return rrc;
    }
    if (is_empty) {
        return -EL0_ENOENT;
    }
    return arm64_vfs_mkdir(path);
}

static int64_t sys_renameat2(el0_vm_t *vm, int olddirfd, uint64_t uold,
                             int newdirfd, uint64_t unew, unsigned int flags) {
    char oldpath[256], newpath[256];
    int e1 = 0, e2 = 0;
    int r1 = vm_resolve_path(vm, olddirfd, uold, oldpath, sizeof(oldpath), &e1);
    if (r1 < 0) return r1;
    int r2 = vm_resolve_path(vm, newdirfd, unew, newpath, sizeof(newpath), &e2);
    if (r2 < 0) return r2;
    if (e1 || e2) return -EL0_ENOENT;

    if ((flags & 1U /* RENAME_NOREPLACE */) != 0U) {
        if (arm64_vfs_stat(newpath, NULL, NULL) == 0) {
            return -EL0_EEXIST;
        }
    }
    return arm64_vfs_rename(oldpath, newpath);
}

static int64_t sys_readlinkat(el0_vm_t *vm, int dirfd, uint64_t upath, uint64_t ubuf, size_t bufsiz) {
    char path[256];
    int is_empty = 0;
    int rrc = vm_resolve_path(vm, dirfd, upath, path, sizeof(path), &is_empty);
    if (rrc < 0) return rrc;
    if (is_empty) return -EL0_ENOENT;
    if (bufsiz == 0) return -EL0_EINVAL;

    if (kstrcmp(path, "/proc/self/exe") == 0) {
        const char *exe = vm->exec_path[0] ? vm->exec_path : "/bin/el0";
        size_t len = kstrlen(exe);
        size_t copy = (len < bufsiz) ? len : bufsiz;
        if (el0_copy_to_user(vm, ubuf, exe, copy) < 0) {
            return -EL0_EFAULT;
        }
        return (int64_t)copy;
    }
    if (arm64_vfs_stat(path, NULL, NULL) == 0) {
        return -EL0_EINVAL;
    }
    return -EL0_ENOENT;
}

static int64_t sys_faccessat(el0_vm_t *vm, int dirfd, uint64_t upath, int mode, int flags) {
    (void)mode;
    (void)flags;
    char path[256];
    int is_empty = 0;
    int rrc = vm_resolve_path(vm, dirfd, upath, path, sizeof(path), &is_empty);
    if (rrc < 0) return rrc;
    if (is_empty) return -EL0_ENOENT;
    if (lookup_dev_path(path) != EL0_FD_NONE) {
        return 0;
    }
    return arm64_vfs_stat(path, NULL, NULL);
}

static int64_t sys_getcwd(el0_vm_t *vm, uint64_t ubuf, size_t size) {
    if (ubuf == 0ULL || size == 0) {
        return -EL0_EINVAL;
    }
    size_t need = kstrlen(vm->cwd) + 1U;
    if (need > size) {
        return -EL0_ERANGE;
    }
    if (el0_copy_to_user(vm, ubuf, vm->cwd, need) < 0) {
        return -EL0_EFAULT;
    }
    return (int64_t)need;
}

static int64_t sys_chdir(el0_vm_t *vm, uint64_t upath) {
    char path[256];
    int is_empty = 0;
    int rrc = vm_resolve_path(vm, EL0_AT_FDCWD, upath, path, sizeof(path), &is_empty);
    if (rrc < 0) return rrc;
    if (is_empty) return -EL0_ENOENT;

    int is_dir = 0;
    int rc = arm64_vfs_stat(path, NULL, &is_dir);
    if (rc < 0) return rc;
    if (!is_dir) return -EL0_ENOTDIR;

    kstrncpy_safe(vm->cwd, path, sizeof(vm->cwd));
    return 0;
}

static int64_t sys_fchdir(el0_vm_t *vm, int fd) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (vm->fds[fd].kind != EL0_FD_VFS_DIR) {
        return -EL0_ENOTDIR;
    }
    kstrncpy_safe(vm->cwd, vm->fds[fd].path, sizeof(vm->cwd));
    return 0;
}

static int64_t sys_getdents64(el0_vm_t *vm, int fd, uint64_t udirp, size_t count) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (vm->fds[fd].kind != EL0_FD_VFS_DIR) {
        return -EL0_ENOTDIR;
    }
    size_t written = 0;
    for (;;) {
        uint64_t idx = vm->fds[fd].offset;
        char name[128];
        int child_is_dir = 0;
        if (idx == 0ULL) {
            kstrncpy_safe(name, ".", sizeof(name));
            child_is_dir = 1;
        } else if (idx == 1ULL) {
            kstrncpy_safe(name, "..", sizeof(name));
            child_is_dir = 1;
        } else {
            if (arm64_vfs_list_dir(vm->fds[fd].path, (int)(idx - 2ULL),
                                   name, sizeof(name), &child_is_dir) < 0) {
                break;
            }
        }
        size_t namelen = kstrlen(name) + 1U;
        size_t reclen = (19U + namelen + 7U) & ~7U;
        if (written + reclen > count) {
            if (written == 0) {
                return -EL0_EINVAL;
            }
            break;
        }

        uint8_t rec[160];
        if (reclen > sizeof(rec)) {
            break;
        }
        kmemset(rec, 0, reclen);
        uint64_t ino = idx + 100ULL;
        int64_t  off = (int64_t)(idx + 1ULL);
        uint16_t rl  = (uint16_t)reclen;
        uint8_t  dt  = child_is_dir ? 4U /* DT_DIR */ : 8U /* DT_REG */;
        kmemcpy(rec + 0,  &ino, sizeof(ino));
        kmemcpy(rec + 8,  &off, sizeof(off));
        kmemcpy(rec + 16, &rl,  sizeof(rl));
        rec[18] = dt;
        kmemcpy(rec + 19, name, namelen);

        if (el0_copy_to_user(vm, udirp + written, rec, reclen) < 0) {
            return (written > 0) ? (int64_t)written : -EL0_EFAULT;
        }
        written += reclen;
        vm->fds[fd].offset = idx + 1ULL;
    }
    return (int64_t)written;
}

static int64_t sys_ftruncate(el0_vm_t *vm, int fd, int64_t length) {
    if (length < 0) return -EL0_EINVAL;
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (vm->fds[fd].kind != EL0_FD_VFS_FILE && vm->fds[fd].kind != EL0_FD_MEMFD) {
        return -EL0_EINVAL;
    }
    if ((vm->fds[fd].flags & EL0_O_ACCMODE) == EL0_O_RDONLY) {
        return -EL0_EINVAL;
    }
    return arm64_vfs_truncate(vm->fds[fd].path, (uint32_t)length);
}

static int64_t sys_fallocate(el0_vm_t *vm, int fd, int mode, int64_t offset, int64_t len) {
    (void)mode;
    if (offset < 0 || len <= 0) return -EL0_EINVAL;
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (vm->fds[fd].kind != EL0_FD_VFS_FILE && vm->fds[fd].kind != EL0_FD_MEMFD) {
        return -EL0_EINVAL;
    }
    uint32_t cur_sz = 0;
    int rc = arm64_vfs_stat(vm->fds[fd].path, &cur_sz, NULL);
    if (rc < 0) return rc;
    uint64_t end = (uint64_t)offset + (uint64_t)len;
    if (end > 0x10000000ULL) return -EL0_ENOSPC;
    if (end > (uint64_t)cur_sz) {
        return arm64_vfs_truncate(vm->fds[fd].path, (uint32_t)end);
    }
    return 0;
}

static int64_t sys_memfd_create(el0_vm_t *vm, uint64_t uname, unsigned int flags) {
    char name[64];
    if (el0_copy_str_from_user(vm, name, uname, sizeof(name)) < 0) {
        return -EL0_EFAULT;
    }
    if ((flags & ~(EL0_MFD_CLOEXEC | EL0_MFD_ALLOW_SEALING)) != 0U) {
        return -EL0_EINVAL;
    }

    int fd = alloc_fd_from(vm, 3);
    if (fd < 0) {
        return fd;
    }

    arm64_vfs_ensure_dir("/tmp");

    char mpath[128];
    uint32_t id = vm->next_memfd_id++;
    /* Build "/tmp/.memfd_<id>" without snprintf */
    const char *pfx = "/tmp/.memfd_";
    size_t pos = 0;
    while (pfx[pos]) {
        mpath[pos] = pfx[pos];
        pos++;
    }
    char digits[16];
    int dlen = 0;
    uint32_t tmp = id;
    do {
        digits[dlen++] = (char)('0' + (tmp % 10U));
        tmp /= 10U;
    } while (tmp > 0U && dlen < (int)sizeof(digits));
    while (dlen > 0) {
        mpath[pos++] = digits[--dlen];
    }
    mpath[pos] = '\0';

    char norm[128];
    int rc = arm64_vfs_open_file(mpath, EL0_O_CREAT | EL0_O_RDWR | EL0_O_TRUNC, norm, sizeof(norm));
    if (rc < 0) {
        return rc;
    }

    el0_memfd_t *mf = (el0_memfd_t *)kcalloc(1, sizeof(el0_memfd_t));
    if (!mf) {
        arm64_vfs_unlink(norm, 0);
        return -EL0_ENOMEM;
    }
    mf->refs  = 1;
    mf->seals = (flags & EL0_MFD_ALLOW_SEALING) ? 0U : 1U;
    kstrncpy_safe(mf->path, norm, sizeof(mf->path));

    vm->fds[fd].kind     = EL0_FD_MEMFD;
    vm->fds[fd].flags    = EL0_O_RDWR;
    vm->fds[fd].fd_flags = (flags & EL0_MFD_CLOEXEC) ? EL0_FD_CLOEXEC : 0;
    vm->fds[fd].offset   = 0;
    kstrncpy_safe(vm->fds[fd].path, norm, sizeof(vm->fds[fd].path));
    vm->fds[fd].priv     = mf;
    return fd;
}

static int64_t sys_pipe2(el0_vm_t *vm, uint64_t upipefd, int flags) {
    if ((flags & ~(EL0_O_CLOEXEC | EL0_O_NONBLOCK)) != 0) {
        return -EL0_EINVAL;
    }
    int rfd = alloc_fd_from(vm, 3);
    if (rfd < 0) return rfd;
    vm->fds[rfd].kind = EL0_FD_PIPE_READ;
    int wfd = alloc_fd_from(vm, rfd + 1);
    if (wfd < 0) {
        vm->fds[rfd].kind = EL0_FD_NONE;
        return wfd;
    }

    el0_pipe_t *p = (el0_pipe_t *)kcalloc(1, sizeof(el0_pipe_t));
    if (!p) {
        vm->fds[rfd].kind = EL0_FD_NONE;
        return -EL0_ENOMEM;
    }
    p->readers = 1;
    p->writers = 1;

    int32_t pair[2] = { rfd, wfd };
    if (el0_copy_to_user(vm, upipefd, pair, sizeof(pair)) < 0) {
        vm->fds[rfd].kind = EL0_FD_NONE;
        kfree(p);
        return -EL0_EFAULT;
    }

    int st_flags = (flags & EL0_O_NONBLOCK);
    int fd_flags = (flags & EL0_O_CLOEXEC) ? EL0_FD_CLOEXEC : 0;

    vm->fds[rfd].kind     = EL0_FD_PIPE_READ;
    vm->fds[rfd].flags    = EL0_O_RDONLY | st_flags;
    vm->fds[rfd].fd_flags = fd_flags;
    vm->fds[rfd].priv     = p;

    vm->fds[wfd].kind     = EL0_FD_PIPE_WRITE;
    vm->fds[wfd].flags    = EL0_O_WRONLY | st_flags;
    vm->fds[wfd].fd_flags = fd_flags;
    vm->fds[wfd].priv     = p;
    return 0;
}

static int64_t sys_lseek(el0_vm_t *vm, int fd, int64_t offset, int whence) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (vm->fds[fd].kind != EL0_FD_VFS_FILE && vm->fds[fd].kind != EL0_FD_MEMFD) {
        return -EL0_ESPIPE;
    }
    uint32_t sz = 0;
    int rc = arm64_vfs_stat(vm->fds[fd].path, &sz, NULL);
    if (rc < 0) {
        return rc;
    }
    int64_t base = 0;
    switch (whence) {
        case EL0_SEEK_SET: base = 0; break;
        case EL0_SEEK_CUR: base = (int64_t)vm->fds[fd].offset; break;
        case EL0_SEEK_END: base = (int64_t)sz; break;
        default: return -EL0_EINVAL;
    }
    int64_t next = base + offset;
    if (next < 0) {
        return -EL0_EINVAL;
    }
    vm->fds[fd].offset = (uint64_t)next;
    return next;
}

static int64_t sys_brk(el0_vm_t *vm, uint64_t addr) {
    if (addr == 0ULL) {
        return (int64_t)vm->brk_cur;
    }
    if (addr < vm->brk_start || addr > vm->brk_limit) {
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
    if (len == 0ULL) {
        return -EL0_EINVAL;
    }
    int is_anon = (flags & EL0_MAP_ANONYMOUS) != 0;
    const char *file_path = NULL;
    uint64_t gfx_pa    = 0ULL;
    uint64_t gfx_bytes = 0ULL;
    int      is_gfx    = 0;
    if (!is_anon) {
        if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
            return -EL0_EBADF;
        }
        if (off < 0 || ((uint64_t)off & PAGE_MASK) != 0ULL) {
            return -EL0_EINVAL;
        }
        if (vm->fds[fd].kind == EL0_FD_GFX && vm->fds[fd].priv) {
            el0_gfx_fd_t *gh = (el0_gfx_fd_t *)vm->fds[fd].priv;
            if (arm64_gfx_win_mmap_info(gh->win_id, &gfx_pa, &gfx_bytes) < 0) {
                return -EL0_EBADF;
            }
            is_gfx = 1;
        } else if (vm->fds[fd].kind == EL0_FD_VFS_FILE || vm->fds[fd].kind == EL0_FD_MEMFD) {
            file_path = vm->fds[fd].path;
        } else {
            return -EL0_EBADF;
        }
    }

    uint64_t aligned_len = align_up_4k(len);
    if (is_gfx) {
        if ((uint64_t)off >= gfx_bytes || aligned_len > gfx_bytes - (uint64_t)off) {
            return -EL0_EINVAL;
        }
    }
    uint64_t base = 0ULL;
    int is_fixed = (flags & EL0_MAP_FIXED) != 0;
    if (is_fixed) {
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
    int accessible = (prot & (EL0_PROT_READ | EL0_PROT_WRITE | EL0_PROT_EXEC)) != 0;

    for (uint64_t off_va = 0; off_va < aligned_len; off_va += PAGE_SIZE) {
        if (is_gfx) {
            if (!vm_map_shared_page(vm, base + off_va, gfx_pa + (uint64_t)off + off_va,
                                    writable, executable, accessible)) {
                return -EL0_ENOMEM;
            }
            continue;
        }
        void *pa = vm_map_user_page_opts(vm, base + off_va, writable, executable, accessible, is_fixed);
        if (!pa) {
            return -EL0_ENOMEM;
        }
        if (file_path && off_va < len) {
            size_t to_read = (len - off_va < PAGE_SIZE) ? (size_t)(len - off_va) : (size_t)PAGE_SIZE;
            int64_t r = arm64_vfs_pread(file_path, (uint64_t)off + off_va, pa, to_read);
            if (r < 0) {
                return r;
            }
            if (executable) {
                dcache_clean_inv(pa, PAGE_SIZE);
            }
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
        if (slot && (*slot & 3ULL) == PAGE_DESC_PAGE &&
            ((*slot & PAGE_SW_USER) != 0ULL || (*slot & PAGE_SW_SHARED) != 0ULL)) {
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
    int accessible = (prot & (EL0_PROT_READ | EL0_PROT_WRITE | EL0_PROT_EXEC)) != 0;

    for (uint64_t off_va = 0; off_va < aligned_len; off_va += PAGE_SIZE) {
        uint64_t *slot = vm_get_or_create_l3_slot(vm, addr + off_va, 0);
        if (!slot || (*slot & 3ULL) != PAGE_DESC_PAGE ||
            ((*slot & PAGE_SW_USER) == 0ULL && (*slot & PAGE_SW_SHARED) == 0ULL)) {
            continue;
        }
        uint64_t pa = *slot & PAGE_PA_MASK;
        uint64_t sw = *slot & PAGE_SW_SHARED;
        *slot = pa | build_user_pte_attrs(writable, executable, accessible) | sw;
        if (executable) {
            dcache_clean_inv((const void *)(uintptr_t)pa, PAGE_SIZE);
        }
    }
    tlb_flush_all();
    return 0;
}

static int64_t sys_madvise(el0_vm_t *vm, uint64_t addr, uint64_t len, int advice) {
    if ((addr & PAGE_MASK) != 0ULL) {
        return -EL0_EINVAL;
    }
    if (len == 0ULL) {
        return 0;
    }
    if (advice == EL0_MADV_DONTNEED || advice == EL0_MADV_FREE) {
        uint64_t aligned_len = align_up_4k(len);
        for (uint64_t off_va = 0; off_va < aligned_len; off_va += PAGE_SIZE) {
            uint64_t *slot = vm_get_or_create_l3_slot(vm, addr + off_va, 0);
            if (slot && (*slot & 3ULL) == PAGE_DESC_PAGE &&
                (*slot & PAGE_SW_USER) != 0ULL && (*slot & PAGE_SW_SHARED) == 0ULL &&
                (*slot & PAGE_AP_MASK) == PAGE_AP_EL0_RW) {
                kmemset((void *)(uintptr_t)(*slot & PAGE_PA_MASK), 0, PAGE_SIZE);
            }
        }
    }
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

static int64_t sys_clock_getres(el0_vm_t *vm, int clk_id, uint64_t ures) {
    (void)clk_id;
    if (ures == 0ULL) {
        return 0;
    }
    uint64_t freq = timer_freq();
    if (freq == 0ULL) {
        freq = 54000000ULL;
    }
    int64_t ns = (int64_t)(1000000000ULL / freq);
    if (ns <= 0) ns = 1;
    el0_timespec_t ts = { 0, ns };
    return el0_copy_to_user(vm, ures, &ts, sizeof(ts));
}

/* --- EL0 Thread Scheduler, Timer Preemption, Nanosleep & Futex --- */

static uint64_t g_el0_quantum_ticks = 0;

static uint64_t el0_clock_now_us(void) {
    uint64_t freq = timer_freq();
    if (freq == 0ULL) {
        freq = 54000000ULL;
    }
    uint64_t ticks = timer_ticks();
    return (ticks / freq) * 1000000ULL + ((ticks % freq) * 1000000ULL) / freq;
}

static void el0_timer_rearm(void) {
    uint64_t q = g_el0_quantum_ticks;
    if (q == 0ULL) {
        uint64_t freq = timer_freq();
        if (freq == 0ULL) {
            freq = 54000000ULL;
        }
        q = freq / 200ULL; /* 5 ms preemptive quantum */
        if (q < 1000ULL) {
            q = 1000ULL;
        }
        g_el0_quantum_ticks = q;
    }
    __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(q) : "memory");
    uint64_t ctl = 1ULL; /* ENABLE=1, IMASK=0 */
    __asm__ volatile("msr cntp_ctl_el0, %0" :: "r"(ctl) : "memory");
    isb();
}

static void el0_timer_start(void) {
    if (gic_get_num_irqs() > 30U) {
        gic_enable_irq(30U); /* Non-secure EL1 physical timer (PPI 14 -> IRQ 30) */
        el0_timer_rearm();
    }
}

static void el0_timer_stop(void) {
    __asm__ volatile("msr cntp_ctl_el0, xzr" ::: "memory");
    isb();
}

static inline el0_thread_t *vm_cur_thread(el0_vm_t *vm) {
    int idx = vm->current_thread;
    if (idx < 0 || idx >= EL0_MAX_THREADS) {
        idx = 0;
    }
    return &vm->threads[idx];
}

static el0_thread_t *vm_find_thread_by_tid(el0_vm_t *vm, int tid) {
    if (tid <= 0) {
        return NULL;
    }
    for (int i = 0; i < EL0_MAX_THREADS; i++) {
        if (vm->threads[i].used && !vm->threads[i].exited && vm->threads[i].tid == tid) {
            return &vm->threads[i];
        }
    }
    return NULL;
}

static int vm_active_thread_count(const el0_vm_t *vm) {
    int n = 0;
    for (int i = 0; i < EL0_MAX_THREADS; i++) {
        if (vm->threads[i].used && !vm->threads[i].exited) {
            n++;
        }
    }
    return n;
}

static int vm_has_other_runnable(const el0_vm_t *vm) {
    for (int i = 0; i < EL0_MAX_THREADS; i++) {
        if (i == vm->current_thread) {
            continue;
        }
        if (vm->threads[i].used && !vm->threads[i].exited &&
            vm->threads[i].sleep_reason == EL0_THREAD_RUNNABLE) {
            return 1;
        }
    }
    return 0;
}

static void el0_save_frame(el0_vm_t *vm, const pt_regs_arm64_t *regs) {
    int cur_idx = vm->current_thread;
    if (cur_idx < 0 || cur_idx >= EL0_MAX_THREADS) {
        return;
    }
    el0_thread_t *cur = &vm->threads[cur_idx];
    if (cur->used && !cur->exited) {
        cur->regs = *regs;
        cur->tpidr_el0 = regs->tpidr_el0;
        kmemcpy(cur->qregs, (const void *)(regs + 1), sizeof(cur->qregs));
    }
}

static void el0_load_frame(el0_vm_t *vm, pt_regs_arm64_t *regs, int next_idx) {
    el0_thread_t *nxt = &vm->threads[next_idx];
    *regs = nxt->regs;
    regs->tpidr_el0 = nxt->tpidr_el0;
    kmemcpy((void *)(regs + 1), nxt->qregs, sizeof(nxt->qregs));
    vm->current_thread = next_idx;
}

static void el0_wake_expired_threads(el0_vm_t *vm, uint64_t now_us) {
    for (int i = 0; i < EL0_MAX_THREADS; i++) {
        el0_thread_t *t = &vm->threads[i];
        if (!t->used || t->exited || t->sleep_reason == EL0_THREAD_RUNNABLE || !t->has_deadline) {
            continue;
        }
        if (now_us < t->wake_deadline_us) {
            continue;
        }
        if (t->sleep_reason == EL0_THREAD_NANOSLEEP) {
            int64_t rc = 0;
            if (t->nanosleep_urem != 0ULL) {
                el0_timespec_t zero = { 0, 0 };
                if (el0_copy_to_user(vm, t->nanosleep_urem, &zero, sizeof(zero)) < 0) {
                    rc = -EL0_EFAULT;
                }
            }
            t->regs.regs[0] = (uint64_t)rc;
            t->nanosleep_urem = 0ULL;
        } else if (t->sleep_reason == EL0_THREAD_FUTEX_WAIT) {
            t->futex_woken = 0;
            t->waiting_futex_uaddr = 0ULL;
            t->waiting_futex_pa = 0ULL;
            t->regs.regs[0] = (uint64_t)(int64_t)(-EL0_ETIMEDOUT);
        }
        t->has_deadline = 0;
        t->sleep_reason = EL0_THREAD_RUNNABLE;
    }
}

static int el0_pick_next_runnable(const el0_vm_t *vm, int include_cur) {
    int cur = vm->current_thread;
    for (int off = 1; off <= EL0_MAX_THREADS; off++) {
        int idx = (cur + off) % EL0_MAX_THREADS;
        if (!include_cur && idx == cur) {
            continue;
        }
        const el0_thread_t *t = &vm->threads[idx];
        if (t->used && !t->exited && t->sleep_reason == EL0_THREAD_RUNNABLE) {
            return idx;
        }
    }
    return -1;
}

static void el0_schedule_preempt(el0_vm_t *vm, pt_regs_arm64_t *regs) {
    int next_idx = el0_pick_next_runnable(vm, 0);
    if (next_idx < 0) {
        return;
    }
    el0_save_frame(vm, regs);
    el0_load_frame(vm, regs, next_idx);
}

static void el0_schedule_block(el0_vm_t *vm, pt_regs_arm64_t *regs) {
    el0_save_frame(vm, regs);

    for (;;) {
        el0_wake_expired_threads(vm, el0_clock_now_us());
        int next_idx = el0_pick_next_runnable(vm, 1);
        if (next_idx >= 0) {
            el0_load_frame(vm, regs, next_idx);
            return;
        }

        int any_deadline = 0;
        int fallback_idx = -1;
        for (int i = 0; i < EL0_MAX_THREADS; i++) {
            if (!vm->threads[i].used || vm->threads[i].exited) {
                continue;
            }
            if (fallback_idx < 0) {
                fallback_idx = i;
            }
            if (vm->threads[i].has_deadline) {
                any_deadline = 1;
                break;
            }
        }

        if (!any_deadline) {
            /* All remaining threads are blocked in untimed futex_wait: avoid kernel hang */
            if (fallback_idx < 0) {
                arm64_exit_el0(0);
            }
            el0_thread_t *fb = &vm->threads[fallback_idx];
            fb->sleep_reason = EL0_THREAD_RUNNABLE;
            fb->waiting_futex_uaddr = 0ULL;
            fb->waiting_futex_pa = 0ULL;
            fb->has_deadline = 0;
            fb->regs.regs[0] = (uint64_t)(int64_t)(-EL0_EAGAIN);
            el0_load_frame(vm, regs, fallback_idx);
            return;
        }

        arm64_net_coop_poll();
        udelay(200);
    }
}

static int64_t sys_nanosleep_thr(el0_vm_t *vm, pt_regs_arm64_t *regs,
                                 uint64_t ureq, uint64_t urem, int flags,
                                 int *skip_ret_write) {
    el0_timespec_t req;
    if (el0_copy_from_user(vm, &req, ureq, sizeof(req)) < 0) {
        return -EL0_EFAULT;
    }
    if (req.tv_sec < 0 || req.tv_nsec < 0 || req.tv_nsec >= 1000000000LL) {
        return -EL0_EINVAL;
    }
    uint64_t now_us = el0_clock_now_us();
    uint64_t target_us = 0ULL;
    uint64_t us = 0ULL;
    if ((flags & 1) != 0) {
        /* TIMER_ABSTIME */
        target_us = (uint64_t)req.tv_sec * 1000000ULL + (uint64_t)req.tv_nsec / 1000ULL;
        if (target_us <= now_us) {
            return 0;
        }
        us = target_us - now_us;
        urem = 0ULL;
    } else {
        us = (uint64_t)req.tv_sec * 1000000ULL + (uint64_t)req.tv_nsec / 1000ULL;
        if (us == 0ULL && req.tv_nsec > 0) {
            us = 1ULL;
        }
        target_us = now_us + us;
    }

    if (us > 0ULL && vm_active_thread_count(vm) > 1) {
        el0_thread_t *cur = vm_cur_thread(vm);
        cur->sleep_reason = EL0_THREAD_NANOSLEEP;
        cur->has_deadline = 1;
        cur->wake_deadline_us = target_us;
        cur->nanosleep_urem = urem;
        *skip_ret_write = 1;
        el0_schedule_block(vm, regs);
        return 0;
    }

    if (us > 10000000ULL) {
        us = 10000000ULL;
    }
    if (us > 0ULL) {
        udelay(us);
    }
    if (urem != 0ULL) {
        el0_timespec_t zero = { 0, 0 };
        if (el0_copy_to_user(vm, urem, &zero, sizeof(zero)) < 0) {
            return -EL0_EFAULT;
        }
    }
    return 0;
}

static int el0_futex_wake_locked(el0_vm_t *vm, uint64_t uaddr, uint64_t pa,
                                 int max_wake, uint32_t bitset) {
    if (max_wake <= 0 || bitset == 0U) {
        return 0;
    }
    int woken = 0;
    int cur = vm->current_thread;
    for (int off = 1; off <= EL0_MAX_THREADS && woken < max_wake; off++) {
        int idx = (cur + off) % EL0_MAX_THREADS;
        el0_thread_t *t = &vm->threads[idx];
        if (!t->used || t->exited || t->sleep_reason != EL0_THREAD_FUTEX_WAIT) {
            continue;
        }
        int addr_match = (t->waiting_futex_uaddr == uaddr) ||
                         (pa != 0ULL && t->waiting_futex_pa == pa);
        if (!addr_match || (t->futex_bitset & bitset) == 0U) {
            continue;
        }
        t->sleep_reason = EL0_THREAD_RUNNABLE;
        t->waiting_futex_uaddr = 0ULL;
        t->waiting_futex_pa = 0ULL;
        t->has_deadline = 0;
        t->futex_woken = 1;
        t->regs.regs[0] = 0ULL;
        woken++;
    }
    return woken;
}

static int64_t sys_futex(el0_vm_t *vm, pt_regs_arm64_t *regs, uint64_t uaddr, int op,
                         uint32_t val, uint64_t utimeout, uint64_t uaddr2, uint32_t val3,
                         int *skip_ret_write) {
    if ((uaddr & 3ULL) != 0ULL) {
        return -EL0_EINVAL;
    }
    int cmd = op & 0x7F;

    if (cmd == EL0_FUTEX_WAIT || cmd == EL0_FUTEX_WAIT_BITSET) {
        uint32_t bitset = (cmd == EL0_FUTEX_WAIT_BITSET) ? val3 : 0xFFFFFFFFU;
        if (bitset == 0U) {
            return -EL0_EINVAL;
        }
        uint32_t cur = 0;
        if (el0_copy_from_user(vm, &cur, uaddr, sizeof(cur)) < 0) {
            return -EL0_EFAULT;
        }
        if (cur != val) {
            return -EL0_EAGAIN;
        }

        int has_tmo = 0;
        uint64_t target_us = 0ULL;
        if (utimeout != 0ULL) {
            el0_timespec_t ts;
            if (el0_copy_from_user(vm, &ts, utimeout, sizeof(ts)) < 0) {
                return -EL0_EFAULT;
            }
            if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000LL) {
                return -EL0_EINVAL;
            }
            uint64_t now_us = el0_clock_now_us();
            if (cmd == EL0_FUTEX_WAIT_BITSET) {
                target_us = (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
            } else {
                uint64_t rel_us = (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
                if (rel_us == 0ULL && ts.tv_nsec > 0) {
                    rel_us = 1ULL;
                }
                target_us = now_us + rel_us;
            }
            if (target_us <= now_us) {
                return -EL0_ETIMEDOUT;
            }
            has_tmo = 1;
        }

        if (vm_active_thread_count(vm) <= 1) {
            if (!has_tmo) {
                return -EL0_EAGAIN;
            }
            uint64_t now_us = el0_clock_now_us();
            uint64_t wait_us = (target_us > now_us) ? (target_us - now_us) : 0ULL;
            if (wait_us > 50000ULL) {
                wait_us = 50000ULL;
            }
            if (wait_us > 0ULL) {
                udelay(wait_us);
            }
            return -EL0_ETIMEDOUT;
        }

        uint64_t pa = (uint64_t)vm_translate_user(vm, uaddr, 0);
        el0_thread_t *t = vm_cur_thread(vm);
        t->sleep_reason = EL0_THREAD_FUTEX_WAIT;
        t->waiting_futex_uaddr = uaddr;
        t->waiting_futex_pa = pa;
        t->futex_bitset = bitset;
        t->has_deadline = has_tmo;
        t->wake_deadline_us = target_us;
        t->futex_woken = 0;

        *skip_ret_write = 1;
        el0_schedule_block(vm, regs);
        return 0;
    }

    if (cmd == EL0_FUTEX_WAKE || cmd == EL0_FUTEX_WAKE_BITSET) {
        uint32_t bitset = (cmd == EL0_FUTEX_WAKE_BITSET) ? val3 : 0xFFFFFFFFU;
        if (bitset == 0U) {
            return -EL0_EINVAL;
        }
        uint64_t pa = (uint64_t)vm_translate_user(vm, uaddr, 0);
        if (pa == 0ULL) {
            return -EL0_EFAULT;
        }
        int max_wake = (val > 0x7FFFFFFFU) ? 0x7FFFFFFF : (int)val;
        return el0_futex_wake_locked(vm, uaddr, pa, max_wake, bitset);
    }

    if (cmd == EL0_FUTEX_REQUEUE || cmd == EL0_FUTEX_CMP_REQUEUE) {
        if ((uaddr2 & 3ULL) != 0ULL) {
            return -EL0_EINVAL;
        }
        uint64_t pa1 = (uint64_t)vm_translate_user(vm, uaddr, 0);
        uint64_t pa2 = (uint64_t)vm_translate_user(vm, uaddr2, 0);
        if (pa1 == 0ULL || pa2 == 0ULL) {
            return -EL0_EFAULT;
        }
        if (cmd == EL0_FUTEX_CMP_REQUEUE) {
            uint32_t cur = 0;
            if (el0_copy_from_user(vm, &cur, uaddr, sizeof(cur)) < 0) {
                return -EL0_EFAULT;
            }
            if (cur != val3) {
                return -EL0_EAGAIN;
            }
        }
        int wake_max = (val > 0x7FFFFFFFU) ? 0x7FFFFFFF : (int)val;
        int req_max = (utimeout > 0x7FFFFFFFULL) ? 0x7FFFFFFF : (int)(uint32_t)utimeout;
        int woken = el0_futex_wake_locked(vm, uaddr, pa1, wake_max, 0xFFFFFFFFU);
        int requeued = 0;
        int cur_idx = vm->current_thread;
        for (int off = 1; off <= EL0_MAX_THREADS && requeued < req_max; off++) {
            int idx = (cur_idx + off) % EL0_MAX_THREADS;
            el0_thread_t *t = &vm->threads[idx];
            if (!t->used || t->exited || t->sleep_reason != EL0_THREAD_FUTEX_WAIT) {
                continue;
            }
            if (t->waiting_futex_uaddr == uaddr || t->waiting_futex_pa == pa1) {
                t->waiting_futex_uaddr = uaddr2;
                t->waiting_futex_pa = pa2;
                requeued++;
            }
        }
        return woken + requeued;
    }

    return -EL0_ENOSYS;
}

static int64_t sys_prctl(el0_vm_t *vm, int option, uint64_t arg2) {
    el0_thread_t *t = vm_cur_thread(vm);
    switch (option) {
        case EL0_PR_SET_NAME:
            return (el0_copy_str_from_user(vm, t->comm, arg2, sizeof(t->comm)) < 0 &&
                    t->comm[0] == '\0') ? -EL0_EFAULT : 0;
        case EL0_PR_GET_NAME:
            return el0_copy_to_user(vm, arg2, t->comm, sizeof(t->comm));
        case EL0_PR_GET_DUMPABLE:
        case EL0_PR_GET_NO_NEW_PRIVS:
            return 1;
        case EL0_PR_SET_DUMPABLE:
        case EL0_PR_SET_NO_NEW_PRIVS:
        case EL0_PR_SET_VMA:
            return 0;
        default:
            return -EL0_EINVAL;
    }
}

static int64_t sys_sched_getaffinity(el0_vm_t *vm, int pid, size_t cpusetsize, uint64_t umask) {
    if (pid != 0 && !vm_find_thread_by_tid(vm, pid)) {
        return -EL0_ESRCH;
    }
    if (cpusetsize == 0) {
        return -EL0_EINVAL;
    }
    uint8_t kbuf[128];
    size_t sz = (cpusetsize > sizeof(kbuf)) ? sizeof(kbuf) : cpusetsize;
    kmemset(kbuf, 0, sz);
    kbuf[0] = 0x01U; /* CPU 0 online */
    if (el0_copy_to_user(vm, umask, kbuf, sz) < 0) {
        return -EL0_EFAULT;
    }
    return (int64_t)((cpusetsize >= 8) ? 8 : cpusetsize);
}

static int64_t sys_sysinfo(el0_vm_t *vm, uint64_t uinfo) {
    el0_sysinfo_t si;
    kmemset(&si, 0, sizeof(si));
    si.uptime = (int64_t)(timer_uptime_ms() / 1000ULL);
    size_t h_total = 0, h_used = 0, h_free = 0;
    heap_get_stats(&h_total, &h_used, &h_free);
    const rpi4_hdmi_info_t *hi = hdmi_get_info();
    const fdt_info_t *fi = fdt_get_info();
    si.totalram = (hi && hi->arm_mem_size > 0U) ? (uint64_t)hi->arm_mem_size :
                  ((fi && fi->has_mem && fi->mem_size > 0ULL) ? fi->mem_size : (512ULL * 1024ULL * 1024ULL));
    si.freeram  = (h_free > 0) ? (uint64_t)h_free : (256ULL * 1024ULL * 1024ULL);
    si.procs    = (uint16_t)vm_active_thread_count(vm);
    si.mem_unit = 1;
    return el0_copy_to_user(vm, uinfo, &si, sizeof(si));
}

static int64_t sys_sigaltstack(el0_vm_t *vm, uint64_t uss, uint64_t uold_ss) {
    el0_thread_t *t = vm_cur_thread(vm);
    if (uold_ss != 0ULL) {
        if (el0_copy_to_user(vm, uold_ss, &t->sig_stack, sizeof(t->sig_stack)) < 0) {
            return -EL0_EFAULT;
        }
    }
    if (uss != 0ULL) {
        el0_stack_t next;
        if (el0_copy_from_user(vm, &next, uss, sizeof(next)) < 0) {
            return -EL0_EFAULT;
        }
        if ((next.ss_flags & ~(EL0_SS_DISABLE | EL0_SS_ONSTACK)) != 0) {
            return -EL0_EINVAL;
        }
        t->sig_stack = next;
    }
    return 0;
}

static int64_t sys_signal_send(el0_vm_t *vm, int pid, int tid, int sig) {
    if (pid != -1 && pid != 0 && pid != 1) {
        return -EL0_ESRCH;
    }
    if (tid != 0 && !vm_find_thread_by_tid(vm, tid)) {
        return -EL0_ESRCH;
    }
    if (sig == 0) {
        return 0;
    }
    if (sig < 0 || sig >= 64) {
        return -EL0_EINVAL;
    }
    /* Fatal signals terminate EL0 cleanly */
    if (sig == 4 || sig == 6 || sig == 7 || sig == 8 || sig == 9 || sig == 11 || sig == 15) {
        arm64_exit_el0(128 + sig);
    }
    return 0;
}

static int64_t sys_eventfd2(el0_vm_t *vm, unsigned int initval, int flags) {
    if ((flags & ~(EL0_O_CLOEXEC | EL0_O_NONBLOCK | EL0_EFD_SEMAPHORE)) != 0U) {
        return -EL0_EINVAL;
    }
    int fd = alloc_fd_from(vm, 3);
    if (fd < 0) return fd;

    el0_eventfd_t *ef = (el0_eventfd_t *)kcalloc(1, sizeof(el0_eventfd_t));
    if (!ef) return -EL0_ENOMEM;
    ef->refs      = 1;
    ef->semaphore = (flags & EL0_EFD_SEMAPHORE) ? 1 : 0;
    ef->val       = (uint64_t)initval;

    vm->fds[fd].kind     = EL0_FD_EVENTFD;
    vm->fds[fd].flags    = flags & EL0_O_NONBLOCK;
    vm->fds[fd].fd_flags = (flags & EL0_O_CLOEXEC) ? EL0_FD_CLOEXEC : 0;
    vm->fds[fd].priv     = ef;
    return fd;
}

static uint32_t fd_poll_ready(el0_vm_t *vm, int fd) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return EL0_POLLNVAL;
    }
    switch (vm->fds[fd].kind) {
        case EL0_FD_STDOUT:
        case EL0_FD_STDERR:
            return EL0_POLLOUT;
        case EL0_FD_STDIN:
            return 0U;
        case EL0_FD_DEV_NULL:
        case EL0_FD_DEV_ZERO:
        case EL0_FD_DEV_URANDOM:
        case EL0_FD_VFS_FILE:
        case EL0_FD_VFS_DIR:
        case EL0_FD_MEMFD:
            return EL0_POLLIN | EL0_POLLOUT;
        case EL0_FD_PIPE_READ: {
            el0_pipe_t *p = (el0_pipe_t *)vm->fds[fd].priv;
            uint32_t ev = 0U;
            if (p && p->len > 0U) ev |= EL0_POLLIN;
            if (p && p->writers <= 0) ev |= EL0_POLLHUP;
            return ev;
        }
        case EL0_FD_PIPE_WRITE: {
            el0_pipe_t *p = (el0_pipe_t *)vm->fds[fd].priv;
            if (!p || p->readers <= 0) return EL0_POLLERR | EL0_POLLHUP;
            return (p->len < EL0_PIPE_CAP) ? EL0_POLLOUT : 0U;
        }
        case EL0_FD_EVENTFD: {
            el0_eventfd_t *ef = (el0_eventfd_t *)vm->fds[fd].priv;
            uint32_t ev = 0U;
            if (ef && ef->val > 0ULL) ev |= EL0_POLLIN;
            if (ef && ef->val < ~0ULL - 1ULL) ev |= EL0_POLLOUT;
            return ev;
        }
        case EL0_FD_GFX: {
            el0_gfx_fd_t *gh = (el0_gfx_fd_t *)vm->fds[fd].priv;
            return gh ? arm64_gfx_win_poll_mask(gh->win_id) : EL0_POLLERR;
        }
        case EL0_FD_SOCKET: {
            el0_socket_t *sk = (el0_socket_t *)vm->fds[fd].priv;
            if (!sk) return 0U;
            if (sk->domain == EL0_AF_INET) {
                arm64_net_coop_poll();
                if (sk->type == EL0_SOCK_STREAM) {
                    if (sk->connecting && sk->tcp_conn >= 0) {
                        int st = tcp_state(sk->tcp_conn);
                        if (st == TCP_STATE_ESTABLISHED) {
                            sk->connecting = 0;
                            sk->connected = 1;
                            return EL0_POLLOUT;
                        }
                        if (st == TCP_STATE_CLOSED || st < 0) {
                            return EL0_POLLERR | EL0_POLLHUP;
                        }
                        return 0U;
                    }
                    if (sk->listening && sk->tcp_conn >= 0) {
                        return tcp_has_pending_accept(sk->tcp_conn) ? EL0_POLLIN : 0U;
                    }
                    if (!sk->connected || sk->tcp_conn < 0) return 0U;
                    uint32_t ev = 0U;
                    int st = tcp_state(sk->tcp_conn);
                    if (tcp_rx_avail(sk->tcp_conn) > 0U) ev |= EL0_POLLIN;
                    if (st == TCP_STATE_CLOSE_WAIT || st == TCP_STATE_LAST_ACK ||
                        st == TCP_STATE_CLOSING || st == TCP_STATE_TIME_WAIT ||
                        st == TCP_STATE_CLOSED || st < 0) {
                        ev |= EL0_POLLIN | EL0_POLLHUP;
                    }
                    if (st == TCP_STATE_ESTABLISHED && !sk->shutdown_wr) ev |= EL0_POLLOUT;
                    return ev;
                }
                if (sk->type == EL0_SOCK_DGRAM) {
                    uint32_t ev = 0U;
                    if (sk->udp_rx && sk->udp_rx->count > 0U) ev |= EL0_POLLIN;
                    if (!sk->shutdown_wr) ev |= EL0_POLLOUT;
                    return ev;
                }
                return 0U;
            }
            if (!sk->connected) return 0U;
            uint32_t ev = 0U;
            if (sk->rx && sk->rx->len > 0U) ev |= EL0_POLLIN;
            if (sk->rx && sk->rx->writers <= 0) ev |= EL0_POLLHUP;
            if (sk->tx && sk->tx->len < EL0_PIPE_CAP && !sk->shutdown_wr) ev |= EL0_POLLOUT;
            return ev;
        }
        default:
            return 0U;
    }
}

static int64_t sys_ppoll(el0_vm_t *vm, uint64_t ufds, uint64_t nfds, uint64_t utmo) {
    if (nfds > EL0_MAX_FDS) {
        return -EL0_EINVAL;
    }
    el0_pollfd_t pfds[EL0_MAX_FDS];
    if (nfds > 0ULL && el0_copy_from_user(vm, pfds, ufds, (size_t)nfds * sizeof(el0_pollfd_t)) < 0) {
        return -EL0_EFAULT;
    }

    if (arm64_gfx_has_active_windows()) {
        arm64_gfx_pump_compositor(0);
    }

    int ready = 0;
    for (uint64_t i = 0; i < nfds; i++) {
        if (pfds[i].fd < 0) {
            pfds[i].revents = 0;
            continue;
        }
        uint32_t r = fd_poll_ready(vm, pfds[i].fd);
        uint32_t mask = (uint32_t)(uint16_t)pfds[i].events | EL0_POLLERR | EL0_POLLHUP | EL0_POLLNVAL;
        pfds[i].revents = (int16_t)(r & mask);
        if (pfds[i].revents != 0) {
            ready++;
        }
    }

    if (ready == 0 && utmo != 0ULL) {
        el0_timespec_t tmo;
        if (el0_copy_from_user(vm, &tmo, utmo, sizeof(tmo)) < 0) {
            return -EL0_EFAULT;
        }
        if (tmo.tv_sec < 0 || tmo.tv_nsec < 0 || tmo.tv_nsec >= 1000000000LL) {
            return -EL0_EINVAL;
        }
        uint64_t us = (uint64_t)tmo.tv_sec * 1000000ULL + (uint64_t)tmo.tv_nsec / 1000ULL;
        if (vm_has_other_runnable(vm)) {
            us = 0ULL;
        } else if (us > 20000ULL) {
            us = 20000ULL;
        }
        if (us > 0ULL) {
            uint64_t deadline = timer_uptime_us() + us;
            while (ready == 0 && timer_uptime_us() < deadline) {
                arm64_net_coop_poll();
                if (arm64_gfx_has_active_windows()) {
                    arm64_gfx_pump_compositor(0);
                }
                for (uint64_t i = 0; i < nfds; i++) {
                    if (pfds[i].fd < 0) continue;
                    uint32_t r = fd_poll_ready(vm, pfds[i].fd);
                    uint32_t mask = (uint32_t)(uint16_t)pfds[i].events | EL0_POLLERR | EL0_POLLHUP | EL0_POLLNVAL;
                    pfds[i].revents = (int16_t)(r & mask);
                    if (pfds[i].revents != 0) ready++;
                }
                if (ready == 0) udelay(500);
            }
        }
    }

    if (nfds > 0ULL && el0_copy_to_user(vm, ufds, pfds, (size_t)nfds * sizeof(el0_pollfd_t)) < 0) {
        return -EL0_EFAULT;
    }
    return ready;
}

static int64_t sys_epoll_create1(el0_vm_t *vm, int flags) {
    if ((flags & ~EL0_O_CLOEXEC) != 0) {
        return -EL0_EINVAL;
    }
    int fd = alloc_fd_from(vm, 3);
    if (fd < 0) return fd;

    el0_epoll_t *ep = (el0_epoll_t *)kcalloc(1, sizeof(el0_epoll_t));
    if (!ep) return -EL0_ENOMEM;
    ep->refs = 1;

    vm->fds[fd].kind     = EL0_FD_EPOLL;
    vm->fds[fd].fd_flags = (flags & EL0_O_CLOEXEC) ? EL0_FD_CLOEXEC : 0;
    vm->fds[fd].priv     = ep;
    return fd;
}

static int64_t sys_epoll_ctl(el0_vm_t *vm, int epfd, int op, int fd, uint64_t uevent) {
    if (epfd < 0 || epfd >= EL0_MAX_FDS || vm->fds[epfd].kind != EL0_FD_EPOLL || !vm->fds[epfd].priv) {
        return -EL0_EBADF;
    }
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        return -EL0_EBADF;
    }
    if (fd == epfd) {
        return -EL0_EINVAL;
    }
    el0_epoll_t *ep = (el0_epoll_t *)vm->fds[epfd].priv;

    int found = -1;
    int empty = -1;
    for (int i = 0; i < EL0_EPOLL_MAX_EV; i++) {
        if (ep->entries[i].used && ep->entries[i].fd == fd) {
            found = i;
        } else if (!ep->entries[i].used && empty < 0) {
            empty = i;
        }
    }

    el0_epoll_event_t ev;
    if (op == EL0_EPOLL_CTL_ADD || op == EL0_EPOLL_CTL_MOD) {
        if (el0_copy_from_user(vm, &ev, uevent, sizeof(ev)) < 0) {
            return -EL0_EFAULT;
        }
    }

    switch (op) {
        case EL0_EPOLL_CTL_ADD:
            if (found >= 0) return -EL0_EEXIST;
            if (empty < 0) return -EL0_ENOMEM;
            ep->entries[empty].used   = 1;
            ep->entries[empty].fd     = fd;
            ep->entries[empty].events = ev.events;
            ep->entries[empty].data   = ev.data;
            return 0;
        case EL0_EPOLL_CTL_MOD:
            if (found < 0) return -EL0_ENOENT;
            ep->entries[found].events = ev.events;
            ep->entries[found].data   = ev.data;
            return 0;
        case EL0_EPOLL_CTL_DEL:
            if (found < 0) return -EL0_ENOENT;
            ep->entries[found].used = 0;
            return 0;
        default:
            return -EL0_EINVAL;
    }
}

static int64_t sys_epoll_pwait(el0_vm_t *vm, int epfd, uint64_t uevents, int maxevents, int timeout) {
    if (epfd < 0 || epfd >= EL0_MAX_FDS || vm->fds[epfd].kind != EL0_FD_EPOLL || !vm->fds[epfd].priv) {
        return -EL0_EBADF;
    }
    if (maxevents <= 0) {
        return -EL0_EINVAL;
    }
    el0_epoll_t *ep = (el0_epoll_t *)vm->fds[epfd].priv;
    el0_epoll_event_t out[EL0_EPOLL_MAX_EV];
    int cap = (maxevents > EL0_EPOLL_MAX_EV) ? EL0_EPOLL_MAX_EV : maxevents;
    int count = 0;

    if (arm64_gfx_has_active_windows()) {
        arm64_gfx_pump_compositor(0);
    }

    for (int i = 0; i < EL0_EPOLL_MAX_EV && count < cap; i++) {
        if (!ep->entries[i].used) continue;
        uint32_t r = fd_poll_ready(vm, ep->entries[i].fd);
        uint32_t mask = ep->entries[i].events | EL0_POLLERR | EL0_POLLHUP;
        uint32_t ev = r & mask;
        if (ev != 0U) {
            out[count].events = ev;
            out[count]._pad   = 0U;
            out[count].data   = ep->entries[i].data;
            count++;
        }
    }

    if (count == 0 && timeout > 0 && !vm_has_other_runnable(vm)) {
        uint32_t ms = (timeout > 20) ? 20U : (uint32_t)timeout;
        uint64_t deadline = timer_uptime_ms() + (uint64_t)ms;
        while (count == 0 && timer_uptime_ms() < deadline) {
            arm64_net_coop_poll();
            if (arm64_gfx_has_active_windows()) {
                arm64_gfx_pump_compositor(0);
            }
            for (int i = 0; i < EL0_EPOLL_MAX_EV && count < cap; i++) {
                if (!ep->entries[i].used) continue;
                uint32_t r = fd_poll_ready(vm, ep->entries[i].fd);
                uint32_t mask = ep->entries[i].events | EL0_POLLERR | EL0_POLLHUP;
                uint32_t ev = r & mask;
                if (ev != 0U) {
                    out[count].events = ev;
                    out[count]._pad   = 0U;
                    out[count].data   = ep->entries[i].data;
                    count++;
                }
            }
            if (count == 0) msleep(1);
        }
    }
    if (count > 0 && el0_copy_to_user(vm, uevents, out, (size_t)count * sizeof(el0_epoll_event_t)) < 0) {
        return -EL0_EFAULT;
    }
    return count;
}

static el0_socket_t *get_socket(el0_vm_t *vm, int fd, int *err_out) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind == EL0_FD_NONE) {
        *err_out = -EL0_EBADF;
        return NULL;
    }
    if (vm->fds[fd].kind != EL0_FD_SOCKET || !vm->fds[fd].priv) {
        *err_out = -EL0_ENOTSOCK;
        return NULL;
    }
    return (el0_socket_t *)vm->fds[fd].priv;
}

static int64_t sys_socket(el0_vm_t *vm, int domain, int type, int protocol) {
    if (domain != EL0_AF_UNIX && domain != EL0_AF_INET &&
        domain != EL0_AF_INET6 && domain != EL0_AF_NETLINK) {
        return -EL0_EAFNOSUPPORT;
    }
    int stype = type & 0xFF;
    if (domain == EL0_AF_INET) {
        if (stype != EL0_SOCK_STREAM && stype != EL0_SOCK_DGRAM) {
            return -EL0_ESOCKTNOSUPPORT;
        }
        if (stype == EL0_SOCK_STREAM && protocol != 0 && protocol != EL0_IPPROTO_TCP) {
            return -EL0_EPROTONOSUPPORT;
        }
        if (stype == EL0_SOCK_DGRAM && protocol != 0 && protocol != EL0_IPPROTO_UDP) {
            return -EL0_EPROTONOSUPPORT;
        }
    }

    int fd = alloc_fd_from(vm, 3);
    if (fd < 0) return fd;

    el0_socket_t *sk = (el0_socket_t *)kcalloc(1, sizeof(el0_socket_t));
    if (!sk) return -EL0_ENOMEM;
    sk->refs     = 1;
    sk->domain   = domain;
    sk->type     = stype;
    sk->protocol = (domain == EL0_AF_INET && protocol == 0)
        ? ((stype == EL0_SOCK_STREAM) ? EL0_IPPROTO_TCP : EL0_IPPROTO_UDP)
        : protocol;
    sk->tcp_conn = -1;

    if (domain == EL0_AF_INET && stype == EL0_SOCK_DGRAM) {
        sk->udp_rx = (el0_udp_rx_t *)kcalloc(1, sizeof(el0_udp_rx_t));
        if (!sk->udp_rx) {
            kfree(sk);
            return -EL0_ENOMEM;
        }
    }

    vm->fds[fd].kind     = EL0_FD_SOCKET;
    vm->fds[fd].flags    = (type & EL0_O_NONBLOCK) ? EL0_O_NONBLOCK : 0;
    vm->fds[fd].fd_flags = (type & EL0_O_CLOEXEC)  ? EL0_FD_CLOEXEC : 0;
    vm->fds[fd].priv     = sk;
    return fd;
}

static int64_t sys_socketpair(el0_vm_t *vm, int domain, int type, int protocol, uint64_t usv) {
    if (domain != EL0_AF_UNIX) {
        return -EL0_EAFNOSUPPORT;
    }
    int fd0 = alloc_fd_from(vm, 3);
    if (fd0 < 0) return fd0;
    vm->fds[fd0].kind = EL0_FD_SOCKET;
    int fd1 = alloc_fd_from(vm, fd0 + 1);
    if (fd1 < 0) {
        vm->fds[fd0].kind = EL0_FD_NONE;
        return fd1;
    }

    el0_socket_t *s0 = (el0_socket_t *)kcalloc(1, sizeof(el0_socket_t));
    el0_socket_t *s1 = (el0_socket_t *)kcalloc(1, sizeof(el0_socket_t));
    el0_pipe_t   *p0 = (el0_pipe_t *)kcalloc(1, sizeof(el0_pipe_t));
    el0_pipe_t   *p1 = (el0_pipe_t *)kcalloc(1, sizeof(el0_pipe_t));
    if (!s0 || !s1 || !p0 || !p1) {
        vm->fds[fd0].kind = EL0_FD_NONE;
        kfree(s0); kfree(s1); kfree(p0); kfree(p1);
        return -EL0_ENOMEM;
    }

    p0->readers = 1; p0->writers = 1;
    p1->readers = 1; p1->writers = 1;

    s0->refs = 1; s0->domain = domain; s0->type = type & 0xFF; s0->protocol = protocol;
    s0->connected = 1; s0->rx = p0; s0->tx = p1; s0->tcp_conn = -1;

    s1->refs = 1; s1->domain = domain; s1->type = type & 0xFF; s1->protocol = protocol;
    s1->connected = 1; s1->rx = p1; s1->tx = p0; s1->tcp_conn = -1;

    int32_t pair[2] = { fd0, fd1 };
    if (el0_copy_to_user(vm, usv, pair, sizeof(pair)) < 0) {
        vm->fds[fd0].kind = EL0_FD_NONE;
        kfree(s0); kfree(s1); kfree(p0); kfree(p1);
        return -EL0_EFAULT;
    }

    int st_flags = (type & EL0_O_NONBLOCK) ? EL0_O_NONBLOCK : 0;
    int fd_flags = (type & EL0_O_CLOEXEC)  ? EL0_FD_CLOEXEC : 0;

    vm->fds[fd0].kind = EL0_FD_SOCKET; vm->fds[fd0].flags = st_flags; vm->fds[fd0].fd_flags = fd_flags; vm->fds[fd0].priv = s0;
    vm->fds[fd1].kind = EL0_FD_SOCKET; vm->fds[fd1].flags = st_flags; vm->fds[fd1].fd_flags = fd_flags; vm->fds[fd1].priv = s1;
    return 0;
}

static int64_t sys_bind_inet(el0_vm_t *vm, int fd, uint64_t uaddr, uint32_t addrlen) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if (sk->domain != EL0_AF_INET) {
        return 0;
    }
    if (addrlen < sizeof(el0_sockaddr_in_t)) {
        return -EL0_EINVAL;
    }
    el0_sockaddr_in_t sin;
    if (el0_copy_from_user(vm, &sin, uaddr, sizeof(sin)) < 0) {
        return -EL0_EFAULT;
    }
    if (sin.sin_family != EL0_AF_INET) {
        return -EL0_EAFNOSUPPORT;
    }
    if (sk->bound || sk->connected) {
        return -EL0_EINVAL;
    }
    int is_any = ((sin.sin_addr[0] | sin.sin_addr[1] | sin.sin_addr[2] | sin.sin_addr[3]) == 0);
    int is_lo  = (sin.sin_addr[0] == 127 && sin.sin_addr[1] == 0 && sin.sin_addr[2] == 0 && sin.sin_addr[3] == 1);
    int is_cfg = (ipv4_config.configured &&
                  sin.sin_addr[0] == ipv4_config.src_ip[0] &&
                  sin.sin_addr[1] == ipv4_config.src_ip[1] &&
                  sin.sin_addr[2] == ipv4_config.src_ip[2] &&
                  sin.sin_addr[3] == ipv4_config.src_ip[3]);
    if (!is_any && !is_lo && !is_cfg) {
        return -EL0_EADDRNOTAVAIL;
    }
    uint16_t port = el0_be16(sin.sin_port);
    if (is_any && ipv4_config.configured) {
        kmemcpy(sk->local_ip, ipv4_config.src_ip, 4);
    } else {
        kmemcpy(sk->local_ip, sin.sin_addr, 4);
    }
    if (sk->type == EL0_SOCK_DGRAM) {
        return el0_udp_bind_port(sk, port);
    }
    if (port == 0U) {
        port = (uint16_t)(49152U + (uint16_t)fd);
    }
    sk->local_port = port;
    sk->bound = 1;
    return 0;
}

static int64_t sys_listen_inet(el0_vm_t *vm, int fd, int backlog) {
    (void)backlog;
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if (sk->domain != EL0_AF_INET) {
        return 0;
    }
    if (sk->type != EL0_SOCK_STREAM) {
        return -EL0_EOPNOTSUPP;
    }
    if (sk->listening && sk->tcp_conn >= 0) {
        return 0;
    }
    if (sk->local_port == 0U) {
        sk->local_port = (uint16_t)(49152U + (uint16_t)fd);
        sk->bound = 1;
    }
    int cid = tcp_listen(sk->local_port);
    if (cid < 0) {
        return -EL0_EADDRINUSE;
    }
    sk->tcp_conn = cid;
    sk->listening = 1;
    return 0;
}

static int64_t sys_accept_inet(el0_vm_t *vm, int fd, uint64_t uaddr, uint64_t uaddrlen, int flags) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if ((flags & ~(EL0_O_NONBLOCK | EL0_O_CLOEXEC)) != 0) {
        return -EL0_EINVAL;
    }
    if (sk->domain != EL0_AF_INET || sk->type != EL0_SOCK_STREAM || !sk->listening || sk->tcp_conn < 0) {
        return -EL0_EAGAIN;
    }
    arm64_net_coop_poll();
    int cid = tcp_accept(sk->tcp_conn);
    if (cid < 0) {
        return -EL0_EAGAIN;
    }
    int nfd = alloc_fd_from(vm, 3);
    if (nfd < 0) {
        tcp_abort(cid);
        return nfd;
    }
    el0_socket_t *nsk = (el0_socket_t *)kcalloc(1, sizeof(el0_socket_t));
    if (!nsk) {
        tcp_abort(cid);
        return -EL0_ENOMEM;
    }
    nsk->refs       = 1;
    nsk->domain     = EL0_AF_INET;
    nsk->type       = EL0_SOCK_STREAM;
    nsk->protocol   = EL0_IPPROTO_TCP;
    nsk->connected  = 1;
    nsk->bound      = 1;
    nsk->tcp_conn   = cid;
    nsk->local_port = sk->local_port;
    kmemcpy(nsk->local_ip, ipv4_config.src_ip, 4);

    if (uaddr != 0ULL && uaddrlen != 0ULL) {
        uint32_t slen = 0;
        if (el0_copy_from_user(vm, &slen, uaddrlen, sizeof(slen)) < 0) {
            tcp_abort(cid);
            kfree(nsk);
            return -EL0_EFAULT;
        }
        el0_sockaddr_in_t sin;
        kmemset(&sin, 0, sizeof(sin));
        sin.sin_family = EL0_AF_INET;
        uint32_t copy_n = (slen < (uint32_t)sizeof(sin)) ? slen : (uint32_t)sizeof(sin);
        if (copy_n > 0U && el0_copy_to_user(vm, uaddr, &sin, copy_n) < 0) {
            tcp_abort(cid);
            kfree(nsk);
            return -EL0_EFAULT;
        }
        uint32_t actual = (uint32_t)sizeof(sin);
        if (el0_copy_to_user(vm, uaddrlen, &actual, sizeof(actual)) < 0) {
            tcp_abort(cid);
            kfree(nsk);
            return -EL0_EFAULT;
        }
    }

    vm->fds[nfd].kind     = EL0_FD_SOCKET;
    vm->fds[nfd].flags    = (flags & EL0_O_NONBLOCK) ? EL0_O_NONBLOCK : 0;
    vm->fds[nfd].fd_flags = (flags & EL0_O_CLOEXEC)  ? EL0_FD_CLOEXEC : 0;
    vm->fds[nfd].priv     = nsk;
    return nfd;
}

static int64_t sys_connect_inet(el0_vm_t *vm, int fd, uint64_t uaddr, uint32_t addrlen) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if (sk->domain != EL0_AF_INET) {
        return (sk->domain == EL0_AF_UNIX) ? -EL0_ENOENT : -EL0_ECONNREFUSED;
    }
    if (addrlen < sizeof(el0_sockaddr_in_t)) {
        return -EL0_EINVAL;
    }
    el0_sockaddr_in_t sin;
    if (el0_copy_from_user(vm, &sin, uaddr, sizeof(sin)) < 0) {
        return -EL0_EFAULT;
    }
    if (sin.sin_family != EL0_AF_INET) {
        return -EL0_EAFNOSUPPORT;
    }
    uint16_t dport = el0_be16(sin.sin_port);
    if (dport == 0U) {
        return -EL0_ECONNREFUSED;
    }

    if (sk->type == EL0_SOCK_DGRAM) {
        if (!sk->bound) {
            int brc = el0_udp_bind_port(sk, 0U);
            if (brc < 0) {
                return brc;
            }
            kmemcpy(sk->local_ip, ipv4_config.src_ip, 4);
        }
        kmemcpy(sk->peer_ip, sin.sin_addr, 4);
        sk->peer_port = dport;
        sk->connected = 1;
        return 0;
    }

    if (sk->type == EL0_SOCK_STREAM) {
        if (sk->connected) {
            return -EL0_EISCONN;
        }
        if (sk->connecting && sk->tcp_conn >= 0) {
            arm64_net_coop_poll();
            int st = tcp_state(sk->tcp_conn);
            if (st == TCP_STATE_ESTABLISHED) {
                sk->connecting = 0;
                sk->connected = 1;
                return 0;
            }
            if (st == TCP_STATE_SYN_SENT || st == TCP_STATE_SYN_RECEIVED) {
                return -EL0_EALREADY;
            }
            sk->connecting = 0;
            sk->tcp_conn = -1;
            return -EL0_ECONNREFUSED;
        }
        if (!ipv4_config.configured) {
            return -EL0_ENETUNREACH;
        }
        kmemcpy(sk->peer_ip, sin.sin_addr, 4);
        sk->peer_port = dport;
        if (!sk->bound) {
            kmemcpy(sk->local_ip, ipv4_config.src_ip, 4);
            sk->local_port = (uint16_t)(49152U + (uint16_t)fd);
        }
        if ((vm->fds[fd].flags & EL0_O_NONBLOCK) != 0) {
            int cid = tcp_connect_async(sk->peer_ip, sk->peer_port);
            if (cid < 0) {
                return -EL0_ECONNREFUSED;
            }
            sk->tcp_conn = cid;
            sk->connecting = 1;
            return -EL0_EINPROGRESS;
        }
        int cid = tcp_connect(sk->peer_ip, sk->peer_port);
        if (cid < 0) {
            return -EL0_ECONNREFUSED;
        }
        sk->tcp_conn = cid;
        sk->connected = 1;
        return 0;
    }

    return -EL0_EOPNOTSUPP;
}

static int64_t sys_getsockopt_inet(el0_vm_t *vm, int fd, int level, int optname,
                                   uint64_t uoptval, uint64_t uoptlen) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if (level == 1 /* SOL_SOCKET */ && optname == 4 /* SO_ERROR */ &&
        uoptval != 0ULL && uoptlen != 0ULL) {
        uint32_t olen = 0;
        if (el0_copy_from_user(vm, &olen, uoptlen, sizeof(olen)) < 0) {
            return -EL0_EFAULT;
        }
        int32_t so_err = 0;
        if (sk->domain == EL0_AF_INET && sk->type == EL0_SOCK_STREAM &&
            sk->connecting && sk->tcp_conn >= 0) {
            arm64_net_coop_poll();
            int st = tcp_state(sk->tcp_conn);
            if (st == TCP_STATE_ESTABLISHED) {
                sk->connecting = 0;
                sk->connected = 1;
            } else if (st == TCP_STATE_CLOSED || st < 0) {
                sk->connecting = 0;
                sk->tcp_conn = -1;
                so_err = EL0_ECONNREFUSED;
            }
        }
        if (olen >= (uint32_t)sizeof(so_err)) {
            if (el0_copy_to_user(vm, uoptval, &so_err, sizeof(so_err)) < 0) {
                return -EL0_EFAULT;
            }
            uint32_t out_len = (uint32_t)sizeof(so_err);
            return el0_copy_to_user(vm, uoptlen, &out_len, sizeof(out_len));
        }
    }
    return 0;
}

static int64_t sys_setsockopt_inet(el0_vm_t *vm, int fd, int level, int optname,
                                   uint64_t uoptval, uint32_t optlen) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if (sk->domain == EL0_AF_INET && sk->type == EL0_SOCK_STREAM &&
        sk->tcp_conn >= 0 && level == EL0_IPPROTO_TCP && optname == 1 /* TCP_NODELAY */ &&
        uoptval != 0ULL && optlen >= 4U) {
        int32_t v = 0;
        if (el0_copy_from_user(vm, &v, uoptval, sizeof(v)) < 0) {
            return -EL0_EFAULT;
        }
        tcp_set_nodelay(sk->tcp_conn, v != 0);
    }
    return 0;
}

static int64_t sys_getsockname_peername(el0_vm_t *vm, int fd, uint64_t uaddr, uint64_t uaddrlen, int is_peer) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if (is_peer && !sk->connected) {
        return -EL0_ENOTCONN;
    }
    uint32_t slen = 0;
    if (el0_copy_from_user(vm, &slen, uaddrlen, sizeof(slen)) < 0) {
        return -EL0_EFAULT;
    }
    if (sk->domain == EL0_AF_INET) {
        el0_sockaddr_in_t sin;
        kmemset(&sin, 0, sizeof(sin));
        sin.sin_family = EL0_AF_INET;
        if (is_peer) {
            sin.sin_port = el0_be16(sk->peer_port);
            kmemcpy(sin.sin_addr, sk->peer_ip, 4);
        } else {
            sin.sin_port = el0_be16(sk->local_port);
            if ((sk->local_ip[0] | sk->local_ip[1] | sk->local_ip[2] | sk->local_ip[3]) != 0) {
                kmemcpy(sin.sin_addr, sk->local_ip, 4);
            } else if (ipv4_config.configured) {
                kmemcpy(sin.sin_addr, ipv4_config.src_ip, 4);
            }
        }
        uint32_t copy_n = (slen < (uint32_t)sizeof(sin)) ? slen : (uint32_t)sizeof(sin);
        if (copy_n > 0U && el0_copy_to_user(vm, uaddr, &sin, copy_n) < 0) {
            return -EL0_EFAULT;
        }
        uint32_t out_len = (uint32_t)sizeof(sin);
        return el0_copy_to_user(vm, uaddrlen, &out_len, sizeof(out_len));
    }
    uint16_t fam = (uint16_t)sk->domain;
    if (slen >= 2U && el0_copy_to_user(vm, uaddr, &fam, sizeof(fam)) < 0) {
        return -EL0_EFAULT;
    }
    uint32_t out_len = 2U;
    return el0_copy_to_user(vm, uaddrlen, &out_len, sizeof(out_len));
}

static int64_t sys_sendto_inet(el0_vm_t *vm, int fd, uint64_t ubuf, size_t len,
                               int flags, uint64_t udest, uint32_t addrlen) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if (sk->domain == EL0_AF_INET) {
        return inet_socket_send(vm, fd, sk, ubuf, len, flags, udest, addrlen);
    }
    (void)flags;
    (void)udest;
    (void)addrlen;
    return sk->connected ? sys_write_fd(vm, fd, ubuf, len) : -EL0_EPIPE;
}

static int64_t sys_recvfrom_inet(el0_vm_t *vm, int fd, uint64_t ubuf, size_t len,
                                 int flags, uint64_t usrc, uint64_t uaddrlen) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    if (sk->domain == EL0_AF_INET) {
        return inet_socket_recv(vm, fd, sk, ubuf, len, flags, usrc, uaddrlen);
    }
    (void)flags;
    (void)usrc;
    (void)uaddrlen;
    return sk->connected ? sys_read_fd(vm, fd, ubuf, len) : -EL0_ENOTCONN;
}

static int64_t sys_sendmsg_recvmsg(el0_vm_t *vm, int fd, uint64_t umsg, int is_send) {
    int err = 0;
    el0_socket_t *sk = get_socket(vm, fd, &err);
    if (!sk) return err;
    el0_msghdr_t msg;
    if (el0_copy_from_user(vm, &msg, umsg, sizeof(msg)) < 0) {
        return -EL0_EFAULT;
    }
    if (msg.msg_iovlen > 1024ULL) {
        return -EL0_EINVAL;
    }
    if (sk->domain == EL0_AF_INET) {
        if (sk->type == EL0_SOCK_DGRAM && msg.msg_iovlen > 0ULL) {
            el0_iovec_t iov;
            if (el0_copy_from_user(vm, &iov, msg.msg_iov, sizeof(iov)) < 0) {
                return -EL0_EFAULT;
            }
            if (is_send) {
                if (msg.msg_iovlen == 1ULL) {
                    return inet_socket_send(vm, fd, sk, iov.iov_base, (size_t)iov.iov_len,
                                            0, msg.msg_name, msg.msg_namelen);
                }
            } else if (msg.msg_iovlen == 1ULL) {
                uint64_t ulen = (msg.msg_name != 0ULL) ? (umsg + offsetof(el0_msghdr_t, msg_namelen)) : 0ULL;
                return inet_socket_recv(vm, fd, sk, iov.iov_base, (size_t)iov.iov_len,
                                        0, msg.msg_name, ulen);
            }
        }
        if (!sk->connected && !sk->connecting) {
            return is_send ? -EL0_EPIPE : -EL0_ENOTCONN;
        }
        return is_send
            ? sys_writev(vm, fd, msg.msg_iov, (int)msg.msg_iovlen)
            : sys_readv(vm, fd, msg.msg_iov, (int)msg.msg_iovlen);
    }
    if (!sk->connected) {
        return is_send ? -EL0_EPIPE : -EL0_ENOTCONN;
    }
    return is_send
        ? sys_writev(vm, fd, msg.msg_iov, (int)msg.msg_iovlen)
        : sys_readv(vm, fd, msg.msg_iov, (int)msg.msg_iovlen);
}

static int64_t sys_clone(el0_vm_t *vm, pt_regs_arm64_t *regs,
                         uint64_t flags, uint64_t stack,
                         uint64_t parent_tid, uint64_t tls, uint64_t child_tid) {
    if ((flags & EL0_CLONE_THREAD) == 0ULL) {
        return -EL0_ENOSYS;
    }
    if ((flags & EL0_CLONE_VM) == 0ULL) {
        return -EL0_EINVAL;
    }

    int free_idx = -1;
    for (int i = 0; i < EL0_MAX_THREADS; i++) {
        if (!vm->threads[i].used || vm->threads[i].exited) {
            free_idx = i;
            break;
        }
    }
    if (free_idx < 0) {
        return -EL0_EAGAIN;
    }

    int tid = vm->next_tid++;
    if (vm->next_tid <= 1) {
        vm->next_tid = 2;
    }

    el0_thread_t *parent = vm_cur_thread(vm);
    el0_thread_t *child  = &vm->threads[free_idx];
    kmemset(child, 0, sizeof(*child));

    child->used            = 1;
    child->exited          = 0;
    child->tid             = tid;
    child->sleep_reason    = EL0_THREAD_RUNNABLE;
    child->regs            = *regs;
    kmemcpy(child->qregs, (const void *)(regs + 1), sizeof(child->qregs));
    child->regs.regs[0]    = 0ULL;
    if (stack != 0ULL) {
        child->regs.sp_el0 = stack;
    }
    child->tpidr_el0       = (flags & EL0_CLONE_SETTLS) ? tls : regs->tpidr_el0;
    child->regs.tpidr_el0  = child->tpidr_el0;
    child->clear_child_tid = (flags & EL0_CLONE_CHILD_CLEARTID) ? child_tid : 0ULL;
    child->sig_stack       = parent->sig_stack;
    kstrncpy_safe(child->comm, parent->comm, sizeof(child->comm));

    int32_t tid32 = (int32_t)tid;
    if ((flags & EL0_CLONE_PARENT_SETTID) && parent_tid != 0ULL) {
        if (el0_copy_to_user(vm, parent_tid, &tid32, sizeof(tid32)) < 0) {
            kmemset(child, 0, sizeof(*child));
            return -EL0_EFAULT;
        }
    }
    if ((flags & EL0_CLONE_CHILD_SETTID) && child_tid != 0ULL) {
        if (el0_copy_to_user(vm, child_tid, &tid32, sizeof(tid32)) < 0) {
            kmemset(child, 0, sizeof(*child));
            return -EL0_EFAULT;
        }
    }

    return (int64_t)tid;
}

static void sys_exit_thread(el0_vm_t *vm, pt_regs_arm64_t *regs, int status) {
    el0_thread_t *cur = vm_cur_thread(vm);

    if (cur->clear_child_tid != 0ULL) {
        uint64_t ctid_va = cur->clear_child_tid;
        uint32_t zero = 0U;
        if (el0_copy_to_user(vm, ctid_va, &zero, sizeof(zero)) == 0) {
            uint64_t pa = (uint64_t)vm_translate_user(vm, ctid_va, 0);
            el0_futex_wake_locked(vm, ctid_va, pa, 1, 0xFFFFFFFFU);
        }
        cur->clear_child_tid = 0ULL;
    }

    cur->exited = 1;
    cur->used = 0;
    cur->sleep_reason = EL0_THREAD_RUNNABLE;
    cur->waiting_futex_uaddr = 0ULL;
    cur->waiting_futex_pa = 0ULL;
    cur->has_deadline = 0;

    if (vm_active_thread_count(vm) <= 0) {
        arm64_exit_el0(status);
    }

    el0_schedule_block(vm, regs);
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

static int64_t sys_arctian_gfx_create(el0_vm_t *vm, uint64_t utitle,
                                      uint32_t w, uint32_t h, uint32_t flags) {
    char title[64];
    if (!utitle || el0_copy_str_from_user(vm, title, utitle, sizeof(title)) < 0 || !title[0]) {
        kstrncpy_safe(title, "Arctian Ring-3", sizeof(title));
    }
    int fd = alloc_fd_from(vm, 3);
    if (fd < 0) return fd;

    el0_gfx_fd_t *gh = (el0_gfx_fd_t *)kcalloc(1, sizeof(el0_gfx_fd_t));
    if (!gh) return -EL0_ENOMEM;

    int wid = arm64_gfx_win_create(title, w, h, flags);
    if (wid < 0) {
        kfree(gh);
        return wid;
    }

    gh->refs   = 1;
    gh->win_id = wid;
    vm->fds[fd].kind     = EL0_FD_GFX;
    vm->fds[fd].flags    = EL0_O_RDWR;
    vm->fds[fd].fd_flags = 0;
    vm->fds[fd].priv     = gh;
    return fd;
}

static el0_gfx_fd_t *get_gfx_fd(el0_vm_t *vm, int fd) {
    if (fd < 0 || fd >= EL0_MAX_FDS || vm->fds[fd].kind != EL0_FD_GFX || !vm->fds[fd].priv) {
        return NULL;
    }
    return (el0_gfx_fd_t *)vm->fds[fd].priv;
}

static int64_t sys_arctian_gfx_present(el0_vm_t *vm, int fd, int32_t x, int32_t y,
                                       int32_t w, int32_t h) {
    el0_gfx_fd_t *gh = get_gfx_fd(vm, fd);
    if (!gh) return -EL0_EBADF;
    return arm64_gfx_win_present(gh->win_id, x, y, w, h);
}

static int64_t sys_arctian_gfx_poll(el0_vm_t *vm, int fd, uint64_t uev, int timeout_ms) {
    el0_gfx_fd_t *gh = get_gfx_fd(vm, fd);
    if (!gh) return -EL0_EBADF;
    arctian_gfx_event_t ev;
    kmemset(&ev, 0, sizeof(ev));
    int rc = arm64_gfx_win_poll(gh->win_id, &ev, timeout_ms);
    if (rc <= 0) return rc;
    if (!uev || el0_copy_to_user(vm, uev, &ev, sizeof(ev)) < 0) {
        return -EL0_EFAULT;
    }
    return 1;
}

static int64_t sys_arctian_gfx_resize(el0_vm_t *vm, int fd, uint32_t w, uint32_t h) {
    el0_gfx_fd_t *gh = get_gfx_fd(vm, fd);
    if (!gh) return -EL0_EBADF;
    return arm64_gfx_win_resize(gh->win_id, w, h);
}

static int64_t sys_arctian_gfx_destroy(el0_vm_t *vm, int fd) {
    if (!get_gfx_fd(vm, fd)) return -EL0_EBADF;
    return sys_close(vm, fd);
}

static int64_t sys_arctian_gfx_set_flags(el0_vm_t *vm, int fd, uint32_t flags) {
    el0_gfx_fd_t *gh = get_gfx_fd(vm, fd);
    if (!gh) return -EL0_EBADF;
    return arm64_gfx_win_set_flags(gh->win_id, flags);
}

static int64_t sys_arctian_shm_create(el0_vm_t *vm, uint64_t size) {
    int fd = alloc_fd_from(vm, 3);
    if (fd < 0) return fd;

    arm64_vfs_ensure_dir("/tmp");
    char mpath[128];
    uint32_t id = vm->next_memfd_id++;
    const char *pfx = "/tmp/.shm_";
    size_t pos = 0;
    while (pfx[pos]) {
        mpath[pos] = pfx[pos];
        pos++;
    }
    char digits[16];
    int dlen = 0;
    uint32_t tmp = id;
    do {
        digits[dlen++] = (char)('0' + (tmp % 10U));
        tmp /= 10U;
    } while (tmp > 0U && dlen < (int)sizeof(digits));
    while (dlen > 0) {
        mpath[pos++] = digits[--dlen];
    }
    mpath[pos] = '\0';

    char norm[128];
    int rc = arm64_vfs_open_file(mpath, EL0_O_CREAT | EL0_O_RDWR | EL0_O_TRUNC, norm, sizeof(norm));
    if (rc < 0) return rc;

    if (size > 0ULL) {
        if (size > 0x10000000ULL) {
            arm64_vfs_unlink(norm, 0);
            return -EL0_ENOMEM;
        }
        int trc = arm64_vfs_truncate(norm, (uint32_t)size);
        if (trc < 0) {
            arm64_vfs_unlink(norm, 0);
            return trc;
        }
    }

    el0_memfd_t *mf = (el0_memfd_t *)kcalloc(1, sizeof(el0_memfd_t));
    if (!mf) {
        arm64_vfs_unlink(norm, 0);
        return -EL0_ENOMEM;
    }
    mf->refs  = 1;
    mf->seals = 1U;
    kstrncpy_safe(mf->path, norm, sizeof(mf->path));

    vm->fds[fd].kind     = EL0_FD_MEMFD;
    vm->fds[fd].flags    = EL0_O_RDWR;
    vm->fds[fd].fd_flags = 0;
    vm->fds[fd].offset   = 0;
    kstrncpy_safe(vm->fds[fd].path, norm, sizeof(vm->fds[fd].path));
    vm->fds[fd].priv     = mf;
    return fd;
}

static int64_t sys_arctian_clip_get(el0_vm_t *vm, uint64_t ubuf, uint64_t cap) {
    if (cap == 0ULL) {
        return (int64_t)arm64_gfx_clip_get(NULL, 0U);
    }
    if (!ubuf) return -EL0_EFAULT;
    char *tmp = (char *)kmalloc(4096);
    if (!tmp) return -EL0_ENOMEM;
    uint32_t req_cap = (cap > 4096ULL) ? 4096U : (uint32_t)cap;
    int n = arm64_gfx_clip_get(tmp, req_cap);
    int64_t ret = n;
    if (n >= 0) {
        if (el0_copy_to_user(vm, ubuf, tmp, (size_t)n + 1U) < 0) {
            ret = -EL0_EFAULT;
        }
    }
    kfree(tmp);
    return ret;
}

static int64_t sys_arctian_clip_set(el0_vm_t *vm, uint64_t ustr, uint64_t len) {
    if (len > 0ULL && !ustr) return -EL0_EFAULT;
    uint32_t req = (len >= 4096ULL) ? 4095U : (uint32_t)len;
    char *tmp = (char *)kmalloc(4096);
    if (!tmp) return -EL0_ENOMEM;
    if (req > 0U && el0_copy_from_user(vm, tmp, ustr, req) < 0) {
        kfree(tmp);
        return -EL0_EFAULT;
    }
    tmp[req] = '\0';
    arm64_gfx_clip_set(tmp, req, NULL);
    kfree(tmp);
    return 0;
}

/* --- EL0 IRQ Preemption & Synchronous Syscall Trap Dispatchers --- */

void arm64_el0_irq_handler(pt_regs_arm64_t *regs) {
    uint32_t iar = gic_read_iar();
    uint32_t irq = iar & 0x3FFU;
    if (irq < 1020U) {
        if (irq == 30U || irq == 27U) {
            el0_timer_rearm();
            gic_eoi(iar);
            el0_vm_t *vm = g_current_vm;
            if (vm) {
                el0_wake_expired_threads(vm, el0_clock_now_us());
                el0_schedule_preempt(vm, regs);
            } else {
                el0_timer_stop();
            }
            return;
        }
        gic_eoi(iar);
    }
}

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

    int skip_ret_write = 0;
    int64_t ret = -EL0_ENOSYS;
    switch (nr) {
        /* FS / Paths */
        case NR_getcwd:
            ret = sys_getcwd(vm, a0, (size_t)a1);
            break;
        case NR_chdir:
            ret = sys_chdir(vm, a0);
            break;
        case NR_fchdir:
            ret = sys_fchdir(vm, (int)a0);
            break;
        case NR_mkdirat:
            ret = sys_mkdirat(vm, (int)a0, a1, (int)a2);
            break;
        case NR_readlinkat:
            ret = sys_readlinkat(vm, (int)a0, a1, a2, (size_t)a3);
            break;
        case NR_getdents64:
            ret = sys_getdents64(vm, (int)a0, a1, (size_t)a2);
            break;
        case NR_ftruncate:
            ret = sys_ftruncate(vm, (int)a0, (int64_t)a1);
            break;
        case NR_fallocate:
            ret = sys_fallocate(vm, (int)a0, (int)a1, (int64_t)a2, (int64_t)a3);
            break;
        case NR_fcntl:
            ret = sys_fcntl(vm, (int)a0, (int)a1, a2);
            break;
        case NR_dup:
            ret = sys_dup(vm, (int)a0);
            break;
        case NR_dup3:
            ret = sys_dup3(vm, (int)a0, (int)a1, (int)a2);
            break;
        case NR_pipe2:
            ret = sys_pipe2(vm, a0, (int)a1);
            break;
        case NR_statx:
            ret = sys_statx(vm, (int)a0, a1, (int)a2, (unsigned int)a3, a4);
            break;
        case NR_faccessat:
            ret = sys_faccessat(vm, (int)a0, a1, (int)a2, 0);
            break;
        case NR_faccessat2:
            ret = sys_faccessat(vm, (int)a0, a1, (int)a2, (int)a3);
            break;
        case NR_renameat2:
            ret = sys_renameat2(vm, (int)a0, a1, (int)a2, a3, (unsigned int)a4);
            break;
        case NR_memfd_create:
            ret = sys_memfd_create(vm, a0, (unsigned int)a1);
            break;
        case NR_read:
            ret = sys_read_fd(vm, (int)a0, a1, (size_t)a2);
            break;
        case NR_write:
            ret = sys_write_fd(vm, (int)a0, a1, (size_t)a2);
            break;
        case NR_readv:
            ret = sys_readv(vm, (int)a0, a1, (int)a2);
            break;
        case NR_writev:
            ret = sys_writev(vm, (int)a0, a1, (int)a2);
            break;
        case NR_pread64:
            ret = sys_pread64(vm, (int)a0, a1, (size_t)a2, (int64_t)a3);
            break;
        case NR_pwrite64:
            ret = sys_pwrite64(vm, (int)a0, a1, (size_t)a2, (int64_t)a3);
            break;
        case NR_openat:
            ret = sys_openat(vm, (int)a0, a1, (int)a2, (int)a3);
            break;
        case NR_unlinkat:
            ret = sys_unlinkat(vm, (int)a0, a1, (int)a2);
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

        /* Memory */
        case NR_brk:
            ret = sys_brk(vm, a0);
            break;
        case NR_mmap:
            ret = sys_mmap(vm, a0, a1, (int)a2, (int)a3, (int)a4, (int64_t)a5);
            break;
        case NR_munmap:
            ret = sys_munmap(vm, a0, a1);
            break;
        case NR_clone:
            ret = sys_clone(vm, regs, a0, a1, a2, a3, a4);
            break;
        case NR_mprotect:
            ret = sys_mprotect(vm, a0, a1, (int)a2);
            break;
        case NR_madvise:
            ret = sys_madvise(vm, a0, a1, (int)a2);
            break;

        /* Process / TLS / Sync */
        case NR_exit:
            sys_exit_thread(vm, regs, (int)(int32_t)a0);
            skip_ret_write = 1;
            break;
        case NR_exit_group:
            arm64_exit_el0((int)(int32_t)a0);
            break;
        case NR_getpid:
        case NR_getppid:
            ret = 1;
            break;
        case NR_gettid:
            ret = vm_cur_thread(vm)->tid;
            break;
        case NR_getuid:
        case NR_geteuid:
        case NR_getgid:
        case NR_getegid:
            ret = 0;
            break;
        case NR_getresuid:
        case NR_getresgid: {
            uint32_t zero = 0U;
            if ((a0 && el0_copy_to_user(vm, a0, &zero, sizeof(zero)) < 0) ||
                (a1 && el0_copy_to_user(vm, a1, &zero, sizeof(zero)) < 0) ||
                (a2 && el0_copy_to_user(vm, a2, &zero, sizeof(zero)) < 0)) {
                ret = -EL0_EFAULT;
            } else {
                ret = 0;
            }
            break;
        }
        case NR_set_tid_address: {
            el0_thread_t *cur = vm_cur_thread(vm);
            cur->clear_child_tid = a0;
            ret = cur->tid;
            break;
        }
        case NR_prctl:
            ret = sys_prctl(vm, (int)a0, a1);
            break;
        case NR_set_robust_list:
            if (a1 != 24ULL) {
                ret = -EL0_EINVAL;
            } else {
                el0_thread_t *cur = vm_cur_thread(vm);
                cur->robust_list_head = a0;
                cur->robust_list_len  = a1;
                ret = 0;
            }
            break;
        case NR_get_robust_list: {
            int tid_arg = (int)a0;
            el0_thread_t *target = (tid_arg == 0) ? vm_cur_thread(vm)
                                                  : vm_find_thread_by_tid(vm, tid_arg);
            if (!target) {
                ret = -EL0_ESRCH;
            } else if ((a1 && el0_copy_to_user(vm, a1, &target->robust_list_head, sizeof(uint64_t)) < 0) ||
                       (a2 && el0_copy_to_user(vm, a2, &target->robust_list_len, sizeof(uint64_t)) < 0)) {
                ret = -EL0_EFAULT;
            } else {
                ret = 0;
            }
            break;
        }
        case NR_rseq:
            ret = -EL0_ENOSYS;
            break;
        case NR_sched_getaffinity:
            ret = sys_sched_getaffinity(vm, (int)a0, (size_t)a1, a2);
            break;
        case NR_sched_yield:
            regs->regs[0] = 0ULL;
            el0_wake_expired_threads(vm, el0_clock_now_us());
            el0_schedule_preempt(vm, regs);
            skip_ret_write = 1;
            break;
        case NR_sysinfo:
            ret = sys_sysinfo(vm, a0);
            break;
        case NR_uname:
            ret = sys_uname(vm, a0);
            break;
        case NR_clock_gettime:
            ret = sys_clock_gettime(vm, (int)a0, a1);
            break;
        case NR_clock_getres:
            ret = sys_clock_getres(vm, (int)a0, a1);
            break;
        case NR_nanosleep:
            ret = sys_nanosleep_thr(vm, regs, a0, a1, 0, &skip_ret_write);
            break;
        case NR_clock_nanosleep:
            ret = sys_nanosleep_thr(vm, regs, a2, a3, (int)a1, &skip_ret_write);
            break;
        case NR_futex:
            ret = sys_futex(vm, regs, a0, (int)a1, (uint32_t)a2, a3, a4, (uint32_t)a5, &skip_ret_write);
            break;
        case NR_sigaltstack:
            ret = sys_sigaltstack(vm, a0, a1);
            break;
        case NR_kill:
            ret = sys_signal_send(vm, (int)a0, 0, (int)a1);
            break;
        case NR_tkill:
            ret = sys_signal_send(vm, 1, (int)a0, (int)a1);
            break;
        case NR_tgkill:
            ret = sys_signal_send(vm, (int)a0, (int)a1, (int)a2);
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
        case NR_getrandom:
            ret = sys_getrandom(vm, a0, (size_t)a1, (unsigned int)a2);
            break;
        case NR_ioctl:
            ret = sys_ioctl(vm, (int)a0, a1, a2);
            break;

        /* Polling / Event / Sockets */
        case NR_ppoll:
            ret = sys_ppoll(vm, a0, a1, a2);
            if (ret == 0 && vm_has_other_runnable(vm)) {
                regs->regs[0] = 0ULL;
                el0_schedule_preempt(vm, regs);
                skip_ret_write = 1;
            }
            break;
        case NR_eventfd2:
            ret = sys_eventfd2(vm, (unsigned int)a0, (int)a1);
            break;
        case NR_epoll_create1:
            ret = sys_epoll_create1(vm, (int)a0);
            break;
        case NR_epoll_ctl:
            ret = sys_epoll_ctl(vm, (int)a0, (int)a1, (int)a2, a3);
            break;
        case NR_epoll_pwait:
        case NR_epoll_pwait2:
            ret = sys_epoll_pwait(vm, (int)a0, a1, (int)a2, (int)a3);
            if (ret == 0 && vm_has_other_runnable(vm)) {
                regs->regs[0] = 0ULL;
                el0_schedule_preempt(vm, regs);
                skip_ret_write = 1;
            }
            break;
        case NR_socket:
            ret = sys_socket(vm, (int)a0, (int)a1, (int)a2);
            break;
        case NR_socketpair:
            ret = sys_socketpair(vm, (int)a0, (int)a1, (int)a2, a3);
            break;
        case NR_bind:
            ret = sys_bind_inet(vm, (int)a0, a1, (uint32_t)a2);
            break;
        case NR_listen:
            ret = sys_listen_inet(vm, (int)a0, (int)a1);
            break;
        case NR_setsockopt:
            ret = sys_setsockopt_inet(vm, (int)a0, (int)a1, (int)a2, a3, (uint32_t)a4);
            break;
        case NR_getsockopt:
            ret = sys_getsockopt_inet(vm, (int)a0, (int)a1, (int)a2, a3, a4);
            break;
        case NR_shutdown: {
            int err = 0;
            el0_socket_t *sk = get_socket(vm, (int)a0, &err);
            if (!sk) ret = err;
            else {
                if ((int)a1 == 0 || (int)a1 == 2) sk->shutdown_rd = 1;
                if ((int)a1 == 1 || (int)a1 == 2) sk->shutdown_wr = 1;
                ret = 0;
            }
            break;
        }
        case NR_getsockname:
            ret = sys_getsockname_peername(vm, (int)a0, a1, a2, 0);
            break;
        case NR_getpeername:
            ret = sys_getsockname_peername(vm, (int)a0, a1, a2, 1);
            break;
        case NR_accept:
            ret = sys_accept_inet(vm, (int)a0, a1, a2, 0);
            break;
        case NR_accept4:
            ret = sys_accept_inet(vm, (int)a0, a1, a2, (int)a3);
            break;
        case NR_connect:
            ret = sys_connect_inet(vm, (int)a0, a1, (uint32_t)a2);
            break;
        case NR_sendto:
            ret = sys_sendto_inet(vm, (int)a0, a1, (size_t)a2, (int)a3, a4, (uint32_t)a5);
            break;
        case NR_recvfrom:
            ret = sys_recvfrom_inet(vm, (int)a0, a1, (size_t)a2, (int)a3, a4, a5);
            break;
        case NR_sendmsg:
            ret = sys_sendmsg_recvmsg(vm, (int)a0, a1, 1);
            break;
        case NR_recvmsg:
            ret = sys_sendmsg_recvmsg(vm, (int)a0, a1, 0);
            break;

        /* Arctian Ring-3 Graphics, Input & Clipboard Bridge (500..508) */
        case NR_arctian_gfx_create:
            ret = sys_arctian_gfx_create(vm, a0, (uint32_t)a1, (uint32_t)a2, (uint32_t)a3);
            break;
        case NR_arctian_gfx_present:
            ret = sys_arctian_gfx_present(vm, (int)a0, (int32_t)a1, (int32_t)a2,
                                          (int32_t)a3, (int32_t)a4);
            break;
        case NR_arctian_gfx_poll:
            ret = sys_arctian_gfx_poll(vm, (int)a0, a1, (int)a2);
            break;
        case NR_arctian_gfx_resize:
            ret = sys_arctian_gfx_resize(vm, (int)a0, (uint32_t)a1, (uint32_t)a2);
            break;
        case NR_arctian_gfx_destroy:
            ret = sys_arctian_gfx_destroy(vm, (int)a0);
            break;
        case NR_arctian_shm_create:
            ret = sys_arctian_shm_create(vm, a0);
            break;
        case NR_arctian_clip_get:
            ret = sys_arctian_clip_get(vm, a0, a1);
            break;
        case NR_arctian_clip_set:
            ret = sys_arctian_clip_set(vm, a0, a1);
            break;
        case NR_arctian_gfx_set_flags:
            ret = sys_arctian_gfx_set_flags(vm, (int)a0, (uint32_t)a1);
            break;

        default:
            ret = -EL0_ENOSYS;
            break;
    }

    if (!skip_ret_write) {
        regs->regs[0] = (uint64_t)ret;
    }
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
        rpi4_printf("[wlf] Paket mimarisi uyumsuz (e_machine=%u, expected=%u AArch64)\n",
                    eh->e_machine, EL0_EM_AARCH64);
        el0_log_puts("[wlf] Paket mimarisi uyumsuz\n");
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

static int load_elf64_image(el0_vm_t *vm, const void *elf_data, uint64_t elf_size,
                            uint64_t dyn_base, el0_elf_loaded_t *out) {
    if (validate_elf64(elf_data, elf_size) < 0) {
        return -EL0_EINVAL;
    }

    kmemset(out, 0, sizeof(*out));
    const uint8_t *raw = (const uint8_t *)elf_data;
    const el0_elf64_ehdr_t *eh = (const el0_elf64_ehdr_t *)elf_data;
    const el0_elf64_phdr_t *phdrs = (const el0_elf64_phdr_t *)(raw + eh->e_phoff);

    uint64_t min_vaddr = ~0ULL;
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        if (phdrs[i].p_type == EL0_PT_LOAD && phdrs[i].p_memsz > 0ULL) {
            if (phdrs[i].p_vaddr < min_vaddr) {
                min_vaddr = phdrs[i].p_vaddr;
            }
        }
    }
    if (min_vaddr == ~0ULL) {
        return -EL0_EINVAL;
    }

    uint64_t load_bias = 0ULL;
    if (eh->e_type == EL0_ET_DYN) {
        load_bias = dyn_base - (min_vaddr & ~PAGE_MASK);
    }

    uint64_t max_va  = dyn_base;
    uint64_t min_va  = ~0ULL;
    uint64_t phdr_va = 0ULL;

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const el0_elf64_phdr_t *ph = &phdrs[i];
        if (ph->p_type == EL0_PT_PHDR) {
            phdr_va = ph->p_vaddr + load_bias;
            continue;
        }
        if (ph->p_type == EL0_PT_INTERP) {
            if (ph->p_filesz == 0ULL || ph->p_offset > elf_size ||
                ph->p_filesz > elf_size - ph->p_offset ||
                ph->p_filesz >= sizeof(out->interp_path)) {
                return -EL0_EINVAL;
            }
            kmemcpy(out->interp_path, raw + ph->p_offset, (size_t)ph->p_filesz);
            out->interp_path[ph->p_filesz] = '\0';
            out->has_interp = (out->interp_path[0] != '\0') ? 1 : 0;
            continue;
        }
        if (ph->p_type != EL0_PT_LOAD || ph->p_memsz == 0ULL) {
            continue;
        }
        if (ph->p_filesz > ph->p_memsz || ph->p_offset > elf_size ||
            ph->p_filesz > elf_size - ph->p_offset) {
            return -EL0_EINVAL;
        }

        uint64_t seg_start  = ph->p_vaddr + load_bias;
        uint64_t seg_end    = seg_start + ph->p_memsz;
        uint64_t page_start = seg_start & ~PAGE_MASK;
        uint64_t page_end   = align_up_4k(seg_end);

        if (segment_overlaps_kernel(page_start, page_end)) {
            rpi4_printf("[el0] segment 0x%08lx..0x%08lx overlaps kernel/MMIO\n",
                        page_start, page_end);
            return -EL0_EINVAL;
        }

        int writable   = (ph->p_flags & EL0_PF_W) != 0U;
        int executable = (ph->p_flags & EL0_PF_X) != 0U;

        for (uint64_t va = page_start; va < page_end; va += PAGE_SIZE) {
            if (!vm_map_user_page(vm, va, writable, executable)) {
                return -EL0_ENOMEM;
            }
        }

        /* Copy file bytes directly into physical pages mapped at [seg_start, seg_start + filesz) */
        uint64_t copied = 0ULL;
        while (copied < ph->p_filesz) {
            uint64_t va = seg_start + copied;
            uint64_t *slot = vm_get_or_create_l3_slot(vm, va, 0);
            if (!slot) {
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

        /* Flush D-cache to PoC for I-cache coherency */
        for (uint64_t va = page_start; va < page_end; va += PAGE_SIZE) {
            uint64_t *slot = vm_get_or_create_l3_slot(vm, va, 0);
            if (slot) {
                dcache_clean_inv((const void *)(uintptr_t)(*slot & PAGE_PA_MASK), PAGE_SIZE);
            }
        }

        if (phdr_va == 0ULL &&
            eh->e_phoff >= ph->p_offset &&
            eh->e_phoff + (uint64_t)eh->e_phnum * sizeof(el0_elf64_phdr_t) <= ph->p_offset + ph->p_filesz) {
            phdr_va = seg_start + (eh->e_phoff - ph->p_offset);
        }

        if (page_start < min_va) {
            min_va = page_start;
        }
        if (page_end > max_va) {
            max_va = page_end;
        }
    }

    out->load_bias = load_bias;
    out->phdr_va   = phdr_va;
    out->entry     = eh->e_entry + load_bias;
    out->min_va    = min_va;
    out->max_va    = max_va;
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

    el0_vm_t *vm = (el0_vm_t *)kcalloc(1, sizeof(el0_vm_t));
    if (!vm) {
        return -EL0_ENOMEM;
    }
    if (vm_init(vm) < 0) {
        kfree(vm);
        rpi4_printf("[el0] failed to allocate user page tables\n");
        return -EL0_ENOMEM;
    }

    const el0_elf64_ehdr_t *eh = (const el0_elf64_ehdr_t *)elf_data;
    el0_elf_loaded_t main_info;
    int lrc = load_elf64_image(vm, elf_data, elf_size, MAIN_PIE_BASE, &main_info);
    if (lrc < 0) {
        vm_destroy(vm);
        kfree(vm);
        return lrc;
    }

    uint64_t at_base   = 0ULL;
    uint64_t run_entry = main_info.entry;
    uint64_t max_va    = main_info.max_va;

    if (main_info.has_interp) {
        uint32_t interp_sz = 0;
        int is_dir = 0;
        int st_rc = arm64_vfs_stat(main_info.interp_path, &interp_sz, &is_dir);
        if (st_rc < 0 || is_dir || interp_sz < (uint32_t)sizeof(el0_elf64_ehdr_t)) {
            rpi4_printf("[el0] PT_INTERP '%s' not found in VFS\n", main_info.interp_path);
            vm_destroy(vm);
            kfree(vm);
            return (st_rc < 0) ? st_rc : -EL0_EINVAL;
        }

        uint8_t *interp_buf = (uint8_t *)kmalloc(interp_sz);
        if (!interp_buf) {
            vm_destroy(vm);
            kfree(vm);
            return -EL0_ENOMEM;
        }
        uint32_t got = arm64_vfs_read_path(main_info.interp_path, interp_buf, interp_sz);
        if (got != interp_sz) {
            kfree(interp_buf);
            vm_destroy(vm);
            kfree(vm);
            return -EL0_EIO;
        }

        const el0_elf64_ehdr_t *ieh = (const el0_elf64_ehdr_t *)interp_buf;
        el0_elf_loaded_t interp_info;
        int irc = (ieh->e_type == EL0_ET_DYN)
            ? load_elf64_image(vm, interp_buf, (uint64_t)interp_sz, INTERP_BASE, &interp_info)
            : -EL0_EINVAL;
        kfree(interp_buf);

        if (irc < 0 || interp_info.has_interp) {
            rpi4_printf("[el0] invalid PT_INTERP image '%s'\n", main_info.interp_path);
            vm_destroy(vm);
            kfree(vm);
            return (irc < 0) ? irc : -EL0_EINVAL;
        }

        at_base   = interp_info.load_bias;
        run_entry = interp_info.entry;
        if (interp_info.max_va > max_va) {
            max_va = interp_info.max_va;
        }
    }

    /* Map 1 MiB user stack at [USER_STACK_BOTTOM, USER_STACK_TOP) */
    for (uint64_t va = USER_STACK_BOTTOM; va < USER_STACK_TOP; va += PAGE_SIZE) {
        if (!vm_map_user_page(vm, va, 1, 0)) {
            vm_destroy(vm);
            kfree(vm);
            return -EL0_ENOMEM;
        }
    }

    vm->brk_start = main_info.max_va;
    vm->brk_cur   = main_info.max_va;
    uint64_t mmap_min = (max_va + 0xFFFFULL) & ~0xFFFFULL;
    vm->mmap_next = (mmap_min > USER_MMAP_BASE) ? mmap_min : USER_MMAP_BASE;

    uint64_t brk_cap = vm->brk_start + USER_BRK_MAX_SPAN;
    if (main_info.has_interp && vm->brk_start < INTERP_BASE && brk_cap > INTERP_BASE) {
        brk_cap = INTERP_BASE;
    }
    if (brk_cap > vm->mmap_next) {
        brk_cap = vm->mmap_next;
    }
    vm->brk_limit = brk_cap;

    /* Populate Linux ELF64 initial stack (strings, random, auxv, envp, argv, argc) */
    if (argc < 0) {
        argc = 0;
    }
    if (argc > 32) {
        argc = 32;
    }
    if (argc > 0 && argv && argv[0]) {
        kstrncpy_safe(vm->exec_path, argv[0], sizeof(vm->exec_path));
    }

    uint64_t sp = USER_STACK_TOP;
    uint64_t rand_bytes[2] = { vm_next_rand(vm), vm_next_rand(vm) };
    if (push_bytes_to_user_stack(vm, &sp, rand_bytes, sizeof(rand_bytes)) < 0) {
        vm_destroy(vm);
        kfree(vm);
        return -EL0_EFAULT;
    }
    uint64_t rand_va = sp;

    static const char *default_envp[] = {
        "OS=Arctian",
        "ARCH=aarch64",
        "PATH=/bin:/usr/bin:/opt/firefox",
        "HOME=/home/user"
    };
    const int envc = (int)(sizeof(default_envp) / sizeof(default_envp[0]));
    uint64_t envp_va[4];
    for (int i = envc - 1; i >= 0; i--) {
        size_t slen = kstrlen(default_envp[i]) + 1U;
        if (push_bytes_to_user_stack(vm, &sp, default_envp[i], slen) < 0) {
            vm_destroy(vm);
            kfree(vm);
            return -EL0_EFAULT;
        }
        envp_va[i] = sp;
    }

    uint64_t argv_va[32];
    for (int i = argc - 1; i >= 0; i--) {
        const char *arg_s = (argv && argv[i]) ? argv[i] : "";
        size_t slen = kstrlen(arg_s) + 1U;
        if (push_bytes_to_user_stack(vm, &sp, arg_s, slen) < 0) {
            vm_destroy(vm);
            kfree(vm);
            return -EL0_EFAULT;
        }
        argv_va[i] = sp;
    }

    sp &= ~0xFULL;

    typedef struct { uint64_t type; uint64_t val; } aux_ent_t;
    const aux_ent_t auxv[] = {
        { EL0_AT_PHDR,   main_info.phdr_va },
        { EL0_AT_PHENT,  eh->e_phentsize },
        { EL0_AT_PHNUM,  eh->e_phnum },
        { EL0_AT_PAGESZ, PAGE_SIZE },
        { EL0_AT_BASE,   at_base },
        { EL0_AT_ENTRY,  main_info.entry },
        { EL0_AT_UID,    0ULL },
        { EL0_AT_EUID,   0ULL },
        { EL0_AT_GID,    0ULL },
        { EL0_AT_EGID,   0ULL },
        { EL0_AT_CLKTCK, 100ULL },
        { EL0_AT_SECURE, 0ULL },
        { EL0_AT_RANDOM, rand_va },
        { EL0_AT_EXECFN, (argc > 0) ? argv_va[0] : 0ULL },
        { EL0_AT_NULL,   0ULL }
    };
    const int auxc = (int)(sizeof(auxv) / sizeof(auxv[0]));

    /* Ensure final SP (pointing to argc) is 16-byte aligned */
    int total_slots = 1 + (argc + 1) + (envc + 1) + (auxc * 2);
    if ((total_slots & 1) != 0) {
        if (push_u64_to_user_stack(vm, &sp, 0ULL) < 0) {
            vm_destroy(vm);
            kfree(vm);
            return -EL0_EFAULT;
        }
    }

    for (int i = auxc - 1; i >= 0; i--) {
        if (push_u64_to_user_stack(vm, &sp, auxv[i].val) < 0 ||
            push_u64_to_user_stack(vm, &sp, auxv[i].type) < 0) {
            vm_destroy(vm);
            kfree(vm);
            return -EL0_EFAULT;
        }
    }

    if (push_u64_to_user_stack(vm, &sp, 0ULL) < 0) {
        vm_destroy(vm);
        kfree(vm);
        return -EL0_EFAULT;
    }
    for (int i = envc - 1; i >= 0; i--) {
        if (push_u64_to_user_stack(vm, &sp, envp_va[i]) < 0) {
            vm_destroy(vm);
            kfree(vm);
            return -EL0_EFAULT;
        }
    }

    if (push_u64_to_user_stack(vm, &sp, 0ULL) < 0) {
        vm_destroy(vm);
        kfree(vm);
        return -EL0_EFAULT;
    }
    for (int i = argc - 1; i >= 0; i--) {
        if (push_u64_to_user_stack(vm, &sp, argv_va[i]) < 0) {
            vm_destroy(vm);
            kfree(vm);
            return -EL0_EFAULT;
        }
    }

    if (push_u64_to_user_stack(vm, &sp, (uint64_t)argc) < 0) {
        vm_destroy(vm);
        kfree(vm);
        return -EL0_EFAULT;
    }

    g_current_vm = vm;
    el0_timer_start();
    int status = arm64_enter_el0(run_entry, sp, (uint64_t)(uintptr_t)vm->l1);
    el0_timer_stop();
    g_current_vm = NULL;

    vm_destroy(vm);
    kfree(vm);
    return status;
}

int arm64_wlf_run_bytes_argv(const uint8_t *wlf_data, uint32_t wlf_size, const char **argv, int argc) {
    if (!wlf_data || wlf_size < WLF_HEADER_SIZE) {
        rpi4_printf("[wlf] Gecersiz paket boyutu (%u)\n", wlf_size);
        el0_log_puts("[wlf] Gecersiz paket boyutu\n");
        return -EL0_EINVAL;
    }

    wlf_header_t hdr;
    kmemcpy(&hdr, wlf_data, sizeof(hdr));

    if (hdr.magic != WLF_MAGIC || hdr.version != WLF_VERSION) {
        rpi4_printf("[wlf] Gecersiz WLF1 basligi (magic=0x%08x ver=%u)\n",
                    hdr.magic, hdr.version);
        el0_log_puts("[wlf] Gecersiz WLF1 basligi\n");
        return -EL0_EINVAL;
    }
    if ((hdr.flags & WLF_FLAG_RING3_ELF) == 0U) {
        rpi4_printf("[wlf] Paket Ring-3 ELF64 bayragi tasimiyor (flags=0x%04x)\n", hdr.flags);
        el0_log_puts("[wlf] Ring-3 ELF64 bayragi yok\n");
        return -EL0_EINVAL;
    }
    if (hdr.payload_off < WLF_HEADER_SIZE ||
        hdr.payload_len < (uint32_t)sizeof(el0_elf64_ehdr_t) ||
        (uint64_t)hdr.payload_off + (uint64_t)hdr.payload_len > (uint64_t)wlf_size) {
        rpi4_printf("[wlf] Bozuk payload sinirlari (off=%u len=%u size=%u)\n",
                    hdr.payload_off, hdr.payload_len, wlf_size);
        el0_log_puts("[wlf] Bozuk payload sinirlari\n");
        return -EL0_EINVAL;
    }

    const uint8_t *elf_data = wlf_data + hdr.payload_off;
    uint32_t elf_size = hdr.payload_len;

    el0_elf64_ehdr_t eh;
    kmemcpy(&eh, elf_data, sizeof(eh));
    if (eh.e_ident[0] != 0x7FU || eh.e_ident[1] != 'E' ||
        eh.e_ident[2] != 'L'   || eh.e_ident[3] != 'F' ||
        eh.e_ident[EL0_EI_CLASS] != EL0_ELFCLASS64 ||
        eh.e_ident[EL0_EI_DATA]  != EL0_ELFDATA2LSB) {
        rpi4_printf("[wlf] Payload gecerli ELF64 degil\n");
        el0_log_puts("[wlf] Payload gecerli ELF64 degil\n");
        return -EL0_EINVAL;
    }
    if (eh.e_machine != EL0_EM_AARCH64) {
        rpi4_printf("[wlf] Paket mimarisi uyumsuz (e_machine=%u, expected=%u AArch64)\n",
                    eh.e_machine, EL0_EM_AARCH64);
        el0_log_puts("[wlf] Paket mimarisi uyumsuz\n");
        return -EL0_EINVAL;
    }

    char fallback_name[WLF_NAME_LEN + 1];
    kstrncpy_safe(fallback_name, hdr.name[0] ? hdr.name : "wlf_app", sizeof(fallback_name));
    const char *default_argv[1] = { fallback_name };
    const char **run_argv = (argv && argc > 0 && argv[0]) ? argv : default_argv;
    int run_argc = (argv && argc > 0 && argv[0]) ? argc : 1;

    return arm64_elf64_load_and_run(elf_data, (uint64_t)elf_size, run_argv, run_argc);
}

int arm64_wlf_run_bytes(const uint8_t *wlf_data, uint32_t wlf_size, const char *argv0) {
    const char *av[1] = { argv0 };
    return arm64_wlf_run_bytes_argv(wlf_data, wlf_size, av, (argv0 && argv0[0]) ? 1 : 0);
}

int arm64_wlf_run_path_argv(const char *path, const char **argv, int argc) {
    if (!path || !path[0]) {
        return -EL0_EINVAL;
    }
    uint32_t sz = 0;
    int is_dir = 0;
    int st_rc = arm64_vfs_stat(path, &sz, &is_dir);
    if (st_rc < 0 || is_dir || sz < (uint32_t)sizeof(el0_elf64_ehdr_t)) {
        rpi4_printf("[wlf] Dosya acilamadi: %s\n", path);
        el0_log_puts("[wlf] Dosya acilamadi\n");
        return (st_rc < 0) ? st_rc : -EL0_EINVAL;
    }

    uint8_t *buf = (uint8_t *)kmalloc(sz);
    if (!buf) {
        return -EL0_ENOMEM;
    }
    uint32_t got = arm64_vfs_read_path(path, buf, sz);
    if (got != sz) {
        kfree(buf);
        return -EL0_EIO;
    }

    const char *default_argv[1] = { path };
    const char **run_argv = (argv && argc > 0 && argv[0]) ? argv : default_argv;
    int run_argc = (argv && argc > 0 && argv[0]) ? argc : 1;

    int rc;
    if (buf[0] == 0x7FU && buf[1] == 'E' && buf[2] == 'L' && buf[3] == 'F') {
        rc = arm64_elf64_load_and_run(buf, (uint64_t)sz, run_argv, run_argc);
    } else {
        rc = arm64_wlf_run_bytes_argv(buf, sz, run_argv, run_argc);
    }

    kfree(buf);
    return rc;
}

int arm64_wlf_run_path(const char *path) {
    const char *av[1] = { path };
    return arm64_wlf_run_path_argv(path, av, 1);
}

extern const unsigned char g_el0_ld_musl[];
extern const unsigned int  g_el0_ld_musl_len;
extern const unsigned char g_el0_hello_dyn[];
extern const unsigned int  g_el0_hello_dyn_len;

int el0_posix_selftest(void) {
    const char *argv[] = { "/bin/el0_selftest" };
    rpi4_printf("[el0] Running AArch64 EL0 Ring-3 ELF64 selftest (%u bytes)...\n",
                g_el0_selftest_elf_len);
    int rc = arm64_elf64_load_and_run(g_el0_selftest_elf,
                                      (uint64_t)g_el0_selftest_elf_len,
                                      argv, 1);
    rpi4_printf("[el0] EL0 selftest returned cleanly to EL1 (exit_group=%d)\n", rc);

    if (g_el0_ld_musl_len > 0U && g_el0_hello_dyn_len > 0U) {
        arm64_vfs_ensure_dir("/lib");
        arm64_vfs_ensure_dir("/tmp");
        if (arm64_vfs_seed_file("/lib/ld-musl-aarch64.so.1", g_el0_ld_musl, g_el0_ld_musl_len) == 0 &&
            arm64_vfs_seed_file("/tmp/hello_dyn.elf", g_el0_hello_dyn, g_el0_hello_dyn_len) == 0) {
            rpi4_printf("[el0] Seeded /lib/ld-musl-aarch64.so.1 (%u bytes) and /tmp/hello_dyn.elf (%u bytes)\n",
                        g_el0_ld_musl_len, g_el0_hello_dyn_len);
        }
    }

    uint32_t dyn_sz = 0, interp_sz = 0;
    int dyn_dir = 0, interp_dir = 0;
    if (arm64_vfs_stat("/lib/ld-musl-aarch64.so.1", &interp_sz, &interp_dir) == 0 && !interp_dir &&
        arm64_vfs_stat("/tmp/hello_dyn.elf", &dyn_sz, &dyn_dir) == 0 && !dyn_dir && dyn_sz > 0U) {
        rpi4_printf("[el0] Running /tmp/hello_dyn.elf (%u bytes, PT_INTERP=/lib/ld-musl-aarch64.so.1)...\n", dyn_sz);
        int drc = arm64_wlf_run_path("/tmp/hello_dyn.elf");
        rpi4_printf("[el0] /tmp/hello_dyn.elf returned cleanly to EL1 (exit=%d)\n", drc);
        if (rc == 0 && drc != 0) {
            rc = drc;
        }
    }

    uint32_t wlf_sz = 0;
    int is_dir = 0;
    if (arm64_vfs_stat("/apps/rpi_diag.wlf", &wlf_sz, &is_dir) == 0 && !is_dir && wlf_sz > 0U) {
        rpi4_printf("[wlf] Running /apps/rpi_diag.wlf (%u bytes) in AArch64 EL0 Ring-3...\n", wlf_sz);
        int wrc = arm64_wlf_run_path("/apps/rpi_diag.wlf");
        uint32_t rep_sz = 0;
        int rep_dir = 0;
        int has_rep = (arm64_vfs_stat("/tmp/rpi_diag_report.txt", &rep_sz, &rep_dir) == 0 && !rep_dir);
        rpi4_printf("[wlf] /apps/rpi_diag.wlf returned cleanly to EL1 (exit=%d, /tmp/rpi_diag_report.txt=%s %u bytes)\n",
                    wrc, has_rep ? "OK" : "MISSING", rep_sz);
        if (rc == 0 && wrc != 0) {
            rc = wrc;
        }
    }
    return rc;
}
