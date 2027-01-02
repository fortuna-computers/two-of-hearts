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

#ifdef ESP_PLATFORM /* its /rom has no echo and cat yet (11.8) */
static void put_tool(const char *name, const char *path, const char *mark)
{
    use_program(name);
    put(path, program, program_size);

    Database *tools = open_db("/tmp/bin", OPEN_WRITE);

    CHECK(db_set_bool(tools, mark, true) == OK && db_close(tools) == OK);
}
#endif

static void test_system(void)
{
#ifdef ESP_PLATFORM
    Database *tmp = open_db("/tmp", OPEN_WRITE);

    CHECK(db_set_empty(tmp, "bin", DB_OBJECT) == OK && db_set_text(tmp, "bin/type", "folder") == OK);
    CHECK(db_close(tmp) == OK);
    put_tool("posix-echo", "/tmp/bin/echo", "echo/executable");
    put_tool("posix-cat", "/tmp/bin/cat", "cat/executable");
#endif
    use_program("posix-system");
    check_works(NULL, NULL, NULL);
}

void kernel_main(void)
{
    program_tests_init("posix-programs");
    test_programs();
    test_vfork();
    test_system();
    test_end();
}
