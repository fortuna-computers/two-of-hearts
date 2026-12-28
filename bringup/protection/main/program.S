// The test program. It is copied to its own memory, so it uses no address of its own but relative
// ones. What it does: offsets.h.
#include "offsets.h"

    .section .rodata.program, "a"
    .option push
    .option norelax
    .balign 128
    .global program_start, program_end
program_start:
    li t0, OP_LOAD
    beq a0, t0, load
    li t0, OP_STORE
    beq a0, t0, store
    li t0, OP_JUMP
    beq a0, t0, jump
    li t0, OP_MSTATUS
    beq a0, t0, machine_register
    li t0, OP_CALLS
    beq a0, t0, call_many
    li t0, OP_WILD_SP
    beq a0, t0, wild_sp
    li t0, OP_WILD_GP
    beq a0, t0, wild_gp
    li t0, OP_WORK
    beq a0, t0, work
    li t0, OP_HARDWARE_LOOP
    beq a0, t0, hardware_loop
    li t0, OP_SELF
    beq a0, t0, self

    mul a0, a1, a2
    add a0, a0, a3
exit:
    li a7, CALL_EXIT
    ecall
load:
    lw a0, 0(a1)
    j exit
store:
    sw a2, 0(a1)
    li a0, 0
    j exit
jump:
    jr a1
machine_register:
    csrw mstatus, zero
    li a0, 0
    j exit
call_many:
    mv s0, a1
1:
    li a7, CALL_NOTHING
    ecall
    addi s0, s0, -1
    bnez s0, 1b
    li a0, 0
    j exit
wild_sp:
    mv sp, a1
1:
    j 1b
wild_gp:
    mv gp, a1
    mv tp, a1
1:
    addi a2, a2, -1
    bnez a2, 1b
    sub a0, gp, a1 // 0 if both are still as they were set
    sub t0, tp, a1
    or a0, a0, t0
    j exit
hardware_loop:
    li a0, 0
    esp.lp.setup 0, a1, 1f
    addi a0, a0, 1
    nop
1:
    nop
    j exit
self:
    lla a1, program_start
    sw zero, 0(a1)
    li a0, 0
    j exit

// Turn after turn: 64 words of its variables, from a1 + 64, and 64 of its stack are what the last turn
// wrote; s2 to s7 and the floating-point registers are what they were given. Returns how many times
// something wasn't, in a0. The turns are counted at a1 + 4.
    .macro check_register register, plus
    addi t0, a2, \plus
    beq \register, t0, 9f
    addi a0, a0, 1
9:
    .endm
    .macro set_float register, plus
    addi t0, a2, \plus
    fcvt.s.w \register, t0
    .endm
    .macro check_float register, plus
    addi t0, a2, \plus
    fcvt.s.w ft0, t0
    feq.s t0, \register, ft0
    bnez t0, 9f
    addi a0, a0, 1
9:
    .endm
    .macro fill_or_check_words what
    addi t1, a1, 64
    mv t2, sp
    li t3, 64
    add t4, a2, s0 // what they are in this turn
2:
    .ifc \what, check
    lw t5, 0(t1)
    beq t5, t4, 3f
    addi a0, a0, 1
3:
    lw t5, 0(t2)
    beq t5, t4, 4f
    addi a0, a0, 1
4:
    addi t6, t4, 1
    .else
    mv t6, t4
    .endif
    sw t6, 0(t1)
    sw t6, 0(t2)
    addi t1, t1, 4
    addi t2, t2, 4
    addi t4, t4, 7
    addi t3, t3, -1
    bnez t3, 2b
    .endm

work:
    addi sp, sp, -256
    li a0, 0
    li s0, 0
    addi s2, a2, 2
    addi s3, a2, 3
    addi s4, a2, 4
    addi s5, a2, 5
    addi s6, a2, 6
    addi s7, a2, 7
    set_float fs0, 0
    set_float fs1, 0
    fadd.s fs1, fs0, fs0 // fs1 = fs1 / 2 + fs0 leaves it as it is
    li t0, 0x3f000000
    fmv.w.x fa0, t0
    set_float fs2, 12
    set_float fs3, 13
    set_float fs4, 14
    set_float fs5, 15
    set_float ft11, 16
    fill_or_check_words fill
turn:
    fill_or_check_words check
    fmul.s fs1, fs1, fa0
    fadd.s fs1, fs1, fs0
    fadd.s ft1, fs0, fs0
    feq.s t0, ft1, fs1
    bnez t0, 1f
    addi a0, a0, 1
1:
    check_float fs2, 12
    check_float fs3, 13
    check_float fs4, 14
    check_float fs5, 15
    check_float ft11, 16
    check_register s2, 2
    check_register s3, 3
    check_register s4, 4
    check_register s5, 5
    check_register s6, 6
    check_register s7, 7
    addi s0, s0, 1
    sw s0, 4(a1)
    lw t0, 0(a1)
    beqz t0, turn
    addi sp, sp, 256
    j exit
    .balign 128
program_end:
    .option pop
