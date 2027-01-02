/* Only for the files of this folder, and the tests. */
#ifndef PROCESS_INTERNAL_H
#define PROCESS_INTERNAL_H

#include <stdatomic.h>

#include "calls-kernel.h"
#include "handles.h"
#include "inherited.h"
#include "memory-more.h"
#include "owned-folder.h"
#include "process.h"
#include "resolver.h"
#include "resolver/resource.h"
#include "signals.h"

#define HELD_MOST 6 /* pieces of the program's memory that one call uses at once */

/* A thread of a program. Only the functions of threads.c change the list. */
struct ProcessThread {
    Process *process;
    int number;            /* 1: the main one, which is Process.main */
    char name[PROCESS_NAME_SIZE];
    int64_t started;       /* as clock_now */
    void (*run)(void *);   /* in the program. NULL: the main thread, which runs its first function */
    void *data;
    size_t memory;         /* bytes: its stacks. 0 in the main one: Process.memory has them */
    long call;             /* the number of the call it is in; only for itself */
    atomic_bool sleeping;  /* in a res_wait for nothing */
    _Atomic(const OpenResource *) wants_lock; /* in a res_lock for this. Only compared */
    HeldMemory held[HELD_MOST]; /* only for handles.c */
    int held_count;

    /* These need the lock of the list of programs. */
    Thread *thread;
    ProcessThread *next;   /* by number */
    uint64_t sleeping_since; /* as time_now_us; of the last time that `sleeping` was true */
    OwnedFolder shared;    /* /proc/12/threads/2/shared */
};

/* Something in the program's folder in /proc. Only folder.c uses it. */
typedef struct {
    Resource resource; /* first */
    Process *process;
    bool open; /* and then it is one of the program's users */
} ProcessResource;

/* A copy or move that it is making: jobs.h. */
typedef struct Job Job;

/* The same in the folder of a thread. Only for threads-folder.c. */
typedef struct ThreadResource ThreadResource;

struct Process {
    Process *next;
    int number;
    bool ends_with_parent;
    bool module; /* process_add_module: no code and no thread, and it never ends */
    Code *code; /* NULL once it has ended */
    ProcessThread main;
    ProcessEndedEvent *ended_event;
    void *arg;
    ProcessStart *start; /* the kernel's copy, without the number, until the program has its own */
    size_t start_size;
    int64_t started;    /* as clock_now */
    ProcessResource folder, info, jobs_folder, settings, pause;
    ThreadResource *thread_resources; /* those that are open */
    Signals signals;    /* only for signals.c */
    Handles handles;    /* what it has open */
    MemoryPieces pieces; /* what memory_more gave it */
    InheritedList inherited; /* doesn't change once the program runs */
    atomic_bool ending; /* every call that waits checks process_is_leaving in its loop, and returns if true */
    /* The program that this one turns into, never on the list: only what is loaded from its file, and what
     * comes with it, is used. All threads leave the old one; then it goes away, and this is NULL again. */
    _Atomic(Process *) next_program;

    /* These need the lock of the list. Only the main thread changes the first two, between two programs, so
     * the program's own threads read them without it. */
    char name[PROCESS_NAME_SIZE];
    char *path;         /* as it was given; "" from process_start_file */
    char *libraries;    /* their paths, for libraries_path. NULL: a module */
    ProcessThread *threads; /* those that haven't left it. NULL once it is gone */
    int last_thread;    /* the last number given */
    Job *jobs;          /* by number. Only jobs.c changes the list */
    uint64_t cpu_us;    /* of the threads that have left it */
    OwnedFolder shared; /* /proc/12/shared */
    unsigned users; /* the list is one, and each open resource another. The last one frees it */
    bool gone;      /* no longer on the list: only its resources are left */
    int parent;     /* its number; 0: the kernel, or it has ended */
    bool ended;     /* all threads but the last have left, and that one no longer accepts a stop or a pause */
    bool answers_stop; /* it opened its signals: "stop" is only a request */
    bool interrupts;   /* each message in its signals interrupts the main thread, which has a function for it */
    bool paused;       /* by /proc/12/pause; all_paused, of kshell, is apart */
    bool pauses_itself; /* and the thread "process" hasn't done it yet */
    uint64_t end_at;   /* as time_now_us: when it is ended by force; 0: never */
    int priority;   /* PRIORITY_PROGRAM_... */
    size_t memory;  /* bytes: its code, variables, stacks and pieces */
    int64_t memory_limit; /* bytes; 0: none */
    ProcessEnd end; /* once ending is true: what to report */
    char crash[240]; /* end.reason is PROCESS_CRASHED: what it did, and where */
};

/* Covers the list of programs, and part of each. Only for process.c, threads.c and jobs.c. */
extern Lock processes_lock;

/* The one that the current thread runs, or NULL. */
Process *process_self(void);
ProcessThread *process_thread_self(void);

/* Its threads must leave the program that they run: it is ending, or turns into another. */
static inline bool process_is_leaving(const Process *process)
{
    return atomic_load(&process->ending) || atomic_load(&process->next_program);
}

/* A copy, since process_replace changes it. */
void process_name(const Process *process, char name[PROCESS_NAME_SIZE]);

/* ---- Between process.c and threads.c. Those with "locked" in their name need the lock of the list ---- */

void process_threads_do_locked(const Process *process, void (*action)(Thread *));

/* The function of each thread of a program; arg is its ProcessThread. */
void process_thread_run(void *arg);

/* In the main thread, when its code_run is over: true if it must call it once more. Then the process has its
 * next program, if there was one, and nothing is left of the last one. */
bool process_goes_on(Process *process);

/* In the last thread, when its code_run is over: closes all, tells how the program ended and forgets it. */
void process_over(Process *process);

/* NULL: none. */
Process *process_find_locked(int number);

bool process_is_paused_locked(const Process *process);

/* The processor time of all its threads, or CPU_TIME_UNKNOWN. After a crash without the lock. */
uint64_t process_cpu_time_locked(const Process *process);

/* ---- Its threads ---- */

typedef struct {
    const char *name;
    void (*run)(void *);
    void *data;
    void *memory; /* of the program, for the stack. NULL: new memory */
    size_t stack; /* a power of two, or the size of `memory` */
} NewThread;

/* number can be NULL, and is written before the thread runs. ERROR_NO_MEMORY: also beyond the
 * memory_limit, or too many threads. ERROR_STOPPED: the program is ending. */
Error process_thread_start(Process *process, const NewThread *new, int *number);

typedef enum { THREAD_RUNNING, THREAD_WAITING, THREAD_PAUSED } ThreadState;

typedef struct {
    char name[PROCESS_NAME_SIZE];
    int64_t started;
    ThreadState state;
    Shared *waits_for; /* to be left with shared_leave; NULL: nothing that is open */
    uint64_t cpu_us;   /* or CPU_TIME_UNKNOWN */
    size_t stack, stack_used;
} ThreadLook;

/* False if it has ended, and then there is nothing to leave. */
bool process_thread_look(Process *process, int number, ThreadLook *look);

/* This thread begins to wait in a res_wait for nothing, or has ended it. */
void process_thread_sleeps(ProcessThread *thread, bool sleeps);

/* The first with a larger number, and when it started. 0: none. */
int process_thread_next(const Process *process, int number, int64_t *started);

/* folder.c: reads a number as the folders of /proc write them: no sign, no zeros before it. *rest is what comes
 * after it. 0: there is none. */
int process_read_number(const char *text, const char **rest);

/* The open of what a path has after /proc/12/threads/2/shared: "" is the folder itself. ERROR_FILE_NOT_FOUND: there
 * is no such thread. */
Error process_thread_open_shared(Process *process, int number, const char *inside, unsigned how,
                                 Resource **resource);

/* folder.c: what a path has after `shared`, where rest begins, without the `/`: "" is the folder itself. NULL:
 * rest is of something else. */
const char *process_path_in_shared(const char *rest);

/* threads-folder.c: the folder's open, for what comes after /proc/12/threads. The program has one user more
 * already, which becomes the resource, or is gone after an error. */
Error process_threads_open(Process *process, const char *inside, unsigned how, Resource **resource);

/* ---- For look.c, also after a crash, and then without locks ---- */

/* As process_use and process_leave. After a crash it has no user more, and nothing is freed. */
LookResult process_use_to_look(int number, Process **process);
void process_leave_looked(Process *process);

void process_look_details(const Process *process, bool *paused, size_t *memory);

/* What one of its threads is doing at this moment. */
typedef struct {
    const Thread *thread; /* only to compare */
    bool sleeping;
    uint64_t sleeping_since;
    const OpenResource *wants_lock; /* only to compare; NULL: none */
    bool has_position;
    CodePosition position;
} ThreadMoment;
LookResult process_thread_moment(const Process *process, int number, ThreadMoment *moment);

/* The number of the one that this is. LOOK_NONE: it has left. */
LookResult process_thread_find(const Process *process, const Thread *thread, int *number);

/* ---- For its folder ---- */

/* Registers /proc. Only modules_init and the tests call it. */
void process_folder_init(void);

/* As process_use, or the first with a larger number. */
Process *process_use_next(int number);

typedef enum { PROCESS_RUNNING, PROCESS_PAUSED, PROCESS_ENDING } ProcessState;

/* The open of what a path has after /proc/12/shared. */
Error process_open_shared(Process *process, const char *inside, unsigned how, Resource **resource);

/* Its path, as the text of the value. */
Error process_give_path(const Process *process, DbValue *value);

size_t process_library_count(const Process *process);

/* The path of its library with this index, as the text of the value. ERROR_NOT_FOUND: it has fewer. */
Error process_give_library(const Process *process, size_t index, DbValue *value);

/* What may change. False if it is gone. */
bool process_look(const Process *process, ProcessState *state, int *parent);

/* Bytes, with the stacks of its threads. */
size_t process_memory(const Process *process);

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
bool process_count_memory_locked(Process *process, size_t size);
void process_uncount_memory(Process *process, size_t size);

/* ---- For its pause ---- */

/* Whether it has a `pause`: only that of /proc, not kshell's. False if it is gone. */
bool process_has_pause(const Process *process);

/* Pauses or continues it, and tells its parent, and itself if it opened its signals. ERROR_FILE_EXISTS: it
 * is paused already. ERROR_NOT_FOUND: it isn't. ERROR_GONE: it is ending or has ended. In any thread, also
 * its own: then it stops once its call has ended. ERROR_NOT_SUPPORTED: a module. */
Error process_change_pause(Process *process, bool pause);

/* ---- For its signals ---- */

/* "stop" for this program: if it doesn't answer it, it ends, and *keep is false. ERROR_GONE: there is none
 * with this number. */
Error process_ask_stop(int number, bool *keep);

/* From now on it answers "stop" itself. */
void process_answers_stop(Process *process);

/* Whether it has opened its signals. A module always has. */
bool process_reads_signals(Process *process);

/* In its main thread, in a call: from now on each message in its signals makes it run this function of the program.
 * NULL: no more. ERROR_BAD_REQUEST: it hasn't opened its signals. ERROR_NOT_SUPPORTED: as code_set_interrupt. */
Error process_set_on_signal(Process *process, void (*function)(void));

/* A message has just come in the signals of this program, if it is still there. With "stop", a copy that the main
 * thread is making is cancelled too. */
void process_interrupt(int number, bool is_stop);

/* In a call: must the program's function run before this thread waits? False outside a program. */
bool process_interrupt_waits(void);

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

/* The same for the next program of this process, whose number, parent, ends_with_parent and ended_event stay. After
 * CODE_OK all its threads must leave the one that they run. CODE_REFUSED: also if it is leaving already. */
CodeStatus process_load_next(Process *process, const NewProcess *new);

/* start-path.c: turns the program of this process into the one in the file. In one of its threads, in a call.
 * The errors of process_start_from, and then nothing has changed. */
Error process_replace_from(Process *process, const ProcessDescription *description);

/* start-path.c: the whole file, to be freed with mem_free. The errors of resolver_open, and of reading.
 * ERROR_NOT_A_PROGRAM: it isn't a file. ERROR_NO_MEMORY: also if it would leave less than MEMORY_KEPT_FREE.
 * ERROR_STOPPED: as process_may_start, which is asked between two pieces. */
Error process_read_file(const char *path, int parent, void **content, size_t *size);

/* Whether process_load would refuse this parent now. */
bool process_may_start(int parent);

/* ---- For the calls ---- */

/* These two are for a call to end the program that made it. They return, and so must the call:
 * the thread ends when the call does, and so do the others. If something ended it first, that counts. */
void process_finish(Process *process, int result);
void process_crash(ProcessThread *thread, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* The same for a fault of the processor, which counts more than a stop that came first. */
void process_fault(ProcessThread *thread, const CodeEnd *end);

/* The GateHandler of all programs; context is the ProcessThread. */
long call_handle(void *context, long number, const long args[6]);

/* The calls of the other files, for the table in calls.c. */
long call_process_start(ProcessThread *thread, const long args[6]);
long call_process_replace(ProcessThread *thread, const long args[6]);
long call_get_inherited(ProcessThread *thread, const long args[6]);
long call_stream_open(ProcessThread *thread, const long args[6]);
long call_stream_close(ProcessThread *thread, const long args[6]);
long call_stream_read(ProcessThread *thread, const long args[6]);
long call_stream_read_from(ProcessThread *thread, const long args[6]);
long call_stream_write(ProcessThread *thread, const long args[6]);
long call_stream_move(ProcessThread *thread, const long args[6]);
long call_process_register(ProcessThread *thread, const long args[6]);
long call_db_open(ProcessThread *thread, const long args[6]);
long call_db_close(ProcessThread *thread, const long args[6]);
long call_db_undo(ProcessThread *thread, const long args[6]);
long call_db_get_type(ProcessThread *thread, const long args[6]);
long call_db_get(ProcessThread *thread, const long args[6]);
long call_db_get_comment(ProcessThread *thread, const long args[6]);
long call_db_set(ProcessThread *thread, const long args[6]);
long call_db_set_comment(ProcessThread *thread, const long args[6]);
long call_db_remove(ProcessThread *thread, const long args[6]);
long call_db_move(ProcessThread *thread, const long args[6]);
long call_db_subscribe(ProcessThread *thread, const long args[6]);
long call_db_keys_start(ProcessThread *thread, const long args[6]);
long call_db_keys_next(ProcessThread *thread, const long args[6]);
long call_db_keys_enter(ProcessThread *thread, const long args[6]);
long call_db_keys_end(ProcessThread *thread, const long args[6]);
long call_block_open(ProcessThread *thread, const long args[6]);
long call_block_close(ProcessThread *thread, const long args[6]);
long call_block_read(ProcessThread *thread, const long args[6]);
long call_block_write(ProcessThread *thread, const long args[6]);
long call_block_size(ProcessThread *thread, const long args[6]);
long call_block_resize(ProcessThread *thread, const long args[6]);
long call_block_map(ProcessThread *thread, const long args[6]);
long call_block_from_stream(ProcessThread *thread, const long args[6]);
long call_res_wait(ProcessThread *thread, const long args[6]);
long call_res_flush(ProcessThread *thread, const long args[6]);
long call_res_lock(ProcessThread *thread, const long args[6]);
long call_res_unlock(ProcessThread *thread, const long args[6]);
long call_res_info(ProcessThread *thread, const long args[6]);
long call_thread_start(ProcessThread *thread, const long args[6]);
long call_thread_number(ProcessThread *thread, const long args[6]);
long call_file_copy(ProcessThread *thread, const long args[6]);
long call_file_move(ProcessThread *thread, const long args[6]);
long call_process_on_signal(ProcessThread *thread, const long args[6]);
long call_res_give(ProcessThread *thread, const long args[6]);

/* What a call answers. A wait also ends because another thread closed the handle: for the program that is
 * ERROR_GONE. If it was because the program is being stopped, it doesn't see the answer. */
Error error_for_program(Error e);

/* For a call, before it touches what the program points to, which then stays until the call ends
 * (memory_hold). If false, the program is ending as crashed, and the call must return. */
bool process_memory_ok(ProcessThread *thread, const void *p, size_t size, bool write);

#endif
