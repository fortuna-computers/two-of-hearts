/* The lock that everything that is open has, for the calls res_lock and res_unlock. It belongs to one
 * thread, and is of the thing itself: who opened the same file meets at the same lock. Only for this
 * folder, and the tests. */
#ifndef LOCKS_H
#define LOCKS_H

#include <stdbool.h>
#include <stdint.h>

#include "error.h"
#include "platform.h"
#include "process.h"
#include "resolver.h"

typedef struct Process Process;

void locks_init(void);

/* For this thread, of this process, in order of arrival. path: how it opened it, only for kshell. The caller has it open during the call; until the
 * unlock, the lock itself keeps it open. ERROR_TIME_LIMIT; ERROR_STOPPED, as any wait (waits.h);
 * ERROR_BAD_REQUEST: this thread has it already; ERROR_NO_MEMORY. *last_holder_died is true for the first
 * one that takes it after a process_locks_released. */
Error resource_lock(const Process *process, OpenResource *open, const char *path, uint32_t limit_ms,
                    bool *last_holder_died);

/* ERROR_BAD_REQUEST: this thread doesn't have it. */
Error resource_unlock(OpenResource *open);

/* The thread, or the whole process if it is NULL, has left the program: gives back all that it still holds. */
void process_locks_released(const Process *process, const Thread *thread);

/* ---- Looking, for kshell ---- */

/* Who has the lock of this, which is only compared: the number of the process, and the thread, only to compare.
 * LOOK_NONE: nobody. */
LookResult locks_look_holder(const OpenResource *open, int *process, const Thread **thread);

/* The path of one that this thread has, from 0. LOOK_NONE: there are no more. */
LookResult locks_look(const Process *process, const Thread *thread, size_t index, char path[LOOK_PATH_SIZE]);

#endif
