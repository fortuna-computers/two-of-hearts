/* Only for the files of this folder, and the tests. */
#ifndef PROCESS_INTERNAL_H
#define PROCESS_INTERNAL_H

#include <stdatomic.h>

#include "process.h"

typedef struct Process Process;
struct Process {
    Process *next;
    int number;
    char name[PROCESS_NAME_SIZE];
    char *path;            /* as it was given; "" from process_start_file */
    bool ends_with_parent; /* only kept, until 7.8c1 */
    Code *code;
    Thread *thread;
    ProcessEndedEvent *ended_event;
    void *arg;
    ProcessStart *start; /* the kernel's copy, without the number, until the program has its own */
    size_t start_size;
    long call;          /* the number of the call it is in; only for its own thread */
    atomic_bool ending; /* every call that waits checks it in its loop, and returns if true */

    /* These need the lock of the list. */
    int parent;     /* its number; 0: the kernel, or it has ended */
    bool ended;     /* its thread no longer accepts a stop or a pause */
    ProcessEnd end; /* once ending is true: what to report */
    char crash[96]; /* end.reason is PROCESS_CRASHED: what it did */
};

/* The one that the current thread runs, or NULL. After processes_init, and without the lock of
 * the list. */
Process *process_self(void);

/* What a program is started with. All may be freed afterwards. */
typedef struct {
    const char *name, *path;
    int parent;
    bool ends_with_parent;
    const void *file; /* the whole program file */
    size_t size;
    ProcessArguments arguments;
    ProcessEndedEvent *ended_event; /* or NULL */
    void *arg;
} NewProcess;

/* process_start_file and process_start_from end here. CODE_REFUSED also if the parent is ending. */
CodeStatus process_load(const NewProcess *new, int *number);

/* Whether process_load would refuse this parent now. */
bool process_may_start(int parent);

/* These two are for a call to end the program that made it. They return, and so must the call:
 * the program ends when the call does. If something ended it first, that counts. */
void process_finish(Process *process, int result);
void process_crash(Process *process, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* The GateHandler of all programs; context is the Process. */
long call_handle(void *context, long number, const long args[6]);

/* The calls of the other files, for the table in calls.c. */
long call_process_start(Process *process, const long args[6]);

/* For a call, before it touches what the program points to. If false, the program is ending as
 * crashed, and the call must return. */
bool process_memory_ok(Process *process, const void *p, size_t size, bool write);

#endif
