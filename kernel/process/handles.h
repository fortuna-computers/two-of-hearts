/* What a program has open. It never gets an address of the kernel: what it sees as a Stream * is a
 * number, the handle, which is checked at each call. Only for this folder, and the tests. */
#ifndef HANDLES_H
#define HANDLES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "platform.h"

typedef struct Process Process;

typedef enum { HANDLE_STREAM = 1, HANDLE_BLOCK, HANDLE_DATABASE, HANDLE_KEYS } HandleType;

/* Something open, with a count: several processes may have it. */
typedef struct Shared Shared;

/* The rest is only for handles.c. */

typedef struct {
    Shared *shared; /* NULL: free */
    uint16_t count; /* how many times this place was used: the high half of the handle */
} HandlePlace;

/* One call in progress. */
typedef struct HandleUse HandleUse;
struct HandleUse {
    Thread *thread;
    Process *process;
    long handle;
    Shared *shared;
    bool closed; /* the handle, since the call began */
    HandleUse *next;
};

typedef struct {
    HandlePlace *places;
    size_t size, first_free; /* no free place is before first_free */
    HandleUse use;           /* for one call at a time, so that it needs no memory; free if process is NULL */
} Handles;

void handles_init(void);

/* ERROR_NO_MEMORY: also if it has 65,535. Then the caller still has to close what is open. */
Error handle_add(Process *process, HandleType type, void *open, long *handle);

/* Around each use, in the same thread. ERROR_BAD_REQUEST: a wrong number or type, or closed. If another
 * thread closes the handle meanwhile, a wait for what is open ends with ERROR_STOPPED, which for the
 * program is ERROR_GONE; the thing itself stays open until handle_end. */
Error handle_begin(Process *process, long handle, HandleType type, void **open);
void handle_end(Process *process, long handle);

/* The handle is gone at once. The error is that of closing the thing, if this was its last user; if a
 * call in progress is, the error goes to the log. */
Error handle_close(Process *process, long handle);

/* At the end of the program. abandon: without saving, since it crashed or was stopped. Errors go to the
 * log. */
void handles_close_all(Process *process, bool abandon);

/* Whether the handle of a call that this thread is in was closed since the call began. */
bool handle_was_closed(void);

#endif
