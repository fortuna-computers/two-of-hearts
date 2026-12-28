// What the assembly needs of the C structs, checked in traps.c, and the operations of the test
// program. Only numbers, since the assembler reads it too.
#pragma once

// struct frame: at kernel_sp, on the kernel's part of the thread's stack.
#define FRAME_PROGRAM 0
#define FRAME_SP 4
#define FRAME_PC 8
#define FRAME_GP 12
#define FRAME_TP 16
#define FRAME_T0 20
#define FRAME_RA 24
#define FRAME_KERNEL_TP 28
#define FRAME_SIZE 32

// program_t
#define PROGRAM_KERNEL_SP 0
#define PROGRAM_CAUSE 4
#define PROGRAM_VALUE 8
#define PROGRAM_OUR_VECTORS 12

#define MSTATUS_MIE_BIT 0x8
#define MSTATUS_MPIE_BIT 0x80
#define MSTATUS_MPP_BITS 0x1800

#define CAUSE_ECALL 8

// The calls to the kernel, in a7.
#define CALL_EXIT 0
#define CALL_NOTHING 1

// What the program does, in a0. The rest is in a1 to a3.
#define OP_CALCULATE 0  // a1 * a2 + a3
#define OP_LOAD 1       // reads the word at a1
#define OP_STORE 2      // writes a2 at a1
#define OP_JUMP 3       // jumps to a1
#define OP_MSTATUS 4    // writes a machine-mode register
#define OP_CALLS 5      // calls the kernel a1 times
#define OP_WILD_SP 6    // sp = a1, and stays in a loop
#define OP_WILD_GP 7    // gp = tp = a1, for a2 turns of a loop
#define OP_WORK 8       // checks memory and registers until the word at a1 isn't 0; a2 = seed
#define OP_HARDWARE_LOOP 9 // adds 1 a1 times
#define OP_SELF 10      // writes over its own code
