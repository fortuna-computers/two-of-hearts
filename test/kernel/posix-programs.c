/* How posix.1 starts programs and waits for them, by programs that compare it with Linux (test/programs/posix-compare.h). */
#include "c-library-tests.h"

/* On the board fewer: each start takes 20 times as long. */
#ifdef ESP_PLATFORM
#define IN_A_ROW "80"
#else
#define IN_A_ROW "400"
#endif

static void test_programs(void)
{
    use_from_tmp("posix-programs");
    for (int i = 0; i < 2; i++) {
        size_t before = settled_memory();

        for (const char *letter = "x\0t\0f\0"; *letter; letter += 2)
            check_works(letter, NULL, NULL);
        check_works(NULL, NULL, NULL);
        wait_programs(0);
        if (i > 0)
            check_memory(before);
    }
    check_works("B", NULL, NULL); /* how long a start takes, in the log */
    check_works("P", NULL, NULL);
    CHECK(update("/tmp", (DbChange[]){ { .action = DB_REMOVE, .key = "posix-programs.prog" }, { 0 } }) == OK);
}

static void test_vfork(void)
{
    Started s;

    use_from_tmp("posix-vfork");
    check_works(NULL, NULL, NULL);
    check_works("v", NULL, NULL);

    size_t before = settled_memory();

    start_waiting(&s, "z", NULL, NULL);
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    wait_programs(0);
    check_works("m", IN_A_ROW, NULL);
    check_memory(before);
}

static void test_system(void)
{
    use_program("posix-system");
#ifndef ESP_PLATFORM /* the board's /rom has no shell yet (11.7) */
    check_works(NULL, NULL, NULL);
#endif
    check_works("n", NULL, NULL);
}

void kernel_main(void)
{
    program_tests_init("posix-programs");
    test_programs();
    test_vfork();
    test_system();
    test_end();
}
