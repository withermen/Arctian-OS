.section ".text.boot"
.global _start

#ifdef ARCTIAN_MOBILE_BUILD
/* Standard 64-byte Linux ARM64 Image boot header */
_image_header:
    b       _start                  /* 0x00: code0 - branch to kernel entry */
    .long   0                       /* 0x04: code1 */
    .quad   0x00080000              /* 0x08: text_offset (512 KB) */
    .quad   __kernel_image_size     /* 0x10: image_size */
    .quad   0x000000000000000A      /* 0x18: flags (LE, 4K pages, phys anywhere) */
    .quad   0                       /* 0x20: res2 */
    .quad   0                       /* 0x28: res3 */
    .quad   0                       /* 0x30: res4 */
    .long   0x644d5241              /* 0x38: magic ("ARM\x64") */
    .long   0                       /* 0x3C: res5 */
#endif

_start:
    /* Preserve DTB pointer passed by firmware/QEMU in x0 */
    mov     x19, x0

    /* Park secondary cores (MPIDR_EL1[1:0] != 0) */
    mrs     x1, mpidr_el1
    and     x1, x1, #3
    cbnz    x1, .Lpark

    /* Check CurrentEL (bits [3:2]) */
    mrs     x1, CurrentEL
    and     x1, x1, #0xC
    cmp     x1, #0xC
    b.eq    .Lfrom_el3
    cmp     x1, #0x8
    b.eq    .Lfrom_el2
    b       .Lel1_entry

.Lfrom_el3:
    mov     x1, #0x531          /* RW=1 (AArch64), HCE=1, RES1, NS=1 */
    msr     scr_el3, x1
    mov     x1, #0x3c9          /* DAIF masked, EL2h */
    msr     spsr_el3, x1
    adr     x1, .Lfrom_el2
    msr     elr_el3, x1
    eret

.Lfrom_el2:
    /* Allow EL1 access to FP/SIMD without trapping to EL2 */
    msr     cptr_el2, xzr

    /* Allow EL1 access to physical timer & counter */
    mrs     x1, cnthctl_el2
    orr     x1, x1, #3
    msr     cnthctl_el2, x1
    msr     cntvoff_el2, xzr

    /* Set EL1 to AArch64 (HCR_EL2.RW = 1) */
    mov     x1, #(1 << 31)
    msr     hcr_el2, x1

    /* Drop to EL1h with DAIF masked (SPSR_EL2 = 0x3c5) */
    mov     x1, #0x3c5
    msr     spsr_el2, x1
    adr     x1, .Lel1_entry
    msr     elr_el2, x1
    eret

.Lel1_entry:
    /* Enable FP/SIMD access in CPACR_EL1 (safe even with -mgeneral-regs-only) */
    mov     x1, #(3 << 20)
    msr     cpacr_el1, x1
    isb

#ifdef ARCTIAN_MOBILE_BUILD
    /* Stack grows down from below the Image header */
    adr     x1, _image_header
    mov     sp, x1
#else
    /* Stack grows down from below 0x80000 */
    ldr     x1, =_start
    mov     sp, x1
#endif

    /* Install EL1 exception vector table */
    adr     x1, _vectors
    msr     vbar_el1, x1
    isb

    /* Zero BSS (__bss_start .. __bss_end, 16-byte aligned in linker.ld) */
    ldr     x1, =__bss_start
    ldr     x2, =__bss_end
.Lbss_loop:
    cmp     x1, x2
    b.hs    .Lbss_done
    str     xzr, [x1], #8
    b       .Lbss_loop
.Lbss_done:

    /* Call C entry: arm64_kmain(uint64_t dtb_ptr) */
    mov     x0, x19
    bl      arm64_kmain

.Lpark:
    wfe
    b       .Lpark

/* --- EL1 Exception Vector Table (2048-byte aligned) --- */
.macro VEC_ENTRY id
    .align 7
    mrs     x0, esr_el1
    mrs     x1, elr_el1
    mrs     x2, far_el1
    mov     x3, #\id
    bl      arm64_exception_handler
    b       .Lpark
.endm

.section ".text"
.align 11
_vectors:
    VEC_ENTRY 0
    VEC_ENTRY 1
    VEC_ENTRY 2
    VEC_ENTRY 3

    /* Vector 4: Current EL with SP_ELx, Synchronous (supports safe MMIO probe) */
    .align 7
    stp     x0, x1, [sp, #-16]!
    ldr     x0, =g_probe_active
    ldr     w1, [x0]
    cbz     w1, .Lvec4_unhandled
    ldr     x0, =g_probe_faulted
    mov     w1, #1
    str     w1, [x0]
    mrs     x0, elr_el1
    add     x0, x0, #4
    msr     elr_el1, x0
    ldp     x0, x1, [sp], #16
    eret
.Lvec4_unhandled:
    ldp     x0, x1, [sp], #16
    mrs     x0, esr_el1
    mrs     x1, elr_el1
    mrs     x2, far_el1
    mov     x3, #4
    bl      arm64_exception_handler
    b       .Lpark

    VEC_ENTRY 5
    VEC_ENTRY 6
    VEC_ENTRY 7

    /* Vector 8 (0x400): Lower EL using AArch64, Synchronous (SVC #0 / EL0 faults) */
    .align 7
    b       .Lel0_sync_entry

    /* Vector 9 (0x480): Lower EL using AArch64, IRQ (preemptive timer / GIC) */
    .align 7
    b       .Lel0_irq_entry
    VEC_ENTRY 10
    VEC_ENTRY 11
    VEC_ENTRY 12
    VEC_ENTRY 13
    VEC_ENTRY 14
    VEC_ENTRY 15

.macro EL0_SAVE_FRAME
    sub     sp, sp, #512
    stp     q0,  q1,  [sp, #(0  * 32)]
    stp     q2,  q3,  [sp, #(1  * 32)]
    stp     q4,  q5,  [sp, #(2  * 32)]
    stp     q6,  q7,  [sp, #(3  * 32)]
    stp     q8,  q9,  [sp, #(4  * 32)]
    stp     q10, q11, [sp, #(5  * 32)]
    stp     q12, q13, [sp, #(6  * 32)]
    stp     q14, q15, [sp, #(7  * 32)]
    stp     q16, q17, [sp, #(8  * 32)]
    stp     q18, q19, [sp, #(9  * 32)]
    stp     q20, q21, [sp, #(10 * 32)]
    stp     q22, q23, [sp, #(11 * 32)]
    stp     q24, q25, [sp, #(12 * 32)]
    stp     q26, q27, [sp, #(13 * 32)]
    stp     q28, q29, [sp, #(14 * 32)]
    stp     q30, q31, [sp, #(15 * 32)]

    sub     sp, sp, #288
    stp     x0,  x1,  [sp, #(0  * 16)]
    stp     x2,  x3,  [sp, #(1  * 16)]
    stp     x4,  x5,  [sp, #(2  * 16)]
    stp     x6,  x7,  [sp, #(3  * 16)]
    stp     x8,  x9,  [sp, #(4  * 16)]
    stp     x10, x11, [sp, #(5  * 16)]
    stp     x12, x13, [sp, #(6  * 16)]
    stp     x14, x15, [sp, #(7  * 16)]
    stp     x16, x17, [sp, #(8  * 16)]
    stp     x18, x19, [sp, #(9  * 16)]
    stp     x20, x21, [sp, #(10 * 16)]
    stp     x22, x23, [sp, #(11 * 16)]
    stp     x24, x25, [sp, #(12 * 16)]
    stp     x26, x27, [sp, #(13 * 16)]
    stp     x28, x29, [sp, #(14 * 16)]
    mrs     x9,  sp_el0
    stp     x30, x9,  [sp, #(15 * 16)]
    mrs     x10, elr_el1
    mrs     x11, spsr_el1
    stp     x10, x11, [sp, #(16 * 16)]
    mrs     x12, tpidr_el0
    stp     x12, xzr, [sp, #(17 * 16)]
.endm

.Lel0_sync_entry:
    EL0_SAVE_FRAME
    mov     x0, sp
    bl      arm64_el0_sync_handler
    b       .Lel0_trap_ret

.Lel0_irq_entry:
    EL0_SAVE_FRAME
    mov     x0, sp
    bl      arm64_el0_irq_handler

.Lel0_trap_ret:
    ldp     x12, xzr, [sp, #(17 * 16)]
    msr     tpidr_el0, x12
    ldp     x10, x11, [sp, #(16 * 16)]
    msr     elr_el1,  x10
    msr     spsr_el1, x11
    ldp     x30, x9,  [sp, #(15 * 16)]
    msr     sp_el0,   x9
    ldp     x28, x29, [sp, #(14 * 16)]
    ldp     x26, x27, [sp, #(13 * 16)]
    ldp     x24, x25, [sp, #(12 * 16)]
    ldp     x22, x23, [sp, #(11 * 16)]
    ldp     x20, x21, [sp, #(10 * 16)]
    ldp     x18, x19, [sp, #(9  * 16)]
    ldp     x16, x17, [sp, #(8  * 16)]
    ldp     x14, x15, [sp, #(7  * 16)]
    ldp     x12, x13, [sp, #(6  * 16)]
    ldp     x10, x11, [sp, #(5  * 16)]
    ldp     x8,  x9,  [sp, #(4  * 16)]
    ldp     x6,  x7,  [sp, #(3  * 16)]
    ldp     x4,  x5,  [sp, #(2  * 16)]
    ldp     x2,  x3,  [sp, #(1  * 16)]
    ldp     x0,  x1,  [sp, #(0  * 16)]
    add     sp, sp, #288

    ldp     q30, q31, [sp, #(15 * 32)]
    ldp     q28, q29, [sp, #(14 * 32)]
    ldp     q26, q27, [sp, #(13 * 32)]
    ldp     q24, q25, [sp, #(12 * 32)]
    ldp     q22, q23, [sp, #(11 * 32)]
    ldp     q20, q21, [sp, #(10 * 32)]
    ldp     q18, q19, [sp, #(9  * 32)]
    ldp     q16, q17, [sp, #(8  * 32)]
    ldp     q14, q15, [sp, #(7  * 32)]
    ldp     q12, q13, [sp, #(6  * 32)]
    ldp     q10, q11, [sp, #(5  * 32)]
    ldp     q8,  q9,  [sp, #(4  * 32)]
    ldp     q6,  q7,  [sp, #(3  * 32)]
    ldp     q4,  q5,  [sp, #(2  * 32)]
    ldp     q2,  q3,  [sp, #(1  * 32)]
    ldp     q0,  q1,  [sp, #(0  * 32)]
    add     sp, sp, #512
    eret

/* int arm64_enter_el0(uint64_t entry, uint64_t user_sp, uint64_t user_ttbr0) */
.global arm64_enter_el0
arm64_enter_el0:
    ldr     x9, =g_el0_kctx
    stp     x19, x20, [x9, #0]
    stp     x21, x22, [x9, #16]
    stp     x23, x24, [x9, #32]
    stp     x25, x26, [x9, #48]
    stp     x27, x28, [x9, #64]
    stp     x29, x30, [x9, #80]
    mov     x10, sp
    mrs     x11, ttbr0_el1
    stp     x10, x11, [x9, #96]
    stp     d8,  d9,  [x9, #112]
    stp     d10, d11, [x9, #128]
    stp     d12, d13, [x9, #144]
    stp     d14, d15, [x9, #160]
    mrs     x10, daif
    mov     x11, #1
    stp     x10, x11, [x9, #176]
    mrs     x10, tpidr_el0
    str     x10, [x9, #192]

    cbz     x2, .Lel0_skip_ttbr0
    dsb     ish
    msr     ttbr0_el1, x2
    isb
    tlbi    vmalle1
    ic      iallu
    dsb     ish
    isb
.Lel0_skip_ttbr0:
    msr     tpidr_el0, xzr
    msr     elr_el1, x0
    msr     sp_el0,  x1
    msr     spsr_el1, xzr       /* EL0t, DAIF=0 (IRQs enabled) */
    isb
    eret

/* void arm64_exit_el0(int status) __attribute__((noreturn)) */
.global arm64_exit_el0
arm64_exit_el0:
    mov     w12, w0
    msr     cntp_ctl_el0, xzr
    isb
    ldr     x9, =g_el0_kctx
    ldr     x11, [x9, #184]
    cbz     x11, .Lpark

    ldp     x10, x11, [x9, #96]
    dsb     ish
    msr     ttbr0_el1, x11
    isb
    tlbi    vmalle1
    ic      iallu
    dsb     ish
    isb
    mov     sp, x10

    ldp     x10, x11, [x9, #176]
    str     xzr, [x9, #184]
    msr     daif, x10
    ldr     x10, [x9, #192]
    msr     tpidr_el0, x10

    ldp     d8,  d9,  [x9, #112]
    ldp     d10, d11, [x9, #128]
    ldp     d12, d13, [x9, #144]
    ldp     d14, d15, [x9, #160]
    ldp     x19, x20, [x9, #0]
    ldp     x21, x22, [x9, #16]
    ldp     x23, x24, [x9, #32]
    ldp     x25, x26, [x9, #48]
    ldp     x27, x28, [x9, #64]
    ldp     x29, x30, [x9, #80]
    sxtw    x0, w12
    ret

.section ".bss"
.align 4
g_el0_kctx:
    .skip   208
