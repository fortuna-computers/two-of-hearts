/* What on-signal.c shows to the kernel's test, in the block /shared/seen, which both have mapped: so the program
 * makes no call to say how far it is. */
#ifndef ON_SIGNAL_H
#define ON_SIGNAL_H

#include <stdatomic.h>

typedef struct {
    atomic_int step;     /* what it is about to do, from 1 */
    atomic_int runs;     /* of the function */
    atomic_int messages; /* that the function read */
    atomic_int stops;    /* those that were "stop" */
    atomic_int result;   /* of what the step did */
    atomic_int further;  /* the step of its further thread */
    atomic_int go;       /* set by the test: the program may go on */
} Seen;

#define PIPE_SIZE 4096
#define PART_SIZE 10240 /* of a write that is interrupted */
#define TIMES 100       /* the function is left by longjmp, or a wait for signals is interrupted */
#define BURST 50        /* messages, "1" to "50" */

#endif
