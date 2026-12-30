/* Kshell on the board with a program that never calls the kernel: it is paused while kshell is open,
 * but for run, and then goes on. It is as important as a program can be. Kshell opens again, and kill ends it, paused. The PC types the keys in tests.txt. */
#include "driver.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "part.h"
#include "process/process_internal.h"
#include "resolver.h"
#include "test.h"

static ProcessInfo program;
static atomic_int measured; /* how many times the PC has asked */

static uint64_t time_used(void)
{
    static ThreadInfo threads[32];
    size_t count = threads_list(threads, 32);

    for (size_t i = 0; i < count && i < 32; i++)
        if (threads[i].thread == program.thread)
            return threads[i].cpu_us;
    CHECK(!"the program is there");
    return 0;
}

static bool is_running(void)
{
    uint64_t before = time_used();

    thread_sleep(100);
    return time_used() - before > 5000;
}

/* In kshell's thread, so that kshell stays open meanwhile. */
static Error measure(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    atomic_fetch_add(&measured, 1);
    snprintf(answer, size, "%s", is_running() ? "it runs" : "it is paused");
    return OK;
}

static const Action actions[] = {
    { "measure", .run = measure, .help = "whether the program uses the processor" },
    { 0 },
};
static Part part = { .name = "typed", .actions = actions };

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    (void)number;
    CHECK(end->reason == PROCESS_STOPPED);
    atomic_store((atomic_bool *)arg, true);
}

static void start_stuck(const void *file, size_t size, atomic_bool *ended)
{
    int number;

    CHECK(process_start_file("stuck", file, size, NULL, on_end, ended, &number) == CODE_OK);
    CHECK(processes_list(&program, 1) == 1 && program.number == number);
    Process *process = process_use(number);
    CHECK(process_change_settings(process, &(ProcessSettings){ PRIORITY_PROGRAM_HIGH, -1 }));
    process_leave(process);
}

void kernel_main(void)
{
    static atomic_bool killed, ended;
    size_t size;

    part_register(&part);
    void *file = program_file("stuck", &size); /* registers the part rom, before the drivers start */
    resolver_init(); /* "check" looks at what the threads wait for */
    processes_init();
    drivers_start(platform_drivers);
    kshell_init();
    start_stuck(file, size, &killed);
    CHECK(is_running());
    log_info("typed", "a line while it runs");
    log_drain(); /* the thread that sends it isn't held back */
    CHECK(driver_restart(platform_drivers[0]) == OK);

    kshell_ask();
    while (atomic_load(&measured) < 2) /* before and after run */
        thread_sleep(10);
    while (!is_running()) /* until the PC has typed exit */
        ;
    CHECK(!atomic_load(&killed));

    kshell_ask();
    while (!atomic_load(&killed))
        thread_sleep(10);
    start_stuck(file, size, &ended); /* paused: it tells when kshell closes */
    mem_free(file);
    while (!is_running())
        ;
    CHECK(process_end(program.number) == OK);
    WAIT_SOON(atomic_load(&ended));
    CHECK(atomic_load(&ended));
    test_end();
}
