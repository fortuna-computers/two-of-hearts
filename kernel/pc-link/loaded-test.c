#include "loaded-test.h"

#include <stdatomic.h>
#include <string.h>

#include "kernel.h"
#include "pc-link.h"
#include "platform.h"
#include "signatures.h"

#define STACK (16 * 1024)

/* Made at the first test and never freed, so that without tests it takes no memory. */
typedef struct {
    Lock lock; /* covers all below */
    uint8_t *memory; /* of a test that arrives or is ready; NULL: none */
    size_t size;
    bool running, passed; /* passed: the last one that ended */
    Thread *waiting;      /* the thread of the call that runs it */
    char *argument;       /* of the last one that began. A thread of the test may use it for ever */
    TestEntry *entry;
} Tests;

static _Atomic(Tests *) tests; /* other than NULL also means: a test came since the start */

/* NULL: no memory. */
static Tests *get_tests(void)
{
    Tests *there = atomic_load(&tests);

    if (there)
        return there;
    Tests *made = mem_alloc(sizeof *made);
    if (!made)
        return NULL;
    memset(made, 0, sizeof *made);
    lock_init(&made->lock);
    if (atomic_compare_exchange_strong(&tests, &there, made))
        return made;
    mem_free(made); /* another call was faster */
    return there;
}

/* ---- The test's side ---- */

_Noreturn void loaded_test_end(bool passed)
{
    Tests *t = atomic_load(&tests);

    lock(&t->lock);
    t->passed = passed;
    t->running = false;
    thread_wake(t->waiting);
    unlock(&t->lock);
    for (;;)
        thread_sleep(FOREVER);
}

static void run_entry(void *arg)
{
    const Tests *t = arg;

    t->entry(t->argument); /* it ends with loaded_test_end */
    kernel_crash("a test returned to the kernel");
}

/* ---- The calls ---- */

static Error refuse(const char **reason, const char *text)
{
    *reason = text;
    return ERROR_BAD_REQUEST;
}

/* Takes the place of one that was never run. */
static Error begin(int64_t size, const char *build, const char **reason, int64_t *address)
{
    Tests *t = get_tests();
    Error e = OK;

    if (!t)
        return ERROR_NO_MEMORY;
    if (strcmp(build, platform_build()) != 0) {
        *reason = "the test was built for another kernel";
        return ERROR_OTHER_VERSION;
    }
    if (size <= 0 || (uint64_t)size > SIZE_MAX)
        return ERROR_BAD_REQUEST;
    lock(&t->lock);
    if (t->running) {
        e = refuse(reason, "another test is running");
    } else {
        test_memory_free(t->memory);
        t->memory = test_memory_alloc((size_t)size);
        t->size = (size_t)size;
        *address = (int64_t)(uintptr_t)t->memory;
        e = t->memory ? OK : ERROR_NO_MEMORY;
    }
    unlock(&t->lock);
    return e;
}

static Error write(int64_t position, const void *data, size_t size)
{
    Tests *t = atomic_load(&tests);
    Error e = ERROR_BAD_REQUEST;

    if (!t)
        return e;
    lock(&t->lock);
    if (t->memory && position >= 0 && (uint64_t)position <= t->size && size <= t->size - (size_t)position) {
        memcpy(t->memory + position, data, size);
        e = OK;
    }
    unlock(&t->lock);
    return e;
}

/* With the lock. The memory is the platform's from here on. */
static Error load(Tests *t, const char *argument, const char **reason)
{
    if (t->running)
        return refuse(reason, "another test is running");
    if (!t->memory)
        return refuse(reason, "no test was sent");
    char *copy = mem_alloc(strlen(argument) + 1);
    if (!copy)
        return ERROR_NO_MEMORY;
    strcpy(copy, argument);
    t->entry = test_load(t->memory, t->size, reason);
    t->memory = NULL;
    if (!t->entry) {
        mem_free(copy);
        return ERROR_BAD_REQUEST;
    }
    t->argument = copy;
    t->running = true;
    t->waiting = thread_self();
    return OK;
}

static bool wait_for_end(Tests *t)
{
    for (;;) {
        lock(&t->lock);
        bool running = t->running, passed = t->passed;
        unlock(&t->lock);
        if (!running)
            return passed;
        thread_sleep(FOREVER);
    }
}

static Error run(const char *argument, const char **reason)
{
    Tests *t = atomic_load(&tests);

    if (!t)
        return refuse(reason, "no test was sent");
    lock(&t->lock);
    Error e = load(t, argument, reason);
    unlock(&t->lock);
    if (e != OK)
        return e;
    if (!thread_create("test", run_entry, t, STACK, PRIORITY_NORMAL))
        kernel_crash("cannot create the test's thread");
    if (wait_for_end(t))
        return OK;
    *reason = "see the log";
    return ERROR_TEST_FAILED;
}

/* After an empty start. */
static Error start_rest(const char **reason)
{
    if (atomic_load(&tests))
        return refuse(reason, "a test has run: restart first");
    if (!kernel_start_rest())
        return refuse(reason, "the OS has already started");
    return OK;
}

bool test_call_exists(uint32_t call)
{
    return call >= CALL_TEST_BEGIN && call <= CALL_START_REST;
}

Error test_call_run(uint32_t call, const LinkValue *a, LinkValue *results)
{
    const char **reason = &results[0].text;

    switch (call) {
    case CALL_TEST_BEGIN:
        return begin(a[0].number, a[1].text, reason, &results[1].number);
    case CALL_TEST_WRITE:
        return write(a[0].number, a[1].data.at, a[1].data.size);
    case CALL_TEST_RUN:
        return run(a[0].text, reason);
    case CALL_RESTART_EMPTY:
        pc_link_restart(true);
    case CALL_START_REST:
        return start_rest(reason);
    }
    return ERROR_NOT_SUPPORTED;
}
