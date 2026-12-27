/* Runs the tests that the PC asks for, one line each: the name and perhaps an argument. Before each one it says READY, with
 * the first digits of the hash of the program, so that scripts/nano.py knows what is flashed. */
#include "runner.h"

#include "esp_app_desc.h"
#include "kernel.h"
#include "nano.h"
#include "test.h"

#define LINE_SIZE 128

const char *test_argument;

static Thread *runner;
static atomic_bool ended;

void test_print(const char *text)
{
    console_write(text, strlen(text));
}

/* The thread stays: a helper of the test may still be about to wake it. Until the next reset,
 * each test leaves a few KB behind. */
_Noreturn void test_exit(bool ok)
{
    (void)ok; /* the PC has read the RESULT line */
    atomic_store(&ended, true);
    thread_wake(runner);
    for (;;)
        thread_sleep(FOREVER);
}

static void read_line(char line[LINE_SIZE])
{
    size_t size = 0;

    for (;;) {
        char byte;

        while (console_read(&byte, 1) == 0)
            thread_sleep(10);
        if (byte == '\n')
            break;
        if (size < LINE_SIZE - 1)
            line[size++] = byte;
    }
    line[size] = '\0';
}

static void run_test(void *arg)
{
    const Test *test = arg;

    test->run();
    test_print("the test returned without test_end\n");
    test_exit(false);
}

static void run_line(char *line)
{
    char *space = strchr(line, ' ');

    if (space)
        *space = '\0';
    test_argument = space ? space + 1 : "";
    for (const Test *test = tests; test->name; test++) {
        if (strcmp(test->name, line) != 0)
            continue;
        atomic_store(&ended, false);
        if (!thread_create("test", run_test, (void *)test, 16 * 1024, PRIORITY_NORMAL))
            kernel_crash("cannot create the test's thread");
        while (!atomic_load(&ended))
            thread_sleep(FOREVER);
        return;
    }
    test_print("UNKNOWN ");
    test_print(line);
    test_print("\n");
}

static void run(void *arg)
{
    char line[LINE_SIZE];

    (void)arg;
    runner = thread_self();
    while (console_read(line, sizeof line) > 0) /* what came before the reset */
        ;
    for (;;) {
        test_print("READY ");
        test_print(esp_app_get_elf_sha256_str());
        test_print("\n");
        read_line(line);
        run_line(line);
    }
}

void app_main(void)
{
    nano_init();
    if (!thread_create("runner", run, NULL, 4096, PRIORITY_NORMAL))
        kernel_crash("cannot create the runner's thread");
}
