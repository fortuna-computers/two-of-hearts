/* The terminal in posix.1, by a program that compares it with Linux (test/programs/posix-compare.h). This is the other
 * side of the program's pty, and does what it asks there: test/programs/posix-terminal.c. */
#include "c-library-tests.h"

#include "stream.h"

#define PTY "/shared/pty1"

static Stream *typed, *screen;

static void create(void)
{
    Database *shared = open_db("/shared", OPEN_WRITE);

    CHECK(db_set_empty(shared, "pty1", DB_OBJECT) == OK && db_set_text(shared, "pty1/type", "pty") == OK);
    CHECK(db_set_int(shared, "pty1/columns", 80) == OK && db_set_int(shared, "pty1/rows", 24) == OK);
    CHECK(db_close(shared) == OK);
    CHECK(stream_open(PTY "/input", OPEN_WRITE, &typed, 0) == OK);
    CHECK(stream_open(PTY "/output", OPEN_READ, &screen, 0) == OK);
    if (!typed || !screen)
        test_end();
}

static void finish(void)
{
    CHECK(stream_close(typed) == OK && stream_close(screen) == OK);
    CHECK(update("/shared", (DbChange[]){ { .action = DB_REMOVE, .key = "pty1" }, { 0 } }) == OK);
}

static void set_size(int columns, int rows)
{
    Database *settings = open_db(PTY "/settings", OPEN_WRITE);

    CHECK(db_set_int(settings, "columns", columns) == OK && db_set_int(settings, "rows", rows) == OK);
    CHECK(db_close(settings) == OK);
}

/* thread_sleep may end early: a stream that was ready again, after the last read, has woken this thread. */
static void wait_ms(unsigned ms)
{
    const uint64_t end = time_now_us() + ms * 1000u;

    for (uint64_t now; (now = time_now_us()) < end;)
        thread_sleep((uint32_t)((end - now + 999) / 1000));
}

/* "type 6162", "later 6162", "size 100 30" or "resize 100 30", which is later too. */
static void obey(const char *request)
{
    char keys[100];
    size_t count = 0;
    int columns, rows;
    unsigned byte;

    if (sscanf(request, "size %d %d", &columns, &rows) == 2 || sscanf(request, "resize %d %d", &columns, &rows) == 2) {
        if (*request == 'r')
            wait_ms(300);
        set_size(columns, rows);
        return;
    }
    if (strncmp(request, "later ", 6) == 0)
        wait_ms(300);
    else
        CHECK(strncmp(request, "type ", 5) == 0);
    for (const char *at = strchr(request, ' ') + 1; count < sizeof keys && sscanf(at, "%2x", &byte) == 1; at += 2)
        keys[count++] = (char)byte;
    CHECK(stream_write(typed, keys, count, NULL, 0) == OK);
}

/* Until the program ends. What isn't a request is its echo. */
static void serve(const Started *s)
{
    char piece[200], request[200];
    size_t length = 0, got;
    bool in_request = false;

    while (!atomic_load(&s->ended)) {
        if (stream_read(screen, piece, sizeof piece, &got, 20) != OK)
            continue;
        for (size_t i = 0; i < got; i++) {
            if (piece[i] == '\1') {
                in_request = true;
                length = 0;
            } else if (piece[i] == '\2' && in_request) {
                request[length] = '\0';
                in_request = false;
                obey(request);
            } else if (in_request && length < sizeof request - 1) {
                request[length++] = piece[i];
            }
        }
    }
}

static void run(const char *letter)
{
    const char *args[] = { program_name, letter, NULL }, *env[] = { "TERMINAL=" PTY, NULL };
    Started s = { 0 };

    create();
    CHECK(process_start_file(program_name, program, program_size, &(ProcessArguments){ .args = args, .env = env },
                             on_end, &s, &s.number) == CODE_OK);
    serve(&s);
    check_worked(letter ? letter : "all", &s.end);
    wait_programs(0);
    finish();
}

void kernel_main(void)
{
    program_tests_init("posix-terminal");
    processes_start_thread();
    use_from_tmp("posix-terminal");
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        size_t before = settled_memory();

        run(NULL);
        run("o");
        if (i > 0)
            check_memory(before);
    }
    run("t"); /* what it costs, in the log */
    CHECK(update("/tmp", (DbChange[]){ { .action = DB_REMOVE, .key = "posix-terminal.prog" }, { 0 } }) == OK);
    test_end();
}
