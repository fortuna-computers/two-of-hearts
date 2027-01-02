/* posix.1: conditions, each a queue. */
#include "threads.h"

/* In a pthread_cond_t, whose zeros are a good one. */
typedef struct {
    clockid_t clock; /* 0 is CLOCK_REALTIME */
    Queue queue;
} Condition;

_Static_assert(sizeof(Condition) <= sizeof(pthread_cond_t) && _Alignof(Condition) <= _Alignof(pthread_cond_t) &&
               CLOCK_REALTIME == 0, "no room");

static Condition *inside(pthread_cond_t *cond)
{
    return (Condition *)cond;
}

/* until NULL: no limit. */
static int wait_until(Condition *c, pthread_mutex_t *mutex, const Until *until)
{
    Waiter waiter;

    pthread_testcancel();
    if (!mutex_is_own(mutex))
        return EPERM;

    PosixThread *own = ready_to_wait();

    guard(); /* so nobody can take the mutex, and wake those that wait, before this one does */
    enter_queue(&waiter, own, &c->queue);
    mutex_give_back_guarded(mutex);
    unguard();

    const int result = wait_in_queue(&waiter, until, ENDS_BY_CANCEL), error = pthread_mutex_lock(mutex);

    if (result == ECANCELED) /* only now: its cleanups count on the mutex */
        pthread_testcancel();
    return error ? error : result;
}

PUBLIC int pthread_cond_wait(pthread_cond_t *restrict cond, pthread_mutex_t *restrict mutex)
{
    return wait_until(inside(cond), mutex, NULL);
}

PUBLIC int pthread_cond_timedwait(pthread_cond_t *restrict cond, pthread_mutex_t *restrict mutex,
                                  const struct timespec *restrict time)
{
    Until until;

    return until_time(&until, inside(cond)->clock, time) ? wait_until(inside(cond), mutex, &until) : EINVAL;
}

PUBLIC int pthread_cond_signal(pthread_cond_t *cond)
{
    guard();
    wake(take_first(&inside(cond)->queue));
    unguard();
    return 0;
}

PUBLIC int pthread_cond_broadcast(pthread_cond_t *cond)
{
    guard();
    wake_all(&inside(cond)->queue);
    unguard();
    return 0;
}

PUBLIC int pthread_cond_init(pthread_cond_t *restrict cond, const pthread_condattr_t *restrict attributes)
{
    *inside(cond) = (Condition){ .clock = attributes ? (clockid_t)attributes->__attr : CLOCK_REALTIME };
    return 0;
}

/* Those that were woken have nothing more to do with it. */
PUBLIC int pthread_cond_destroy(pthread_cond_t *cond)
{
    guard();

    const bool is_free = !inside(cond)->queue.first;

    unguard();
    return is_free ? 0 : EBUSY;
}

/* ---- Attributes: only the clock ---- */

PUBLIC int pthread_condattr_init(pthread_condattr_t *attributes)
{
    attributes->__attr = CLOCK_REALTIME;
    return 0;
}

PUBLIC int pthread_condattr_destroy(pthread_condattr_t *attributes)
{
    (void)attributes;
    return 0;
}

PUBLIC int pthread_condattr_setclock(pthread_condattr_t *attributes, clockid_t clock)
{
    if (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC)
        return EINVAL;
    attributes->__attr = (unsigned)clock;
    return 0;
}

PUBLIC int pthread_condattr_getclock(const pthread_condattr_t *restrict attributes, clockid_t *restrict clock)
{
    *clock = (clockid_t)attributes->__attr;
    return 0;
}

PUBLIC int pthread_condattr_setpshared(pthread_condattr_t *attributes, int shared)
{
    (void)attributes;
    return shared == PTHREAD_PROCESS_PRIVATE ? 0 : shared == PTHREAD_PROCESS_SHARED ? ENOTSUP : EINVAL;
}

PUBLIC int pthread_condattr_getpshared(const pthread_condattr_t *restrict attributes, int *restrict shared)
{
    (void)attributes;
    *shared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}
