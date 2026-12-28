#include "offsets.h"
#include "riscv/rvruntime-frames.h"

    .section .iram1.traps, "ax"
    .option push
    .option norvc

// ---- Into user mode and out of it ----

    .macro kernel_gp
    .option push
    .option norelax
    lla gp, __global_pointer$
    .option pop
    .endm

// void enter_user_mode(program_t *a0, uint32_t pc, uint32_t sp, const uint32_t args[4])
    .global enter_user_mode
    .type enter_user_mode, @function
enter_user_mode:
    addi sp, sp, -(FRAME_SIZE + 64)
    sw ra, (FRAME_SIZE + 0)(sp)
    sw s0, (FRAME_SIZE + 4)(sp)
    sw s1, (FRAME_SIZE + 8)(sp)
    sw s2, (FRAME_SIZE + 12)(sp)
    sw s3, (FRAME_SIZE + 16)(sp)
    sw s4, (FRAME_SIZE + 20)(sp)
    sw s5, (FRAME_SIZE + 24)(sp)
    sw s6, (FRAME_SIZE + 28)(sp)
    sw s7, (FRAME_SIZE + 32)(sp)
    sw s8, (FRAME_SIZE + 36)(sp)
    sw s9, (FRAME_SIZE + 40)(sp)
    sw s10, (FRAME_SIZE + 44)(sp)
    sw s11, (FRAME_SIZE + 48)(sp)

    csrci mstatus, MSTATUS_MIE_BIT
    sw a0, FRAME_PROGRAM(sp)
    sw a1, FRAME_PC(sp)
    sw a2, FRAME_SP(sp)
    sw gp, FRAME_GP(sp)
    sw tp, FRAME_TP(sp)
    sw tp, FRAME_KERNEL_TP(sp)
    sw sp, PROGRAM_KERNEL_SP(a0)
    lw t1, PROGRAM_OUR_VECTORS(a0)
    lw a0, 0(a3)
    lw a1, 4(a3)
    lw a2, 8(a3)
    lw a3, 12(a3)
    bnez t1, return_to_user

    // The same without mscratch, as IDF's own vectors expect.
    lw t0, FRAME_PC(sp)
    csrw mepc, t0
    csrw mcause, zero
    li t0, MSTATUS_MPP_BITS
    csrc mstatus, t0
    li t0, MSTATUS_MPIE_BIT
    csrs mstatus, t0
    lw sp, FRAME_SP(sp)
    mret

// In machine mode, with sp at the frame and all other registers the program's. An interrupt may
// come before the first instruction: it is then an ordinary one of the kernel.
    .global return_to_user
return_to_user:
    csrci mstatus, MSTATUS_MIE_BIT
    sw t0, FRAME_T0(sp)
    lw t0, FRAME_PC(sp)
    csrw mepc, t0
    csrw mcause, zero // it has a copy of the mode, and the level of interrupt to go back to
    li t0, MSTATUS_MPP_BITS
    csrc mstatus, t0
    li t0, MSTATUS_MPIE_BIT
    csrs mstatus, t0
    lw gp, FRAME_GP(sp)
    lw tp, FRAME_TP(sp)
    csrw mscratch, sp
    lw t0, FRAME_T0(sp)
    lw sp, FRAME_SP(sp)
    mret

// Where a program that ended goes on: machine mode, interrupts masked, t0 = the frame.
    .global leave_user_mode
leave_user_mode:
    csrci mstatus, MSTATUS_MIE_BIT
    mv sp, t0
    kernel_gp
    lw tp, FRAME_KERNEL_TP(sp)
    lw ra, (FRAME_SIZE + 0)(sp)
    lw s0, (FRAME_SIZE + 4)(sp)
    lw s1, (FRAME_SIZE + 8)(sp)
    lw s2, (FRAME_SIZE + 12)(sp)
    lw s3, (FRAME_SIZE + 16)(sp)
    lw s4, (FRAME_SIZE + 20)(sp)
    lw s5, (FRAME_SIZE + 24)(sp)
    lw s6, (FRAME_SIZE + 28)(sp)
    lw s7, (FRAME_SIZE + 32)(sp)
    lw s8, (FRAME_SIZE + 36)(sp)
    lw s9, (FRAME_SIZE + 40)(sp)
    lw s10, (FRAME_SIZE + 44)(sp)
    lw s11, (FRAME_SIZE + 48)(sp)
    addi sp, sp, FRAME_SIZE + 64
    csrsi mstatus, MSTATUS_MIE_BIT
    ret

// ---- Our vectors ----
// They change to the kernel's part of the stack before anything is saved. mscratch is the frame
// while a program runs, and 0 otherwise. IDF's handler then saves the registers, and believes that it
// interrupted return_to_user, in machine mode: so it can change threads as always.
// sp never has anything but a stack: the guard would see it.

// Goes on at \kernel if the kernel was running. Otherwise: sp = the frame, the kernel's gp and tp, t0
// free, everything of the program saved but the general registers.
    .macro change_stack kernel
    csrrw t0, mscratch, t0
    bnez t0, 1f
    csrrw t0, mscratch, t0
    j \kernel
1:
    sw sp, FRAME_SP(t0)
    mv sp, t0
    csrrw t0, mscratch, zero
    sw t0, FRAME_T0(sp)
    csrr t0, mepc
    sw t0, FRAME_PC(sp)
    sw gp, FRAME_GP(sp)
    sw tp, FRAME_TP(sp)
    kernel_gp
    lw tp, FRAME_KERNEL_TP(sp)
    .endm

    .macro hand_over handler
    lla t0, return_to_user
    csrw mepc, t0
    li t0, MSTATUS_MPP_BITS
    csrs mstatus, t0
    lw t0, FRAME_T0(sp)
    j \handler
    .endm

    .macro vector name, handler
\name:
    change_stack \handler
    hand_over \handler
    .endm

    vector our_interrupt, _interrupt_handler
    vector our_panic, _panic_handler
    vector our_ipc, esp_ipc_isr_handler

// Goes on at \place in machine mode, with interrupts. It must be with mret: when a program's last call
// left with a jump, the core got no more interrupts (each time tried; why isn't known). Uses t1.
    .macro leave_trap place
    lla t1, \place
    csrw mepc, t1
    csrw mcause, zero
    li t1, MSTATUS_MPP_BITS | MSTATUS_MPIE_BIT
    csrs mstatus, t1
    mret
    .endm

our_exception:
    change_stack _panic_handler
    csrr t0, mcause
    slli t0, t0, 20
    srli t0, t0, 20
    addi t0, t0, -CAUSE_ECALL
    beqz t0, 2f
    hand_over _panic_handler
2:
    // A call, without IDF: the program expects to lose the temporary registers, as in any call.
    lw t0, FRAME_PC(sp)
    addi t0, t0, 4
    sw t0, FRAME_PC(sp)
    beqz a7, 3f
    sw ra, FRAME_RA(sp)
    leave_trap 4f
4:
    call call_nothing
    lw ra, FRAME_RA(sp)
    j return_to_user
3:
    lw t0, FRAME_PROGRAM(sp)
    sw a0, PROGRAM_VALUE(t0)
    li t1, CAUSE_ECALL
    sw t1, PROGRAM_CAUSE(t0)
    mv t0, sp
    leave_trap leave_user_mode

// The interrupts' table, as IDF's _mtvt_table. Written here and not at run time, since the processor
// reads it as instructions, and so not through the data's cache.
    .balign 64
    .global our_table
our_table:
    .rept 16
    .word our_panic
    .endr
    .rept 24
    .word our_interrupt
    .endr
    .word our_panic     // 40: the watchdog of the interrupts
    .word our_panic     // 41: the cache
    .word our_interrupt // 42
    .word our_panic     // 43: the guard of the stack
    .word our_ipc       // 44: calls from the other core
    .rept 3
    .word our_interrupt
    .endr

    .balign 64
    .global our_exception_vector
our_exception_vector:
    j our_exception

// ---- The change of thread ----
// FreeRTOS's assembly calls it with the mstatus that the interrupt will return with in s11, and
// mcause in s1. They are the interrupted thread's, and with them its mode, which the next thread
// would get.
    .global __wrap_vTaskSwitchContext
    .type __wrap_vTaskSwitchContext, @function
__wrap_vTaskSwitchContext:
    addi sp, sp, -16
    sw ra, 12(sp)
    mv a0, s11
    call before_switch
    call __real_vTaskSwitchContext
    mv a0, s11
    call after_switch
    mv s11, a0
    li t0, MSTATUS_MPP_BITS
    and t1, a0, t0
    slli t0, t0, 17 // mcause has the same two bits in 28 and 29
    slli t1, t1, 17
    not t0, t0
    and s1, s1, t0
    or s1, s1, t1
    lw ra, 12(sp)
    addi sp, sp, 16
    ret

// ---- To compare with ----
// void call_with_other_stack(void *stack_end): a direct call to call_nothing, on another stack, as
// the kernel's gate does it (platform/nano/gate.S), in short.
#include "esp_private/hw_stack_guard.h"
#include "freertos/FreeRTOSConfig.h"
#include "portmacro.h"
    .global call_with_other_stack
    .type call_with_other_stack, @function
call_with_other_stack:
    .macro swap_limits // t1, t2 = the new ones; leaves in them the old ones
    lla t0, pxCurrentTCBs
    lw t0, 0(t0)
    lw t3, PORT_OFFSET_PX_STACK(t0)
    lw t6, PORT_OFFSET_PX_END_OF_STACK(t0)
    sw t1, PORT_OFFSET_PX_STACK(t0)
    sw t2, PORT_OFFSET_PX_END_OF_STACK(t0)
    ESP_HW_STACK_GUARD_SET_BOUNDS_CPU0 t4 t1 t2
    mv t1, t3
    mv t2, t6
    .endm

    csrci mstatus, MSTATUS_MIE_BIT
    ESP_HW_STACK_GUARD_MONITOR_STOP_CPU0 t4 t5
    mv t2, a0
    li t1, 4096
    sub t1, t2, t1
    swap_limits
    addi t0, a0, -32
    sw ra, 12(t0)
    sw sp, 8(t0)
    sw t1, 4(t0)
    sw t2, 0(t0)
    mv sp, t0
    ESP_HW_STACK_GUARD_MONITOR_START_CPU0 t4 t5
    csrsi mstatus, MSTATUS_MIE_BIT
    call call_nothing
    csrci mstatus, MSTATUS_MIE_BIT
    ESP_HW_STACK_GUARD_MONITOR_STOP_CPU0 t4 t5
    lw t1, 4(sp)
    lw t2, 0(sp)
    swap_limits
    lw ra, 12(sp)
    lw sp, 8(sp)
    ESP_HW_STACK_GUARD_MONITOR_START_CPU0 t4 t5
    csrsi mstatus, MSTATUS_MIE_BIT
    ret

    .option pop
