/* posix.1, by programs that compare it with Linux (test/programs/posix-compare.h). */
#include "c-library-tests.h"

#include "fs.h"
#include "memory-cards.h"

static void test_descriptors(void)
{
    use_from_tmp("posix-descriptors");
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        size_t before = settled_memory();

        for (const char *letter = "h\0x\0m\0s\0"; *letter; letter += 2)
            check_works(letter, NULL, NULL);
        check_works(NULL, NULL, NULL); /* what is compared */
        if (i > 0)
            check_memory(before);
    }
}

static void measure_descriptors(void)
{
    static const struct {
        const char *letter, *what;
    } each[] = {
        { "D", "10,000 times dup2" },
        { "R", "10,000 times read of 1 byte, from /dev/null" },
        { "S", "10,000 times res2h_stream_read of the same" },
        { "Q", "asking for all 1,024 numbers" },
    };
    unsigned nothing = time_program("posix-descriptors", "N", 5);

    log_info("test", "posix-descriptors: %u us to start and end", nothing);
    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++)
        log_info("test", "%s: %d us", each[i].what,
                 (int)(time_program("posix-descriptors", each[i].letter, 5) - nothing));
}

static void card_in(void)
{
    OpenResource *open = NULL;

    put_in(&cards[0]);
    WAIT_SOON(resolver_open("/sd", OPEN_READ, &open) == OK);
    CHECK(open != NULL);
    resolver_close(open);
}

static void test_files(void)
{
    use_program("posix-files");
    for (int i = 0; i < 2; i++) {
        size_t before = settled_memory();

        check_works("c", NULL, NULL);
        check_works("p", NULL, NULL);
        check_works(NULL, NULL, NULL);
        if (i > 0)
            check_memory(before);
    }
    check_works("m", "/tmp", NULL);
    check_works("m", "/sd", NULL);
}

void kernel_main(void)
{
    make_card(&cards[0], 4000, 1); /* 2 MB */
    program_tests_init("posix-descriptors");
    drivers_start(drivers);
    fs_start();
    test_descriptors();
    measure_descriptors();
    card_in();
    test_files();
    drivers_stop();
    test_end();
}
