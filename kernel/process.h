/* The programs that are running: starting, stopping and pausing them, and how they ended.
 * Full description: doc/internals/process.md */
#ifndef PROCESS_H
#define PROCESS_H

#include <stdbool.h>
#include <stddef.h>

#include "calls.h" /* HandleType */
#include "error.h"
#include "platform.h"
#include "process-start.h"

typedef enum { PROCESS_FINISHED, PROCESS_CRASHED, PROCESS_STOPPED } ProcessEndReason;
typedef struct {
    ProcessEndReason reason;
    int result; /* PROCESS_FINISHED: what main returned, or what it gave to exit */
} ProcessEnd;

#define PROCESS_NAME_SIZE 32 /* with the final zero; a longer name is cut */

/* Called once, in the last of the program's threads, after its memory is free. May come before
 * process_start_file returns. Must not call processes_end, which waits for it. */
typedef void ProcessEndedEvent(int number, const ProcessEnd *end, void *arg);

/* Once, before any program starts. */
void processes_init(void);

/* Starts the module's thread, which ends by force what doesn't answer "stop" in time, and pauses the programs
 * that asked it for themselves. Once, after the drivers. */
void processes_start_thread(void);

/* What the program receives in its ProcessStart. */
typedef struct {
    const char **args; /* ends with NULL. NULL: only the program's name */
    const char **env;  /* "NAME=value"; ends with NULL. NULL: none */
    const char *folder; /* NULL: "/" */
} ProcessArguments;

/* file is the whole program file. It and the arguments may be freed afterwards. arguments may be
 * NULL, and ended_event too. number is set only by CODE_OK. Its libraries are read from /rom/lib and /sd/lib:
 * in a thread of thread_create. */
CodeStatus process_start_file(const char *name, const void *file, size_t size,
                              const ProcessArguments *arguments,
                              ProcessEndedEvent *ended_event, void *arg, int *number);

/* Starts the program that is in a file. parent: the number of the program that asks, or 0 for the
 * kernel. path, args and the first of args can't be NULL: ERROR_BAD_REQUEST. The errors of
 * resolver_open; ERROR_NOT_A_PROGRAM: also what isn't a file; ERROR_OTHER_PLATFORM; ERROR_NO_LIBRARY;
 * ERROR_PROCESS_TOO_MANY_ARGS; ERROR_NO_MEMORY; ERROR_STOPPED: the computer is stopping, or the
 * parent ended or is ending. The handles in the resources are the parent's, so with parent 0 there can be
 * none; ERROR_BAD_REQUEST: that, a wrong handle or label, or more than INHERITED_MOST. number is set only by
 * OK. In a thread of thread_create. */
Error process_start_from(int parent, const ProcessDescription *description, int *number);

/* The same with parent 0, and ended_event with its arg, as in process_start_file. */
Error process_start_from_kernel(const ProcessDescription *description, ProcessEndedEvent *ended_event, void *arg,
                                int *number);

/* The name of the program that the current thread runs, cut to size. False, and name stays: it runs none. */
bool process_own_name(char *name, size_t size);

/* The number of the program that the current thread runs, or 0: it is the kernel's. */
int process_current(void);

/* Asks and returns at once. ERROR_GONE: there is none with this number. ERROR_NOT_SUPPORTED: it is a module of
 * the kernel. */
Error process_end(int number);

/* Sends a message to the program's `signals`, in any thread; never waits. "stop" ends a program that hasn't
 * opened them. ERROR_GONE: there is no such program. After any other error the message is lost, and the log says
 * so. Call it without locks: it may end the program, and what it created goes away. */
Error process_tell(int number, const char *message);

/* The same for a message that may be lost, such as "resized": only to a program that has opened its `signals`, since
 * nobody would read it in those of another, and only if the same one doesn't wait there already. OK also if it
 * hasn't, if it has ended, and if its queue is full. Not for "stop". */
Error process_tell_listener(int number, const char *message);

/* ---- Modules of the kernel that are a parent like any other: a number, `info` and `signals` in /proc ---- */

/* It has no program and no thread, can't be paused, and never ends. "stop" to it is a message like the others.
 * ERROR_NO_MEMORY; ERROR_NOT_SUPPORTED: before processes_init. number is set only by OK. */
Error process_add_module(const char *name, int *number);

/* As when a program crashes, but the module stays: what it had open is closed, without saving; its locks are
 * free; its children with ends_with_parent get "stop", and the others go on without a parent; and its signals
 * are empty: who had them open gets ERROR_GONE. Only for a module. Never waits for a program. */
void process_forget_all(int number);

/* All programs, also those that start afterwards. Pausing twice is as once. For kshell: one that is paused in
 * /proc stays so after processes_resume. */
void processes_pause(void);
void processes_resume(void);

typedef struct {
    int number;
    int parent; /* 0: the kernel started it, or its parent has ended */
    char name[PROCESS_NAME_SIZE];
    const Thread *thread; /* the main one, to find it in threads_list. NULL: it has ended */
    uint64_t cpu_us;      /* of all its threads, or CPU_TIME_UNKNOWN */
    bool ending;
    bool module; /* of the kernel, from process_add_module: thread is NULL */
} ProcessInfo;

/* Fills at most size entries, the newest programs first, and returns how many there are,
 * at most 1,000, modules too. After parts_crashed it takes no lock, and ends where the list is damaged. */
size_t processes_list(ProcessInfo *list, size_t size);

typedef struct {
    int number; /* 1: the main one */
    char name[PROCESS_NAME_SIZE];
    const Thread *thread; /* to find it in threads_list */
} ProcessThreadInfo;

/* The same for the threads of one program, the lowest numbers first. 0: there is no such program. */
size_t process_threads_list(int number, ProcessThreadInfo *list, size_t size);

/* ---- What a program and its threads are doing, for kshell. After parts_crashed they take no lock ---- */

/* What the functions below answer. DAMAGED only after a crash. After NONE and DAMAGED what they fill in isn't
 * to be used. */
typedef enum { LOOK_OK, LOOK_NONE, LOOK_DAMAGED } LookResult;

#define LOOK_PATH_SIZE 64 /* with the final zero; a longer path loses its beginning, for "..." */

typedef struct {
    bool paused;          /* by /proc/12/pause, not by processes_pause */
    size_t memory;        /* bytes, all of it, as in /proc/12/info */
    size_t pieces, pieces_memory; /* of memory_more: how many, and their bytes, which are part of memory */
} ProcessDetails;
LookResult process_details(int number, ProcessDetails *details);

typedef struct {
    char path[LOOK_PATH_SIZE]; /* as it was opened; "": without one */
    HandleType type;
    bool inherited;
} ProcessOpenThing;

/* The one with this index, from 0. LOOK_NONE: there are no more. */
LookResult process_open_thing(int number, size_t index, ProcessOpenThing *thing);

typedef enum { THREAD_WAITS_NOT, THREAD_WAITS_TIME, THREAD_WAITS_THING, THREAD_WAITS_LOCK } ThreadWait;

typedef struct {
    ThreadWait wait;
    uint64_t since_us;         /* as time_now_us: when this wait began */
    char path[LOOK_PATH_SIZE]; /* THING, LOCK. "": unknown */
    size_t more;               /* THING: how many others it waits for too */
    int holder, holder_thread; /* LOCK: who has it. 0: nobody any more; the thread of a module is 0 */
    bool has_position;
    CodePosition position;     /* as in thread_position */
} ProcessThreadDetails;
LookResult process_thread_details(int number, int thread, ProcessThreadDetails *details);

/* The path of a lock that this thread has, as it opened the thing. index: as in process_open_thing. */
LookResult process_thread_lock(int number, int thread, size_t index, char path[LOOK_PATH_SIZE]);

/* Sends "stop" to all, gives them 2 seconds to save, ends the rest by force, and waits. Paused programs
 * continue, to answer. From then on, none starts: CODE_REFUSED. */
void processes_end(void);

/* processes_end was called: the computer is stopping or restarting. */
bool processes_are_ending(void);

#endif
