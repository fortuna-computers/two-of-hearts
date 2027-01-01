/* Time, the locale, random bytes and the marks of float, of core.1, by test/programs/c-time.c. */
#include "c-library-tests.h"

#include "fs.h"
#include "settings-tests.h"

/* A program that starts after the change has the new zone. west: in minutes. */
static void check_zone(Database *settings, const char *value, const char *west, const char *name)
{
    CHECK(db_set_text(settings, "system/time_zone", value) == OK && db_flush(settings) == OK);
    check_works("z", west, name);
}

static void test_setting(void)
{
    Database *settings = open_db("/settings/system", OPEN_WRITE);

    check_works("z", "0", "UTC");
    check_zone(settings, "-03:00", "180", "-03:00");
    check_zone(settings, "+05:45", "-345", "+05:45");
    check_zone(settings, "-00:30", "30", "-00:30");
    check_zone(settings, "+14:00", "-840", "+14:00");
    /* What the kernel refuses is UTC here too. */
    check_zone(settings, "+14:01", "0", "UTC");
    check_zone(settings, "-3:00", "0", "UTC");
    check_zone(settings, "-03:60", "0", "UTC");
    check_zone(settings, "America/Sao_Paulo", "0", "UTC");
    CHECK(db_close(settings) == OK);
}

static void test_all(void)
{
    /* The last one by far the slowest on the board. */
    for (const char *letter = "d\0c\0s\0p\0n\0l\0r\0f\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    /* Without memory protection a program can't be interrupted. */
    check_works("i", NULL, NULL);
}

void kernel_main(void)
{
    make_card(&cards[0], 4000, 1); /* 2 MB */
    cards[0].inserted_at_start = true;
    program_tests_init("c-time");
    drivers_start(drivers);
    fs_start();
    settings_start();
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        size_t before = settled_memory();

        test_all();
        if (i > 0)
            check_memory(before);
    }
    check_works("t", NULL, NULL);
    test_setting();
    check_works("m", NULL, NULL);
    drivers_stop();
    test_end();
}
