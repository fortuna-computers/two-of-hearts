/* base2h, threads and locks, by a program that uses the library: test/programs/library-threads.c. */
#include "program-tests.h"

#ifdef ESP_PLATFORM
#define STARTS "50"
#define ROUNDS "8"
#define COUNTS "500"
#define LEAST  "4"
#else
#define STARTS "500"
#define ROUNDS "50"
#define COUNTS "20000"
#define LEAST  "63"
#endif

static void timed(const char *letter, const char *times, const char *more, const char *what)
{
    uint64_t start = time_now_us();

    check_works(letter, times, more);
    log_info("test", "%s, %s times: %u ms", what, times, (unsigned)((time_now_us() - start) / 1000));
}

void kernel_main(void)
{
    program_tests_init("library-threads");
    for (int i = 0; i < 2; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        check_works("w", "5", NULL);
        check_works("s", ROUNDS, NULL);
        for (const char *letter = "i\0d\0n\0e\0"; *letter; letter += 2)
            check_works(letter, "1", NULL);
        if (i > 0)
            check_memory(before);
    }
    timed("w", STARTS, NULL, "a thread started and waited for");
    timed("m", "50", LEAST, "as many threads as fit");
    timed("c", COUNTS, NULL, "4 threads that count with a lock");
    test_end();
}
