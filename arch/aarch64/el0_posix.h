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
} pt_regs_arm64_t;

_Static_assert(sizeof(pt_regs_arm64_t) == 272, "pt_regs_arm64_t must be 272 bytes");
_Static_assert(offsetof(pt_regs_arm64_t, sp_el0)   == 248, "sp_el0 offset mismatch");
_Static_assert(offsetof(pt_regs_arm64_t, elr_el1)  == 256, "elr_el1 offset mismatch");
_Static_assert(offsetof(pt_regs_arm64_t, spsr_el1) == 264, "spsr_el1 offset mismatch");

/* Linux AArch64 (asm-generic/unistd.h) syscall numbers */
#define NR_io_setup         0
#define NR_ioctl            29
#define NR_openat           56
#define NR_close            57
#define NR_lseek            62
#define NR_read             63
#define NR_write            64
#define NR_writev           66
#define NR_newfstatat       79
#define NR_fstat            80
#define NR_exit             93
#define NR_exit_group       94
#define NR_set_tid_address  96
#define NR_clock_gettime    113
#define NR_rt_sigaction     134
#define NR_rt_sigprocmask   135
#define NR_uname            160
#define NR_getpid           172
#define NR_getuid           174
#define NR_geteuid          175
#define NR_getgid           176
#define NR_getegid          177
#define NR_gettid           178
#define NR_brk              214
#define NR_munmap           215
#define NR_mmap             222
#define NR_mprotect         226
#define NR_getrandom        278

/* POSIX / Linux errno values */
#define EL0_EPERM   1
#define EL0_ENOENT  2
#define EL0_EBADF   9
#define EL0_ENOMEM  12
#define EL0_EFAULT  14
#define EL0_EINVAL  22
#define EL0_ENOTTY  25
#define EL0_ESPIPE  29
#define EL0_ENOSYS  38

/* ELF64 types & constants */
#define EL0_EI_NIDENT    16
#define EL0_EI_CLASS     4
#define EL0_EI_DATA      5
#define EL0_ELFCLASS64   2
#define EL0_ELFDATA2LSB  1
#define EL0_ET_EXEC      2
#define EL0_ET_DYN       3
#define EL0_EM_AARCH64   183

#define EL0_PT_NULL      0
#define EL0_PT_LOAD      1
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

/* C trap dispatcher & ELF64 loader */
void arm64_el0_sync_handler(pt_regs_arm64_t *regs);
int  arm64_elf64_load_and_run(const void *elf_data, uint64_t elf_size, const char **argv, int argc);
int  el0_posix_selftest(void);

#endif /* ARCTIAN_AARCH64_EL0_POSIX_H */
