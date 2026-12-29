/* What threads.c and the kernel's test tell each other. */
#ifndef THREADS_H
#define THREADS_H

#include <stdatomic.h>

/* What its threads can run. FUNCTION_IN_VARIABLES is the address of a variable. */
enum {
    FUNCTION_ADD,      /* data: a ThreadWork */
    FUNCTION_LOOP,     /* data: an atomic_int, counted for ever */
    FUNCTION_CALLING_LOOP, /* the same, with a call now and then */
    FUNCTION_CRASH,    /* writes to 8, after a call */
    FUNCTION_OVERFLOW, /* uses all of its stack */
    FUNCTION_LEND,     /* gives the address of its local variable to the kernel, and returns its value then */
    FUNCTION_WRITE,    /* data: an int, set to THREADS_WRITTEN */
    FUNCTION_TELL,     /* gives data to the kernel */
    FUNCTION_BUFFER,   /* the same, as the address of an int */
    FUNCTION_IN_VARIABLES,
    FUNCTION_COUNT,
};

#define THREADS_WRITTEN 77

/* Its calls. CALL_FUNCTIONS is only for main, and as long as it lasts the others run. */
enum {
    CALL_FUNCTIONS = 1, /* args: the list of FUNCTION_COUNT addresses, &sum (an atomic_uint), a local int of main */
    CALL_ADDED,         /* the ThreadWork */
    CALL_LOCAL,         /* the address of a local int */
    CALL_VALUE,         /* a value */
    CALL_BUFFER,        /* the address of an int of any thread */
    CALL_NOTHING,
};

typedef struct {
    int number, rounds;
    int counted;    /* by the thread, on its stack */
    float fraction; /* number + 1 + 1/2 + 1/4..., so close to number + 2 */
} ThreadWork;

#endif
