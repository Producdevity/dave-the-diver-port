/* Register layout and checksum follow AOSP arch-arm64/bionic/setjmp.S.
 * Copyright (C) 2013 The Android Open Source Project. See LICENSE. */
.text
.p2align 2
.global bionic_setjmp
.type bionic_setjmp, %function
bionic_setjmp:
    mov w1, #1
    b bionic_sigsetjmp
.size bionic_setjmp, .-bionic_setjmp

.global bionic__setjmp
.type bionic__setjmp, %function
bionic__setjmp:
    mov w1, #0
    b bionic_sigsetjmp
.size bionic__setjmp, .-bionic__setjmp

.macro save_pair first, second, offset
    eor x11, \first, x9
    eor x12, \second, x9
    stp x11, x12, [x0, #\offset]
.endm
.macro restore_pair first, second, offset
    ldp \first, \second, [x0, #\offset]
    eor \first, \first, x9
    eor \second, \second, x9
.endm

.global bionic_sigsetjmp
.type bionic_sigsetjmp, %function
bionic_sigsetjmp:
    .cfi_startproc
    hint #25
    .cfi_negate_ra_state
    stp x0, x30, [sp, #-32]!
    .cfi_def_cfa_offset 32
    .cfi_offset x30, -24
    str x18, [sp, #16]
    bl bionic_jump_prepare
    mov x9, x0
    ldr x18, [sp, #16]
    ldp x0, x30, [sp], #32
    .cfi_def_cfa_offset 0
    .cfi_restore x30
    mov x10, sp
    save_pair x30, x10, 16
    save_pair x28, x29, 32
    save_pair x26, x27, 48
    save_pair x24, x25, 64
    save_pair x22, x23, 80
    save_pair x20, x21, 96
    save_pair x18, x19, 112
    stp d14, d15, [x0, #128]
    stp d12, d13, [x0, #144]
    stp d10, d11, [x0, #160]
    stp d8, d9, [x0, #176]
    mov x11, #0
    .irp word,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23
    ldr x12, [x0, #(\word * 8)]
    eor x11, x11, x12
    .endr
    str x11, [x0, #192]
    mov w0, #0
    hint #29
    .cfi_negate_ra_state
    ret
    .cfi_endproc
.size bionic_sigsetjmp, .-bionic_sigsetjmp

.global bionic_siglongjmp
.type bionic_siglongjmp, %function
bionic_siglongjmp:
    .cfi_startproc
    stp x0, x1, [sp, #-32]!
    .cfi_def_cfa_offset 32
    str x30, [sp, #16]
    .cfi_offset x30, -16
    bl bionic_jump_validate
    mov x9, x0
    ldp x0, x1, [sp], #32
    .cfi_def_cfa_offset 0
    restore_pair x28, x29, 32
    restore_pair x26, x27, 48
    restore_pair x24, x25, 64
    restore_pair x22, x23, 80
    restore_pair x20, x21, 96
    restore_pair x18, x19, 112
    ldp d14, d15, [x0, #128]
    ldp d12, d13, [x0, #144]
    ldp d10, d11, [x0, #160]
    ldp d8, d9, [x0, #176]
    restore_pair x30, x10, 16
    .cfi_restore x30
    .cfi_negate_ra_state
    mov sp, x10
    cmp w1, #0
    csinc w0, w1, wzr, ne
    hint #29
    .cfi_negate_ra_state
    ret
    .cfi_endproc
.size bionic_siglongjmp, .-bionic_siglongjmp

.global bionic_longjmp
.set bionic_longjmp, bionic_siglongjmp
.global bionic__longjmp
.set bionic__longjmp, bionic_siglongjmp
.section .note.GNU-stack,"",%progbits
