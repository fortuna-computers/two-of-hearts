/* Threads, mutexes and conditions in posix.1, by a program that compares them with Linux
 * (test/programs/posix-compare.h). */
#include "c-library-tests.h"

/* How many times. On the board fewer: there a turn between two threads takes 0.4 ms. */
#ifdef ESP_PLATFORM
#define ADDED "1000" /* by each of 4 threads */
#define THINGS "800"
#define RACES "150"
#define IN_A_ROW "200"
#define TIMED "300"
#else
#define ADDED "100000"
#define THINGS "10000"
#define RACES "1000"
#define IN_A_ROW "1000"
#define TIMED "2000"
#endif

static void test_cases(void)
{
    static const char *const cases[][2] = {
        { NULL, NULL }, { "a", ADDED }, { "q", THINGS }, { "l", RACES }, { "o", IN_A_ROW },
        { "n", "" }, { "d", "" }, { "b", "" },
#ifndef __SANITIZE_THREAD__ /* it reports that a signal's function runs inside the emulator's own functions */
        { "s", "" },
#endif
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const uint64_t start = time_now_us();

        check_works(cases[i][0], cases[i][1], NULL);
        log_info("test", "%s: %d ms", cases[i][0] ? cases[i][0] : "compared", (int)((time_now_us() - start) / 1000));
    }
}

static void test_main_leaves(void)
{
    const int before = logged_times("main has gone, and this goes on");

    check_works("x", "", NULL);
    CHECK(logged_times("main has gone, and this goes on") == before + 1);
}

/* In the emulator a thread has another stack than the one that it was given. */
static void test_overflow(void)
{
#ifdef ESP_PLATFORM
    const ProcessEnd end = run_program("f", "", NULL);

    check_crashed(&end, " of res2h.1"); /* where abort is */
    CHECK(logged_times("stack overflow in the thread too-deep") == 1);
#endif
}

static void test_stopped(void)
{
    Started s;

    start_waiting(&s, "w", "", NULL);
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    wait_programs(0);
}

void kernel_main(void)
{
    program_tests_init("posix-pthreads");
    check_works(NULL, NULL, NULL); /* so that all files have been there once */

    const size_t before = settled_memory();

    test_cases();
    test_main_leaves();
    test_overflow();
    test_stopped();
    check_memory(before);
    check_works("T", TIMED, NULL); /* what it costs, in the log */
    test_end();
}
