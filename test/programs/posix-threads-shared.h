/* What posix-threads.c and posix-threads-other.c have in common. */
#ifndef POSIX_THREADS_SHARED_H
#define POSIX_THREADS_SHARED_H

#include "resources.h"

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

#define SEMAPHORE_FIRST "/turn-first"
#define SEMAPHORE_OTHER "/turn-other"
#define COUNT_PATH "/shared/count" /* a block with one int */
#define TURNS 500

/* In two steps, which are only right if the turns are. */
static inline bool add_one(Block *block, int expected)
{
    int count;
    size_t got;

    if (block_read(block, 0, &count, sizeof count, &got) != OK || got != sizeof count || count != expected)
        return false;
    count++;
    return block_write(block, 0, &count, sizeof count, NULL) == OK;
}

#endif
