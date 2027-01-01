/* vfork and its jump, for RISC-V with single decimals. What is saved, in this order: ra, sp, s0-s11, fs0-fs11.
 * library/posix/vfork.c has the rest. */
.text
.hidden vfork_begin, vfork_jump
.globl vfork, vfork_jump
.type vfork, @function
vfork:
    addi sp, sp, -112
    sw ra, 0(sp)
    addi t0, sp, 112
    sw t0, 4(sp)
    sw s0, 8(sp)
    sw s1, 12(sp)
    sw s2, 16(sp)
    sw s3, 20(sp)
    sw s4, 24(sp)
    sw s5, 28(sp)
    sw s6, 32(sp)
    sw s7, 36(sp)
    sw s8, 40(sp)
    sw s9, 44(sp)
    sw s10, 48(sp)
    sw s11, 52(sp)
    fsw fs0, 56(sp)
    fsw fs1, 60(sp)
    fsw fs2, 64(sp)
    fsw fs3, 68(sp)
    fsw fs4, 72(sp)
    fsw fs5, 76(sp)
    fsw fs6, 80(sp)
    fsw fs7, 84(sp)
    fsw fs8, 88(sp)
    fsw fs9, 92(sp)
    fsw fs10, 96(sp)
    fsw fs11, 100(sp)
    mv a0, sp
    call vfork_begin
    lw ra, 0(sp)
    addi sp, sp, 112
    ret
.size vfork, . - vfork

.type vfork_jump, @function
vfork_jump:
    lw ra, 0(a0)
    lw s0, 8(a0)
    lw s1, 12(a0)
    lw s2, 16(a0)
    lw s3, 20(a0)
    lw s4, 24(a0)
    lw s5, 28(a0)
    lw s6, 32(a0)
    lw s7, 36(a0)
    lw s8, 40(a0)
    lw s9, 44(a0)
    lw s10, 48(a0)
    lw s11, 52(a0)
    flw fs0, 56(a0)
    flw fs1, 60(a0)
    flw fs2, 64(a0)
    flw fs3, 68(a0)
    flw fs4, 72(a0)
    flw fs5, 76(a0)
    flw fs6, 80(a0)
    flw fs7, 84(a0)
    flw fs8, 88(a0)
    flw fs9, 92(a0)
    flw fs10, 96(a0)
    flw fs11, 100(a0)
    lw sp, 4(a0) /* last: what is read may be below it, where a function of process_on_signal writes */
    mv a0, a1
    ret
.size vfork_jump, . - vfork_jump

.section .note.GNU-stack,"",%progbits
