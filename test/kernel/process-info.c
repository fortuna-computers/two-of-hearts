/* The calls res_info and block_from_stream, with use-info.c of test/programs. */
#include "program-tests.h"

#include "block.h"
#include "memory-stream.h"
#include "stream.h"

#define LETTERS "abcdefghijklmnopqrstuvwxyz"
#define FILE_PATH "/tmp/letters"
#define PROGRAM "/tmp/use-info.prog"

static Resource *stream_resource_of_test;

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance, (void)inside, (void)how;
    *resource = stream_resource_of_test;
    memory_stream_use(*resource);
    return OK;
}

static bool file_begins(const char *path, const char *text, uint64_t size)
{
    char content[32] = "";
    uint64_t has = 0;
    Block *block;

    CHECK(block_open(path, OPEN_READ, &block) == OK);
    if (!block)
        return false;
    CHECK(block_size(block, &has) == OK && block_read(block, 0, content, strlen(text), NULL) == OK);
    CHECK(block_close(block) == OK);
    return has == size && strcmp(content, text) == 0;
}

static void test_one_program(void)
{
    put_text(FILE_PATH, LETTERS);
    check_works("n", FILE_PATH, "");
    check_works("f", FILE_PATH, ""); /* removes it */
    put_text("/tmp/values.toml", "a = 1\n");
    check_works("t", "/tmp/values.toml", "");
}

static void test_bad_addresses(void)
{
    static const char *const crashes[][2] = {
        { "i", " in call 40 (res_info)" }, { "c", " in call 40 (res_info)" },
        { "p", " in call 40 (res_info)" }, { "b", " in call 41 (block_from_stream)" },
    };

    put_text(FILE_PATH, LETTERS);
    size_t before = settled_memory();
    for (size_t i = 0; i < sizeof crashes / sizeof crashes[0]; i++) {
        ProcessEnd end = run_program("c", FILE_PATH, crashes[i][0]);

        check_crashed(&end, crashes[i][1]);
    }
    check_memory(before);
}

static void test_gone(void)
{
    Started s;

    CHECK(memory_stream_create(&(MemoryStreamOptions){ .queue = 64 }, &stream_resource_of_test) == OK);
    Place *place = resolver_add("test", open_test, NULL);
    start_waiting(&s, "w", "/dev/test/0", "");
    resolver_remove(place);
    wait_end(&s);
    wait_programs(0);
    check_worked("w", &s.end);
}

/* A parent gives the file as "input", and ends; what: as in give of use-info.c. */
static void check_child(const char *path, const char *what)
{
    int done = logged_times(": child done\n");

    check_works("g", path, what);
    wait_programs(0);
    CHECK(logged_times(": child done\n") == done + 1); /* else the log has the line where it failed */
}

static void test_inherited(void)
{
    Stream *file;

    CHECK(stream_open(PROGRAM, OPEN_WRITE | OPEN_CREATE, &file, 0) == OK);
    CHECK(stream_write(file, program, program_size, NULL, 0) == OK && stream_close(file) == OK);

    put_text(FILE_PATH, LETTERS);
    check_child(FILE_PATH, "s");
    check_child(FILE_PATH, "sg");
    check_child(FILE_PATH, "m");
    CHECK(file_begins(FILE_PATH, "abc", 26));
    check_child(FILE_PATH, "mw");
    CHECK(file_begins(FILE_PATH, "Xbc", 26));
    check_child(FILE_PATH, "ow");
    CHECK(file_begins(FILE_PATH, "Xbc", 3));
    put_text(FILE_PATH, LETTERS);
    check_child(FILE_PATH, "sr");
    CHECK(open_error(FILE_PATH, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    check_child("/shared/pipe", "p");
}

static void test_many_times(void)
{
    put_text(FILE_PATH, LETTERS);
    check_works("l", FILE_PATH, "");
    size_t before = settled_memory();
    for (int i = 0; i < 100; i++)
        check_works("l", FILE_PATH, "");
    check_memory(before);
}

void kernel_main(void)
{
    program_tests_init("use-info");
    create_shared("block", "block", "size", NULL, 300);
    Database *shared = open_db("/shared", OPEN_WRITE);
    CHECK(db_set_empty(shared, "pipe", DB_OBJECT) == OK && db_set_text(shared, "pipe/type", "stream") == OK);
    CHECK(db_set_bool(shared, "pipe/pipe", true) == OK && db_close(shared) == OK);

    test_one_program();
    test_bad_addresses();
    test_gone();
    test_inherited();
    test_many_times();
    test_end();
}
