#ifndef ARCTIAN_AARCH64_EL0_POSIX_H
#define ARCTIAN_AARCH64_EL0_POSIX_H

#include <stdint.h>
#include <stddef.h>

/* Saved EL0 trap frame on EL1 stack (matches boot.S .Lel0_sync_entry) */
typedef struct pt_regs_arm64 {
    uint64_t regs[31];   /* x0 .. x30 */
    uint64_t sp_el0;     /* offset 248 */
    uint64_t elr_el1;    /* offset 256 */
    uint64_t spsr_el1;   /* offset 264 */
    uint64_t tpidr_el0;  /* offset 272 */
    uint64_t __pad;      /* offset 280 (16-byte stack alignment) */
} pt_regs_arm64_t;

_Static_assert(sizeof(pt_regs_arm64_t) == 288, "pt_regs_arm64_t must be 288 bytes");
_Static_assert(offsetof(pt_regs_arm64_t, sp_el0)    == 248, "sp_el0 offset mismatch");
_Static_assert(offsetof(pt_regs_arm64_t, elr_el1)   == 256, "elr_el1 offset mismatch");
_Static_assert(offsetof(pt_regs_arm64_t, spsr_el1)  == 264, "spsr_el1 offset mismatch");
_Static_assert(offsetof(pt_regs_arm64_t, tpidr_el0) == 272, "tpidr_el0 offset mismatch");

/* Linux AArch64 (asm-generic/unistd.h) syscall numbers */
#define NR_io_setup          0
#define NR_getcwd            17
#define NR_eventfd2          19
#define NR_epoll_create1     20
#define NR_epoll_ctl         21
#define NR_epoll_pwait       22
#define NR_dup               23
#define NR_dup3              24
#define NR_fcntl             25
#define NR_ioctl             29
#define NR_mkdirat           34
#define NR_unlinkat          35
#define NR_ftruncate         46
#define NR_fallocate         47
#define NR_faccessat         48
#define NR_chdir             49
#define NR_fchdir            50
#define NR_openat            56
#define NR_close             57
#define NR_pipe2             59
#define NR_getdents64        61
#define NR_lseek             62
#define NR_read              63
#define NR_write             64
#define NR_readv             65
#define NR_writev            66
#define NR_pread64           67
#define NR_pwrite64          68
#define NR_ppoll             73
#define NR_readlinkat        78
#define NR_newfstatat        79
#define NR_fstat             80
#define NR_exit              93
#define NR_exit_group        94
#define NR_set_tid_address   96
#define NR_futex             98
#define NR_set_robust_list   99
#define NR_get_robust_list   100
#define NR_nanosleep         101
#define NR_clock_gettime     113
#define NR_clock_getres      114
#define NR_clock_nanosleep   115
#define NR_sched_getaffinity 123
#define NR_sched_yield       124
#define NR_kill              129
#define NR_tkill             130
#define NR_tgkill            131
#define NR_sigaltstack       132
#define NR_rt_sigaction      134
#define NR_rt_sigprocmask    135
#define NR_getresuid         148
#define NR_getresgid         150
#define NR_uname             160
#define NR_prctl             167
#define NR_getpid            172
#define NR_getppid           173
#define NR_getuid            174
#define NR_geteuid           175
#define NR_getgid            176
#define NR_getegid           177
#define NR_gettid            178
#define NR_sysinfo           179
#define NR_socket            198
#define NR_socketpair        199
#define NR_bind              200
#define NR_listen            201
#define NR_accept            202
#define NR_connect           203
#define NR_getsockname       204
#define NR_getpeername       205
#define NR_sendto            206
#define NR_recvfrom          207
#define NR_setsockopt        208
#define NR_getsockopt        209
#define NR_shutdown          210
#define NR_sendmsg           211
#define NR_recvmsg           212
#define NR_brk               214
#define NR_munmap            215
#define NR_clone             220
#define NR_mmap              222
#define NR_mprotect          226
#define NR_madvise           233
#define NR_accept4           242
#define NR_renameat2         276
#define NR_getrandom         278
#define NR_memfd_create      279
#define NR_statx             291
#define NR_rseq              293
#define NR_faccessat2        439
#define NR_epoll_pwait2      441

/* Arctian Ring-3 Graphics, Input & Clipboard Bridge syscalls (500..508) */
#define NR_arctian_gfx_create    500
#define NR_arctian_gfx_present   501
#define NR_arctian_gfx_poll      502
#define NR_arctian_gfx_resize    503
#define NR_arctian_gfx_destroy   504
#define NR_arctian_shm_create    505
#define NR_arctian_clip_get      506
#define NR_arctian_clip_set      507
#define NR_arctian_gfx_set_flags 508

/* POSIX / Linux errno values */
#define EL0_EPERM        1
#define EL0_ENOENT       2
#define EL0_ESRCH        3
#define EL0_EINTR        4
#define EL0_EIO          5
#define EL0_EBADF        9
#define EL0_EAGAIN       11
#define EL0_EWOULDBLOCK  11
#define EL0_ENOMEM       12
#define EL0_EACCES       13
#define EL0_EFAULT       14
#define EL0_EBUSY        16
#define EL0_EEXIST       17
#define EL0_ENOTDIR      20
#define EL0_EISDIR       21
#define EL0_EINVAL       22
#define EL0_EMFILE       24
#define EL0_ENOTTY       25
#define EL0_ENOSPC       28
#define EL0_ESPIPE       29
#define EL0_EPIPE        32
#define EL0_ERANGE       34
#define EL0_ENOSYS       38
#define EL0_ENOTSOCK        88
#define EL0_EDESTADDRREQ    89
#define EL0_EMSGSIZE        90
#define EL0_EPROTONOSUPPORT 93
#define EL0_ESOCKTNOSUPPORT 94
#define EL0_EOPNOTSUPP      95
#define EL0_EAFNOSUPPORT    97
#define EL0_EADDRINUSE      98
#define EL0_EADDRNOTAVAIL   99
#define EL0_ENETUNREACH     101
#define EL0_ECONNRESET      104
#define EL0_EISCONN         106
#define EL0_ENOTCONN        107
#define EL0_ETIMEDOUT       110
#define EL0_ECONNREFUSED    111
#define EL0_EALREADY        114
#define EL0_EINPROGRESS     115

#define EL0_SOCK_STREAM     1
#define EL0_SOCK_DGRAM      2
#define EL0_IPPROTO_IP      0
#define EL0_IPPROTO_TCP     6
#define EL0_IPPROTO_UDP     17
#define EL0_MSG_DONTWAIT    0x40
#define EL0_MAX_THREADS          64
#define EL0_CLONE_VM             0x00000100ULL
#define EL0_CLONE_FS             0x00000200ULL
#define EL0_CLONE_FILES          0x00000400ULL
#define EL0_CLONE_SIGHAND        0x00000800ULL
#define EL0_CLONE_PARENT         0x00008000ULL
#define EL0_CLONE_THREAD         0x00010000ULL
#define EL0_CLONE_SYSVSEM        0x00040000ULL
#define EL0_CLONE_SETTLS         0x00080000ULL
#define EL0_CLONE_PARENT_SETTID  0x00100000ULL
#define EL0_CLONE_CHILD_CLEARTID 0x00200000ULL
#define EL0_CLONE_DETACHED       0x00400000ULL
#define EL0_CLONE_CHILD_SETTID   0x01000000ULL

/* Linux AArch64 openat / lseek / unlinkat / fcntl flags */
#define EL0_O_ACCMODE   0x0003
#define EL0_O_RDONLY    0x0000
#define EL0_O_WRONLY    0x0001
#define EL0_O_RDWR      0x0002
#define EL0_O_CREAT     0100
#define EL0_O_EXCL      0200
#define EL0_O_TRUNC     01000
#define EL0_O_APPEND    02000
#define EL0_O_NONBLOCK  04000
#define EL0_O_DIRECTORY 040000
#define EL0_O_NOFOLLOW  0100000
#define EL0_O_CLOEXEC   02000000
#define EL0_O_PATH      010000000
#define EL0_FD_CLOEXEC  1
#define EL0_AT_REMOVEDIR  0x200
#define EL0_AT_EMPTY_PATH 0x1000
#define EL0_SEEK_SET    0
#define EL0_SEEK_CUR    1
#define EL0_SEEK_END    2

/* ELF64 types & constants */
#define EL0_EI_NIDENT    16
#define EL0_EI_CLASS     4
#define EL0_EI_DATA      5
#define EL0_ELFCLASS64   2
#define EL0_ELFDATA2LSB  1
#define EL0_ET_EXEC      2
#define EL0_ET_DYN       3
#define EL0_EM_X86_64    62
#define EL0_EM_AARCH64   183

#define EL0_PT_NULL      0
#define EL0_PT_LOAD      1
#define EL0_PT_INTERP    3
#define EL0_PT_PHDR      6

#define EL0_PF_X         1U
#define EL0_PF_W         2U
#define EL0_PF_R         4U

/* Auxiliary vector types */
#define EL0_AT_NULL      0ULL
#define EL0_AT_PHDR      3ULL
#define EL0_AT_PHENT     4ULL
#define EL0_AT_PHNUM     5ULL
#define EL0_AT_PAGESZ    6ULL
#define EL0_AT_BASE      7ULL
#define EL0_AT_ENTRY     9ULL
#define EL0_AT_UID       11ULL
#define EL0_AT_EUID      12ULL
#define EL0_AT_GID       13ULL
#define EL0_AT_EGID      14ULL
#define EL0_AT_CLKTCK    17ULL
#define EL0_AT_SECURE    23ULL
#define EL0_AT_RANDOM    25ULL
#define EL0_AT_EXECFN    31ULL

typedef struct {
    uint8_t  e_ident[EL0_EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} el0_elf64_ehdr_t;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} el0_elf64_phdr_t;

_Static_assert(sizeof(el0_elf64_ehdr_t) == 64, "Elf64_Ehdr size");
_Static_assert(sizeof(el0_elf64_phdr_t) == 56, "Elf64_Phdr size");

/* Assembly helpers in boot.S */
int  arm64_enter_el0(uint64_t entry, uint64_t user_sp, uint64_t user_ttbr0);
void arm64_exit_el0(int status) __attribute__((noreturn));

/* C trap dispatcher, ELF64 & .wlf loader */
void arm64_el0_sync_handler(pt_regs_arm64_t *regs);
int  arm64_el0_is_active(void);
void arm64_el0_irq_handler(pt_regs_arm64_t *regs);
int  arm64_elf64_load_and_run(const void *elf_data, uint64_t elf_size, const char **argv, int argc);
int  arm64_wlf_run_bytes(const uint8_t *wlf_data, uint32_t wlf_size, const char *argv0);
int  arm64_wlf_run_bytes_argv(const uint8_t *wlf_data, uint32_t wlf_size, const char **argv, int argc);
int  arm64_wlf_run_path(const char *path);
int  arm64_wlf_run_path_argv(const char *path, const char **argv, int argc);
int  el0_posix_selftest(void);

#endif /* ARCTIAN_AARCH64_EL0_POSIX_H */
