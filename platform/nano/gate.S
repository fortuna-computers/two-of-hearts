/* The changes of stack: into a program, through its gate into the kernel, and back. What each
 * stack is for: doc/internals/nano.md "Programs".
 *
 * FreeRTOS sets the limits of the stack guard from the task's struct at each switch, and looks
 * for the save area of the coprocessors at the end of the stack given there. So all of that
 * changes together with sp, with interrupts masked and the guard off. Nothing is stored below
 * the program's sp, which may be at the end of its stack.
 *
 * With memory protection (PROTECT_PROGRAMS), a program is entered and left through traps.S, and only
 * the start and the end of a program change FreeRTOS's struct: from one to the other it has the
 * kernel's stack, since that is where the program's registers are saved.
 *
 * All the kernel's threads, and so all programs, run on core 0. A Thread starts with its
 * FreeRTOS struct, so FreeRTOS's current task is also our Thread. */
#include "esp_private/hw_stack_guard.h"
#include "freertos/FreeRTOSConfig.h"
#include "portmacro.h"

#include "gate.h"

#define MSTATUS_MIE 8

/* What FreeRTOS's struct has while the program runs. */
#if PROTECT_PROGRAMS
#define RUNNING_STACK KERNEL_STACK
#else
#define RUNNING_STACK PROGRAM_STACK
#endif

/* t0 = the thread. Uses t4 and t5. */
.macro begin_change
    csrci mstatus, MSTATUS_MIE
    lla t0, pxCurrentTCBs
    lw t0, 0(t0)
    ESP_HW_STACK_GUARD_MONITOR_STOP_CPU0 t4 t5
.endm

.macro end_change
    ESP_HW_STACK_GUARD_MONITOR_START_CPU0 t4 t5
    csrsi mstatus, MSTATUS_MIE
.endm

/* From one stack of the thread to another: all but sp. Leaves in t2 the end of the new one, above
 * its save area. Uses t1 and t3 too. */
.macro change_limits from, to
    lw t1, (\from + 4)(t0)
    lw t2, (\to + 4)(t0)
    .irp word, 0, 4, 8, 12, 16, 20, 24, 28
    lw t3, (\word - SAVE_AREA)(t1)
    sw t3, (\word - SAVE_AREA)(t2)
    .endr
    lw t1, \to(t0)
    sw t1, PORT_OFFSET_PX_STACK(t0)
    sw t2, PORT_OFFSET_PX_END_OF_STACK(t0)
    ESP_HW_STACK_GUARD_SET_BOUNDS_CPU0 t3 t1 t2
.endm

/* The kernel's, whatever the program did with them. */
.macro kernel_registers
    .option push
    .option norelax
    lla gp, __global_pointer$
    .option pop
    lw tp, OWN_TP(t0)
.endm

    .section .text

/* int program_call(int (*entry)(Gate *), Gate *gate): calls entry(gate) in the part of this
 * thread's stack below here, whose end it writes in the thread. If a stop has come, it doesn't, and
 * what it returns means nothing. A pause that has come is waited for first. */
    .global program_call
    .type program_call, @function
program_call:
    addi sp, sp, -16
    sw ra, 12(sp)
    sw s0, 8(sp)
    addi s0, sp, 16 /* so that a crash report finds the callers */
    sw a0, 4(sp)
    sw a1, 0(sp)
enter:
    begin_change
    lbu t1, STOPPING(t0)
    bnez t1, not_entered
    lbu t1, PAUSING(t0)
    bnez t1, wait_to_enter
    andi t1, sp, -128
    sw t1, (PROGRAM_STACK + 4)(t0)
    sw sp, OWN_SP(t0)
    sw tp, OWN_TP(t0)
    change_limits OWN_STACK, RUNNING_STACK
#if PROTECT_PROGRAMS
    /* code_run has written the rest of the Registers. The program ends by a call, not here. */
    addi sp, t2, -(SAVE_AREA + REGISTERS_SIZE)
    sw tp, REGISTER_KERNEL_TP(sp)
    lw t1, (PROGRAM_STACK + 4)(t0)
    srli t3, t1, 2 /* as the processor wants the limits of an area */
    sw t3, (REGISTER_AREAS + 16)(sp)
    addi t1, t1, -SAVE_AREA
    sw t1, REGISTER_SP(sp)
    mv a0, a1
    lla ra, program_end
    li s0, 0
    li t1, 1
    sb t1, IN_PROGRAM(t0)
    tail return_to_user
#else
    addi sp, t2, -SAVE_AREA
    li t1, 1
    sb t1, IN_PROGRAM(t0)
    end_change

    mv t1, a0
    mv a0, a1
    jalr t1

    begin_change
    sb zero, IN_PROGRAM(t0)
    kernel_registers
    change_limits PROGRAM_STACK, OWN_STACK
    lw sp, OWN_SP(t0)
#endif
not_entered:
    end_change
    lw ra, 12(sp)
    lw s0, 8(sp)
    addi sp, sp, 16
    ret

wait_to_enter:
    end_change
    call wait_paused
    lw a0, 4(sp)
    lw a1, 0(sp)
    j enter
    .size program_call, . - program_call

#if PROTECT_PROGRAMS
/* From traps.S, when a program calls its gate: with sp at its Registers, gp and tp the kernel's,
 * interrupts masked and the guard off. Calls handler(context, number, args). */
    .global program_called
    .type program_called, @function
program_called:
    lla t0, pxCurrentTCBs
    lw t0, 0(t0)
    sb zero, IN_PROGRAM(t0)
    lw t1, REGISTER_SP(sp)
    sw t1, PROGRAM_SP(t0)
    sw s0, REGISTER_S0(sp)
    addi s0, sp, REGISTERS_SIZE
    sw a1, (REGISTER_ARGS + 0)(sp)
    sw a2, (REGISTER_ARGS + 4)(sp)
    sw a3, (REGISTER_ARGS + 8)(sp)
    sw a4, (REGISTER_ARGS + 12)(sp)
    sw a5, (REGISTER_ARGS + 16)(sp)
    sw a6, (REGISTER_ARGS + 20)(sp)
    lw t6, HANDLER(t0)
    mv a1, a0
    lw a0, CONTEXT(t0)
    addi a2, sp, REGISTER_ARGS
    end_change

    jalr t6
    sw a0, REGISTER_RESULT(sp)

go_back:
    begin_change
    lbu t1, STOPPING(t0)
    bnez t1, leave_stopped
    lbu t1, PAUSING(t0)
    bnez t1, wait_to_go_back
    lw a0, REGISTER_RESULT(sp)
    lw ra, REGISTER_RA(sp)
    lw s0, REGISTER_S0(sp)
    li t1, 1
    sb t1, IN_PROGRAM(t0)
    tail return_to_user
    .size program_called, . - program_called

/* The same, when the program's first function returned. */
    .global program_returned
    .type program_returned, @function
program_returned:
    lla t0, pxCurrentTCBs
    lw t0, 0(t0)
    sb zero, IN_PROGRAM(t0)
    sw a0, RESULT(t0)
    li a1, WAY_FINISHED
    j leave_change_begun
    .size program_returned, . - program_returned

#else
/* The Gate that programs get. Calls handler(context, number, args) on the kernel's stack. */
    .global program_gate
    .type program_gate, @function
program_gate:
    begin_change
    lw t1, PROGRAM_STACK(t0)
    bltu sp, t1, overflowed
    sb zero, IN_PROGRAM(t0)
    sw sp, PROGRAM_SP(t0)
    change_limits PROGRAM_STACK, KERNEL_STACK
    addi sp, t2, -(SAVE_AREA + 48)
    sw ra, 44(sp)
    sw s0, 40(sp)
    addi s0, sp, 48
    sw a1, 0(sp)
    sw a2, 4(sp)
    sw a3, 8(sp)
    sw a4, 12(sp)
    sw a5, 16(sp)
    sw a6, 20(sp)
    kernel_registers
    lw t6, HANDLER(t0)
    mv a1, a0
    lw a0, CONTEXT(t0)
    mv a2, sp
    end_change

    jalr t6
    sw a0, 24(sp)

go_back:
    begin_change
    lbu t1, STOPPING(t0)
    bnez t1, leave_stopped
    lbu t1, PAUSING(t0)
    bnez t1, wait_to_go_back
    lw a0, 24(sp)
    lw ra, 44(sp)
    lw s0, 40(sp)
    change_limits KERNEL_STACK, PROGRAM_STACK
    lw sp, PROGRAM_SP(t0)
    li t1, 1
    sb t1, IN_PROGRAM(t0)
    end_change
    ret
    .size program_gate, . - program_gate
#endif

wait_to_go_back:
    end_change
    call wait_paused
    j go_back

/* Back to code_run, which ends the change: sp is the thread's own again only after longjmp. */
leave_stopped:
    change_limits KERNEL_STACK, OWN_STACK
    addi a0, t0, WAY_OUT
    li a1, WAY_STOPPED
    call longjmp

#if !PROTECT_PROGRAMS
/* The stack ran out so shortly before the call that the guard's interrupt hasn't come yet. */
overflowed:
    sb zero, IN_PROGRAM(t0)
    li t1, 1
    sb t1, CRASH_OVERFLOW(t0)
    addi t1, ra, -2 /* inside the instruction that called */
    sw t1, CRASH_INSTRUCTION(t0)
    li a1, WAY_CRASHED
    j leave_change_begun
#endif

/* Where a program goes on, in place of its next instruction, when code.c has taken it out: with
 * any sp, and with interrupts masked or not. One for each way. */
    .global leave_program_stopped
    .type leave_program_stopped, @function
leave_program_stopped:
    li a1, WAY_STOPPED
    j leave
    .size leave_program_stopped, . - leave_program_stopped

    .global leave_program_crashed
    .type leave_program_crashed, @function
leave_program_crashed:
    li a1, WAY_CRASHED
leave:
    begin_change
leave_change_begun:
    lw sp, (KERNEL_STACK + 4)(t0) /* empty, since the program was running */
    addi sp, sp, -SAVE_AREA
    kernel_registers
    change_limits RUNNING_STACK, OWN_STACK
    addi a0, t0, WAY_OUT
    call longjmp
    .size leave_program_crashed, . - leave_program_crashed
