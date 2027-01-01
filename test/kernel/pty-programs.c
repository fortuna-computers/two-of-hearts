/* Ctrl-C and the programs in the foreground of a pty, and a pty whose owner ends. The programs are use-pty.c of
 * test/programs/. */
#include "program-tests.h"

#include "process/process_internal.h"
#include "stream.h"

#define PTY "/shared/pty1"
#define WAITERS 16

static Database *settings;
static Stream *typed, *screen;

static void start(void)
{
    Database *shared = open_db("/shared", OPEN_WRITE);

    CHECK(db_set_empty(shared, "pty1", DB_OBJECT) == OK && db_set_text(shared, "pty1/type", "pty") == OK);
    CHECK(db_set_int(shared, "pty1/columns", 80) == OK && db_set_int(shared, "pty1/rows", 25) == OK);
    CHECK(db_close(shared) == OK);
    settings = open_db(PTY "/settings", OPEN_WRITE);
    CHECK(stream_open(PTY "/input", OPEN_WRITE, &typed, 0) == OK);
    CHECK(stream_open(PTY "/output", OPEN_READ, &screen, 0) == OK);
    if (!typed || !screen)
        test_end();
}

static void finish(void)
{
    CHECK(db_close(settings) == OK && stream_close(typed) == OK && stream_close(screen) == OK);
    CHECK(update("/shared", (DbChange[]){ { .action = DB_REMOVE, .key = "pty1" }, { 0 } }) == OK);
}

static void set_foreground(const Started *programs, int count)
{
    CHECK(db_set_empty(settings, "foreground", DB_LIST) == OK);
    for (int i = 0; i < count; i++)
        CHECK(db_set_int(settings, "foreground/-", programs[i].number) == OK);
    CHECK(db_flush(settings) == OK);
}

static void type(const char *keys)
{
    CHECK(stream_write(typed, keys, strlen(keys), NULL, 0) == OK);
}

static void check_stopped(Started *s)
{
    wait_end(s);
    CHECK(s->end.reason == PROCESS_STOPPED);
}

static void test_foreground(void)
{
    static Started programs[WAITERS];
    Started other;

    start();
    start_waiting(&other, "z", "", "");
    start_waiting(&programs[0], "z", "", ""); /* never opens its signals */
    start_waiting(&programs[1], "a", "", ""); /* answers */
    type("\003"); /* an empty list: a key */
    set_foreground(programs, 2);
    CHECK(db_set_bool(settings, "ctrl_c_as_key", true) == OK && db_flush(settings) == OK);
    type("\003");
    thread_sleep(50);
    CHECK(!atomic_load(&programs[0].ended) && !atomic_load(&programs[1].ended));
    CHECK(db_set_bool(settings, "ctrl_c_as_key", false) == OK && db_flush(settings) == OK);
    type("\003");
    check_stopped(&programs[0]);
    wait_end(&programs[1]);
    check_worked("a", &programs[1].end);

    /* As many as can be, and one of them has ended already. */
    for (int i = 0; i < WAITERS; i++)
        start_waiting(&programs[i], "z", "", "");
    CHECK(process_end(programs[0].number) == OK);
    check_stopped(&programs[0]);
    set_foreground(programs, WAITERS);
    type("\003");
    for (int i = 1; i < WAITERS; i++)
        check_stopped(&programs[i]);
    CHECK(!atomic_load(&other.ended) && process_end(other.number) == OK);
    check_stopped(&other);
    finish();
}

/* The program that types the Ctrl-C is itself in the foreground. */
static void test_itself(void)
{
    Started s;

    for (int answers = 0; answers < 2; answers++) {
        start();
        start_waiting(&s, answers ? "I" : "i", PTY "/input", "");
        set_foreground(&s, 1);
        type("go\r");
        if (answers) {
            wait_end(&s);
            check_worked("I", &s.end);
        } else {
            check_stopped(&s);
            type("x\r"); /* the turn to write is free again */
        }
        finish();
    }
}

typedef struct {
    Stream *stream;
    bool writes;
    Error error;
    atomic_bool over;
} Waiting;

static void wait_in_thread(void *arg)
{
    Waiting *w = arg;
    char byte = 'x';

    w->error = w->writes ? stream_write(w->stream, &byte, 1, NULL, FOREVER)
                         : stream_read(w->stream, &byte, 1, NULL, FOREVER);
    atomic_store(&w->over, true);
}

static void start_thread(Waiting *w, Stream *stream, bool writes)
{
    *w = (Waiting){ .stream = stream, .writes = writes };
    CHECK(thread_create("waits", wait_in_thread, w, 8 * KB, PRIORITY_NORMAL));
}

static void check_gone(Waiting *w)
{
    WAIT_SOON(atomic_load(&w->over));
    CHECK(atomic_load(&w->over) && w->error == ERROR_GONE);
}

static Stream *open_piece(int number, const char *name)
{
    Stream *stream;
    char path[60];

    snprintf(path, sizeof path, "/proc/%d/shared/pty1/%s", number, name);
    CHECK(stream_open(path, OPEN_WRITE, &stream, 0) == OK);
    if (!stream)
        test_end();
    return stream;
}

static void test_owner_ends(void)
{
    static Waiting reader, writer;
    static char full[4096];
    Started owner;
    char path[60];
    int64_t columns = 0;

    start_waiting(&owner, "o", "", "");
    Stream *input = open_piece(owner.number, "input"), *output = open_piece(owner.number, "output");
    snprintf(path, sizeof path, "/proc/%d/shared/pty1/settings", owner.number);
    Database *kept = open_db(path, OPEN_WRITE);

    CHECK(stream_write(output, full, sizeof full, NULL, 0) == OK);
    start_thread(&reader, input, false);
    start_thread(&writer, output, true);
    thread_sleep(50);
    CHECK(!atomic_load(&reader.over) && !atomic_load(&writer.over));
    CHECK(process_end(owner.number) == OK);
    check_stopped(&owner);
    check_gone(&reader);
    check_gone(&writer);
    CHECK(stream_write(input, "x", 1, NULL, 0) == ERROR_GONE);
    CHECK(stream_read(output, full, 1, NULL, 0) == ERROR_GONE);
    CHECK(stream_close(input) == OK && stream_close(output) == OK);

    /* The settings go on, as any database. */
    CHECK(db_get_int(kept, "columns", &columns) == OK && columns == 80);
    CHECK(db_set_int(kept, "columns", 100) == OK && db_close(kept) == OK);
    CHECK(open_error(path, OPEN_READ) == ERROR_FILE_NOT_FOUND);
}

void kernel_main(void)
{
    program_tests_init("use-pty");
    process_folder_init();
    processes_start_thread();
    test_foreground();
    test_itself();
    test_owner_ends();
    wait_programs(0);
    test_end();
}
