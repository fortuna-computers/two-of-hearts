/* Kernel crashes and faults. TEST_CASE says which; test/pc/crashes.sh runs them all.
 * The functions aren't static, so that the list of functions has their names. */
#include <stdlib.h>

#include "kernel.h"
#include "log.h"
#include "../programs/position.h"
#include "running.h"

void crash_by_call(void);
void write_to_null(void);
void use_all_stack(int depth);
void fault_inside_log(void);
void crash_after_lines(void);
void crash_inside_log_after_lines(void);
void crash_together(void *number);
long fault_in_call(void *context, long number, const long args[6]);
void look_after_freeze(void);
void look_at_paused(void);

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

/* The log's thread can't have sent them all. crashes.sh looks for them. */
static void log_lines(void)
{
    log_start();
    for (int i = 0; i < 100; i++)
        log_info("test", "waiting %d", i);
}

void crash_after_lines(void)
{
    log_lines();
    kernel_crash("after the lines");
}

/* With the lock of the log's memory. */
void crash_inside_log_after_lines(void)
{
    log_lines();
    fault_inside_log();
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

/* The program is running, but the fault is the kernel's. */
long fault_in_call(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    write_to_null();
    return 0;
}

static void crash_in_call(void)
{
    size_t size;
    void *file = program_file("call", &size);
    Code *code;
    CodeEnd end;

    if (code_load(&(CodeFile){ .name = "call", .content = file, .size = size }, 1, &code) == CODE_OK)
        code_run(code, &(CodeRun){ .handler = fault_in_call }, &end);
}

static void allocate_without_pause(void *arg)
{
    (void)arg;
    for (;;) {
        mem_free(mem_alloc(100));
        threads_list(NULL, 0);
    }
}

/* All that must work after a crash, with the locks that the other thread may have. */
void look_after_freeze(void)
{
    static ThreadInfo list[16];
    static int variable;
    MemInfo memory;
    Thread *other = thread_create("other", allocate_without_pause, NULL, 4096, PRIORITY_LOW);
    bool found = false;

    thread_sleep(20);
    threads_freeze();
    size_t count = threads_list(list, 16);
    for (size_t i = 0; i < count && i < 16; i++)
        if (list[i].thread == other)
            found = strcmp(list[i].name, "other") == 0 && list[i].priority == PRIORITY_LOW &&
                    list[i].stack_used > 0 && list[i].cpu_us != CPU_TIME_UNKNOWN;
    CHECK(found);
    mem_info(&memory);
    CHECK(memory.free > 0 && memory.free < memory.total);
    CHECK(mem_free_size() == memory.free);
    CHECK(mem_accessible(&variable, sizeof variable, true));
    CHECK(!mem_accessible(NULL, 1, false));
    CHECK(console_read((char *)&variable, 1) == 0);
    kernel_crash("%d checks failed", atomic_load(&test_failures));
}

static long count_call(void *context, long number, const long args[6])
{
    (void)number;
    (void)args;
    atomic_fetch_add((atomic_int *)context, 1);
    return 0;
}

/* Frozen while paused, a program stays there whatever is asked of it. */
void look_at_paused(void)
{
    static atomic_int calls;
    static Running r;

    start_running(&r, load("call-loop"), count_call, &calls);
    thread_sleep(20);
    code_pause(r.thread);
    thread_sleep(20); /* a call may be ending */
    int before = atomic_load(&calls);
    threads_freeze();
    code_resume(r.thread);
    code_stop(r.thread);
    thread_sleep(50);
    CHECK(before > 0 && atomic_load(&calls) == before);
    CHECK(!atomic_load(&r.over));
    kernel_crash("%d checks failed", atomic_load(&test_failures));
}

typedef struct {
    PositionPlaces places;
    atomic_bool ready;
    bool wait; /* in the call, for ever */
} Placed;

static bool is_between(const CodePosition *position, const Placed *placed, uintptr_t start, uintptr_t end)
{
    return position->position >= start - placed->places.base && position->position < end - placed->places.base;
}

static long take_places(void *context, long number, const long args[6])
{
    Placed *placed = context;

    if (number == CALL_PLACES) {
        placed->places = *(const PositionPlaces *)args[0];
        atomic_store(&placed->ready, true);
        while (placed->wait)
            thread_sleep(FOREVER);
    }
    return 0;
}

/* Frozen without a pause, two in their own instructions, one of them in a library, and one in a call. */
void look_at_positions(void)
{
    static Placed spinning, calling = { .wait = true }, inside;
    static Running spins, calls, in_library;
    CodePosition position = { 0 };

    start_running(&spins, load("position"), take_places, &spinning);
    start_running(&calls, load("position"), take_places, &calling);
    start_running(&in_library, load_with("stay-in-library", "stay.1"), take_places, &inside);
    WAIT_SOON(atomic_load(&spinning.ready) && atomic_load(&calling.ready) && atomic_load(&inside.ready));
    CHECK(atomic_load(&spinning.ready) && atomic_load(&calling.ready) && atomic_load(&inside.ready));
    thread_sleep(50);
    CHECK(!thread_position(spins.thread, &position));
    threads_freeze();
    WAIT_SOON(thread_position(spins.thread, &position));
    CHECK(thread_position(spins.thread, &position));
    CHECK(is_between(&position, &spinning, spinning.places.spin, spinning.places.spin_end));
    CHECK(!position.library[0]);
    WAIT_SOON(thread_position(in_library.thread, &position));
    CHECK(thread_position(in_library.thread, &position));
    CHECK(is_between(&position, &inside, inside.places.spin, inside.places.spin_end));
    CHECK(strcmp(position.library, "stay.1") == 0);
    CHECK(thread_position(calls.thread, &position));
    CHECK(is_between(&position, &calling, calling.places.call, calling.places.call + 256));
    CHECK(!position.library[0]);
    kernel_crash("%d checks failed", atomic_load(&test_failures));
}

static const struct {
    const char *name;
    void (*run)(void);
} cases[] = {
    { "call", crash_by_call },
    { "write-to-null", write_to_null },
    { "overflow", overflow },
    { "inside-log", fault_inside_log },
    { "lines", crash_after_lines },
    { "lines-inside-log", crash_inside_log_after_lines },
    { "in-call", crash_in_call },
    { "two-at-once", crash_two_at_once },
    { "frozen", look_after_freeze },
    { "paused", look_at_paused },
    { "positions", look_at_positions },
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
