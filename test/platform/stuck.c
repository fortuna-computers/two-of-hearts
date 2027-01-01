/* Stopping and pausing programs that don't help. Not under ThreadSanitizer: it delays signals until the
 * thread calls something, so that a stuck program would never end. */
#include "kernel.h"
#include "module.h"
#include "process.h"
#include "resolver.h"
#include "running.h"

#define PAIRS 4
#define PROGRAMS_EACH 250

static long count_call(void *context, long number, const long args[6])
{
    (void)number;
    (void)args;
    atomic_fetch_add((atomic_int *)context, 1);
    return 0;
}

static void wait_for_call(atomic_int *calls)
{
    while (atomic_load(calls) == 0)
        thread_sleep(1);
}

static void test_stuck(void)
{
    Code *code = load("stuck"), *answer = load("answer");
    atomic_int calls = 0;
    Running r, other;

    start_running(&r, code, count_call, &calls);
    wait_for_call(&calls);
    thread_sleep(20);
    CHECK(!atomic_load(&r.over));

    start_running(&other, answer, NULL, NULL);
    CHECK(finish(&other).result == 42);

    uint64_t start_us = time_now_us();
    code_stop(r.thread);
    CHECK(finish(&r).reason == CODE_STOPPED);
    CHECK(time_now_us() - start_us < SOON_US);
    code_unload(code);
    code_unload(answer);
}

static void test_pause(void)
{
    Code *code = load("stuck");
    atomic_int calls = 0;
    static ThreadInfo list[32]; /* the modules have threads too */
    uint64_t used[2] = { 0, 0 };
    Running r;

    start_running(&r, code, count_call, &calls);
    wait_for_call(&calls);
    thread_sleep(20);
    code_pause(r.thread);
    /* Paused, it uses no processor time. */
    for (int i = 0; i < 2; i++) {
        size_t count = threads_list(list, 32);

        for (size_t j = 0; j < count && j < 32; j++)
            if (list[j].thread == r.thread)
                used[i] = list[j].cpu_us;
        thread_sleep(100);
    }
    CHECK(used[0] > 0);
    CHECK(used[1] - used[0] < 5000);

    code_resume(r.thread);
    thread_sleep(20);
    code_pause(r.thread);
    CHECK(!atomic_load(&r.over));
    code_stop(r.thread);
    CHECK(finish(&r).reason == CODE_STOPPED);
    code_unload(code);
}

static Thread *main_thread;
static atomic_int pairs_done;

static void stop_many(void *arg)
{
    unsigned time = *(unsigned *)arg;
    Code *looping = load("call-loop"); /* a copy runs in one thread at a time */

    for (int i = 0; i < PROGRAMS_EACH; i++) {
        atomic_int calls = 0;
        Running r;

        start_running(&r, looping, count_call, &calls);
        time = time * 1103515245 + 12345;
        uint64_t end = time_now_us() + (time >> 16) % 1000;
        while (time_now_us() < end)
            ;
        code_stop(r.thread);
        CHECK(finish(&r).reason == CODE_STOPPED);
    }
    code_unload(looping);
    atomic_fetch_add(&pairs_done, 1);
    thread_wake(main_thread);
}

static void test_many(void)
{
    static unsigned seeds[PAIRS] = { 1, 2, 3, 4 };
    uint64_t start_us = time_now_us();

    main_thread = thread_self();
    for (int i = 0; i < PAIRS; i++)
        CHECK(thread_create("stopper", stop_many, &seeds[i], 65536, PRIORITY_NORMAL) != NULL);
    while (atomic_load(&pairs_done) < PAIRS)
        thread_sleep(FOREVER);

    uint64_t took = time_now_us() - start_us;
    CHECK(took < SOON_US);
    char text[64];
    snprintf(text, sizeof text, "%d programs in %d ms\n", PAIRS * PROGRAMS_EACH, (int)(took / 1000));
    test_print(text);
}

/* ---- The same, through the list of programs ---- */

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    (void)number;
    CHECK(end->reason == PROCESS_STOPPED);
    atomic_fetch_add((atomic_int *)arg, 1);
}

static void start_program(const char *name, atomic_int *ended)
{
    size_t size;
    void *file = program_file(name, &size);
    int number;

    CHECK(process_start_file(name, file, size, NULL, on_end, ended, &number) == CODE_OK);
    mem_free(file);
}

static void test_process_end(void)
{
    size_t size;
    void *file = program_file("stuck", &size);
    atomic_int ended = 0;
    int first, second;

    CHECK(process_start_file("stuck", file, size, NULL, on_end, &ended, &first) == CODE_OK);
    CHECK(process_start_file("stuck", file, size, NULL, on_end, &ended, &second) == CODE_OK);
    mem_free(file);
    thread_sleep(50);
    CHECK(atomic_load(&ended) == 0);

    CHECK(process_end(first) == OK);
    WAIT_SOON(atomic_load(&ended) != 0);
    CHECK(atomic_load(&ended) == 1);

    /* The rest are paused. */
    start_program("call-loop", &ended);
    start_program("sleep-forever", &ended);
    thread_sleep(20);
    processes_pause();
    start_program("stuck", &ended);
    thread_sleep(20);

    uint64_t start_us = time_now_us();
    processes_end();
    CHECK(atomic_load(&ended) == 5);
    CHECK(time_now_us() - start_us < SOON_US);
}

void kernel_main(void)
{
    resolver_init();
    modules_init();
    test_stuck();
    test_pause();
    test_many();
    test_process_end();
    test_end();
}
