/* posix.1: semaphores. Who is woken only tries again, as with a mutex. sem_post is good in a signal's function: it takes
 * the guard, and no function runs while the main thread has that. */
#include "semaphores.h"

#include <limits.h>

static Semaphore *inside(sem_t *sem)
{
    const uintptr_t unit = _Alignof(Semaphore);

    return (Semaphore *)(((uintptr_t)sem + unit - 1) / unit * unit);
}

/* 0, or -1 and errno. */
static int result(int error)
{
    return error ? failed(error) : 0;
}

PUBLIC int sem_init(sem_t *sem, int shared, unsigned value)
{
    if (value > SEM_VALUE_MAX)
        return failed(EINVAL);
    if (shared) /* with another program; one with a name can be */
        return failed(ENOTSUP);
    *inside(sem) = (Semaphore){ .value = (int)value };
    return 0;
}

PUBLIC int sem_destroy(sem_t *sem)
{
    Semaphore *s = inside(sem);

    if (s->is_named)
        return failed(EINVAL);
    guard();

    const bool is_free = !s->queue.first;

    unguard();
    return is_free ? 0 : failed(EBUSY);
}

PUBLIC int sem_post(sem_t *sem)
{
    Semaphore *s = inside(sem);
    int error = 0;

    if (s->is_named)
        return result(named_post(s));
    guard();
    if (s->value == SEM_VALUE_MAX) {
        error = EOVERFLOW;
    } else {
        s->value++;
        wake(take_first(&s->queue));
    }
    unguard(); /* from here on another thread may free its memory */
    return result(error);
}

/* With the guard. */
static bool take_one(Semaphore *s)
{
    if (s->value == 0)
        return false;
    s->value--;
    return true;
}

PUBLIC int sem_trywait(sem_t *sem)
{
    Semaphore *s = inside(sem);

    if (s->is_named)
        return result(named_try(s));
    guard();

    const bool taken = take_one(s);

    unguard();
    return taken ? 0 : failed(EAGAIN);
}

static int wait_for_one(Semaphore *s, const Until *until)
{
    PosixThread *own = ready_to_wait();
    int error = 0;
    bool taken;

    guard();
    while (!(taken = take_one(s)) && !error) {
        Waiter waiter;

        enter_queue(&waiter, own, &s->queue);
        unguard();
        error = wait_in_queue(&waiter, until, ENDS_BY_CANCEL | ENDS_BY_SIGNAL);
        guard();
    }
    unguard();
    return taken ? 0 : error;
}

/* until NULL: no limit. */
static int wait_until(Semaphore *s, const Until *until)
{
    pthread_testcancel();
    signals_begin_wait();

    const int error = s->is_named ? named_wait(s, until) : wait_for_one(s, until);

    if (error == ECANCELED)
        pthread_testcancel();
    return result(error);
}

PUBLIC int sem_wait(sem_t *sem)
{
    return wait_until(inside(sem), NULL);
}

PUBLIC int sem_timedwait(sem_t *restrict sem, const struct timespec *restrict time)
{
    Until until;

    return until_time(&until, CLOCK_REALTIME, time) ? wait_until(inside(sem), &until) : failed(EINVAL);
}

/* How many bytes a stream has no program can ask. */
PUBLIC int sem_getvalue(sem_t *restrict sem, int *restrict value)
{
    Semaphore *s = inside(sem);

    if (s->is_named)
        return failed(ENOSYS);
    guard();
    *value = s->value;
    unguard();
    return 0;
}
