/* Kshell on the board with a program that never calls the kernel: it is paused while kshell is open,
 * and then goes on. The PC types the keys in tests.txt. */
#include "driver.h"
#include "kernel.h"
#include "kshell.h"
#include "part.h"
#include "program.h"
#include "test.h"

static ProgramInfo program;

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
    snprintf(answer, size, "%s", is_running() ? "it runs" : "it is paused");
    return OK;
}

static const Action actions[] = {
    { "measure", .run = measure, .help = "whether the program uses the processor" },
    { 0 },
};
static Part part = { .name = "typed", .actions = actions };

static void on_end(int number, const ProgramEnd *end, void *arg)
{
    (void)number;
    CHECK(end->reason == PROGRAM_STOPPED);
    atomic_store((atomic_bool *)arg, true);
}

/* Not all the drivers: with the variables of all the tests, the internal RAM is too little for c6. */
static Driver *const no_drivers[] = { NULL };

void kernel_main(void)
{
    static atomic_bool ended;
    size_t size;
    int number;

    part_register(&part);
    void *file = program_file("stuck", &size); /* registers the part rom, before the drivers start */
    programs_init();
    drivers_start(no_drivers);
    kshell_init();

    CHECK(program_start("stuck", file, size, on_end, &ended, &number) == CODE_OK);
    mem_free(file);
    CHECK(programs_list(&program, 1) == 1);
    CHECK(is_running());

    kshell_ask();
    while (is_running())
        ;
    while (!is_running()) /* until the PC has typed exit */
        ;
    CHECK(!atomic_load(&ended));
    CHECK(program_stop(number));
    WAIT_SOON(atomic_load(&ended));
    CHECK(atomic_load(&ended));
    test_end();
}
