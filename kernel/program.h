/* The programs that are running: starting, stopping and pausing them, and how they ended.
 * Full description: doc/internals/kernel-programs.md */
#ifndef PROGRAM_H
#define PROGRAM_H

#include <stdbool.h>
#include <stddef.h>

#include "platform.h"

typedef enum { PROGRAM_FINISHED, PROGRAM_CRASHED, PROGRAM_STOPPED } ProgramEndReason;
typedef struct {
    ProgramEndReason reason;
    int result; /* PROGRAM_FINISHED: what main returned, or what it gave to exit */
} ProgramEnd;

/* Called once, in the program's own thread, after its memory is free. May come before
 * program_start returns. Must not call programs_stop, which waits for it. */
typedef void ProgramEndedEvent(int number, const ProgramEnd *end, void *arg);

/* Once, before any program starts. */
void programs_init(void);

/* file is the whole program file, and may be freed afterwards. number is set only by CODE_OK. */
CodeStatus program_start(const char *name, const void *file, size_t size,
                         ProgramEndedEvent *ended_event, void *arg, int *number);

/* Asks and returns at once. False if there is none with this number. */
bool program_stop(int number);

/* All programs, also those that start afterwards. Pausing twice is as once. */
void programs_pause(void);
void programs_resume(void);

typedef struct {
    int number;
    char name[32];
    const Thread *thread; /* to find it in threads_list */
    bool ending;
} ProgramInfo;

/* Fills at most size entries, the newest programs first, and returns how many programs there are,
 * at most 1,000. After parts_crashed it takes no lock, and ends where the list is damaged. */
size_t programs_list(ProgramInfo *list, size_t size);

/* Ends all and waits. From then on, none starts: CODE_REFUSED. */
void programs_stop(void);

#endif
