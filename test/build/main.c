/* The test build: the whole OS and the kernel's own tests. It starts only the PC link and waits
 * for the PC, which asks for a test or for the rest of the OS, with actions of the part pc-link.
 * Full description: doc/internals/emulator.md "Tests" */
#include "build/tests.h"

#ifndef ESP_PLATFORM /* the emulator */
#include <stdlib.h>

#include "pc.h"
#endif

#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "pc-link/pc-link.h"
#include "test.h"
#include "version.h"

#define STACK (16 * 1024)

const char *test_argument = "";

static Lock state_lock; /* covers all below */
static bool os_started; /* or is starting */
static bool any_test;   /* one has begun, maybe long ago */
static bool running;
static bool passed;     /* the last one that ended */
static Thread *waiting; /* the action's thread */

/* ---- The tests' side ---- */

void test_print(const char *text)
{
    log_write_text(text, strlen(text));
}

/* The thread stays: a helper of the test may still be about to wake it. Until the next restart,
 * each test leaves its memory behind. */
_Noreturn void test_exit(bool ok)
{
    lock(&state_lock);
    passed = ok;
    running = false;
    thread_wake(waiting);
    unlock(&state_lock);
    for (;;)
        thread_sleep(FOREVER);
}

static void run_test(void *arg)
{
    const Test *test = arg;

    atomic_store(&test_failures, 0); /* those of the test before it */
    test->run();
    test_print("the test returned without test_end\n");
    test_exit(false);
}

/* ---- The actions ---- */

static const Test *find_test(const char *name)
{
    static const Test fails = { "fails", test_build_fails };

    for (const Test *test = tests; test->name; test++)
        if (strcmp(test->name, name) == 0)
            return test;
    return strcmp(name, fails.name) == 0 ? &fails : NULL;
}

/* False if another one is running. */
static bool begin_test(void)
{
    lock(&state_lock);
    bool free = !running;
    if (free) {
        running = any_test = true;
        waiting = thread_self();
    }
    unlock(&state_lock);
    return free;
}

static bool wait_for_end(void)
{
    for (;;) {
        lock(&state_lock);
        bool ended = !running, ok = passed;
        unlock(&state_lock);
        if (ended)
            return ok;
        thread_sleep(FOREVER);
    }
}

#ifndef ESP_PLATFORM
/* Not through kernel_stop, which needs what may never have started: exit alone still lets
 * ThreadSanitizer say what it found. */
static Error run_end(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    log_drain();
    exit(0);
}

/* After a test that called parts_crashed no action runs any more, so the emulator ends as after a
 * crash: when whoever is connected leaves. */
static void end_when_alone(void *arg)
{
    (void)arg;
    while (link_has_user())
        thread_sleep(10);
    log_drain();
    exit(0);
}
#endif

static Error run_test_action(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    static char argument[VALUE_TEXT_SIZE]; /* a thread of the test may use it for ever */
    const Test *test = find_test(arguments[0].text);

    (void)part;
    if (!test) {
        snprintf(answer, size, "no test %s", arguments[0].text);
        return ERROR_BAD_REQUEST;
    }
    if (!begin_test()) {
        snprintf(answer, size, "another test is running");
        return ERROR_BAD_REQUEST;
    }
    strcpy(argument, arguments[1].text);
    test_argument = argument;
    if (!thread_create("test", run_test, (void *)test, STACK, PRIORITY_NORMAL))
        kernel_crash("cannot create the test's thread");
    bool ok = wait_for_end();
#ifndef ESP_PLATFORM
    if (part_after_crash() && !thread_create("end", end_when_alone, NULL, STACK, PRIORITY_NORMAL))
        kernel_crash("cannot create the thread that ends the emulator");
#endif
    if (ok)
        return OK;
    snprintf(answer, size, "see the log");
    return ERROR_TEST_FAILED;
}

static Error run_start(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    const char *reason = NULL;

    (void)part;
    (void)arguments;
    lock(&state_lock);
    if (os_started)
        reason = "the OS has already started";
    else if (any_test)
        reason = "a test has run: restart first";
    else
        os_started = true;
    unlock(&state_lock);
    if (reason) {
        snprintf(answer, size, "%s", reason);
        return ERROR_BAD_REQUEST;
    }
    kernel_start(platform_drivers);
    pc_link_add_to_proc();
    log_info("kernel", "started");
    return OK;
}

static const Value test_arguments[] = {
    { "name", .type = VALUE_TEXT },
    { "argument", .type = VALUE_TEXT, .help = "for the test; may be empty" },
    { 0 },
};

static const Action actions[] = {
    { "test", test_arguments, "runs one of the kernel's tests", .run = run_test_action },
    { "start", .run = run_start, .help = "starts the rest of the OS, if no test has run" },
#ifndef ESP_PLATFORM
    { "end", .run = run_end, .help = "ends the emulator at once, with status 0" },
#endif
    { 0 },
};

void kernel_main(void)
{
    log_info("kernel", "Two of Hearts %s", VERSION);
    lock_init(&state_lock);
    pc_link_init(actions);
    log_start();
    log_info("tests", "waiting for the PC"); /* before a test, which may look at the last line */
    pc_link_start();
}
