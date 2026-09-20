.text
.global jump_register_test
.type jump_register_test,%function
jump_register_test:
    sub sp,sp,#512
    stp x29,x30,[sp]
    stp x19,x20,[sp,#16]
    stp x21,x22,[sp,#32]
    stp x23,x24,[sp,#48]
    stp x25,x26,[sp,#64]
    stp x27,x28,[sp,#80]
    stp d8,d9,[sp,#96]
    stp d10,d11,[sp,#112]
    stp d12,d13,[sp,#128]
    stp d14,d15,[sp,#144]
    str x18,[sp,#160]
    .irp reg,18,19,20,21,22,23,24,25,26,27,28,29
    mov x\reg,#\reg
    .endr
    .irp reg,8,9,10,11,12,13,14,15
    mov x0,#\reg
    fmov d\reg,x0
    .endr
    add x0,sp,#192
    bl bionic_setjmp
    cbnz w0,1f
    .irp reg,18,19,20,21,22,23,24,25,26,27,28,29
    mov x\reg,#0
    .endr
    .irp reg,8,9,10,11,12,13,14,15
    fmov d\reg,xzr
    .endr
    add x0,sp,#192
    mov w1,#55
    bl bionic_longjmp
1:
    cmp w0,#55
    b.ne 2f
    .irp reg,18,19,20,21,22,23,24,25,26,27,28,29
    cmp x\reg,#\reg
    b.ne 2f
    .endr
    .irp reg,8,9,10,11,12,13,14,15
    fmov x0,d\reg
    cmp x0,#\reg
    b.ne 2f
    .endr
    mov w0,#0
    b 3f
2:
    mov w0,#1
3:
    ldp x29,x30,[sp]
    ldp x19,x20,[sp,#16]
    ldp x21,x22,[sp,#32]
    ldp x23,x24,[sp,#48]
    ldp x25,x26,[sp,#64]
    ldp x27,x28,[sp,#80]
    ldp d8,d9,[sp,#96]
    ldp d10,d11,[sp,#112]
    ldp d12,d13,[sp,#128]
    ldp d14,d15,[sp,#144]
    ldr x18,[sp,#160]
    add sp,sp,#512
    ret
.size jump_register_test,.-jump_register_test
.section .note.GNU-stack,"",%progbits
