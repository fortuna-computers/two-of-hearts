/* base2h, settings, by a program that uses the library: test/programs/library-settings.c, with a card in memory. What
 * it exports: test/pc/library-names.sh. */
#include "program-tests.h"

#include "fs.h"
#include "memory-cards.h"
#include "stream.h"

#define IGNORED "settings: /settings/lib-test "

static void card_in(void)
{
    put_in(&cards[0]);
    WAIT_SOON(fs_next(NULL));
}

/* Microseconds that 'h' with this letter takes. */
static uint64_t time_of(const char *what)
{
    uint64_t start = time_now_us();

    check_works("h", what, NULL);
    return time_now_us() - start;
}

static void check_log_lines(void)
{
    /* What is there in another type, and texts that don't fit. Missing ones give none. */
    CHECK(logged_times(IGNORED "yes: ") > 0 && logged_times(IGNORED "number: ") > 0);
    CHECK(logged_times(IGNORED "word: its text is too long") > 0);
    CHECK(logged_times(IGNORED "word: the default is too long, and is cut") > 0);
    CHECK(logged_times(IGNORED "missing: the default is too long, and is cut") > 0);
    CHECK(logged_times(IGNORED "missing: its") == 0 && logged_times(IGNORED "none") == 0);
    CHECK(logged_times("settings: /settings/a b number: ") > 0);
    CHECK(logged_times("settings: /settings/a/b") == 0 && logged_times("settings: /settings/..") == 0);
}

void kernel_main(void)
{
    make_card(&cards[0], 4000, 1); /* 2 MB */
    program_tests_init("library-settings");
    drivers_start(drivers);
    fs_start();
    put("/tmp/library-settings.prog", program, program_size);
    check_works("c", NULL, NULL);
    card_in();

    for (int i = 0; i < 2; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        for (const char *letter = "b\0t\0x\0z\0s\0"; *letter; letter += 2)
            check_works(letter, NULL, NULL);
#ifndef __riscv /* the board's /rom has no settings of the tests */
        check_works("d", NULL, NULL);
#endif
        put_text("/sd/settings/broken", "number = [");
        check_works("e", NULL, NULL);
        if (i > 0)
            check_memory(before);
    }
    check_log_lines();

    check_works("h", "m", NULL);
    uint64_t nothing = time_of("n"), reads = time_of("r"), saves = time_of("w");
    log_info("test", "a setting read in %u us, saved in %u us", (unsigned)((reads - nothing) / 10),
             (unsigned)((saves - nothing) / 10));
    drivers_stop();
    test_end();
}
