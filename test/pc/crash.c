/* Kernel crashes and faults. TEST_CASE says which; test/pc/crashes.sh runs them all.
 * The functions aren't static, so that the list of functions has their names. */
#include <stdlib.h>

#include "kernel.h"
#include "log.h"
#include "test.h"

void crash_by_call(void);
void write_to_null(void);
void use_all_stack(int depth);
void fault_inside_log(void);
void crash_together(void *number);

void crash_by_call(void)
{
    kernel_crash("reason %d", 42);
}

void write_to_null(void)
{
    int *volatile nowhere = NULL;

    *nowhere = 1;
}

static volatile int sum;

void use_all_stack(int depth)
{
    volatile char used[1024];

    used[0] = (char)depth;
    if (depth >= 0) /* always; without it the compiler complains */
        use_all_stack(depth + 1);
    sum += used[0];
}

/* The log reads the text with its lock held. A multiple of 16, since ARM's strlen reads from one:
 * the fault is then at the same address on every PC. */
void fault_inside_log(void)
{
    const char *volatile nowhere = (const char *)16;

    log_info("test", "text: %s", nowhere);
}

static atomic_int ready;

void crash_together(void *number)
{
    atomic_fetch_add(&ready, 1);
    while (atomic_load(&ready) < 2)
        ;
    kernel_crash("reason of thread %d", *(int *)number);
}

static void crash_two_at_once(void)
{
    static int numbers[2] = { 1, 2 };

    for (int i = 0; i < 2; i++)
        thread_create("crash", crash_together, &numbers[i], 4096, PRIORITY_NORMAL);
    thread_sleep(FOREVER);
}

static void overflow(void)
{
    use_all_stack(0);
}

static const struct {
    const char *name;
    void (*run)(void);
} cases[] = {
    { "call", crash_by_call },
    { "write-to-null", write_to_null },
    { "overflow", overflow },
    { "inside-log", fault_inside_log },
    { "two-at-once", crash_two_at_once },
};

void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE");

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (wanted && strcmp(wanted, cases[i].name) == 0)
            cases[i].run();
    test_print("no such case, or it didn't crash\n");
    test_exit(false);
}
