/* The programs that are running: starting, stopping and pausing them, and how they ended.
 * Full description: doc/internals/process.md */
#ifndef PROCESS_H
#define PROCESS_H

#include <stdbool.h>
#include <stddef.h>

#include "platform.h"
#include "process-start.h"

typedef enum { PROCESS_FINISHED, PROCESS_CRASHED, PROCESS_STOPPED } ProcessEndReason;
typedef struct {
    ProcessEndReason reason;
    int result; /* PROCESS_FINISHED: what main returned, or what it gave to exit */
} ProcessEnd;

#define PROCESS_NAME_SIZE 32 /* with the final zero; a longer name is cut */

/* Called once, in the program's own thread, after its memory is free. May come before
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
 * NULL, and ended_event too. number is set only by CODE_OK. */
CodeStatus process_start_file(const char *name, const void *file, size_t size,
                              const ProcessArguments *arguments,
                              ProcessEndedEvent *ended_event, void *arg, int *number);

/* Starts the program that is in a file. parent: the number of the program that asks, or 0 for the
 * kernel. path, args and the first of args can't be NULL: ERROR_BAD_REQUEST. The errors of
 * resolver_open; ERROR_NOT_A_PROGRAM: also what isn't a file; ERROR_OTHER_PLATFORM;
 * ERROR_PROCESS_TOO_MANY_ARGS; ERROR_NO_MEMORY; ERROR_STOPPED: the computer is stopping, or the
 * parent ended or is ending. The handles in the resources are the parent's, so with parent 0 there can be
 * none; ERROR_BAD_REQUEST: that, a wrong handle or label, or more than INHERITED_MOST. number is set only by
 * OK. In a thread of thread_create. */
Error process_start_from(int parent, const ProcessDescription *description, int *number);

/* Asks and returns at once. False if there is none with this number. */
bool process_end(int number);

/* All programs, also those that start afterwards. Pausing twice is as once. For kshell: one that is paused in
 * /proc stays so after processes_resume. */
void processes_pause(void);
void processes_resume(void);

typedef struct {
    int number;
    int parent; /* 0: the kernel started it, or its parent has ended */
    char name[PROCESS_NAME_SIZE];
    const Thread *thread; /* to find it in threads_list */
    bool ending;
} ProcessInfo;

/* Fills at most size entries, the newest programs first, and returns how many programs there are,
 * at most 1,000. After parts_crashed it takes no lock, and ends where the list is damaged. */
size_t processes_list(ProcessInfo *list, size_t size);

/* Sends "stop" to all, gives them 2 seconds to save, ends the rest by force, and waits. Paused programs
 * continue, to answer. From then on, none starts: CODE_REFUSED. */
void processes_end(void);

#endif
