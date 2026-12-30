/* Where gate.S finds what it needs of struct Thread. Also for assembly, so only numbers; code.c
 * checks them against the structs of nano.h. */
#ifndef GATE_H
#define GATE_H

#define THREAD_PROGRAM 136 /* the first field that gate.S uses: ProgramState */

#define OWN_STACK (THREAD_PROGRAM + 0)
#define PROGRAM_STACK (THREAD_PROGRAM + 8)
#define KERNEL_STACK (THREAD_PROGRAM + 16)
#define OWN_SP (THREAD_PROGRAM + 24)
#define OWN_TP (THREAD_PROGRAM + 28)
#define PROGRAM_SP (THREAD_PROGRAM + 32)
#define HANDLER (THREAD_PROGRAM + 36)
#define CONTEXT (THREAD_PROGRAM + 40)
#define IN_PROGRAM (THREAD_PROGRAM + 44)
#define STOPPING (THREAD_PROGRAM + 45)
#define PAUSING (THREAD_PROGRAM + 46)
#define CRASH_OVERFLOW (THREAD_PROGRAM + 48)
#define ASKED (THREAD_PROGRAM + 49)
#define INTERRUPTED (THREAD_PROGRAM + 50)
#define CRASH_INSTRUCTION (THREAD_PROGRAM + 52)
#define RESULT (THREAD_PROGRAM + 64)
#define WAY_OUT (THREAD_PROGRAM + 72)

/* What longjmp brings to code_run. */
#define WAY_STOPPED 1
#define WAY_CRASHED 2
#define WAY_FINISHED 3 /* only with memory protection */

/* FreeRTOS keeps there, at the end of each stack, where it saves the registers of the
 * coprocessors (its RvCoprocSaveArea, with the alignment). */
#define SAVE_AREA 32

/* Without memory protection, what program_gate has at the top of the kernel's stack during a call, and
 * where in it the address is that the call returns to. */
#define CALL_FRAME_SIZE 48
#define CALL_FRAME_RA 44

/* ---- Only with memory protection ---- */

/* The struct Registers of code.c, at the start of the kernel's stack while a program runs. */
#define REGISTER_SP 0
#define REGISTER_PC 4
#define REGISTER_GP 8
#define REGISTER_TP 12
#define REGISTER_T0 16
#define REGISTER_T1 20
#define REGISTER_KERNEL_TP 24
#define REGISTER_AREAS 28
#define REGISTER_RESULT 40
#define REGISTER_ARGS 44
#define REGISTER_S0 68
#define REGISTER_GIVEN 72 /* the address of the program's GivenAreas */
#define REGISTER_RA 92
#define REGISTERS_SIZE 96

/* The struct InterruptFrame of code.c: what the program had when its function interrupted it. */
#define FRAME_FLOATS 0 /* ft0-ft11, fa0-fa7 */
#define FRAME_FCSR 80
#define FRAME_LOOPS 84 /* start, end and count of each of the two hardware loops */
#define FRAME_RA 116
#define FRAME_T 120 /* t0-t6 */
#define FRAME_A 148 /* a0-a7 */
#define FRAME_SIZE 192

/* What end_interrupt tells gate.S to do. */
#define INTERRUPT_WRONG 0   /* the program crashed */
#define INTERRUPT_AGAIN 1   /* the function runs once more */
#define INTERRUPT_RESTORE 2 /* the program goes on where it was */

/* What a program asks with ecall, in a7. Any other number is a call to the kernel, as program_gate's 1. */
#define ECALL_END 0
#define ECALL_GATE 1
#define ECALL_INTERRUPT_END 2

/* The processor's list of areas: the first of the 5 entries that are the running program's. */
#define PROGRAM_ENTRY 5
#define PROGRAM_PAGE_SIZE 128 /* the smallest area */

/* In struct GivenAreas of nano.h, after the 8 addresses. */
#define GIVEN_AREAS_RULES 32
#define GIVEN_AREAS_FIRST_STACK 44

#endif
