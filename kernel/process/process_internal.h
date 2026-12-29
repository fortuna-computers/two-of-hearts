/* Only for the files of this folder, and the tests. */
#ifndef PROCESS_INTERNAL_H
#define PROCESS_INTERNAL_H

#include <stdatomic.h>

#include "handles.h"
#include "inherited.h"
#include "memory-more.h"
#include "process.h"
#include "resolver/resource.h"
#include "signals.h"

/* Something in the program's folder in /proc. Only folder.c uses it. */
typedef struct {
    Resource resource; /* first */
    Process *process;
    bool open; /* and then it is one of the program's users */
} ProcessResource;

struct Process {
    Process *next;
    int number;
    char name[PROCESS_NAME_SIZE];
    char *path;            /* as it was given; "" from process_start_file */
    bool ends_with_parent;
    Code *code; /* NULL once it has ended */
    Thread *thread;
    ProcessEndedEvent *ended_event;
    void *arg;
    ProcessStart *start; /* the kernel's copy, without the number, until the program has its own */
    size_t start_size;
    int64_t started;    /* as clock_now */
    ProcessResource folder, info, settings, pause;
    Signals signals;    /* only for signals.c */
    Handles handles;    /* what it has open */
    MemoryPieces pieces; /* what memory_more gave it */
    InheritedList inherited; /* doesn't change once the program runs */
    long call;          /* the number of the call it is in; only for its own thread */
    atomic_bool ending; /* every call that waits checks it in its loop, and returns if true */

    /* These need the lock of the list. */
    unsigned users; /* the list is one, and each open resource another. The last one frees it */
    bool gone;      /* no longer on the list: only its resources are left */
    int parent;     /* its number; 0: the kernel, or it has ended */
    bool ended;     /* its thread no longer accepts a stop or a pause */
    bool answers_stop; /* it opened its signals: "stop" is only a request */
    bool paused;       /* by /proc/12/pause; all_paused, of kshell, is apart */
    bool pauses_itself; /* and the thread "process" hasn't done it yet */
    uint64_t end_at;   /* as time_now_us: when it is ended by force; 0: never */
    int priority;   /* PRIORITY_PROGRAM_... */
    size_t memory;  /* bytes: its code, variables, stacks and pieces */
    int64_t memory_limit; /* bytes; 0: none. For the pieces; the stacks of more threads come with 7.8d2 */
    ProcessEnd end; /* once ending is true: what to report */
    char crash[96]; /* end.reason is PROCESS_CRASHED: what it did */
};

/* The one that the current thread runs, or NULL. After processes_init, and without the lock of
 * the list. */
Process *process_self(void);

/* ---- For its folder ---- */

/* Registers /proc. Only modules_init and the tests call it. */
void process_folder_init(void);

/* The one with this number, or the first with a larger one. It then stays in memory until
 * process_leave, even if it ends. NULL if there is none. */
Process *process_use(int number);
Process *process_use_next(int number);
void process_leave(Process *process);

typedef enum { PROCESS_RUNNING, PROCESS_PAUSED, PROCESS_ENDING } ProcessState;

/* What may change. False if it is gone. */
bool process_look(const Process *process, ProcessState *state, int *parent);

/* Its processor time, or CPU_TIME_UNKNOWN. False if it is gone. */
bool process_cpu_time(const Process *process, uint64_t *us);

/* Bytes: its code, variables, stacks and pieces. */
size_t process_memory(const Process *process);

/* What other programs may change of it. */
typedef struct {
    int priority;         /* PRIORITY_PROGRAM_...; in a change, 0: as it is */
    int64_t memory_limit; /* bytes, 0: none; in a change, -1: as it is */
} ProcessSettings;

/* False if it is gone. */
bool process_settings(const Process *process, ProcessSettings *settings);
bool process_change_settings(Process *process, const ProcessSettings *change);

/* ---- For its memory ---- */

/* Before it gets this much more. False: memory_limit doesn't allow it, and nothing was counted. */
bool process_count_memory(Process *process, size_t size);
void process_uncount_memory(Process *process, size_t size);

/* ---- For its pause ---- */

/* Whether it has a `pause`: only that of /proc, not kshell's. False if it is gone. */
bool process_has_pause(const Process *process);

/* Pauses or continues it, and tells its parent, and itself if it opened its signals. ERROR_FILE_EXISTS: it
 * is paused already. ERROR_NOT_FOUND: it isn't. ERROR_GONE: it is ending or has ended. In any thread, also
 * its own: then it stops once its call has ended. */
Error process_change_pause(Process *process, bool pause);

/* ---- For its signals ---- */

/* "stop" for this program: if it doesn't answer it, it ends, and *keep is false. ERROR_GONE: there is none
 * with this number. */
Error process_ask_stop(int number, bool *keep);

/* From now on it answers "stop" itself. */
void process_answers_stop(Process *process);

/* ---- Starting ---- */

/* What a program is started with. All may be freed afterwards. */
typedef struct {
    const char *name, *path;
    int parent;
    bool ends_with_parent;
    const void *file; /* the whole program file */
    size_t size;
    ProcessArguments arguments;
    const HeldResources *resources; /* what it inherits, or NULL */
    ProcessEndedEvent *ended_event; /* or NULL */
    void *arg;
} NewProcess;

/* process_start_file and process_start_from end here. CODE_REFUSED also if the parent is ending. */
CodeStatus process_load(const NewProcess *new, int *number);

/* Whether process_load would refuse this parent now. */
bool process_may_start(int parent);

/* ---- For the calls ---- */

/* These two are for a call to end the program that made it. They return, and so must the call:
 * the program ends when the call does. If something ended it first, that counts. */
void process_finish(Process *process, int result);
void process_crash(Process *process, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* The GateHandler of all programs; context is the Process. */
long call_handle(void *context, long number, const long args[6]);

/* The calls of the other files, for the table in calls.c. */
long call_process_start(Process *process, const long args[6]);
long call_get_inherited(Process *process, const long args[6]);
long call_stream_open(Process *process, const long args[6]);
long call_stream_close(Process *process, const long args[6]);
long call_stream_read(Process *process, const long args[6]);
long call_stream_read_from(Process *process, const long args[6]);
long call_stream_write(Process *process, const long args[6]);
long call_stream_move(Process *process, const long args[6]);
long call_process_register(Process *process, const long args[6]);
long call_db_open(Process *process, const long args[6]);
long call_db_close(Process *process, const long args[6]);
long call_db_undo(Process *process, const long args[6]);
long call_db_get_type(Process *process, const long args[6]);
long call_db_get(Process *process, const long args[6]);
long call_db_get_comment(Process *process, const long args[6]);
long call_db_set(Process *process, const long args[6]);
long call_db_set_comment(Process *process, const long args[6]);
long call_db_remove(Process *process, const long args[6]);
long call_db_move(Process *process, const long args[6]);
long call_db_subscribe(Process *process, const long args[6]);
long call_db_keys_start(Process *process, const long args[6]);
long call_db_keys_next(Process *process, const long args[6]);
long call_db_keys_enter(Process *process, const long args[6]);
long call_db_keys_end(Process *process, const long args[6]);
long call_block_open(Process *process, const long args[6]);
long call_block_close(Process *process, const long args[6]);
long call_block_read(Process *process, const long args[6]);
long call_block_write(Process *process, const long args[6]);
long call_block_size(Process *process, const long args[6]);
long call_block_resize(Process *process, const long args[6]);
long call_block_map(Process *process, const long args[6]);
long call_block_from_stream(Process *process, const long args[6]);
long call_res_wait(Process *process, const long args[6]);
long call_res_flush(Process *process, const long args[6]);
long call_res_lock(Process *process, const long args[6]);
long call_res_unlock(Process *process, const long args[6]);
long call_res_info(Process *process, const long args[6]);

/* What a call answers. A wait also ends because another thread closed the handle: for the program that is
 * ERROR_GONE. If it was because the program is being stopped, it doesn't see the answer. */
Error error_for_program(Error e);

/* For a call, before it touches what the program points to. If false, the program is ending as
 * crashed, and the call must return. */
bool process_memory_ok(Process *process, const void *p, size_t size, bool write);

#endif
