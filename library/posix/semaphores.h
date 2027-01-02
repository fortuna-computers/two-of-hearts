/* posix.1: semaphores, for its own code. */
#ifndef POSIX_SEMAPHORES_H
#define POSIX_SEMAPHORES_H

#include <semaphore.h>

#include "threads.h"

/* In a sem_t, which is made of ints, and so can begin where a pointer can't: then a little after its start. */
typedef struct {
    int value;     /* of one without a name */
    bool is_named; /* each byte in its stream is 1 */
    union {
        Queue queue;
        Stream *stream;
    };
} Semaphore;

_Static_assert(sizeof(Semaphore) + _Alignof(Semaphore) - _Alignof(sem_t) <= sizeof(sem_t), "no room");

/* ---- Those with a name: named-semaphore.c. 0, or a number of <errno.h> ---- */

int named_post(Semaphore *s);
int named_try(Semaphore *s); /* EAGAIN: it is 0 */

/* until NULL: no limit. As wait_in_queue, with both other ends. */
int named_wait(Semaphore *s, const Until *until);

#endif
