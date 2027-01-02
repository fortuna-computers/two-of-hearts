/* posix.1: mutexes. One that is free is taken, and given back, by one atomic step. Who finds it taken says so in its
 * state, and waits in its queue. Given back it is free, and the first in the queue is woken to try again: whoever comes
 * in between takes it, which is much faster than handing it over (reports/8.7.md).
 *
 * While somebody is in the queue, either the state is WAITED_FOR, or one that was woken is on its way, and will say so
 * again. */
#include "threads.h"

#include <limits.h>

enum { FREE, TAKEN, WAITED_FOR };

/* In a pthread_mutex_t, whose zeros are a good one. */
typedef struct {
    int state;       /* from and to WAITED_FOR only with the guard */
    int kind;        /* PTHREAD_MUTEX_NORMAL: the next two aren't used */
    uintptr_t owner; /* the number of a thread; 0: nobody */
    int count;       /* how many times more the owner has it */
    Queue queue;
} Mutex;

_Static_assert(sizeof(Mutex) <= sizeof(pthread_mutex_t) && _Alignof(Mutex) <= _Alignof(pthread_mutex_t), "no room");

#define KIND_BITS 3u /* of a pthread_mutexattr_t, which has nothing else */

static Mutex *inside(const pthread_mutex_t *mutex)
{
    return (Mutex *)(uintptr_t)mutex;
}

static uintptr_t own_number(void)
{
    return (uintptr_t)own_thread()->number;
}

static bool change_state(Mutex *m, int from, int to)
{
    return __atomic_compare_exchange_n(&m->state, &from, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static uintptr_t owner_of(const Mutex *m)
{
    return __atomic_load_n(&m->owner, __ATOMIC_RELAXED);
}

static void set_owner(Mutex *m, uintptr_t owner)
{
    __atomic_store_n(&m->owner, owner, __ATOMIC_RELAXED);
}

/* ---- Taking it ---- */

/* With the guard. If it can't, who gives it back will wake the first in the queue. */
static bool take_or_mark(Mutex *m)
{
    for (;;) {
        if (change_state(m, FREE, m->queue.first ? WAITED_FOR : TAKEN))
            return true;
        if (change_state(m, TAKEN, WAITED_FOR) || __atomic_load_n(&m->state, __ATOMIC_RELAXED) == WAITED_FOR)
            return false;
    }
}

static int take_when_free(Mutex *m, const Until *until)
{
    PosixThread *own = ready_to_wait();
    int error = 0;

    guard();
    while (!take_or_mark(m)) {
        Waiter waiter;

        if (error) { /* only now: it may have been woken, and then the next one must be by who has it */
            unguard();
            return error;
        }
        enter_queue(&waiter, own, &m->queue);
        unguard();
        error = wait_in_queue(&waiter, until, 0);
        guard();
    }
    unguard();
    return 0;
}

/* time NULL: no limit. */
static int take(Mutex *m, const struct timespec *time)
{
    Until until;

    if (change_state(m, FREE, TAKEN))
        return 0;
    if (time && !until_time(&until, CLOCK_REALTIME, time)) /* as in Linux, only if it must wait */
        return EINVAL;
    return take_when_free(m, time ? &until : NULL);
}

/* If this thread has it already: what that gives. -1: it hasn't. */
static int take_again(Mutex *m, int if_checked)
{
    if (owner_of(m) != own_number())
        return -1;
    if (m->kind == PTHREAD_MUTEX_ERRORCHECK)
        return if_checked;
    if (m->count == INT_MAX)
        return EAGAIN;
    m->count++;
    return 0;
}

static int lock_until(Mutex *m, const struct timespec *time)
{
    if (m->kind == PTHREAD_MUTEX_NORMAL)
        return take(m, time);

    int result = take_again(m, EDEADLK);

    if (result >= 0)
        return result;
    result = take(m, time);
    if (result == 0)
        set_owner(m, own_number());
    return result;
}

PUBLIC int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    return lock_until(inside(mutex), NULL);
}

PUBLIC int pthread_mutex_timedlock(pthread_mutex_t *restrict mutex, const struct timespec *restrict time)
{
    return lock_until(inside(mutex), time);
}

PUBLIC int pthread_mutex_trylock(pthread_mutex_t *mutex)
{
    Mutex *m = inside(mutex);

    if (m->kind != PTHREAD_MUTEX_NORMAL) {
        const int result = take_again(m, EBUSY);

        if (result >= 0)
            return result;
    }
    if (!change_state(m, FREE, TAKEN))
        return EBUSY;
    if (m->kind != PTHREAD_MUTEX_NORMAL)
        set_owner(m, own_number());
    return 0;
}

/* ---- Giving it back ---- */

bool mutex_is_own(const pthread_mutex_t *mutex)
{
    const Mutex *m = inside(mutex);

    return m->kind == PTHREAD_MUTEX_NORMAL || owner_of(m) == own_number();
}

/* Once of several times, which leaves it taken. */
static bool give_back_one(Mutex *m)
{
    if (m->kind == PTHREAD_MUTEX_NORMAL)
        return false;
    if (m->count > 0) {
        m->count--;
        return true;
    }
    set_owner(m, 0);
    return false;
}

/* With the guard. From the moment when it is free, another thread may take it and free its memory. */
static void set_free(Mutex *m)
{
    Waiter *first = take_first(&m->queue);

    __atomic_store_n(&m->state, FREE, __ATOMIC_RELEASE);
    wake(first);
}

void mutex_give_back_guarded(pthread_mutex_t *mutex)
{
    Mutex *m = inside(mutex);

    if (!give_back_one(m) && !change_state(m, TAKEN, FREE))
        set_free(m);
}

PUBLIC int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    Mutex *m = inside(mutex);

    if (!mutex_is_own(mutex))
        return EPERM;
    if (give_back_one(m) || change_state(m, TAKEN, FREE))
        return 0;
    guard();
    set_free(m);
    unguard();
    return 0;
}

/* ---- Making one ---- */

PUBLIC int pthread_mutex_init(pthread_mutex_t *restrict mutex, const pthread_mutexattr_t *restrict attributes)
{
    *inside(mutex) = (Mutex){ .kind = attributes ? (int)(attributes->__attr & KIND_BITS) : PTHREAD_MUTEX_NORMAL };
    return 0;
}

PUBLIC int pthread_mutex_destroy(pthread_mutex_t *mutex)
{
    return __atomic_load_n(&inside(mutex)->state, __ATOMIC_ACQUIRE) == FREE ? 0 : EBUSY;
}

/* None is robust. */
PUBLIC int pthread_mutex_consistent(pthread_mutex_t *mutex)
{
    (void)mutex;
    return EINVAL;
}

/* None has a priority of its own. */
PUBLIC int pthread_mutex_getprioceiling(const pthread_mutex_t *restrict mutex, int *restrict priority)
{
    (void)mutex, (void)priority;
    return EINVAL;
}

PUBLIC int pthread_mutex_setprioceiling(pthread_mutex_t *restrict mutex, int priority, int *restrict before)
{
    (void)mutex, (void)priority, (void)before;
    return EINVAL;
}

/* ---- Attributes ---- */

/* For those of which there is only one value: others that POSIX knows, up to this, are ENOTSUP. */
static int only_first(int value, int last)
{
    return value == 0 ? 0 : value > 0 && value <= last ? ENOTSUP : EINVAL;
}

PUBLIC int pthread_mutexattr_init(pthread_mutexattr_t *attributes)
{
    *attributes = (pthread_mutexattr_t){ 0 };
    return 0;
}

PUBLIC int pthread_mutexattr_destroy(pthread_mutexattr_t *attributes)
{
    (void)attributes;
    return 0;
}

PUBLIC int pthread_mutexattr_settype(pthread_mutexattr_t *attributes, int kind)
{
    if (kind < PTHREAD_MUTEX_NORMAL || kind > PTHREAD_MUTEX_ERRORCHECK)
        return EINVAL;
    attributes->__attr = (unsigned)kind;
    return 0;
}

PUBLIC int pthread_mutexattr_gettype(const pthread_mutexattr_t *restrict attributes, int *restrict kind)
{
    *kind = (int)(attributes->__attr & KIND_BITS);
    return 0;
}

PUBLIC int pthread_mutexattr_setrobust(pthread_mutexattr_t *attributes, int robust)
{
    (void)attributes;
    return only_first(robust, PTHREAD_MUTEX_ROBUST);
}

PUBLIC int pthread_mutexattr_getrobust(const pthread_mutexattr_t *restrict attributes, int *restrict robust)
{
    (void)attributes;
    *robust = PTHREAD_MUTEX_STALLED;
    return 0;
}

PUBLIC int pthread_mutexattr_setpshared(pthread_mutexattr_t *attributes, int shared)
{
    (void)attributes;
    return only_first(shared, PTHREAD_PROCESS_SHARED);
}

PUBLIC int pthread_mutexattr_getpshared(const pthread_mutexattr_t *restrict attributes, int *restrict shared)
{
    (void)attributes;
    *shared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}

PUBLIC int pthread_mutexattr_setprotocol(pthread_mutexattr_t *attributes, int protocol)
{
    (void)attributes;
    return only_first(protocol, PTHREAD_PRIO_PROTECT);
}

PUBLIC int pthread_mutexattr_getprotocol(const pthread_mutexattr_t *restrict attributes, int *restrict protocol)
{
    (void)attributes;
    *protocol = PTHREAD_PRIO_NONE;
    return 0;
}

PUBLIC int pthread_mutexattr_setprioceiling(pthread_mutexattr_t *attributes, int priority)
{
    (void)attributes, (void)priority;
    return ENOTSUP;
}

PUBLIC int pthread_mutexattr_getprioceiling(const pthread_mutexattr_t *restrict attributes, int *restrict priority)
{
    (void)attributes, (void)priority;
    return ENOTSUP;
}
