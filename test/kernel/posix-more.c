/* The rest of the files of posix.1, by programs that compare it with Linux (test/programs/posix-compare.h). Apart from
 * posix.c, which is near the board's limit. */
#include "c-library-tests.h"

#include "fs.h"
#include "memory-cards.h"

static void test_files(void)
{
    use_from_tmp("posix-more-files");
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        const size_t before = settled_memory();

        check_works("c", NULL, NULL);
        check_works("o", NULL, NULL);
        check_works(NULL, NULL, NULL); /* what is compared */
        wait_programs(0);
        if (i > 0)
            check_memory(before);
    }
}

static void test_names(void)
{
    use_from_tmp("posix-names");
    for (int i = 0; i < 2; i++) {
        const size_t before = settled_memory();

        check_works("o", NULL, NULL);
        check_works(NULL, NULL, NULL);
        wait_programs(0);
        if (i > 0)
            check_memory(before);
    }
    check_works("t", "/tmp", NULL);
    check_works("t", "/sd", NULL);
}

static void test_users(void)
{
    use_from_tmp("posix-users");
    for (int i = 0; i < 2; i++) {
        const size_t before = settled_memory();

        check_works("o", NULL, NULL);
        check_works(NULL, NULL, NULL);
        wait_programs(0);
        if (i > 0)
            check_memory(before);
    }
}

static void test_inherited(void)
{
    use_from_tmp("posix-inherit");
    for (int i = 0; i < 2; i++) {
        const size_t before = settled_memory();

        check_works("o", NULL, NULL);
        check_works(NULL, NULL, NULL);
        wait_programs(0);
        if (i > 0)
            check_memory(before);
    }
    check_works("m", NULL, NULL); /* what it adds to a start, in the log */
}

void kernel_main(void)
{
    OpenResource *open = NULL;

    make_card(&cards[0], 4000, 1); /* 2 MB */
    program_tests_init("posix-more-files");
    drivers_start(drivers);
    fs_start();
    put_in(&cards[0]);
    WAIT_SOON(resolver_open("/sd", OPEN_READ, &open) == OK);
    CHECK(open != NULL);
    resolver_close(open);

    test_files();
    test_names();
    test_users();
    test_inherited();
    drivers_stop();
    test_end();
}
