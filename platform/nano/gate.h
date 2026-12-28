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
#define WAY_OUT (THREAD_PROGRAM + 48)

/* FreeRTOS keeps there, at the end of each stack, where it saves the registers of the
 * coprocessors (its RvCoprocSaveArea, with the alignment). */
#define SAVE_AREA 32

#endif
