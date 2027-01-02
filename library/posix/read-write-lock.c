/* posix.1: read-write locks. Readers go first, as in Linux: a thread that has it to read may ask for it again while
 * another waits to write, and would otherwise wait forever. So one that wants to write can wait long.
 *
 * As with a mutex, whoever is woken only tries again. */
#include "threads.h"

#include <limits.h>

#define WRITTEN (-1)

/* In a pthread_rwlock_t, whose zeros are a good one. With the guard. */
typedef struct {
    int readers;      /* or WRITTEN */
    uintptr_t writer; /* the number of a thread; 0: nobody */
    Queue to_read, to_write;
} ReadWriteLock;

_Static_assert(sizeof(ReadWriteLock) <= sizeof(pthread_rwlock_t) &&
               _Alignof(ReadWriteLock) <= _Alignof(pthread_rwlock_t), "no room");

static ReadWriteLock *inside(pthread_rwlock_t *lock)
{
    return (ReadWriteLock *)lock;
}

/* ---- Taking it: with the guard ---- */

typedef int Take(ReadWriteLock *l, uintptr_t own);

/* 0, EBUSY: not now, or another error. */
static int take_to_read(ReadWriteLock *l, uintptr_t own)
{
    if (l->readers == WRITTEN)
        return l->writer == own ? EDEADLK : EBUSY;
    if (l->readers == INT_MAX)
        return EAGAIN;
    l->readers++;
    return 0;
}

static int take_to_write(ReadWriteLock *l, uintptr_t own)
{
    if (l->readers == WRITTEN && l->writer == own)
        return EDEADLK;
    if (l->readers != 0)
        return EBUSY;
    l->readers = WRITTEN;
    l->writer = own;
    return 0;
}

/* time NULL: no limit. */
static int take_until(ReadWriteLock *l, Take *take, Queue *queue, const struct timespec *time)
{
    PosixThread *own = ready_to_wait();
    Until until;
    int error, waited = 0;

    if (time && !until_time(&until, CLOCK_REALTIME, time))
        return EINVAL;
    guard();
    while ((error = take(l, (uintptr_t)own->number)) == EBUSY && !waited) {
        Waiter waiter;

        enter_queue(&waiter, own, queue);
        unguard();
        waited = wait_in_queue(&waiter, time ? &until : NULL, 0);
        guard();
    }
    unguard();
    return error == EBUSY ? waited : error;
}

static int try_to_take(ReadWriteLock *l, Take *take)
{
    const uintptr_t own = (uintptr_t)own_thread()->number;

    guard();

    const int error = take(l, own);

    unguard();
    return error == EDEADLK ? EBUSY : error;
}

PUBLIC int pthread_rwlock_rdlock(pthread_rwlock_t *lock)
{
    return take_until(inside(lock), take_to_read, &inside(lock)->to_read, NULL);
}

PUBLIC int pthread_rwlock_timedrdlock(pthread_rwlock_t *restrict lock, const struct timespec *restrict time)
{
    return take_until(inside(lock), take_to_read, &inside(lock)->to_read, time);
}

PUBLIC int pthread_rwlock_tryrdlock(pthread_rwlock_t *lock)
{
    return try_to_take(inside(lock), take_to_read);
}

PUBLIC int pthread_rwlock_wrlock(pthread_rwlock_t *lock)
{
    return take_until(inside(lock), take_to_write, &inside(lock)->to_write, NULL);
}

PUBLIC int pthread_rwlock_timedwrlock(pthread_rwlock_t *restrict lock, const struct timespec *restrict time)
{
    return take_until(inside(lock), take_to_write, &inside(lock)->to_write, time);
}

PUBLIC int pthread_rwlock_trywrlock(pthread_rwlock_t *lock)
{
    return try_to_take(inside(lock), take_to_write);
}

/* ---- Giving it back ---- */

/* With the guard. From the unguard on, another thread may take it and free its memory. */
static void give_back(ReadWriteLock *l)
{
    l->writer = 0;
    l->readers = l->readers == WRITTEN ? 0 : l->readers - 1;
    if (l->readers > 0)
        return;
    if (l->to_read.first)
        wake_all(&l->to_read);
    else
        wake(take_first(&l->to_write));
}

PUBLIC int pthread_rwlock_unlock(pthread_rwlock_t *lock)
{
    ReadWriteLock *l = inside(lock);
    const uintptr_t own = (uintptr_t)own_thread()->number;

    guard();

    /* Who reads it isn't known. */
    const bool is_right = l->readers == WRITTEN ? l->writer == own : l->readers > 0;

    if (is_right)
        give_back(l);
    unguard();
    return is_right ? 0 : EPERM;
}

/* ---- Making one ---- */

PUBLIC int pthread_rwlock_init(pthread_rwlock_t *restrict lock, const pthread_rwlockattr_t *restrict attributes)
{
    (void)attributes;
    *inside(lock) = (ReadWriteLock){ 0 };
    return 0;
}

PUBLIC int pthread_rwlock_destroy(pthread_rwlock_t *lock)
{
    guard();

    const bool is_free = inside(lock)->readers == 0;

    unguard();
    return is_free ? 0 : EBUSY;
}

/* ---- Attributes: there is nothing to choose ---- */

PUBLIC int pthread_rwlockattr_init(pthread_rwlockattr_t *attributes)
{
    *attributes = (pthread_rwlockattr_t){ 0 };
    return 0;
}

PUBLIC int pthread_rwlockattr_destroy(pthread_rwlockattr_t *attributes)
{
    (void)attributes;
    return 0;
}

PUBLIC int pthread_rwlockattr_setpshared(pthread_rwlockattr_t *attributes, int shared)
{
    (void)attributes;
    return shared == PTHREAD_PROCESS_PRIVATE ? 0 : shared == PTHREAD_PROCESS_SHARED ? ENOTSUP : EINVAL;
}

PUBLIC int pthread_rwlockattr_getpshared(const pthread_rwlockattr_t *restrict attributes, int *restrict shared)
{
    (void)attributes;
    *shared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}
