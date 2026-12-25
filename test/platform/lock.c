#include "kernel.h"
#include "test.h"

#define THREADS 4
#define TIMES 100000

static Thread *main_thread;
static atomic_int done;
static Lock plain;
static IrqLock irq;
static int counter; /* not atomic: only the lock protects it */

static void add_with_lock(void *arg)
{
    (void)arg;
    for (int i = 0; i < TIMES; i++) {
        lock(&plain);
        counter++;
        unlock(&plain);
    }
    atomic_fetch_add(&done, 1);
    thread_wake(main_thread);
}

static void add_with_irq_lock(void *arg)
{
    (void)arg;
    for (int i = 0; i < TIMES; i++) {
        irq_lock(&irq);
        counter++;
        irq_unlock(&irq);
    }
    atomic_fetch_add(&done, 1);
    thread_wake(main_thread);
}

static void count_with(void (*run)(void *))
{
    counter = 0;
    atomic_store(&done, 0);
    for (int i = 0; i < THREADS; i++)
        CHECK(thread_create("add", run, NULL, 4096, PRIORITY_NORMAL) != NULL);
    while (atomic_load(&done) < THREADS)
        thread_sleep(FOREVER);
    CHECK(counter == THREADS * TIMES);
}

void kernel_main(void)
{
    main_thread = thread_self();
    lock_init(&plain);
    irq_lock_init(&irq);
    count_with(add_with_lock);
    count_with(add_with_irq_lock);
    test_end();
}
