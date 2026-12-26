/* What the test programs may use. They have no C library. */
#ifndef PROGRAM_H
#define PROGRAM_H

/* Calls the kernel, through the gate. */
long kernel_call(long number, long a, long b, long c, long d, long e, long f);

#endif
