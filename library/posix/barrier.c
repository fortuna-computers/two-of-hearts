/* posix.1: barriers, where threads wait until enough have come; and spin locks. */
#include "threads.h"

#include <limits.h>

/* In a pthread_barrier_t. With the guard. */
typedef struct {
    unsigned needed, came;
    Queue queue;
} Barrier;

_Static_assert(sizeof(Barrier) <= sizeof(pthread_barrier_t) && _Alignof(Barrier) <= _Alignof(pthread_barrier_t),
               "no room");

static Barrier *inside(pthread_barrier_t *barrier)
{
    return (Barrier *)barrier;
}

PUBLIC int pthread_barrier_init(pthread_barrier_t *restrict barrier, const pthread_barrierattr_t *restrict attributes,
                                unsigned count)
{
    (void)attributes;
    if (count == 0 || count > INT_MAX)
        return EINVAL;
    *inside(barrier) = (Barrier){ .needed = count };
    return 0;
}

/* Those that were woken have nothing more to do with it. */
PUBLIC int pthread_barrier_destroy(pthread_barrier_t *barrier)
{
    guard();

    const bool is_free = inside(barrier)->came == 0;

    unguard();
    return is_free ? 0 : EBUSY;
}

/* The last one that comes wakes the others, and is the one that POSIX wants to be told from them. */
PUBLIC int pthread_barrier_wait(pthread_barrier_t *barrier)
{
    Barrier *b = inside(barrier);
    PosixThread *own = ready_to_wait();
    Waiter waiter;

    guard();

    const bool is_last = ++b->came == b->needed;

    if (is_last) {
        b->came = 0;
        wake_all(&b->queue);
    } else {
        enter_queue(&waiter, own, &b->queue);
    }
    unguard();
    if (is_last)
        return PTHREAD_BARRIER_SERIAL_THREAD;
    wait_in_queue(&waiter, NULL, 0);
    return 0;
}

/* ---- Attributes: there is nothing to choose ---- */

PUBLIC int pthread_barrierattr_init(pthread_barrierattr_t *attributes)
{
    *attributes = (pthread_barrierattr_t){ 0 };
    return 0;
}

PUBLIC int pthread_barrierattr_destroy(pthread_barrierattr_t *attributes)
{
    (void)attributes;
    return 0;
}

PUBLIC int pthread_barrierattr_setpshared(pthread_barrierattr_t *attributes, int shared)
{
    (void)attributes;
    return shared == PTHREAD_PROCESS_PRIVATE ? 0 : shared == PTHREAD_PROCESS_SHARED ? ENOTSUP : EINVAL;
}

PUBLIC int pthread_barrierattr_getpshared(const pthread_barrierattr_t *restrict attributes, int *restrict shared)
{
    (void)attributes;
    *shared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}

/* ---- Spin locks ---- */

/* They don't turn in a loop: programs have one core of the Nano, where that only keeps the other thread from ending.
 * They work as a mutex, but a pthread_spinlock_t is one int, without room for a queue. So all share one, and who waits
 * for another lock only looks again. */

enum { FREE, TAKEN, WAITED_FOR };

static Queue spinning;

static int change(pthread_spinlock_t *lock, int to)
{
    return __atomic_exchange_n(lock, to, __ATOMIC_ACQ_REL);
}

static bool take_free(pthread_spinlock_t *lock)
{
    int from = FREE;

    return __atomic_compare_exchange_n(lock, &from, TAKEN, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}

PUBLIC int pthread_spin_init(pthread_spinlock_t *lock, int shared)
{
    if (shared == PTHREAD_PROCESS_SHARED)
        return ENOTSUP;
    *lock = FREE;
    return 0;
}

PUBLIC int pthread_spin_destroy(pthread_spinlock_t *lock)
{
    (void)lock;
    return 0;
}

PUBLIC int pthread_spin_lock(pthread_spinlock_t *lock)
{
    if (take_free(lock))
        return 0;

    PosixThread *own = ready_to_wait();

    guard();
    while (change(lock, WAITED_FOR) != FREE) {
        Waiter waiter;

        enter_queue(&waiter, own, &spinning);
        unguard();
        wait_in_queue(&waiter, NULL, 0);
        guard();
    }
    unguard();
    return 0;
}

PUBLIC int pthread_spin_trylock(pthread_spinlock_t *lock)
{
    return take_free(lock) ? 0 : EBUSY;
}

/* Nothing touches it after it is free. */
PUBLIC int pthread_spin_unlock(pthread_spinlock_t *lock)
{
    if (change(lock, FREE) != WAITED_FOR)
        return 0;
    guard();
    wake_all(&spinning);
    unguard();
    return 0;
}
