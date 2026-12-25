#include <stdatomic.h>

#include "kernel.h"
#include "platform.h"

void lock_init(Lock *l)
{
    xSemaphoreCreateMutexStatic(&l->mutex);
    atomic_init(&l->owner, NULL);
}

/* The owner is checked before the mutex is touched: misusing the mutex itself would hang. */
void lock(Lock *l)
{
    TaskHandle_t self = xTaskGetCurrentTaskHandle();

    if (atomic_load(&l->owner) == self)
        kernel_crash("lock: this thread already holds it");
    xSemaphoreTake((SemaphoreHandle_t)&l->mutex, portMAX_DELAY);
    atomic_store(&l->owner, self);
}

void unlock(Lock *l)
{
    if (atomic_load(&l->owner) != xTaskGetCurrentTaskHandle())
        kernel_crash("unlock: this thread doesn't hold it");
    atomic_store(&l->owner, NULL);
    xSemaphoreGive((SemaphoreHandle_t)&l->mutex);
}

void irq_lock_init(IrqLock *l)
{
    portMUX_INITIALIZE(&l->spinlock);
}

void irq_lock(IrqLock *l)
{
    portENTER_CRITICAL_SAFE(&l->spinlock);
}

void irq_unlock(IrqLock *l)
{
    portEXIT_CRITICAL_SAFE(&l->spinlock);
}
