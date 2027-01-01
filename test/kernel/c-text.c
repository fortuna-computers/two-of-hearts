/* Regular expressions, wide characters and iconv, of text.1, by test/programs/c-text.c. */
#include "c-library-tests.h"
#include "copy-places.h"

#include "fs.h"

static bool file_exists(const char *path)
{
    Block *file;

    if (block_open(path, OPEN_READ, &file) != OK)
        return false;
    CHECK(block_close(file) == OK);
    return true;
}

/* The emulator's image has the table of Hong Kong's characters in another place, where iconv doesn't look. The board's
 * is the system's own, with all. */
static void test_missing_table(void)
{
    enum { ROOM = 20000 };
    Block *file;
    size_t size;
    char *table = mem_alloc(ROOM);

    if (file_exists("/rom/lib/iconv/hkscs")) {
        mem_free(table);
        return;
    }
    check_works("m", NULL, NULL);

    CHECK(table != NULL);
    make("/sd", "lib", "folder", NULL);
    make("/sd/lib", "iconv", "folder", NULL);
    put("/sd/lib/iconv/hkscs", "damaged", 7);
    check_works("m", NULL, NULL);
    CHECK(block_open("/rom/lib/hkscs", OPEN_READ, &file) == OK);
    CHECK(block_read(file, 0, table, ROOM, &size) == OK && size > 0 && size < ROOM && block_close(file) == OK);
    put("/sd/lib/iconv/hkscs", table, size);
    mem_free(table);
}

/* Two programs with the same table. */
static void test_two(void)
{
    Started a, b;

    start_waiting(&a, "t", NULL, NULL);
    start_waiting(&b, "t", NULL, NULL);
    CHECK(!atomic_load(&a.ended));
    wait_end(&a);
    wait_end(&b);
    check_worked("t", &a.end);
    check_worked("t", &b.end);
    wait_programs(0);
}

void kernel_main(void)
{
#ifdef ESP_PLATFORM
    const char *how = "quick";
#else
    const char *how = "all";
#endif

    make_card(&cards[0], 4000, 1); /* 2 MB */
    cards[0].inserted_at_start = true;
    program_tests_init("c-text");
    drivers_start(drivers);
    fs_start();
    wait_for("/sd");
    use_from_tmp("c-text");
    test_missing_table();
    check_works("r", NULL, NULL);

    size_t before = settled_memory(); /* now that all files have been there once */

    for (const char *letter = "r\0h\0w\0k\0f\0F\0s\0c\0" "4\0b\0B\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    check_works("p", how, NULL);
    test_two();
    check_works("T", NULL, NULL); /* the times are in the log */
    check_memory(before);
    drivers_stop();
    test_end();
}
