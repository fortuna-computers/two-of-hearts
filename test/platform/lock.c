#include "kernel.h"
#include "test.h"

#define THREADS 4
#define TIMES 100000

static Thread *main_thread;
static atomic_int done;

typedef struct {
    Lock plain;
    IrqLock irq;
    int counter; /* not atomic: only the lock in use protects it */
} Shared;

static void add_with_lock(void *arg)
{
    Shared *s = arg;

    for (int i = 0; i < TIMES; i++) {
        lock(&s->plain);
        s->counter++;
        unlock(&s->plain);
    }
    atomic_fetch_add(&done, 1);
    thread_wake(main_thread);
}

static void add_with_irq_lock(void *arg)
{
    Shared *s = arg;

    for (int i = 0; i < TIMES; i++) {
        irq_lock(&s->irq);
        s->counter++;
        irq_unlock(&s->irq);
    }
    atomic_fetch_add(&done, 1);
    thread_wake(main_thread);
}

static void count_with(void (*run)(void *), Shared *s)
{
    s->counter = 0;
    atomic_store(&done, 0);
    for (int i = 0; i < THREADS; i++)
        CHECK(thread_create("add", run, s, 4096, PRIORITY_NORMAL) != NULL);
    while (atomic_load(&done) < THREADS)
        thread_sleep(FOREVER);
    CHECK(s->counter == THREADS * TIMES);
}

static void count_in(Shared *s)
{
    lock_init(&s->plain);
    irq_lock_init(&s->irq);
    count_with(add_with_lock, s);
    count_with(add_with_irq_lock, s);
}

void kernel_main(void)
{
    static Shared fixed;
    Shared *allocated = mem_alloc(sizeof *allocated); /* on the Nano, another kind of memory */

    main_thread = thread_self();
    count_in(&fixed);
    CHECK(allocated != NULL);
    if (allocated)
        count_in(allocated);
    mem_free(allocated);
    test_end();
}
