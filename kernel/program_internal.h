/* Shared by program.c and calls.c only. */
#ifndef PROGRAM_INTERNAL_H
#define PROGRAM_INTERNAL_H

#include <stdatomic.h>

#include "program.h"

typedef struct Program Program;
struct Program {
    Program *next;
    int number;
    char name[32];
    Code *code;
    Thread *thread;
    ProgramEndedEvent *ended_event;
    void *arg;
    long call;          /* the number of the call it is in; only for its own thread */
    atomic_bool ending; /* every call that waits checks it in its loop, and returns if true */

    /* These need the lock of the list. */
    bool ended;     /* its thread no longer accepts a stop or a pause */
    ProgramEnd end; /* once ending is true: what to report */
    char crash[96]; /* end.reason is PROGRAM_CRASHED: what it did */
};

/* These two are for a call to end the program that made it. They return, and so must the call:
 * the program ends when the call does. If something ended it first, that counts. */
void program_finish(Program *program, int result);
void program_crash(Program *program, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* The GateHandler of all programs; context is the Program. */
long call_handle(void *context, long number, const long args[6]);

/* For a call, before it touches what the program points to. If false, the program is ending as
 * crashed, and the call must return. */
bool program_memory_ok(Program *program, const void *p, size_t size, bool write);

#endif
