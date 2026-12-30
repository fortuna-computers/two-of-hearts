/* /dev/log: every reader gets whole lines, at its own pace, and what is written there is logged. Programs do
 * both in system-programs.c. */
#include <stdlib.h>

#include "kernel.h"
#include "log.h"
#include "module.h"
#include "resolver/waits.h"
#include "stream.h"
#include "test.h"

#define BUFFER_SIZE 5000 /* more than one read gives */
#define SOON_MS (SOON_US / 1000)
#define ECHOES 1000

/* One reader, which counts the lines "test: <what> <number>". */
typedef struct {
    Stream *stream;
    char *buffer;
    const char *what;
    int first;       /* the first number, and the one after the last; -1: none came */
    atomic_int next; /* atomic, since a test looks while a thread reads */
    int wrong;       /* not the one after the last, or not whole lines */
    int lost;        /* ERROR_STREAM_LOST */
    int all;         /* the lines "test: ", whatever they say */
} Reader;

static Stream *open_log(void)
{
    Stream *stream = NULL;

    CHECK(stream_open("/dev/log", OPEN_READ, &stream, 0) == OK && stream);
    if (!stream)
        test_end();
    return stream;
}

static Reader new_reader(const char *what)
{
    Reader r = { .stream = open_log(), .buffer = mem_alloc(BUFFER_SIZE + 1), .what = what,
                 .first = -1, .next = -1 };

    if (!r.buffer)
        test_end();
    return r;
}

static void end_reader(Reader *r)
{
    CHECK(stream_close(r->stream) == OK);
    mem_free(r->buffer);
}

static void count_line(Reader *r, const char *line)
{
    char start[32];
    size_t length = (size_t)snprintf(start, sizeof start, "test: %s ", r->what);
    const char *text = strchr(line, ' ');

    if (!text) {
        r->wrong++;
        return;
    }
    r->all += strncmp(text + 1, "test: ", 6) == 0;
    if (strncmp(text + 1, start, length) != 0)
        return; /* another's */
    int number = atoi(text + 1 + length);
    if (r->next < 0)
        r->first = number;
    else if (number != r->next)
        r->wrong++;
    r->next = number + 1;
}

static void count_lines(Reader *r, size_t size)
{
    if (size == 0 || r->buffer[size - 1] != '\n') {
        r->wrong++;
        return;
    }
    r->buffer[size] = '\0';
    for (char *line = r->buffer; *line;) {
        char *end = strchr(line, '\n');

        *end = '\0';
        count_line(r, line);
        line = end + 1;
    }
}

/* One read, of at most size bytes. */
static Error read_some(Reader *r, size_t size, uint32_t limit_ms)
{
    size_t got = 0;
    Error e = stream_read(r->stream, r->buffer, size, &got, limit_ms);

    if (e == OK)
        count_lines(r, got);
    else if (e == ERROR_STREAM_LOST)
        r->lost++;
    return e;
}

/* Until nothing is left. */
static void read_rest(Reader *r, size_t size)
{
    Error e;

    do
        e = read_some(r, size, 0);
    while (e == OK || e == ERROR_STREAM_LOST);
    CHECK(e == ERROR_TIME_LIMIT);
}

static void log_numbers(const char *what, int from, int to)
{
    for (int i = from; i < to; i++)
        log_info("test", "%s %d", what, i);
}

/* ---- A thread that reads until it has a number, or an error ---- */

typedef struct {
    Reader reader;
    int until;
    Error result;
    atomic_bool done;
} Waiting;

static void wait_for_number(void *arg)
{
    Waiting *w = arg;

    do
        w->result = read_some(&w->reader, BUFFER_SIZE, SOON_MS);
    while (w->result == OK && w->reader.next < w->until);
    atomic_store(&w->done, true);
}

/* When it returns, the thread most likely sleeps in its read. */
static void start_waiting(Waiting *w, const char *what, int until)
{
    *w = (Waiting){ .reader = new_reader(what), .until = until };
    CHECK(thread_create("reader", wait_for_number, w, 8192, PRIORITY_NORMAL) != NULL);
    thread_sleep(50);
}

static void end_waiting(Waiting *w)
{
    WAIT_SOON(atomic_load(&w->done));
    CHECK(atomic_load(&w->done));
}

/* ---- The tests ---- */

static void test_opening(void)
{
    static const struct {
        const char *path;
        unsigned how;
        Error error;
    } wrong[] = {
        { "/dev/log", OPEN_WRITE | OPEN_NEW, ERROR_FILE_EXISTS },
        { "/dev/log/x", OPEN_READ, ERROR_FILE_NOT_FOUND },
    };
    Stream *stream;

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(stream_open(wrong[i].path, wrong[i].how, &stream, 0) == wrong[i].error);
}

static void test_old_and_new(void)
{
    static Waiting w;

    log_numbers("old", 0, 3);
    start_waiting(&w, "old", 4);
    CHECK(!atomic_load(&w.done));
    CHECK(w.reader.next == 3 && w.reader.first == 0); /* the atomic one first */
    log_numbers("old", 3, 4);
    end_waiting(&w);
    CHECK(w.result == OK && w.reader.next == 4 && w.reader.wrong == 0 && w.reader.lost == 0);
    end_reader(&w.reader);
}

static void test_ready(void)
{
    Reader r = new_reader("ready");
    StreamWait wait = { .stream = r.stream, .wanted = WAIT_READ };

    log_numbers("ready", 0, 1);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    read_rest(&r, BUFFER_SIZE);
    CHECK(r.next == 1); /* the question took nothing */
    CHECK(stream_wait(&wait, 1, 0) == ERROR_TIME_LIMIT && !wait.ready);
    end_reader(&r);
}

static void test_two_paces(void)
{
    Reader fast = new_reader("pace"), slow = new_reader("pace");

    for (int i = 0; i < 500; i += 50) {
        log_numbers("pace", i, i + 50);
        read_rest(&fast, BUFFER_SIZE);
        CHECK(read_some(&slow, LOG_LINE_MAX + 1, 0) == OK);
    }
    CHECK(slow.next < 500);
    read_rest(&slow, LOG_LINE_MAX + 1);
    CHECK(fast.first == 0 && fast.next == 500 && fast.wrong == 0 && fast.lost == 0);
    CHECK(slow.first == 0 && slow.next == 500 && slow.wrong == 0 && slow.lost == 0);
    end_reader(&fast);
    end_reader(&slow);
}

static void test_behind(void)
{
    enum { MANY = 4000 }; /* over 90 KB */
    Reader r = new_reader("behind");
    StreamWait wait = { .stream = r.stream, .wanted = WAIT_READ };

    read_rest(&r, BUFFER_SIZE);
    log_numbers("behind", 0, MANY);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(read_some(&r, BUFFER_SIZE, 0) == ERROR_STREAM_LOST);
    read_rest(&r, BUFFER_SIZE);
    CHECK(r.lost == 1 && r.wrong == 0 && r.first > 100 && r.next == MANY);
    end_reader(&r);

    /* A new one begins at the oldest line, and has lost nothing. */
    Reader later = new_reader("behind");
    read_rest(&later, BUFFER_SIZE);
    CHECK(later.lost == 0 && later.wrong == 0 && later.first == r.first && later.next == MANY);
    end_reader(&later);
}

static void test_small_buffers(void)
{
    Reader r = new_reader("small");
    size_t length = 0, got = 0;

    read_rest(&r, BUFFER_SIZE);
    log_numbers("small", 10, 13); /* three lines of the same length, or almost */
    for (int i = 0; i < 2; i++) { /* it stays */
        CHECK(stream_read(r.stream, r.buffer, 10, &length, 0) == ERROR_STREAM_MESSAGE_TOO_LONG);
        CHECK(length > 10 && length <= LOG_LINE_MAX + 1);
    }
    CHECK(stream_read(r.stream, r.buffer, length - 1, &got, 0) == ERROR_STREAM_MESSAGE_TOO_LONG);
    CHECK(got == length);
    CHECK(read_some(&r, length, 0) == OK && r.next == 11);
    CHECK(read_some(&r, length + 5, 0) == OK && r.next == 12); /* ends in the next line */
    CHECK(read_some(&r, BUFFER_SIZE, 0) == OK && r.next == 13 && r.wrong == 0);
    end_reader(&r);
}

/* A line for each one that it reads, so there is always one more. */
static void echo(void *arg)
{
    Waiting *w = arg;

    for (int i = 0; i < ECHOES && w->result == OK; i++) {
        w->result = read_some(&w->reader, LOG_LINE_MAX + 1, SOON_MS);
        log_info("test", "echo %d", i);
    }
    atomic_store(&w->done, true);
}

static void test_echo(void)
{
    static Waiting w;

    w = (Waiting){ .reader = new_reader("echo") };
    read_rest(&w.reader, BUFFER_SIZE);
    log_info("test", "the first");
    CHECK(thread_create("echo", echo, &w, 8192, PRIORITY_NORMAL) != NULL);
    end_waiting(&w);
    CHECK(w.result == OK && w.reader.wrong == 0 && w.reader.lost == 0 && w.reader.first == 0);
    end_reader(&w.reader);
}

static void test_closing(void)
{
    static Waiting closed, stays;

    start_waiting(&closed, "closing", 1);
    start_waiting(&stays, "closing", 1);
    CHECK(stream_close(closed.reader.stream) == OK);
    end_waiting(&closed);
    CHECK(closed.result == ERROR_GONE);
    mem_free(closed.reader.buffer);

    CHECK(!atomic_load(&stays.done));
    log_numbers("closing", 0, 1); /* the other still hears of new lines */
    end_waiting(&stays);
    CHECK(stays.result == OK && stays.reader.next == 1);
    end_reader(&stays.reader);
}

/* The log's thread has nothing to send, and still wakes who reads. */
static void test_console_off(void)
{
    static Waiting w;

    log_set_console(false);
    log_numbers("off", 0, 1); /* without a reader */
    thread_sleep(20);
    start_waiting(&w, "off", 3);
    log_numbers("off", 1, 2);
    WAIT_SOON(w.reader.next == 2);
    thread_sleep(20);
    log_numbers("off", 2, 3);
    end_waiting(&w);
    log_set_console(true);
    CHECK(w.result == OK && w.reader.first == 0 && w.reader.next == 3 && w.reader.wrong == 0);
    end_reader(&w.reader);
}

/* ---- Writing. In a thread called "test", since its name goes in the lines ---- */

#define PIECE 4096 /* of a long text: what the module takes at once */

typedef struct {
    const char *text;
    size_t size, written;
    Error result;
    atomic_bool done;
} Writing;

static void write_text(void *arg)
{
    Writing *w = arg;
    Stream *stream;

    CHECK(stream_open("/dev/log", OPEN_WRITE, &stream, 0) == OK);
    w->result = stream_write(stream, w->text, w->size, &w->written, SOON_MS);
    CHECK(stream_close(stream) == OK);
    atomic_store(&w->done, true);
}

static void write_as(const char *name, Writing *w)
{
    CHECK(thread_create(name, write_text, w, 8192, PRIORITY_NORMAL) != NULL);
    WAIT_SOON(atomic_load(&w->done));
    CHECK(atomic_load(&w->done));
}

static void write_all(const char *text, size_t size)
{
    static Writing w;

    w = (Writing){ .text = text, .size = size };
    write_as("test", &w);
    CHECK(w.result == OK && w.written == size);
}

/* The next line, without its time, or NULL. */
static const char *next_line(Reader *r)
{
    size_t got = 0;

    if (stream_read(r->stream, r->buffer, LOG_LINE_MAX + 1, &got, 0) != OK)
        return NULL;
    r->buffer[got] = '\0';
    *strchr(r->buffer, '\n') = '\0'; /* only the first, if there are more */
    CHECK(strlen(r->buffer) == got - 1);
    return strchr(r->buffer, ' ') + 1;
}

static void check_next(Reader *r, const char *expected)
{
    const char *line = next_line(r);

    CHECK(line && strcmp(line, expected) == 0);
}

static void test_written_texts(void)
{
    static Writing w;
    Reader r = new_reader("none");

    read_rest(&r, BUFFER_SIZE);
    w = (Writing){ .text = "from a thread", .size = 13 };
    write_as("writer", &w);
    check_next(&r, "writer: from a thread");

    write_all("\n\n", 2);
    write_all("", 0);
    write_all(NULL, 0);
    CHECK(next_line(&r) == NULL);
    write_all("a\r\n", 3);
    check_next(&r, "test: a?");
    write_all("b\0c", 3);
    check_next(&r, "test: b?c");
    write_all("last\n", 5);
    check_next(&r, "test: last");
    CHECK(next_line(&r) == NULL);
    end_reader(&r);
}

static void test_long_line(void)
{
    enum { LENGTH = 10000 };
    char *text = mem_alloc(LENGTH);
    Reader r = new_reader("none");

    CHECK(text != NULL);
    memset(text, 'x', LENGTH);
    read_rest(&r, BUFFER_SIZE);
    write_all(text, LENGTH);
    const char *line = next_line(&r);
    CHECK(line && strlen(r.buffer) == LOG_LINE_MAX && strcmp(r.buffer + LOG_LINE_MAX - 4, "x...") == 0);
    CHECK(next_line(&r) == NULL);
    mem_free(text);
    end_reader(&r);
}

/* Fills size bytes with a line "<what> <number>", dots and a newline. */
static void fill_line(char *line, size_t size, const char *what, int number)
{
    memset(line, '.', size - 1);
    int length = snprintf(line, size, "%s %d", what, number);
    line[length] = '.'; /* in place of the zero */
    line[size - 1] = '\n';
}

/* 100 KB, while another thread reads. In four writes, so that the memory has all of each. */
static void test_long_text(void)
{
    enum { LENGTH = 80, LINES = 320, WRITES = 4 };
    static Waiting w;
    char *text = mem_alloc(LENGTH * LINES);

    CHECK(text != NULL);
    start_waiting(&w, "text", LINES * WRITES);
    for (int i = 0; i < WRITES; i++) {
        for (int line = 0; line < LINES; line++)
            fill_line(text + line * LENGTH, LENGTH, "text", i * LINES + line);
        write_all(text, LENGTH * LINES);
        WAIT_SOON(atomic_load(&w.reader.next) == (i + 1) * LINES);
    }
    end_waiting(&w);
    CHECK(w.result == OK && w.reader.first == 0 && w.reader.next == LINES * WRITES);
    CHECK(w.reader.wrong == 0 && w.reader.lost == 0);
    mem_free(text);
    end_reader(&w.reader);
}

/* A line ends one byte before the end of a piece, at it, or one after. No line is cut in two. */
static void test_ends_of_pieces(void)
{
    enum { LENGTH = 64, LINES = 80, LAST = PIECE / LENGTH - 1 };
    static char text[LENGTH * LINES + 1];

    for (int more = -1; more <= 1; more++) {
        Reader r = new_reader("edge");
        char *at = text;

        read_rest(&r, BUFFER_SIZE);
        r.all = r.wrong = 0;
        r.next = -1; /* the lines of the turn before were there */
        for (int line = 0; line < LINES; line++) {
            size_t length = (size_t)(LENGTH + (line == LAST ? more : 0));

            fill_line(at, length, "edge", line);
            at += length;
        }
        write_all(text, (size_t)(at - text));
        read_rest(&r, BUFFER_SIZE);
        CHECK(r.all == LINES && r.next == LINES && r.wrong == 0);
        end_reader(&r);
    }
}

static bool always(void)
{
    return true;
}

/* Between two pieces, as when its program is being stopped. */
static void test_stopped_write(void)
{
    static char text[3 * PIECE];
    Stream *stream;
    size_t written = 0;

    for (size_t i = 0; i < sizeof text; i += 64)
        fill_line(text + i, 64, "stopped", (int)(i / 64));
    CHECK(stream_open("/dev/log", OPEN_WRITE, &stream, 0) == OK);
    waits_set_stopped(always);
    CHECK(stream_write(stream, text, sizeof text, &written, FOREVER) == ERROR_STOPPED && written == PIECE);
    CHECK(stream_write(stream, text, PIECE, &written, FOREVER) == OK && written == PIECE);
    waits_set_stopped(NULL);
    CHECK(stream_write(stream, text, sizeof text, &written, FOREVER) == OK && written == sizeof text);
    CHECK(stream_close(stream) == OK);
}

void kernel_main(void)
{
    resolver_init();
    modules_init();
    test_opening();
    test_old_and_new();
    test_ready();
    test_two_paces();
    test_behind();
    test_small_buffers();
    test_echo();
    test_closing();
    test_console_off();
    test_written_texts();
    test_long_line();
    test_long_text();
    test_ends_of_pieces();
    test_stopped_write(); /* the last, since it takes away the function of process */
    test_end();
}
