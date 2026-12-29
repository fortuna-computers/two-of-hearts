/* What a program has open. It never gets an address of the kernel: what it sees as a Stream * is a
 * number, the handle, which is checked at each call. Only for this folder, and the tests. */
#ifndef HANDLES_H
#define HANDLES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "calls.h" /* HandleType */
#include "error.h"
#include "platform.h"

typedef struct Process Process;

/* Something open, with a count: several processes may have it. */
typedef struct Shared Shared;

/* The rest is only for handles.c. */

typedef struct {
    Shared *shared; /* NULL: free */
    uint16_t count; /* how many times this place was used: the high half of the handle */
    bool inherited; /* what is in it came with the start of the program */
    void *mapped;   /* the memory that the program got with it, or NULL */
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

/* path: the one it was opened with, or "", which is copied. ERROR_NO_MEMORY: also if it has 65,535. Then the
 * caller still has to close what is open. */
Error handle_add(Process *process, HandleType type, void *open, const char *path, long *handle);

/* ---- Giving what is open to a new program ---- */

/* One more user of what the handle is of, until shared_leave. NULL: a wrong handle, or one that can't be
 * inherited. */
Shared *handle_share(Process *process, long handle);

/* If it was the last user, closes it, and an error goes to the log, as of this process. */
void shared_leave(Process *process, Shared *shared);

/* A handle of its own, which is one more user, for a process that hasn't started. False: no memory. */
bool handle_inherit(Process *process, Shared *shared, long *handle);

/* False if this inherited handle was closed since, even if its number was used again. */
bool handle_still_inherited(Process *process, long handle, HandleType *type);

/* ---- */

/* Around each use, in the same thread. ERROR_BAD_REQUEST: a wrong number or type, or closed. If another
 * thread closes the handle meanwhile, a wait for what is open ends with ERROR_STOPPED, which for the
 * program is ERROR_GONE; the thing itself stays open until handle_end. */
Error handle_begin(Process *process, long handle, HandleType type, void **open);
void handle_end(Process *process, long handle);

/* The same for a stream, block or database, and says which. A listing of keys is a wrong type. */
Error handle_begin_any(Process *process, long handle, HandleType *type, void **open);

/* The path that it was opened with, by this program or by the one that gave it; "": without one. Between
 * handle_begin and handle_end, in the same thread, and good until handle_end. */
const char *handle_path(Process *process, long handle);

/* The program may use this memory, of what the handle is of, until the handle is gone (code_add_memory,
 * with its errors). Once for each handle: again, nothing changes. Between handle_begin and handle_end.
 * ERROR_STOPPED: another thread has closed the handle meanwhile. */
Error handle_add_memory(Process *process, long handle, void *memory, size_t size, bool write);

/* ERROR_BAD_REQUEST: as handle_begin. Otherwise the handle is gone at once, and so is its memory, and the
 * error is that of closing the thing, if this was its last user; if a call in progress is, the error goes
 * to the log. */
Error handle_close(Process *process, long handle, HandleType type);

/* At the end of the program. abandon: without saving, since it crashed or was stopped. Errors go to the
 * log. */
void handles_close_all(Process *process, bool abandon);

/* The same with abandon, for a process that goes on, also while its threads are in calls. The numbers aren't used
 * again: the counts of the places stay. What is opened meanwhile may stay open. */
void handles_abandon_all(Process *process);

/* Whether the handle of a call that this thread is in was closed since the call began. */
bool handle_was_closed(void);

#endif
