/* The functions of res2h, by a program that uses the library: test/programs/library-res2h.c. What it exports:
 * test/pc/library-names.sh. */
#include "program-tests.h"

static void remove_files(void)
{
    static const char *names[] = { "letters",    "block",     "values.toml", "other.toml", "bad.toml", "values.json",
                                   "keys.toml", "info",      "wait",        "given",      "given.toml" };
    Database *folder = open_db("/tmp", OPEN_WRITE);

    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        CHECK(db_remove(folder, names[i]) == OK);
    CHECK(db_close(folder) == OK);
}

static void create_pipe(void)
{
    Database *shared = open_db("/shared", OPEN_WRITE);

    CHECK(db_set_empty(shared, "pipe", DB_OBJECT) == OK && db_set_text(shared, "pipe/type", "stream") == OK);
    CHECK(db_set_bool(shared, "pipe/pipe", true) == OK && db_close(shared) == OK);
}

static void test_lock(void)
{
    Started holder, taker;

    start_waiting(&holder, "h", NULL, NULL);
    start_program(&taker, "t", NULL, NULL);
    wait_end(&holder);
    wait_end(&taker);
    check_worked("h", &holder.end);
    check_worked("t", &taker.end);
    wait_programs(0);
}

static void test_inherited(void)
{
    int before = logged_times(": child done\n");

    check_works("g", NULL, NULL);
    CHECK(logged_times(": child done\n") == before + 1);
}

void kernel_main(void)
{
    program_tests_init("library-res2h");
    put("/tmp/library-res2h.prog", program, program_size);
    create_shared("messages", "stream", "message", NULL, 64);
    create_pipe();
    create_shared("block", "block", "size", NULL, 300);
    for (int i = 0; i < 2; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        for (const char *letter = "s\0m\0b\0d\0k\0i\0w\0e\0v\0"; *letter; letter += 2)
            check_works(letter, NULL, NULL);
        test_lock();
        test_inherited();
        remove_files();
        if (i > 0)
            check_memory(before);
    }
    test_end();
}
