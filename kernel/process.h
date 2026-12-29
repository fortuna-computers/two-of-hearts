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

/* Called once, in the program's own thread, after its memory is free. May come before
 * process_start_file returns. Must not call processes_end, which waits for it. */
typedef void ProcessEndedEvent(int number, const ProcessEnd *end, void *arg);

/* Once, before any program starts. */
void processes_init(void);

/* What the program receives in its ProcessStart. */
typedef struct {
    const char **args; /* ends with NULL. NULL: only the program's name */
    const char **env;  /* "NAME=value"; ends with NULL. NULL: none */
    const char *folder; /* NULL: "/" */
} ProcessArguments;

/* file is the whole program file. It and the arguments may be freed afterwards. arguments may be
 * NULL. number is set only by CODE_OK. */
CodeStatus process_start_file(const char *name, const void *file, size_t size,
                              const ProcessArguments *arguments,
                              ProcessEndedEvent *ended_event, void *arg, int *number);

/* Asks and returns at once. False if there is none with this number. */
bool process_end(int number);

/* All programs, also those that start afterwards. Pausing twice is as once. */
void processes_pause(void);
void processes_resume(void);

typedef struct {
    int number;
    char name[32];
    const Thread *thread; /* to find it in threads_list */
    bool ending;
} ProcessInfo;

/* Fills at most size entries, the newest programs first, and returns how many programs there are,
 * at most 1,000. After parts_crashed it takes no lock, and ends where the list is damaged. */
size_t processes_list(ProcessInfo *list, size_t size);

/* Ends all and waits. From then on, none starts: CODE_REFUSED. */
void processes_end(void);

#endif
