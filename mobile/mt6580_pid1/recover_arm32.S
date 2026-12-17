.syntax unified
.arch armv7-a
.text
.align 2

.global arctian_setjmp
.type arctian_setjmp, %function
arctian_setjmp:
    stmia   r0, {r4-r11}
    mov     r1, sp
    str     r1, [r0, #32]
    str     lr, [r0, #36]
    movs    r0, #0
    bx      lr
.size arctian_setjmp, .-arctian_setjmp

.global arctian_longjmp
.type arctian_longjmp, %function
arctian_longjmp:
    ldmia   r0, {r4-r11}
    ldr     r2, [r0, #32]
    mov     sp, r2
    ldr     lr, [r0, #36]
    cmp     r1, #0
    moveq   r1, #1
    mov     r0, r1
    bx      lr
.size arctian_longjmp, .-arctian_longjmp
