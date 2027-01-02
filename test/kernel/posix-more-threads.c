/* The other locks, semaphores, cancelling and C11's threads in posix.1, by a program that compares them with Linux
 * (test/programs/posix-compare.h). Apart from posix-pthreads.c, which has the threads themselves. */
#include "c-library-tests.h"

/* How many times. On the board fewer. */
#ifdef ESP_PLATFORM
#define MANY "500"
#define MEETINGS "200"
#define RACES "200"
#define TIMED "1000"
#else
#define MANY "10000"
#define MEETINGS "2000"
#define RACES "1000"
#define TIMED "2000"
#endif

static void test_cases(void)
{
    static const char *const cases[][2] = {
        { NULL, NULL }, { "r", MANY }, { "m", MEETINGS }, { "i", MANY }, { "s", MANY }, { "l", RACES }, { "c", RACES },
        { "p", "" }, { "u", "" }, { "o", "" },
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const uint64_t start = time_now_us();

        check_works(cases[i][0], cases[i][1], NULL);
        log_info("test", "%s: %d ms", cases[i][0] ? cases[i][0] : "compared", (int)((time_now_us() - start) / 1000));
    }
}

static void test_main_cancelled(void)
{
    const int before = logged_times("main was cancelled, and this goes on");

    check_works("x", "", NULL);
    CHECK(logged_times("main was cancelled, and this goes on") == before + 1);
}

void kernel_main(void)
{
    program_tests_init("posix-more-threads");
    use_from_tmp("posix-more-threads");
    check_works(NULL, NULL, NULL); /* so that all files have been there once */
    check_works("p", "", NULL);
    wait_programs(0);

    const size_t before = settled_memory();

    test_cases();
    test_main_cancelled();
    wait_programs(0);
    check_memory(before);
    check_works("T", TIMED, NULL); /* what it costs, in the log */
    test_end();
}
