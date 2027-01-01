/* Programs that give what they have open to others that already run, with give.c of test/programs/. What the folder
 * itself does is in ipc-given.c. */
#include "program-tests.h"

#include "platform_limits.h"
#include "process/given.h"
#include "process/process_internal.h"
#include "stream.h"

#define PROGRAM "/tmp/give.prog"
#define LETTERS_PATH "/tmp/letters"
#define VALUES_PATH "/tmp/values.toml"
#define MOST_HANDLES 0xffff

/* ---- Help ---- */

typedef struct {
    char text[40];
} Path;

static Path in_shared(const Started *s)
{
    Path path;

    snprintf(path.text, sizeof path.text, "/proc/%d/shared/x", s->number);
    return path;
}

static void go(void)
{
    Stream *s;

    CHECK(stream_open("/shared/go", OPEN_WRITE, &s, 0) == OK && s);
    if (!s)
        test_end();
    CHECK(stream_write(s, "g", 1, NULL, 0) == OK && stream_close(s) == OK);
}

static void finish(Started *s, const char *letter)
{
    wait_end(s);
    check_worked(letter, &s->end);
}

static bool file_is(const char *path, const char *text)
{
    char content[64] = "";
    Block *block;

    CHECK(block_open(path, OPEN_READ, &block) == OK);
    if (!block)
        return false;
    CHECK(block_read(block, 0, content, sizeof content - 1, NULL) == OK && block_close(block) == OK);
    return strcmp(content, text) == 0;
}

static Stream *open_pipe(void)
{
    Stream *s;

    CHECK(stream_open("/shared/pipe", OPEN_READ, &s, 0) == OK && s);
    if (!s)
        test_end();
    return s;
}

static Error read_one(Stream *s, char *letter, uint32_t limit_ms)
{
    *letter = '\0';
    return stream_read(s, letter, 1, NULL, limit_ms);
}

static void put_files(void)
{
    put_text(LETTERS_PATH, "abcdef");
    put_text(VALUES_PATH, "a = 1\n");
}

/* ---- The tests ---- */

/* The giver has ended before the other takes it. where: NULL: in the `shared` of the other. */
static void give_then_take(const char *what, const char *where)
{
    Started taker;

    start_waiting(&taker, "t", what, where ? where : "own");
    Path path = in_shared(&taker);
    check_works("g", what, where ? where : path.text);
    go();
    finish(&taker, "t");
    wait_programs(0);
}

static void test_two_programs(void)
{
    static const char *const places[] = { NULL, "/shared/x" };
    Started taker, giver;
    char letter;

    for (int i = 0; i < 2; i++) {
        put_files();
        give_then_take("f", places[i]);
        CHECK(file_is(LETTERS_PATH, "abcDef"));
        give_then_take("d", places[i]);
        CHECK(file_is(VALUES_PATH, "a = 1\nb = 2\nc = 3\n"));
    }

    /* The reader gets its end only after who took it closes it. */
    Stream *pipe = open_pipe();
    start_waiting(&taker, "t", "p", "own");
    check_works("g", "p", in_shared(&taker).text);
    CHECK(read_one(pipe, &letter, 0) == OK && letter == '1' && read_one(pipe, &letter, 0) == ERROR_TIME_LIMIT);
    go();
    finish(&taker, "t");
    CHECK(read_one(pipe, &letter, 0) == OK && letter == '2' && read_one(pipe, &letter, 0) == ERROR_STREAM_END);
    CHECK(stream_close(pipe) == OK);

    /* Both have it mapped. */
    start_waiting(&taker, "t", "b", "own");
    start_waiting(&giver, "g", "b", in_shared(&taker).text);
    go();
    finish(&taker, "t");
    finish(&giver, "g");
    wait_programs(0);
}

/* In the giver's own `shared`, which ends with it. */
static void test_never_taken(void)
{
    static const char *const ends[] = { "f", "c" };
    Started giver;
    char letter;

    for (int i = 0; i < 2; i++) {
        Stream *pipe = open_pipe();
        start_waiting(&giver, "e", "p", ends[i]);
        Path path = in_shared(&giver);
        CHECK(read_one(pipe, &letter, 0) == OK && read_one(pipe, &letter, 0) == ERROR_TIME_LIMIT);
        go();
        wait_end(&giver);
        CHECK(giver.end.reason == (i == 0 ? PROCESS_FINISHED : PROCESS_CRASHED));
        CHECK(read_one(pipe, &letter, SOON_US / 1000) == ERROR_STREAM_END && stream_close(pipe) == OK);
        CHECK(open_error(path.text, OPEN_READ) == ERROR_FILE_NOT_FOUND);

        put_files();
        start_waiting(&giver, "e", "d", ends[i]);
        CHECK(file_is(VALUES_PATH, "a = 1\n"));
        go();
        wait_end(&giver);
        wait_programs(0);
        CHECK(file_is(VALUES_PATH, "a = 1\nb = 2\n"));
    }
}

static void test_one_program(void)
{
    put_files();
    check_works("G", "", "");
    check_works("T", "", "");
    check_works("w", "", "");
    wait_programs(0);
    CHECK(logged_times(": child done\n") == 1);
    ProcessEnd end = run_program("c", "", "");
    check_crashed(&end, " in call 49 (res_give)");
}

/* Nothing is left for the thing in the folder. */
static void test_no_memory(void)
{
    enum { MOST = 64 };
    void *taken[MOST];
    Started s;
    int count = 0;

    start_waiting(&s, "m", "", "");
    size_t each = (mem_free_size() - MEMORY_KEPT_FREE) / MOST;
    while (count < MOST && (taken[count] = mem_alloc(each)))
        count++;
    CHECK(count == MOST);
    go();
    finish(&s, "m");
    while (count > 0)
        mem_free(taken[--count]);
    CHECK(open_error("/shared/x", OPEN_READ) == ERROR_FILE_NOT_FOUND);
}

/* Who takes it has no place for one more handle. */
static void test_no_place(void)
{
    int number = 0;
    long first = 0, handle = 0;
    Stream *stream;
    bool all = true;

    check_works("g", "f", "/shared/x");
    CHECK(process_add_module("module", &number) == OK);
    Process *process = process_use(number);
    CHECK(process && stream_open(LETTERS_PATH, OPEN_READ, &stream, 0) == OK);
    CHECK(handle_add(process, HANDLE_STREAM, stream, LETTERS_PATH, &first) == OK);
    for (int i = 1; i < MOST_HANDLES && all; i++)
        all = handle_add_shared(process, handle_share(process, first), &handle) == OK;
    CHECK(all);
    CHECK(given_open(process, "/shared/x", OPEN_READ, HANDLE_STREAM, &handle) == ERROR_NO_MEMORY);
    CHECK(open_error("/shared/x", OPEN_READ) == OK);
    CHECK(process_close(process, first, HANDLE_STREAM) == OK);
    CHECK(given_open(process, "/shared/x", OPEN_READ, HANDLE_STREAM, &handle) == OK);
    CHECK(open_error("/shared/x", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    process_forget_all(number);
    process_leave(process);
}

static void create_all(void)
{
    Database *shared = open_db("/shared", OPEN_WRITE);

    create_shared("go", "stream", "message", NULL, 1);
    create_shared("block", "block", "size", NULL, 100);
    CHECK(db_set_empty(shared, "pipe", DB_OBJECT) == OK && db_set_text(shared, "pipe/type", "stream") == OK);
    CHECK(db_set_bool(shared, "pipe/pipe", true) == OK);
    CHECK(db_set_empty(shared, "pty", DB_OBJECT) == OK && db_set_text(shared, "pty/type", "pty") == OK);
    CHECK(db_set_int(shared, "pty/columns", 80) == OK && db_set_int(shared, "pty/rows", 24) == OK);
    CHECK(db_close(shared) == OK);
}

void kernel_main(void)
{
    program_tests_init("give");
    process_folder_init();
    processes_start_thread();
    create_all();
    put(PROGRAM, program, program_size);

    put_files();
    give_then_take("f", NULL); /* what is made only once */
    size_t before = settled_memory();
    test_two_programs();
    test_never_taken();
    test_one_program();
    test_no_memory();
    put_files();
    check_memory(before);
    test_no_place();
    test_end();
}
