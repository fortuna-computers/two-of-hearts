/* With memory protection, how the processor goes into a program and what brings it back.
 *
 * A program runs in user mode, where it may touch only its areas (protection.c). Everything that
 * takes the processor from it (an interrupt, a fault, a call to the kernel) comes to the tables here
 * and not to IDF's, on core 0. They change to the kernel's stack of the program before anything is
 * saved, so whatever sp the program has, nothing is written there. IDF's own handlers then go on as
 * always: to them, the thread was running return_to_user, in the kernel.
 *
 * mscratch is the program's Registers (code.c) while it runs, and 0 while the kernel does. The guard
 * of the stack is off while a program runs: its areas already stop it, and its sp isn't in the stack
 * that FreeRTOS knows. */
#include "gate.h"

#if PROTECT_PROGRAMS
#include "esp_private/hw_stack_guard.h"

#define MSTATUS_MIE 0x8
#define MSTATUS_MPIE 0x80
#define MSTATUS_MPP 0x1800
#define CAUSE_CALL 8 /* ecall, in user mode */
#define FIRST_ADDRESS 0x3b0 /* pmpaddr0 */
#define FIRST_RULES 0x3a0   /* pmpcfg0, for the entries 0 to 3 */

    /* In the internal memory, as IDF's. */
    .section .iram1.traps, "ax"
    .option push
    .option norvc

/* t1 = the GivenAreas. Uses t0. */
.macro give_area number, entry
    lw t0, (4 * \number)(t1)
    csrw (FIRST_ADDRESS + \entry), t0
.endm

/* In the kernel, with sp at the Registers and all the others already the program's. An interrupt that
 * comes before the first instruction is one of the kernel, and so is any switch to another thread. */
    .global return_to_user
    .type return_to_user, @function
return_to_user:
    csrci mstatus, MSTATUS_MIE
    sw t0, REGISTER_T0(sp)
    sw t1, REGISTER_T1(sp)
/* The same, with interrupts already masked, and t0 and t1 already in the Registers. */
    .global return_to_user_ready
return_to_user_ready:
    ESP_HW_STACK_GUARD_MONITOR_STOP_CPU0 t0 t1
    /* Another program may have run since. */
    .irp area, 0, 1, 2
    lw t0, (REGISTER_AREAS + 4 * \area)(sp)
    csrw (FIRST_ADDRESS + PROGRAM_ENTRY + \area), t0
    .endr
    lw t1, REGISTER_GIVEN(sp)
    .irp area, 0, 1
    lw t0, (GIVEN_AREAS_FIRST_STACK + 4 * \area)(t1)
    csrw (FIRST_ADDRESS + PROGRAM_ENTRY + 3 + \area), t0
    .endr
    give_area 0, 15
    give_area 1, 24
    give_area 2, 25
    give_area 3, 26
    give_area 4, 28
    give_area 5, 29
    give_area 6, 30
    give_area 7, 31
    li t0, 0xff000000
    csrc FIRST_RULES + 3, t0
    lw t0, GIVEN_AREAS_RULES(t1)
    csrs FIRST_RULES + 3, t0
    lw t0, (GIVEN_AREAS_RULES + 4)(t1) /* the bootloader has locked 27, which stays as it is */
    csrw FIRST_RULES + 6, t0
    lw t0, (GIVEN_AREAS_RULES + 8)(t1)
    csrw FIRST_RULES + 7, t0
    lw t0, REGISTER_PC(sp)
    csrw mepc, t0
    csrw mcause, zero /* it has a copy of the mode, and the level of interrupts to go back to */
    li t0, MSTATUS_MPP
    csrc mstatus, t0
    li t0, MSTATUS_MPIE
    csrs mstatus, t0
    lw gp, REGISTER_GP(sp)
    lw tp, REGISTER_TP(sp)
    csrw mscratch, sp
    lw t1, REGISTER_T1(sp)
    lw t0, REGISTER_T0(sp)
    lw sp, REGISTER_SP(sp)
    mret
    .size return_to_user, . - return_to_user

/* If the kernel was running, goes on at \kernel, with nothing changed. Otherwise leaves sp at the
 * Registers, gp and tp the kernel's, and t0 free. */
.macro change_stack kernel
    csrrw t0, mscratch, t0
    bnez t0, 1f
    csrrw t0, mscratch, t0
    j \kernel
1:
    sw sp, REGISTER_SP(t0)
    mv sp, t0
    csrrw t0, mscratch, zero
    sw t0, REGISTER_T0(sp)
    csrr t0, mepc
    sw t0, REGISTER_PC(sp)
    sw gp, REGISTER_GP(sp)
    sw tp, REGISTER_TP(sp)
    .option push
    .option norelax
    lla gp, __global_pointer$
    .option pop
    lw tp, REGISTER_KERNEL_TP(sp)
.endm

/* Goes on in IDF's handler, which comes back to return_to_user. */
.macro hand_over handler
    lla t0, return_to_user
    csrw mepc, t0
    li t0, MSTATUS_MPP
    csrs mstatus, t0
    lw t0, REGISTER_T0(sp)
    j \handler
.endm

.macro vector name, handler
\name:
    change_stack \handler
    hand_over \handler
.endm

    vector interrupt, _interrupt_handler
    vector panic, _panic_handler
    vector ipc, esp_ipc_isr_handler

exception:
    change_stack _panic_handler
    csrr t0, mcause
    slli t0, t0, 20
    srli t0, t0, 20
    addi t0, t0, -CAUSE_CALL
    beqz t0, called
    hand_over _panic_handler

/* As in any call, the program expects to lose the temporary registers. gate.S goes on, with
 * interrupts masked. It must be by mret: after a jump the core gets no more interrupts. */
called:
    lw t0, REGISTER_PC(sp)
    addi t0, t0, 4
    sw t0, REGISTER_PC(sp)
    sw ra, REGISTER_RA(sp)
    lla t1, program_called
    li t0, ECALL_INTERRUPT_END
    bne a7, t0, 1f
    lla t1, program_interrupt_ended
1:
    bnez a7, 2f
    lla t1, program_returned
2:
    csrw mepc, t1
    csrw mcause, zero
    li t1, MSTATUS_MPP
    csrs mstatus, t1
    li t1, MSTATUS_MPIE
    csrc mstatus, t1
    mret

/* The interrupts, in the places of IDF's _mtvt_table: protection_init checks that they still are the
 * same. Not written at run time, since the processor reads it past the data's cache. */
    .balign 64
    .global trap_table
trap_table:
    .rept 16
    .word panic
    .endr
    .rept 24
    .word interrupt
    .endr
    .word panic     /* 40: the watchdog of the interrupts */
    .word panic     /* 41: the cache */
    .word interrupt
    .word panic     /* 43: the guard of the stack */
    .word ipc       /* 44: calls from the other core */
    .rept 3
    .word interrupt
    .endr

    .balign 64
    .global trap_exception
trap_exception:
    j exception

/* The only page of ours that programs may run, the same for all. */
    .balign PROGRAM_PAGE_SIZE
    .global program_page
program_page:

/* The Gate that programs get. */
    .global program_gate
    .type program_gate, @function
program_gate:
    li a7, ECALL_GATE
    ecall
    ret
    .size program_gate, . - program_gate

/* Where the program's first function returns to, with its result. */
    .global program_end
    .type program_end, @function
program_end:
    li a7, ECALL_END
    ecall
    .size program_end, . - program_end

/* Where a program goes on when its function interrupts it: with sp at the InterruptFrame, and the function
 * in a0. The kernel can't keep these registers: FreeRTOS saves them only when another thread wants them.
 * The short instructions, or it wouldn't fit in the page. */
    .option push
    .option rvc
.macro each_float instruction
    .set float_place, FRAME_FLOATS
    .irp register, ft0, ft1, ft2, ft3, ft4, ft5, ft6, ft7, ft8, ft9, ft10, ft11, fa0, fa1, fa2, fa3, fa4, fa5, fa6, fa7
    \instruction \register, float_place(sp)
    .set float_place, float_place + 4
    .endr
.endm
    .global program_interrupt
    .type program_interrupt, @function
program_interrupt:
    each_float fsw
    frcsr t0
    sw t0, FRAME_FCSR(sp)
    jalr a0
    lw t0, FRAME_FCSR(sp)
    fscsr t0
    each_float flw
    li a7, ECALL_INTERRUPT_END
    ecall
    .size program_interrupt, . - program_interrupt
    .option pop
    .if . - program_page > PROGRAM_PAGE_SIZE
    .error "the page that programs may run is too small"
    .endif
    .balign PROGRAM_PAGE_SIZE

    .option pop
#endif
