/* What the programs and libraries of test/platform/libraries.c and that test tell each other. */
#ifndef USE_LIBRARIES_H
#define USE_LIBRARIES_H

#include "program.h"

enum {
    CALL_ENTRY = 1, /* from a library_entry: the library's number and its `start`. Not 0: crash */
    CALL_WHAT,      /* what to do, of those below */
    CALL_FROM_LIBRARY, /* a number, which comes back */
    CALL_OWNED,     /* an address in a library's code */
    CALL_THREAD,    /* a function of a library for a further thread, and its data */
    CALL_INTERRUPT, /* a function of a library, that must run when the call ends */
};

enum {
    USE_ALL,           /* answers 0, or the line of the first thing that is wrong */
    USE_NEXT,          /* answers how many times this program has asked numbers.1 */
    USE_THREAD,        /* 0 or a line, as USE_ALL */
    USE_INTERRUPT,     /* the same */
    USE_OWNED,         /* the same */
    USE_WRITE_OWN,     /* writes to the program's code */
    USE_WRITE_LIBRARY, /* writes to a library's code, and answers 0 if it is still alive */
    USE_OVERFLOW,      /* uses all of the stack */
    USE_READ_BAD,      /* numbers.1 reads from 0x8 */
};

#endif
