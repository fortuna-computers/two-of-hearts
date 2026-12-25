#include <stdatomic.h>
#include <stdbool.h>

#include "kernel.h"
#include "pc.h"
#include "platform.h"

/* Its address tells threads apart, also those that thread_create didn't make. */
static _Thread_local char identity;
static _Thread_local bool holds_irq_lock;

void check_no_irq_lock(const char *call)
{
    if (holds_irq_lock)
        kernel_crash("%s called while holding an irq_lock", call);
}

/* The owner is checked before the mutex is touched: misusing the mutex itself would hang. */
static void take(pthread_mutex_t *mutex, _Atomic(const void *) *owner, const char *call)
{
    if (atomic_load(owner) == &identity)
        kernel_crash("%s: this thread already holds it", call);
    pthread_mutex_lock(mutex);
    atomic_store(owner, &identity);
}

static void release(pthread_mutex_t *mutex, _Atomic(const void *) *owner, const char *call)
{
    if (atomic_load(owner) != &identity)
        kernel_crash("%s: this thread doesn't hold it", call);
    atomic_store(owner, NULL);
    pthread_mutex_unlock(mutex);
}

void lock_init(Lock *l)
{
    pthread_mutex_init(&l->mutex, NULL);
    atomic_init(&l->owner, NULL);
}

void lock(Lock *l)
{
    check_no_irq_lock("lock");
    take(&l->mutex, &l->owner, "lock");
}

void unlock(Lock *l)
{
    release(&l->mutex, &l->owner, "unlock");
}

void irq_lock_init(IrqLock *l)
{
    pthread_mutex_init(&l->mutex, NULL);
    atomic_init(&l->owner, NULL);
}

void irq_lock(IrqLock *l)
{
    check_no_irq_lock("irq_lock");
    take(&l->mutex, &l->owner, "irq_lock");
    holds_irq_lock = true;
}

void irq_unlock(IrqLock *l)
{
    release(&l->mutex, &l->owner, "irq_unlock");
    holds_irq_lock = false;
}
