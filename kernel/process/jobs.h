/* The copies and moves that a program is making, which /proc/12/jobs shows. Only for this folder, and the tests. */
#ifndef JOBS_H
#define JOBS_H

#include "copy.h"
#include "process_internal.h"

struct Job {
    Resource resource; /* first. Its database, if it is open */
    CopyProgress progress;
    Process *process;
    const ProcessThread *thread; /* the one in the call; NULL: of a module */
    int number;
    int64_t started; /* as clock_now */
    const char *action, *from, *to; /* only until it ends */

    /* These need the lock of the list of programs. */
    Job *next;  /* by number */
    bool shown; /* since bytes are being copied: a move inside one device never is */
    bool interrupted; /* cancelled by a "stop" for the program's function */
    bool open, ended; /* freed when it has ended and isn't open */
};

/* For one call, with its progress. The texts must stay until job_end. If the program is ending, or turns into
 * another, it is cancelled already. ERROR_NO_MEMORY. */
Error job_start(Process *process, const char *action, const char *from, const char *to, Job **job);
/* e: how the copy ended. Returns what the call says: ERROR_INTERRUPTED if that is why it was cancelled. */
Error job_end(Job *job, Error e);

/* All of the program's, but for those that are too late. Doesn't wait. With the lock of the list. */
void jobs_cancel_locked(Process *process);

/* The same, only that of the main thread, whose program has a function that must run first. */
void jobs_interrupt_locked(Process *process);

/* ---- For folder.c: /proc/12/jobs, whose resource is a ProcessResource, and /proc/12/jobs/1 ---- */

Error jobs_list(Resource *resource, const char *inside, Names *names);
Error jobs_update(Resource *resource, const DbChange *changes);

/* name: what comes after "jobs/". What is open doesn't need the program any more. */
Error job_open(const Process *process, const char *name, unsigned how, Resource **resource);

#endif
