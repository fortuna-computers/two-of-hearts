/* poll, select and alarm in posix.1, by a program that compares them with Linux (test/programs/posix-compare.h). Apart
 * from posix-more.c, which is near the board's limit: this one waits for most of its time. */
#include "c-library-tests.h"

void kernel_main(void)
{
    program_tests_init("posix-waits");
    use_from_tmp("posix-waits");
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        const size_t before = settled_memory();

        check_works("o", NULL, NULL);
        check_works(NULL, NULL, NULL); /* what is compared */
        wait_programs(0);
        if (i > 0)
            check_memory(before);
    }
    check_works("t", NULL, NULL); /* what it costs, in the log */
    CHECK(update("/tmp", (DbChange[]){ { .action = DB_REMOVE, .key = "posix-waits.prog" }, { 0 } }) == OK);
    test_end();
}
