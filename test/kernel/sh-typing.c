/* The program sh in a terminal. Its other side, which types, is the program test/programs/sh-typing.c. */
#include "c-library-tests.h"

static void put_tool(const char *name, const char *path, const char *mark)
{
    use_program(name);
    put(path, program, program_size);

    Database *tools = open_db("/tmp/bin", OPEN_WRITE);

    CHECK(db_set_bool(tools, mark, true) == OK && db_close(tools) == OK);
}

void kernel_main(void)
{
    /* Each in its own terminal: test/programs/sh-typing.c. */
    static const char *const parts[] = { "keys", "tab", "ctrl-c", "jobs", "nine", "left", "inside", "start", "end" };

    program_tests_init("sh-typing");

    Database *tmp = open_db("/tmp", OPEN_WRITE);

    CHECK(db_set_empty(tmp, "bin", DB_OBJECT) == OK && db_set_text(tmp, "bin/type", "folder") == OK);
    CHECK(db_close(tmp) == OK);
    put_tool("posix-echo", "/tmp/bin/echo", "echo/executable");
    put_tool("posix-cat", "/tmp/bin/cat", "cat/executable");
    put_tool("sh-typing", "/tmp/bin/child", "child/executable"); /* what sh starts is the same program */
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        const uint64_t start = time_now_us();

        check_works(parts[i], NULL, NULL);
        wait_programs(0);
        log_info("test", "%s: %d ms", parts[i], (int)((time_now_us() - start) / 1000));
    }
    test_end();
}
