/* Which program runs, by the priority of each. The emulator leaves that to Linux. */
#include "process/process_internal.h"
#include "test.h"

static Process *start_stuck(void)
{
    size_t size;
    int number = 0;
    void *file = program_file("stuck", &size);

    CHECK(process_start_file("stuck", file, size, NULL, NULL, NULL, &number) == CODE_OK);
    mem_free(file);
    return process_use(number);
}

static void set(Process *process, int priority)
{
    CHECK(process_change_settings(process, &(ProcessSettings){ priority, -1 }));
}

/* Does it get the processor? */
static bool runs(const Process *process)
{
    uint64_t before, after;

    process_cpu_time(process, &before);
    thread_sleep(100);
    process_cpu_time(process, &after);
    return after - before > 5000;
}

void kernel_main(void)
{
    processes_init();
    Process *a = start_stuck(), *b = start_stuck();

    CHECK(runs(a) && runs(b));
    set(a, PRIORITY_PROGRAM_LOW);
    CHECK(!runs(a) && runs(b));
    set(a, PRIORITY_PROGRAM_HIGH);
    CHECK(runs(a) && !runs(b));
    set(b, PRIORITY_PROGRAM_HIGH);
    CHECK(runs(a) && runs(b));
    set(b, PRIORITY_PROGRAM_LOW);
    process_end(a->number); /* b goes on when it is alone */
    WAIT_SOON(process_end(a->number) != OK);
    CHECK(runs(b));
    processes_end();
    process_leave(a);
    process_leave(b);
    test_end();
}
