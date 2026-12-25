/* Misusing the interface must be a kernel crash on the PC: on the Nano it would hang or corrupt.
 * TEST_CASE says which misuse; test/pc/crashes.sh runs them all. */
#include <stdlib.h>

#include "kernel.h"
#include "test.h"

static Lock plain;
static IrqLock irq, other_irq;

static void unlock_plain(void *arg)
{
    (void)arg;
    unlock(&plain);
}

static void nothing(void *arg)
{
    (void)arg;
}

static void lock_twice(void)
{
    lock(&plain);
    lock(&plain);
}

static void unlock_by_another(void)
{
    lock(&plain);
    thread_create("other", unlock_plain, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(FOREVER);
}

static void irq_lock_twice(void)
{
    irq_lock(&irq);
    irq_lock(&other_irq);
}

static void lock_inside(void)
{
    irq_lock(&irq);
    lock(&plain);
}

static void sleep_inside(void)
{
    irq_lock(&irq);
    thread_sleep(0);
}

static void wake_inside(void)
{
    irq_lock(&irq);
    thread_wake(thread_self());
}

static void create_inside(void)
{
    irq_lock(&irq);
    thread_create("other", nothing, NULL, 4096, PRIORITY_NORMAL);
}

static void alloc_inside(void)
{
    irq_lock(&irq);
    mem_free(mem_alloc(1));
}

static void free_inside(void)
{
    void *p = mem_alloc(1);

    irq_lock(&irq);
    mem_free(p);
}

static const struct {
    const char *name;
    void (*run)(void);
} cases[] = {
    { "lock-twice", lock_twice },
    { "unlock-by-another", unlock_by_another },
    { "irq-lock-twice", irq_lock_twice },
    { "lock-inside", lock_inside },
    { "sleep-inside", sleep_inside },
    { "wake-inside", wake_inside },
    { "create-inside", create_inside },
    { "alloc-inside", alloc_inside },
    { "free-inside", free_inside },
};

void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE");

    lock_init(&plain);
    irq_lock_init(&irq);
    irq_lock_init(&other_irq);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (wanted && strcmp(wanted, cases[i].name) == 0)
            cases[i].run();
    test_print("no such case, or the misuse wasn't noticed\n");
    test_exit(false);
}
