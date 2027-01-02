/* Local sockets and named pipes in posix.1, by a program that compares them with Linux
 * (test/programs/posix-compare.h). */
#include "c-library-tests.h"

#include "fs.h"
#include "memory-cards.h"

void kernel_main(void)
{
    OpenResource *open = NULL;

    make_card(&cards[0], 4000, 1); /* 2 MB */
    program_tests_init("posix-local");
    drivers_start(drivers);
    fs_start();
    put_in(&cards[0]);
    WAIT_SOON(resolver_open("/sd", OPEN_READ, &open) == OK);
    CHECK(open != NULL);
    resolver_close(open);

    use_from_tmp("posix-local");
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        const size_t before = settled_memory();

        check_works(NULL, NULL, NULL); /* what is compared */
        check_works("o", NULL, NULL);
        check_works("d", NULL, NULL);
        wait_programs(0);
        if (i > 0)
            check_memory(before);
    }
    check_works("M", NULL, NULL); /* how fast, in the log */
    drivers_stop();
    test_end();
}
