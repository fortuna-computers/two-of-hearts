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

/* int program_call(uintptr_t function, uintptr_t first, uintptr_t second): calls function(first, second)
 * of the program in its stack, with sp at PROGRAM_SP: code_run has written both in the thread. If a stop has come, it doesn't, and what it returns means nothing.
 * A pause that has come is waited for first. */
    .global program_call
    .type program_call, @function
program_call:
    addi sp, sp, -32
    sw ra, 28(sp)
    sw s0, 24(sp)
    addi s0, sp, 32 /* so that a crash report finds the callers */
    sw a0, 8(sp)
    sw a1, 4(sp)
    sw a2, 0(sp)
enter:
    begin_change
    lbu t1, STOPPING(t0)
    bnez t1, not_entered
    lbu t1, PAUSING(t0)
    bnez t1, wait_to_enter
    sw sp, OWN_SP(t0)
    sw tp, OWN_TP(t0)
    change_limits OWN_STACK, RUNNING_STACK
#if PROTECT_PROGRAMS
    /* code_run has written the rest of the Registers. The program ends by a call, not here. */
    addi sp, t2, -(SAVE_AREA + REGISTERS_SIZE)
    sw tp, REGISTER_KERNEL_TP(sp)
    mv a0, a1
    mv a1, a2
    lla ra, program_end
    li s0, 0
    li t1, 1
    sb t1, IN_PROGRAM(t0)
    tail return_to_user
#else
    lw sp, PROGRAM_SP(t0)
    li t1, 1
    sb t1, IN_PROGRAM(t0)
    end_change

    mv t1, a0
    mv a0, a1
    mv a1, a2
    li tp, 0 /* as with memory protection: the C library knows by it that a thread has no record yet */
    jalr t1

    begin_change
    sb zero, IN_PROGRAM(t0)
    kernel_registers
    change_limits PROGRAM_STACK, OWN_STACK
    lw sp, OWN_SP(t0)
#endif
not_entered:
    end_change
    lw ra, 28(sp)
    lw s0, 24(sp)
    addi sp, sp, 32
    ret

wait_to_enter:
    end_change
    call wait_paused
    lw a0, 8(sp)
    lw a1, 4(sp)
    lw a2, 0(sp)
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
    lbu t1, ASKED(t0)
    bnez t1, look_at_asked
enter_again:
    lw a0, REGISTER_RESULT(sp)
    lw ra, REGISTER_RA(sp)
    lw s0, REGISTER_S0(sp)
    li t1, 1
    sb t1, IN_PROGRAM(t0)
    tail return_to_user

/* The program's function runs first, unless it is what made the call. */
look_at_asked:
    lbu t1, INTERRUPTED(t0)
    bnez t1, enter_again
    mv a0, t0
    call interrupt_after_call
    lla t0, pxCurrentTCBs
    lw t0, 0(t0)
    bnez a0, enter_again
    li a1, WAY_CRASHED
    j leave_change_begun
    .size program_called, . - program_called

/* The same, when the function that interrupted the program has returned. All the registers of the program must
 * come back, and the kernel has none of them: they are in the InterruptFrame, at the program's sp. */
    .global program_interrupt_ended
    .type program_interrupt_ended, @function
program_interrupt_ended:
    lla t0, pxCurrentTCBs
    lw t0, 0(t0)
    sb zero, IN_PROGRAM(t0)
    lw t1, REGISTER_SP(sp)
    sw t1, PROGRAM_SP(t0)
    sw s0, REGISTER_S0(sp)
end_interruption:
    lbu t1, STOPPING(t0)
    bnez t1, leave_stopped
    lbu t1, PAUSING(t0)
    bnez t1, wait_to_end_interruption
    mv a0, t0
    call end_interrupt
    lla t0, pxCurrentTCBs
    lw t0, 0(t0)
    li t1, INTERRUPT_AGAIN
    beq a0, t1, enter_again
    li a1, WAY_CRASHED
    bltu a0, t1, leave_change_begun

    li t1, 1
    sb t1, IN_PROGRAM(t0)
    lw a0, PROGRAM_SP(t0)
    lw ra, FRAME_RA(a0)
    .irp number, 2, 3, 4, 5, 6 /* end_interrupt has put t0 and t1 in the Registers */
    lw t\number, (FRAME_T + 4 * \number)(a0)
    .endr
    .irp number, 1, 2, 3, 4, 5, 6, 7, 0
    lw a\number, (FRAME_A + 4 * \number)(a0)
    .endr
    tail return_to_user_ready

wait_to_end_interruption:
    end_change
    call wait_paused
    begin_change
    j end_interruption
    .size program_interrupt_ended, . - program_interrupt_ended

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
    addi sp, t2, -(SAVE_AREA + CALL_FRAME_SIZE)
    sw ra, CALL_FRAME_RA(sp)
    sw s0, 40(sp)
    addi s0, sp, CALL_FRAME_SIZE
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
    lw ra, CALL_FRAME_RA(sp)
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
