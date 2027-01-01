/* A pty in /shared: what is typed and what is read, the echo, the settings, and making and removing one. Those
 * that need programs are in pty-programs.c. */
#include "ipc-things.h"
#include "module.h"
#include "platform_limits.h"
#include "pty.h"

#define INPUT "/shared/pty1/input"
#define OUTPUT "/shared/pty1/output"
#define SETTINGS "/shared/pty1/settings"
#define NEW "type=pty columns=80 rows=25"
#define THREADS_MS 1000
#define KB 1024

static Database *shared, *settings;
static Stream *typed, *input; /* the terminal's, and the program's */
static Stream *output, *screen;

static void start(void)
{
    CHECK(create(shared, "pty1", NEW) == OK);
    settings = open_db(SETTINGS);
    typed = open_stream(INPUT, OPEN_WRITE);
    input = open_stream(INPUT, OPEN_READ);
    output = open_stream(OUTPUT, OPEN_WRITE);
    screen = open_stream(OUTPUT, OPEN_READ);
}

static void close_all(void)
{
    CHECK(db_close(settings) == OK && stream_close(typed) == OK && stream_close(input) == OK);
    CHECK(stream_close(output) == OK && stream_close(screen) == OK);
}

static void finish(void)
{
    close_all();
    CHECK(remove_name(shared, "pty1") == OK && read_value("things") == 0);
}

static Error flush(void)
{
    Error e = db_flush(settings);

    if (e != OK)
        db_undo(settings);
    return e;
}

static Error switch_to(const char *key, bool value)
{
    CHECK(db_set_bool(settings, key, value) == OK);
    return flush();
}

/* Types it, and the screen gets this echo. */
static bool echoes(const char *keys, const char *echo)
{
    CHECK(write_text(typed, keys) == OK);
    return *echo ? reads(screen, echo) : read_error(screen) == ERROR_TIME_LIMIT;
}

static bool is_ready(Stream *stream, WaitFor wanted)
{
    StreamWait wait = { .stream = stream, .wanted = wanted };

    return stream_wait(&wait, 1, 0) == OK;
}

/* ---- Lines ---- */

/* What is typed, its echo, and what is then read of it: nothing if it isn't finished. */
static void test_bytes(void)
{
    static const struct {
        const char *keys, *echo, *line;
    } rows[] = {
        { "ab\r", "ab\r\n", "ab\n" },
        { "ab\n", "ab\r\n", "ab\n" },
        { "\r", "\r\n", "\n" },
        { "abc\x7f\r", "abc\b \b\r\n", "ab\n" },
        { "abc\b\r", "abc\b \b\r\n", "ab\n" },
        { "\x7f\x7f\r", "\r\n", "\n" },
        { "a\x7f\x7f\x7f" "b\r", "a\b \bb\r\n", "b\n" },
        { "ab\x15" "c\r", "ab\b \b\b \bc\r\n", "c\n" },
        { "\x15\r", "\r\n", "\n" },
        { "one two\x17\r", "one two\b \b\b \b\b \b\r\n", "one \n" },
        { "one  \x17x\r", "one  \b \b\b \b\b \b\b \b\b \bx\r\n", "x\n" },
        { "  \x17\r", "  \b \b\b \b\r\n", "\n" },
        { "\x17\r", "\r\n", "\n" },
        { "a\tb\r", "a b\r\n", "a\tb\n" },
        { "a\t\x7f\r", "a \b \b\r\n", "a\n" },
        { "\x1b[A\r", "^[[A\r\n", "\x1b[A\n" },
        { "\x1b\x7f\r", "^[\b \b\b \b\r\n", "\n" },
        { "\x03\r", "^C\r\n", "\x03\n" }, /* nobody is in the foreground */
        { "a\x04", "a", "a" },
        { "é\x7f\r", "é\b \b\r\n", "\n" },
        { "a♥\x7f\r", "a♥\b \b\r\n", "a\n" },
        { "\xf0\x9f\x98\x80\x7f\r", "\xf0\x9f\x98\x80\b \b\r\n", "\n" },
        { "a\x80\x7f\r", "a\x80\b \b\r\n", "a\n" }, /* not UTF-8: one byte */
        { "é ♥\x17\r", "é ♥\b \b\r\n", "é \n" },
    };

    start();
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        bool ok = echoes(rows[i].keys, rows[i].echo) && reads(input, rows[i].line);

        CHECK(ok && read_error(input) == ERROR_TIME_LIMIT);
        if (!ok)
            test_print(rows[i].line);
    }
    /* A character in two writes, and not finished until Enter. */
    CHECK(echoes("\xc3", "\xc3") && echoes("\xa9", "\xa9") && !is_ready(input, WAIT_READ));
    CHECK(read_error(input) == ERROR_TIME_LIMIT && echoes("\x7f", "\b \b"));
    CHECK(echoes("\xe2\x99", "\xe2\x99") && echoes("\xa5\r", "\xa5\r\n") && reads(input, "♥\n"));
    /* A zero is a byte too. */
    CHECK(stream_write(typed, "\0\r", 2, NULL, 0) == OK && reads(screen, "^@\r\n"));
    char two[4];
    size_t got;
    CHECK(stream_read(input, two, sizeof two, &got, 0) == OK && got == 2 && two[0] == '\0' && two[1] == '\n');
    CHECK(switch_to("echo", false) == OK && echoes("secret\x7f\r", "") && reads(input, "secre\n"));
    finish();
}

typedef struct {
    Stream *stream;
    char text[16];
    size_t got;
    Error error;
    atomic_bool over;
} Reading;

static void read_in_thread(void *arg)
{
    Reading *r = arg;

    r->error = stream_read(r->stream, r->text, sizeof r->text, &r->got, SOON_US / 1000);
    atomic_store(&r->over, true);
}

static void start_reading(Reading *r, Stream *stream)
{
    *r = (Reading){ .stream = stream };
    CHECK(thread_create("reader", read_in_thread, r, 8 * KB, PRIORITY_NORMAL));
    thread_sleep(20);
    CHECK(!atomic_load(&r->over));
}

static Error wait_reading(Reading *r)
{
    WAIT_SOON(atomic_load(&r->over));
    CHECK(atomic_load(&r->over));
    return r->error;
}

static void test_ends(void)
{
    static Reading reading;

    start();
    CHECK(echoes("\x04", "") && is_ready(input, WAIT_READ) && is_ready(input, WAIT_READ));
    CHECK(read_error(input) == ERROR_STREAM_END && read_error(input) == ERROR_TIME_LIMIT);

    /* After a text it only finishes the line; twice, there is an end too. Also byte by byte. */
    CHECK(write_text(typed, "abc\x04") == OK && reads(input, "abc") && read_error(input) == ERROR_TIME_LIMIT);
    CHECK(write_text(typed, "abc\x04\x04" "d\r") == OK);
    for (int i = 0; i < 3; i++)
        CHECK(read_error(input) == OK);
    CHECK(read_error(input) == ERROR_STREAM_END && reads(input, "d\n"));

    /* In its exact place, between lines that nobody read yet. */
    CHECK(write_text(typed, "one\r\x04two\r\x04\x04") == OK);
    CHECK(reads(input, "one\n") && read_error(input) == ERROR_STREAM_END && reads(input, "two\n"));
    CHECK(read_error(input) == ERROR_STREAM_END && read_error(input) == ERROR_STREAM_END);
    CHECK(read_error(input) == ERROR_TIME_LIMIT);

    start_reading(&reading, input);
    CHECK(write_text(typed, "x") == OK);
    thread_sleep(20);
    CHECK(!atomic_load(&reading.over) && write_text(typed, "\x7f\x04") == OK);
    CHECK(wait_reading(&reading) == ERROR_STREAM_END);
    start_reading(&reading, input);
    CHECK(write_text(typed, "hi\r") == OK && wait_reading(&reading) == OK && reading.got == 3);
    finish();
}

static void test_reads(void)
{
    char two[2];
    size_t got;

    start();
    CHECK(write_text(typed, "one\rtwo\rthr") == OK);
    CHECK(stream_read(input, two, sizeof two, &got, 0) == OK && got == 2 && memcmp(two, "on", 2) == 0);
    CHECK(reads(input, "e\n") && reads(input, "two\n") && read_error(input) == ERROR_TIME_LIMIT);

    /* Keys: what was being typed is finished as it is, and the rest at once and unchanged. */
    CHECK(switch_to("lines", false) == OK && reads(input, "thr"));
    CHECK(write_text(typed, "a\r\x7f\x15\x04\x03\n") == OK && reads(input, "a\r\x7f\x15\x04\x03\n"));
    CHECK(reads(screen, "one\r\ntwo\r\nthra^M^?^U^C\r\n"));
    finish();
}

/* Between lines and keys, with things that nobody read yet. */
static void test_changes(void)
{
    start();
    CHECK(switch_to("echo", false) == OK);
    CHECK(write_text(typed, "one\r\x04two\rthr") == OK && switch_to("lines", false) == OK);
    CHECK(write_text(typed, "ee") == OK && reads(input, "one\n"));
    CHECK(read_error(input) == ERROR_STREAM_END && reads(input, "two\nthree"));

    CHECK(write_text(typed, "ab\x04") == OK && switch_to("lines", true) == OK);
    CHECK(write_text(typed, "cd\r") == OK && reads(input, "ab\x04") && reads(input, "cd\n"));
    CHECK(switch_to("lines", false) == OK && switch_to("lines", true) == OK); /* with nothing */
    CHECK(read_error(input) == ERROR_TIME_LIMIT);

    static Reading reading;
    start_reading(&reading, input);
    CHECK(write_text(typed, "k") == OK && switch_to("lines", false) == OK);
    CHECK(wait_reading(&reading) == OK && reading.got == 1 && reading.text[0] == 'k');
    finish();
}

/* ---- Full ---- */

static size_t read_all(Stream *stream, char *to, size_t size)
{
    size_t all = 0, got;

    while (stream_read(stream, to + all, size - all, &got, 0) == OK && got > 0)
        all += got;
    return all;
}

static void test_full(void)
{
    enum { MANY = 5000 };
    char *many = mem_alloc(MANY), *got = mem_alloc(MANY);
    size_t size;

    CHECK(many && got);
    if (!many || !got)
        test_end();
    start();
    memset(many, 'x', MANY);
    CHECK(stream_write(typed, many, MANY, &size, 0) == OK && size == MANY && write_text(typed, "\r") == OK);
    CHECK(read_all(screen, got, MANY) == PTY_QUEUE - 1); /* no room for the two of a new line */
    CHECK(write_text(typed, "no\r\x04") == OK && is_ready(typed, WAIT_WRITE));
    CHECK(stream_read(input, got, MANY, &size, 0) == OK && size == PTY_QUEUE && got[size - 1] == '\n');
    CHECK(read_error(input) == ERROR_TIME_LIMIT);
    CHECK(echoes("yes\r", "yes\r\n") && reads(input, "yes\n"));

    /* The echo is lost if the output is full, and the program waits until somebody reads. */
    CHECK(stream_write(output, many, MANY, &size, 20) == ERROR_TIME_LIMIT && size == PTY_QUEUE);
    CHECK(!is_ready(output, WAIT_WRITE) && write_text(typed, "hi\r") == OK && reads(input, "hi\n"));
    CHECK(stream_write(output, "a", 1, NULL, 0) == ERROR_TIME_LIMIT);

    /* Two places for a new line, and never half of it. */
    CHECK(read_error(screen) == OK && !is_ready(output, WAIT_WRITE));
    CHECK(stream_write(output, "\n", 1, &size, 0) == ERROR_TIME_LIMIT && size == 0);
    CHECK(write_text(typed, "\r") == OK && reads(input, "\n")); /* neither has its echo */
    CHECK(read_error(screen) == OK && is_ready(output, WAIT_WRITE) && write_text(output, "\n") == OK);
    size = read_all(screen, got, MANY);
    CHECK(size == PTY_QUEUE && got[size - 3] == 'x' && got[size - 2] == '\r' && got[size - 1] == '\n');
    finish();
    mem_free(many);
    mem_free(got);
}

static void write_in_thread(void *arg)
{
    Reading *r = arg;

    r->error = stream_write(r->stream, "last\n", 5, &r->got, SOON_US / 1000);
    atomic_store(&r->over, true);
}

static void test_output(void)
{
    static Reading writing;
    char *all = mem_alloc(2 * PTY_QUEUE);
    size_t size;

    CHECK(all != NULL);
    if (!all)
        test_end();
    start();
    CHECK(stream_write(output, "a\nb\r\n", 5, &size, 0) == OK && size == 5 && reads(screen, "a\r\nb\r\r\n"));
    CHECK(write_text(output, "$ ") == OK && write_text(typed, "l\r") == OK && write_text(output, "x\n") == OK);
    CHECK(reads(screen, "$ l\r\nx\r\n") && read_error(screen) == ERROR_TIME_LIMIT);
    CHECK(switch_to("newlines", false) == OK && write_text(output, "a\n") == OK && reads(screen, "a\n"));
    CHECK(echoes("\r", "\r\n") && switch_to("newlines", true) == OK);

    memset(all, 'x', PTY_QUEUE);
    CHECK(stream_write(output, all, PTY_QUEUE, NULL, 0) == OK);
    writing = (Reading){ .stream = output };
    CHECK(thread_create("writer", write_in_thread, &writing, 8 * KB, PRIORITY_NORMAL));
    thread_sleep(20);
    CHECK(!atomic_load(&writing.over));
    size = read_all(screen, all, 2 * PTY_QUEUE);
    CHECK(wait_reading(&writing) == OK && writing.got == 5);
    size += read_all(screen, all + size, 2 * PTY_QUEUE - size);
    CHECK(size == PTY_QUEUE + 6 && memcmp(all + PTY_QUEUE, "last\r\n", 6) == 0);
    finish();
    mem_free(all);
}

/* ---- The settings ---- */

static Error set_foreground(int count, int64_t number)
{
    CHECK(db_set_empty(settings, "foreground", DB_LIST) == OK);
    for (int i = 0; i < count; i++)
        CHECK(db_set_int(settings, "foreground/-", number) == OK);
    return flush();
}

static void test_settings(void)
{
    static const char *const sides[] = { "columns", "rows" };
    static const char *const switches[] = { "echo", "lines", "ctrl_c_as_key", "newlines" };

    start();
    CHECK(lists(keys_of(settings, ""), "columns rows echo lines foreground ctrl_c_as_key newlines "));
    CHECK(int_is(settings, "columns", 80) && int_is(settings, "rows", 25));
    CHECK(bool_is(settings, "echo", true) && bool_is(settings, "lines", true) &&
          bool_is(settings, "ctrl_c_as_key", false) && bool_is(settings, "newlines", true));
    CHECK(lists(keys_of(settings, "foreground"), ""));

    for (int i = 0; i < 2; i++) {
        static const int64_t wrong[] = { 0, -1, 1001, INT64_C(4294967376) };

        for (size_t j = 0; j < sizeof wrong / sizeof wrong[0]; j++)
            CHECK(db_set_int(settings, sides[i], wrong[j]) == OK && flush() == ERROR_BAD_REQUEST);
        CHECK(db_set_text(settings, sides[i], "80") == OK && flush() == ERROR_BAD_REQUEST);
        CHECK(db_set_int(settings, sides[i], 1000) == OK && flush() == OK);
        CHECK(db_set_int(settings, sides[i], 1) == OK && flush() == OK && int_is(settings, sides[i], 1));
    }
    for (int i = 0; i < 4; i++) {
        CHECK(db_set_int(settings, switches[i], 1) == OK && flush() == ERROR_BAD_REQUEST);
        CHECK(db_remove(settings, switches[i]) == OK && flush() == ERROR_NOT_SUPPORTED);
    }
    CHECK(db_set_bool(settings, "ecko", true) == OK && flush() == ERROR_NOT_SUPPORTED);
    CHECK(db_move(settings, "echo", settings, "ecko", false) == OK && flush() == ERROR_NOT_SUPPORTED);
    CHECK(db_remove(settings, "foreground") == OK && flush() == ERROR_NOT_SUPPORTED);
    CHECK(db_set_bool(settings, "foreground", true) == OK && flush() == ERROR_BAD_REQUEST);

    /* All or nothing. */
    CHECK(db_set_bool(settings, "echo", false) == OK && db_set_int(settings, "rows", 0) == OK);
    CHECK(flush() == ERROR_BAD_REQUEST && bool_is(settings, "echo", true) && echoes("a\r", "a\r\n"));
    CHECK(reads(input, "a\n"));

    CHECK(set_foreground(17, 1) == ERROR_BAD_REQUEST && set_foreground(1, 0) == ERROR_BAD_REQUEST);
    CHECK(set_foreground(1, INT64_C(4294967297)) == ERROR_BAD_REQUEST);
    CHECK(lists(keys_of(settings, "foreground"), "") && set_foreground(16, 2147483647) == OK);
    CHECK(db_remove(settings, "foreground/3") == OK && flush() == OK); /* an item may go */
    CHECK(db_set_text(settings, "foreground/3", "x") == OK && flush() == ERROR_BAD_REQUEST);
    CHECK(set_foreground(0, 0) == OK);

    Stream *columns, *echo;
    CHECK(db_subscribe(settings, "columns", &columns) == OK && db_subscribe(settings, "echo", &echo) == OK);
    CHECK(db_set_int(settings, "columns", 100) == OK && flush() == OK);
    CHECK(reads(columns, "") && read_error(echo) == ERROR_TIME_LIMIT);
    CHECK(stream_close(columns) == OK && stream_close(echo) == OK);
    finish();
}

/* Programs that ended long ago: nobody is told, and the rest happens. */
static void test_interrupt(void)
{
    start();
    CHECK(set_foreground(16, 999999) == OK);
    CHECK(write_text(typed, "one\r\x04two") == OK && reads(screen, "one\r\ntwo"));
    CHECK(echoes("\x03", "^C\r\n") && read_error(input) == ERROR_TIME_LIMIT && !is_ready(input, WAIT_READ));
    CHECK(echoes("a\x03" "b\x03" "c\r", "a^C\r\nb^C\r\nc\r\n") && reads(input, "c\n"));
    CHECK(switch_to("echo", false) == OK && echoes("a\x03", "") && switch_to("echo", true) == OK);

    CHECK(switch_to("ctrl_c_as_key", true) == OK && echoes("a\x03\r", "a^C\r\n") && reads(input, "a\x03\n"));
    CHECK(switch_to("lines", false) == OK && echoes("\x03", "^C") && reads(input, "\x03"));
    CHECK(switch_to("ctrl_c_as_key", false) == OK && write_text(typed, "ab\x03") == OK);
    CHECK(reads(screen, "ab^C\r\n") && read_error(input) == ERROR_TIME_LIMIT);
    finish();
}

/* ---- Making and removing ---- */

static void test_creating(void)
{
    static const char *const wrong[] = {
        "type=pty", "type=pty columns=80", "type=pty rows=25", "type=pty columns=0 rows=25",
        "type=pty columns=80 rows=0", "type=pty columns=1001 rows=25", "type=pty columns=80 rows=1001",
        "type=pty columns=-1 rows=25", "type=pty columns=80 rows='25", "type=pty columns=80 rows=25 queue=10",
        "type=pty columns=80 rows=25 size=10", "type=pty columns=80 rows=25 to=/tmp",
        "type=folder columns=80 rows=25", "type=stream columns=80",
    };

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(create(shared, "pty1", wrong[i]) == ERROR_BAD_REQUEST);
    CHECK(read_value("things") == 0 && look("/shared/pty1") == ERROR_FILE_NOT_FOUND);
    Database *tmp = open_db("/tmp");
    CHECK(create(tmp, "pty1", NEW) == ERROR_NOT_SUPPORTED && look("/tmp/pty1") == ERROR_FILE_NOT_FOUND);
    CHECK(db_close(tmp) == OK);

    CHECK(create(shared, "pty1", "rows=1000 type=pty columns=1") == OK && read_value("things") == 4);
    CHECK(create(shared, "pty1", NEW) == ERROR_FILE_EXISTS);
    CHECK(text_is(shared, "pty1/type", "folder") && type_error(shared, "pty1/columns") == ERROR_NOT_FOUND);
    Database *folder = open_db("/shared/pty1");
    CHECK(lists(keys_of(folder, ""), "input output settings ") && text_is(folder, "input/type", "stream") &&
          int_is(folder, "output/queue", PTY_QUEUE) && text_is(folder, "settings/type", "database"));
    CHECK(create(folder, "x", "type=stream") == ERROR_NOT_SUPPORTED);
    CHECK(remove_name(folder, "input") == ERROR_NOT_SUPPORTED);
    CHECK(move_name(folder, "input", folder, "x", false) == ERROR_NOT_SUPPORTED);
    CHECK(move_name(folder, "input", shared, "x", false) == ERROR_NOT_SUPPORTED);
    CHECK(create(shared, "x", "type=stream") == OK);
    CHECK(move_name(shared, "x", folder, "x", false) == ERROR_NOT_SUPPORTED);
    CHECK(move_name(shared, "x", folder, "input", true) == ERROR_NOT_SUPPORTED);
    CHECK(remove_name(shared, "x") == OK);

    /* It isn't an ordinary folder that could take the place of one. */
    CHECK(create(shared, "f", "type=folder") == OK);
    CHECK(move_name(shared, "f", shared, "pty1", true) == ERROR_FILE_EXISTS);
    CHECK(move_name(shared, "pty1", shared, "f", true) == ERROR_FILE_EXISTS);
    Database *inner = open_db("/shared/f");
    CHECK(move_name(shared, "pty1", inner, "p", false) == OK && look("/shared/f/p/input") == OK);
    CHECK(remove_name(shared, "f") == ERROR_FILE_NOT_EMPTY && remove_name(inner, "p") == OK);
    CHECK(remove_name(shared, "f") == OK && read_value("things") == 0);
    CHECK(lists(keys_of(folder, ""), "") && create(folder, "x", "type=stream") == ERROR_FILE_NOT_FOUND);
    CHECK(db_close(inner) == OK && db_close(folder) == OK);

    /* One takes the place of another, and several at once. */
    CHECK(set_new(shared, "a", NEW) == OK && set_new(shared, "b", NEW) == OK && db_flush(shared) == OK);
    CHECK(read_value("things") == 8 && move_name(shared, "a", shared, "b", true) == OK);
    CHECK(read_value("things") == 4 && look("/shared/b/settings") == OK && remove_name(shared, "b") == OK);
}

/* While it is open: who has it goes on, under any name or none. */
static void test_removing(void)
{
    size_t before = mem_free_size();

    start();
    CHECK(write_text(typed, "on") == OK && move_name(shared, "pty1", shared, "pty2", false) == OK);
    CHECK(look(INPUT) == ERROR_FILE_NOT_FOUND && look("/shared/pty2/input") == OK);
    CHECK(write_text(typed, "e\r") == OK && reads(input, "one\n"));
    CHECK(remove_name(shared, "pty2") == OK && read_value("things") == 0);
    CHECK(look("/shared/pty2") == ERROR_FILE_NOT_FOUND && create(shared, "pty1", NEW) == OK);
    CHECK(echoes("two\x7f\r", "one\r\ntwo\b \b\r\n") && reads(input, "tw\n"));
    CHECK(switch_to("echo", false) == OK && echoes("x\r", ""));
    Stream *other = open_stream(INPUT, OPEN_READ);
    CHECK(read_error(other) == ERROR_TIME_LIMIT && stream_close(other) == OK);
    close_all();
    CHECK(remove_name(shared, "pty1") == OK);
#ifndef __SANITIZE_THREAD__
    CHECK(before < mem_free_size() + PTY_QUEUE);
#else
    (void)before;
#endif
}

/* ---- Threads ---- */

static atomic_bool stopping;
static atomic_int running;

static void type_always(void *arg)
{
    (void)arg;
    while (!atomic_load(&stopping))
        /* With a limit, only for the turn of the other one who types. */
        CHECK(stream_write(typed, "ab\x7f\x17 x\x15line\r\x04", 13, NULL, SOON_US / 1000) == OK);
    atomic_fetch_sub(&running, 1);
}

static void read_always(void *arg)
{
    Stream *stream = arg;
    char text[100];

    while (!atomic_load(&stopping)) {
        Error e = stream_read(stream, text, sizeof text, NULL, 10);

        CHECK(e == OK || e == ERROR_TIME_LIMIT || (e == ERROR_STREAM_END && stream == input));
    }
    atomic_fetch_sub(&running, 1);
}

static void write_always(void *arg)
{
    (void)arg;
    while (!atomic_load(&stopping)) {
        Error e = stream_write(output, "a line\nand\n", 11, NULL, 10);

        CHECK(e == OK || e == ERROR_TIME_LIMIT);
    }
    atomic_fetch_sub(&running, 1);
}

static void test_threads(void)
{
    start();
    atomic_store(&running, 8);
    for (int i = 0; i < 2; i++) {
        CHECK(thread_create("types", type_always, NULL, 8 * KB, PRIORITY_NORMAL));
        CHECK(thread_create("reads", read_always, input, 8 * KB, PRIORITY_NORMAL));
        CHECK(thread_create("writes", write_always, NULL, 8 * KB, PRIORITY_NORMAL));
        CHECK(thread_create("shows", read_always, screen, 8 * KB, PRIORITY_NORMAL));
    }
    for (uint64_t end = time_now_us() + THREADS_MS * 1000; time_now_us() < end; thread_sleep(5)) {
        static bool on;

        on = !on;
        CHECK(switch_to("lines", on) == OK && switch_to("newlines", !on) == OK && switch_to("echo", on) == OK);
    }
    atomic_store(&stopping, true);
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0);
    finish();
}

void kernel_main(void)
{
    resolver_init();
    modules_init();
    shared = open_db("/shared");
    test_bytes();
    test_ends();
    test_reads();
    test_changes();
    test_full();
    test_output();
    test_settings();
    test_interrupt();
    test_creating();
    test_removing();
    test_threads();
    CHECK(db_close(shared) == OK);
    test_end();
}
