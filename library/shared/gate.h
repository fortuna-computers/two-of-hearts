/* The way into the kernel, for the code of a library. Each library has its own, in gate.c, which the others don't see. */
#ifndef GATE_H
#define GATE_H

#include "../../kernel/calls.h" /* not the one beside this */
#include "process-start.h"

/* What the kernel gives to a program, and the program to its libraries. */
typedef long Gate(long number, long a, long b, long c, long d, long e, long f);

/* Calls the kernel: doc/internals/calls.md. */
__attribute__((visibility("hidden"))) long kernel_call(long number, long a, long b, long c, long d, long e, long f);

/* The program's number, arguments, env and folder. */
__attribute__((visibility("hidden"))) const ProcessStart *process_own(void);

#endif
