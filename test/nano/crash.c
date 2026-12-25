/* What must end in a kernel crash: one case per run, named by the argument. tests.txt says what
 * each one must show. */
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kernel.h"
#include "log.h"
#include "runner.h"
#include "test.h"

static void write_to_8(void)
{
    int *volatile nowhere = (int *)8;

    *nowhere = 1;
}

static void jump_to_null(void)
{
    void (*volatile nowhere)(void) = NULL;

    nowhere();
}

static void run_invalid_instruction(void)
{
    __asm__ volatile("unimp");
}

static volatile int sum;

static void use_all_stack(int depth)
{
    volatile char used[256];

    used[0] = (char)depth;
    if (depth >= 0) /* always; without it the compiler complains */
        use_all_stack(depth + 1);
    sum += used[0];
}

static void overflow(void *arg)
{
    (void)arg;
    use_all_stack(0);
}

static void overflow_small_stack(void)
{
    thread_create("small", overflow, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(FOREVER);
}

static void block_interrupts(void)
{
    static IrqLock irq;

    irq_lock_init(&irq);
    irq_lock(&irq);
    for (;;)
        ;
}

static void log_without_pause(void *arg)
{
    (void)arg;
    for (int i = 0;; i++)
        log_info("test", "line %d", i);
}

static void write_during_log(void)
{
    thread_create("log", log_without_pause, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(20);
    write_to_8();
}

static void write_in_task(void *arg)
{
    (void)arg;
    vTaskDelay(20);
    write_to_8();
}

static void write_on_core_1(void)
{
    xTaskCreatePinnedToCore(write_in_task, "core1", 4096, NULL, 8, NULL, 1);
    for (;;)
        sum++;
}

static Lock plain;

static void lock_twice(void)
{
    lock(&plain);
    lock(&plain);
}

static void unlock_plain(void *arg)
{
    (void)arg;
    unlock(&plain);
}

static void unlock_by_another(void)
{
    lock(&plain);
    thread_create("other", unlock_plain, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(FOREVER);
}

static const struct {
    const char *name;
    void (*run)(void);
} cases[] = {
    { "write", write_to_8 },
    { "jump", jump_to_null },
    { "instruction", run_invalid_instruction },
    { "stack", overflow_small_stack },
    { "abort", abort },
    { "interrupts", block_interrupts },
    { "log", write_during_log },
    { "core1", write_on_core_1 },
    { "relock", lock_twice },
    { "unlock", unlock_by_another },
};

void kernel_main(void)
{
    lock_init(&plain);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (strcmp(test_argument, cases[i].name) == 0)
            cases[i].run();
    test_print("no such case, or it didn't crash\n");
    test_exit(false);
}
