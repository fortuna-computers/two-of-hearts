/* vfork and its jump, for AArch64. What is saved, in this order: x19-x30, sp, d8-d15.
 * library/posix/vfork.c has the rest. */
.text
.hidden vfork_begin, vfork_jump
.globl vfork, vfork_jump
.type vfork, %function
vfork:
    mov x9, sp
    sub sp, sp, #176
    stp x19, x20, [sp]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    str x9, [sp, #96]
    stp d8, d9, [sp, #104]
    stp d10, d11, [sp, #120]
    stp d12, d13, [sp, #136]
    stp d14, d15, [sp, #152]
    mov x0, sp
    bl vfork_begin
    ldr x30, [sp, #88]
    add sp, sp, #176
    ret
.size vfork, . - vfork

.type vfork_jump, %function
vfork_jump:
    ldp x19, x20, [x0]
    ldp x21, x22, [x0, #16]
    ldp x23, x24, [x0, #32]
    ldp x25, x26, [x0, #48]
    ldp x27, x28, [x0, #64]
    ldp x29, x30, [x0, #80]
    ldr x9, [x0, #96]
    ldp d8, d9, [x0, #104]
    ldp d10, d11, [x0, #120]
    ldp d12, d13, [x0, #136]
    ldp d14, d15, [x0, #152]
    mov sp, x9
    mov w0, w1
    ret
.size vfork_jump, . - vfork_jump

.section .note.GNU-stack,"",%progbits
