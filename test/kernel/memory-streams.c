/* Streams in memory, pipes included, with a module that gives what the test creates. */
#include "memory-stream.h"

#include "platform_limits.h"
#include "resolver.h"
#include "resolver/waits.h"
#include "stream.h"
#include "test.h"

#define KB 1024
#define STACK 8192

/* ---- /dev/test/0 and the others: the module ---- */

#define PLACES 4

static Lock module_lock;
static Resource *created[PLACES];

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    int i = inside[0] - '0';

    (void)instance;
    (void)how;
    if (i < 0 || i >= PLACES)
        return ERROR_FILE_NOT_FOUND;
    lock(&module_lock);
    *resource = created[i];
    if (*resource)
        memory_stream_use(*resource);
    unlock(&module_lock);
    return *resource ? OK : ERROR_FILE_NOT_FOUND;
}

static Error create(int i, MemoryStreamOptions options)
{
    Resource *resource;
    Error e = memory_stream_create(&options, &resource);

    CHECK((e == OK) == (resource != NULL));
    lock(&module_lock);
    created[i] = resource;
    unlock(&module_lock);
    return e;
}

static void drop(int i)
{
    lock(&module_lock);
    Resource *resource = created[i];
    created[i] = NULL;
    unlock(&module_lock);
    if (resource)
        memory_stream_remove(resource);
}

/* ---- Help ---- */

static Stream *open_stream(int i, unsigned how)
{
    char path[] = "/dev/test/0";
    Stream *stream;

    path[sizeof path - 2] = (char)('0' + i);
    Error e = stream_open(path, how, &stream, FOREVER);
    CHECK(e == OK);
    if (e != OK)
        test_end();
    return stream;
}

static Stream *new_stream(MemoryStreamOptions options, unsigned how)
{
    CHECK(create(0, options) == OK);
    return open_stream(0, how);
}

static void end_stream(Stream *stream)
{
    drop(0);
    stream_close(stream);
}

static Error write_text(Stream *stream, const char *text)
{
    return stream_write(stream, text, strlen(text), NULL, 0);
}

static Error read_error(Stream *stream)
{
    char byte;

    return stream_read(stream, &byte, 1, NULL, 0);
}

static bool reads(Stream *stream, const char *text)
{
    char got[64];
    size_t size;

    return stream_read(stream, got, sizeof got, &size, 0) == OK && size == strlen(text) &&
           memcmp(got, text, size) == 0;
}

/* The same byte for a place in any stream of bytes, with a period that no ring has. */
static char byte_at(size_t place)
{
    return (char)(place % 251);
}

static void fill(char *memory, size_t place, size_t size)
{
    for (size_t i = 0; i < size; i++)
        memory[i] = byte_at(place + i);
}

static bool is_filled(const char *memory, size_t place, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if (memory[i] != byte_at(place + i))
            return false;
    return true;
}

/* A read or write in a thread of its own. The resolver asks whether it was stopped before each
 * sleep, which tells that it is about to wait. */
static atomic_int sleeps;

static bool count_sleep(void)
{
    atomic_fetch_add(&sleeps, 1);
    return false;
}

typedef struct {
    Stream *stream;
    const char *from; /* NULL: a read */
    char *to;
    size_t size, moved;
    Error error;
    atomic_bool over;
} Call;

static void run_call(void *arg)
{
    Call *c = arg;

    c->error = c->from ? stream_write(c->stream, c->from, c->size, &c->moved, FOREVER)
                       : stream_read(c->stream, c->to, c->size, &c->moved, FOREVER);
    atomic_store(&c->over, true);
}

static void start_waiting(Call *c)
{
    int before = atomic_load(&sleeps);

    atomic_store(&c->over, false);
    CHECK(thread_create("call", run_call, c, STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&sleeps) > before);
    CHECK(atomic_load(&sleeps) > before && !atomic_load(&c->over));
}

static Error finish_call(Call *c)
{
    WAIT_SOON(atomic_load(&c->over));
    CHECK(atomic_load(&c->over));
    if (!atomic_load(&c->over))
        test_end();
    return c->error;
}

static atomic_int threads_ended;

static void wait_threads(int count)
{
    WAIT_SOON(atomic_load(&threads_ended) == count);
    CHECK(atomic_load(&threads_ended) == count);
    if (atomic_load(&threads_ended) != count)
        test_end();
    atomic_store(&threads_ended, 0);
}

/* ---- Creating ---- */

static void test_options(void)
{
    static const MemoryStreamOptions wrong[] = {
        { .everyone = true, .pipe = true }, { .keep = true }, { .keep = true, .pipe = true },
        { .message = 101, .queue = 100 },   { .message = STREAM_QUEUE_SIZE + 1 },
        { .queue = 1024 * KB + 1 },         { .message = SIZE_MAX }, { .queue = SIZE_MAX },
    };
    static const MemoryStreamOptions right[] = {
        { 0 },
        { .pipe = true },
        { .everyone = true },
        { .everyone = true, .keep = true, .message = 1 },
        { .pipe = true, .message = 100, .queue = 100 },
        { .message = STREAM_QUEUE_SIZE },
        { .queue = 1024 * KB },
        { .queue = 1 },
    };

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(create(0, wrong[i]) == ERROR_BAD_REQUEST);
    for (size_t i = 0; i < sizeof right / sizeof right[0]; i++) {
        CHECK(create(0, right[i]) == OK);
        drop(0);
    }
}

static void test_default_queue(void)
{
    static char text[STREAM_QUEUE_SIZE + 1];
    size_t written;
    Stream *stream = new_stream((MemoryStreamOptions){ 0 }, OPEN_WRITE);

    CHECK(stream_write(stream, text, sizeof text, &written, 0) == ERROR_TIME_LIMIT);
    CHECK(written == STREAM_QUEUE_SIZE);
    end_stream(stream);
}

/* What is taken until less than MEMORY_KEPT_FREE would be left. */
static void test_no_memory(void)
{
    enum { MOST = 64 };
    static void *taken[MOST];
    size_t free = mem_free_size();
    int count = 0;

    if (free > MEMORY_KEPT_FREE + 512 * KB) {
        size_t each = (free - MEMORY_KEPT_FREE - 512 * KB) / MOST;

        while (count < MOST && (taken[count] = mem_alloc(each)))
            count++;
    }
    CHECK(count == MOST);
    CHECK(create(0, (MemoryStreamOptions){ .queue = 1024 * KB }) == ERROR_NO_MEMORY);
    CHECK(create(0, (MemoryStreamOptions){ .queue = 1 * KB }) == OK);
    drop(0);
    while (count > 0)
        mem_free(taken[--count]);
}

/* ---- The ring ---- */

static void test_bytes(void)
{
    enum { QUEUE = 13 };
    char text[QUEUE], got[QUEUE];
    size_t size, place = 0;
    Stream *stream = new_stream((MemoryStreamOptions){ .queue = QUEUE }, OPEN_WRITE);
    char sender[SENDER_SIZE] = "x";

    CHECK(read_error(stream) == ERROR_TIME_LIMIT);
    CHECK(stream_write(stream, NULL, 0, &size, 0) == OK && size == 0);
    CHECK(read_error(stream) == ERROR_TIME_LIMIT);
    /* Each size from each start in the ring. */
    for (int round = 0; round < QUEUE; round++)
        for (size_t length = 1; length <= QUEUE; length++) {
            fill(text, place, length);
            CHECK(stream_write(stream, text, length, &size, 0) == OK && size == length);
            CHECK(stream_read(stream, got, sizeof got, &size, 0) == OK && size == length);
            CHECK(is_filled(got, place, length));
            place += length;
            CHECK(stream_write(stream, "+", 1, NULL, 0) == OK && reads(stream, "+"));
        }
    CHECK(stream_write(stream, text, QUEUE, NULL, 0) == OK);
    CHECK(stream_write(stream, NULL, 0, NULL, 0) == OK); /* also when it is full */
    CHECK(stream_read(stream, got, 5, &size, 0) == OK && size == 5);
    CHECK(stream_write(stream, text, QUEUE, &size, 0) == ERROR_TIME_LIMIT && size == 5);
    CHECK(stream_read(stream, got, sizeof got, &size, 0) == OK && size == QUEUE);

    CHECK(stream_write_as(stream, "7", "a", 1, NULL, 0) == OK);
    CHECK(stream_read_from(stream, got, 1, NULL, sender, sizeof sender, 0) == OK && !sender[0]);
    end_stream(stream);
}

static void test_messages(void)
{
    enum { LARGEST = 40, QUEUE = 50 };
    char text[LARGEST + 1], got[LARGEST], sender[SENDER_SIZE], longest[SENDER_SIZE + 1];
    size_t size, place = 0;
    Stream *stream = new_stream((MemoryStreamOptions){ .message = LARGEST, .queue = QUEUE },
                                OPEN_WRITE);

    memset(longest, 's', SENDER_SIZE);
    longest[SENDER_SIZE] = '\0';
    CHECK(stream_write_as(stream, longest, "a", 1, &size, 0) == ERROR_BAD_REQUEST && size == 0);
    longest[SENDER_SIZE - 1] = '\0';
    for (int round = 0; round < 50; round++)
        for (size_t length = 0; length <= LARGEST; length++) {
            const char *from = longest + (place + length) % SENDER_SIZE;

            fill(text, place, length);
            CHECK(stream_write_as(stream, from, text, length, &size, 0) == OK && size == length);
            memset(sender, 'x', sizeof sender);
            CHECK(stream_read_from(stream, got, sizeof got, &size, sender, sizeof sender, 0) == OK);
            CHECK(size == length && is_filled(got, place, length) && strcmp(sender, from) == 0);
            place += length + 1;
        }
    CHECK(stream_write(stream, text, LARGEST + 1, &size, 0) == ERROR_BAD_REQUEST && size == 0);
    CHECK(read_error(stream) == ERROR_TIME_LIMIT);

    /* The largest, from the longest sender, always fits when it is empty. */
    CHECK(stream_write_as(stream, longest, text, LARGEST, NULL, 0) == OK);
    CHECK(stream_read_from(stream, got, LARGEST - 1, &size, sender, sizeof sender, 0) ==
          ERROR_STREAM_MESSAGE_TOO_LONG && size == LARGEST);
    CHECK(stream_read_from(stream, got, LARGEST, &size, sender, sizeof sender, 0) == OK);
    CHECK(size == LARGEST && strcmp(sender, longest) == 0);

    CHECK(stream_write_as(stream, "12", "a", 1, NULL, 0) == OK && write_text(stream, "") == OK);
    CHECK(stream_read_from(stream, got, 1, NULL, sender, sizeof sender, 0) == OK);
    CHECK(strcmp(sender, "12") == 0);
    CHECK(stream_read_from(stream, got, 1, &size, sender, sizeof sender, 0) == OK);
    CHECK(size == 0 && !sender[0]);
    end_stream(stream);
}

/* Ready to write means that the largest message fits. */
static void test_wait_for_room(void)
{
    enum { LARGEST = 100 };
    char text[LARGEST] = "";
    Stream *stream = new_stream((MemoryStreamOptions){ .message = LARGEST, .queue = LARGEST },
                                OPEN_WRITE);
    StreamWait wait = { stream, WAIT_WRITE, false };

    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(stream_write(stream, text, 1, NULL, 0) == OK);
    CHECK(stream_wait(&wait, 1, 0) == ERROR_TIME_LIMIT && !wait.ready);
    CHECK(stream_write(stream, text, 1, NULL, 0) == OK); /* a small one still fits */
    CHECK(reads(stream, (char[2]){ 0 }) == false);       /* one byte, a zero */
    CHECK(stream_wait(&wait, 1, 0) == ERROR_TIME_LIMIT);
    CHECK(stream_read(stream, text, 1, NULL, 0) == OK);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(stream_write(stream, text, LARGEST, NULL, 0) == OK);
    wait.wanted = WAIT_READ;
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    end_stream(stream);
}

/* ---- Everyone ---- */

/* The next number, whose sender is itself as text; or -1. */
static int take_number(Stream *stream)
{
    char sender[SENDER_SIZE], expected[SENDER_SIZE];
    int got;
    size_t size;

    if (stream_read_from(stream, &got, sizeof got, &size, sender, sizeof sender, 0) != OK)
        return -1;
    snprintf(expected, sizeof expected, "%d", got);
    return size == sizeof got && strcmp(sender, expected) == 0 ? got : -1;
}

static void write_number(Stream *stream, int number)
{
    char sender[SENDER_SIZE];

    snprintf(sender, sizeof sender, "%d", number);
    CHECK(stream_write_as(stream, sender, &number, sizeof number, NULL, 0) == OK);
}

static void test_everyone(void)
{
    MemoryStreamOptions options = { .everyone = true, .message = 4, .queue = 200 };

    for (int keep = 0; keep < 2; keep++) {
        options.keep = keep;
        Stream *writer = new_stream(options, OPEN_WRITE), *quick = open_stream(0, OPEN_READ),
               *slow = open_stream(0, OPEN_READ);

        for (int i = 0; i < 1000; i++) {
            write_number(writer, i);
            CHECK(take_number(quick) == i);
        }
        CHECK(read_error(quick) == ERROR_TIME_LIMIT);
        CHECK(read_error(slow) == ERROR_STREAM_LOST); /* once */
        int first = take_number(slow);
        CHECK(first > 960 && first < 999);
        for (int i = first + 1; i < 1000; i++)
            CHECK(take_number(slow) == i);
        CHECK(read_error(slow) == ERROR_TIME_LIMIT);

        Stream *late = open_stream(0, OPEN_READ);
        for (int i = first; keep && i < 1000; i++)
            CHECK(take_number(late) == i);
        CHECK(read_error(late) == ERROR_TIME_LIMIT);
        write_number(writer, 1000);
        CHECK(take_number(late) == 1000 && take_number(slow) == 1000);
        CHECK(read_error(writer) == ERROR_STREAM_LOST && take_number(writer) == first + 1);
        stream_close(quick);
        stream_close(slow);
        stream_close(late);
        end_stream(writer);
    }
}

static void test_everyone_bytes(void)
{
    MemoryStreamOptions options = { .everyone = true, .queue = 10 };
    Stream *writer = new_stream(options, OPEN_WRITE), *reader = open_stream(0, OPEN_READ);
    StreamWait wait = { writer, WAIT_WRITE, false };
    size_t written;

    CHECK(write_text(writer, "0123456789") == OK);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready); /* its writer never waits */
    CHECK(reads(reader, "0123456789") && write_text(writer, "abc") == OK);
    CHECK(reads(reader, "abc"));
    CHECK(write_text(writer, "defghij") == OK && write_text(writer, "klmn") == OK);
    CHECK(read_error(reader) == ERROR_STREAM_LOST && reads(reader, "efghijklmn"));
    CHECK(stream_write(writer, "0123456789x", 11, &written, 0) == ERROR_BAD_REQUEST);
    CHECK(written == 0 && read_error(reader) == ERROR_TIME_LIMIT);
    CHECK(stream_write(writer, NULL, 0, NULL, 0) == OK);
    stream_close(reader);
    end_stream(writer);
}

/* ---- One reader each ---- */

#define READERS 3
#define SHARED 3000

static atomic_uchar times[SHARED];
static atomic_int arrived;

static void read_shared(void *arg)
{
    Stream *stream = open_stream(0, OPEN_READ);

    (void)arg;
    while (atomic_load(&arrived) < SHARED) {
        int number;
        Error e = stream_read(stream, &number, sizeof number, NULL, 20);

        CHECK(e == OK || e == ERROR_TIME_LIMIT);
        if (e != OK)
            continue;
        CHECK(number >= 0 && number < SHARED && atomic_fetch_add(&times[number], 1) == 0);
        atomic_fetch_add(&arrived, 1);
    }
    stream_close(stream);
    atomic_fetch_add(&threads_ended, 1);
}

static void test_shared(void)
{
    Stream *writer = new_stream((MemoryStreamOptions){ .message = sizeof(int) }, OPEN_WRITE);

    for (int i = 0; i < READERS; i++)
        CHECK(thread_create("reader", read_shared, NULL, STACK, PRIORITY_NORMAL));
    for (int i = 0; i < SHARED; i++)
        CHECK(stream_write(writer, &i, sizeof i, NULL, FOREVER) == OK);
    wait_threads(READERS);
    CHECK(atomic_load(&arrived) == SHARED);
    end_stream(writer);
}

/* What is there waits for a reader, whoever comes and goes. */
static void test_not_pipe(void)
{
    Stream *stream = new_stream((MemoryStreamOptions){ .message = 10 }, OPEN_WRITE);

    CHECK(write_text(stream, "one") == OK);
    stream_close(stream);
    stream = open_stream(0, OPEN_READ);
    CHECK(reads(stream, "one") && read_error(stream) == ERROR_TIME_LIMIT);
    CHECK(write_text(stream, "x") == ERROR_FILE_READ_ONLY);
    stream_close(stream);
    stream = open_stream(0, OPEN_WRITE);
    CHECK(write_text(stream, "two") == OK && reads(stream, "two"));
    end_stream(stream);
}

/* ---- Pipes ---- */

static const MemoryStreamOptions pipe_options = { .pipe = true, .queue = 8 };

static void test_pipe_writer_first(void)
{
    Stream *writer = new_stream(pipe_options, OPEN_WRITE), *reader;
    StreamWait wait = { writer, WAIT_READ, false };
    size_t written;

    CHECK(read_error(writer) == ERROR_BAD_REQUEST);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready); /* its read would be an error */
    /* Nobody has read it yet: it fills, and then waits. */
    CHECK(stream_write(writer, "0123456789", 10, &written, 0) == ERROR_TIME_LIMIT && written == 8);
    stream_close(writer);

    /* What is left, the end, and another writer. */
    reader = open_stream(0, OPEN_READ);
    CHECK(reads(reader, "01234567"));
    CHECK(read_error(reader) == ERROR_STREAM_END && read_error(reader) == ERROR_STREAM_END);
    writer = open_stream(0, OPEN_WRITE);
    CHECK(read_error(reader) == ERROR_TIME_LIMIT);
    CHECK(write_text(writer, "more") == OK && reads(reader, "more"));

    /* The last reader leaves, and another comes. */
    stream_close(reader);
    wait = (StreamWait){ writer, WAIT_WRITE, false };
    CHECK(write_text(writer, "x") == ERROR_STREAM_NO_READER);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(stream_write(writer, NULL, 0, NULL, 0) == OK);
    reader = open_stream(0, OPEN_READ);
    CHECK(write_text(writer, "again") == OK && reads(reader, "again"));
    stream_close(reader);
    end_stream(writer);
}

static void test_pipe_reader_first(void)
{
    Stream *reader = new_stream(pipe_options, OPEN_READ), *writer, *other;
    char got[8], text[20] = "";
    Call read = { .stream = reader, .to = got, .size = sizeof got };

    /* Before the first writer it waits. */
    CHECK(read_error(reader) == ERROR_TIME_LIMIT);
    start_waiting(&read);
    writer = open_stream(0, OPEN_WRITE);
    other = open_stream(0, OPEN_WRITE);
    CHECK(write_text(writer, "a") == OK);
    CHECK(finish_call(&read) == OK && read.moved == 1);

    /* One of two writers leaves, and then the last, while it waits. */
    stream_close(other);
    CHECK(read_error(reader) == ERROR_TIME_LIMIT);
    start_waiting(&read);
    stream_close(writer);
    CHECK(finish_call(&read) == ERROR_STREAM_END && read.moved == 0);

    /* The last reader leaves while a writer waits for room. */
    writer = open_stream(0, OPEN_WRITE);
    other = open_stream(0, OPEN_READ);
    Call write = { .stream = writer, .from = text, .size = sizeof text };
    start_waiting(&write);
    stream_close(other);
    CHECK(!atomic_load(&write.over));
    stream_close(reader);
    CHECK(finish_call(&write) == ERROR_STREAM_NO_READER && write.moved == 8);
    end_stream(writer);
}

static void test_find_is_nobody(void)
{
    Stream *reader = new_stream(pipe_options, OPEN_READ);
    OpenResource *open;

    CHECK(resolver_open("/dev/test/0", OPEN_WRITE, &open) == OK);
    resolver_close(open);
    CHECK(read_error(reader) == ERROR_TIME_LIMIT); /* not the end: no writer came */
    end_stream(reader);
}

/* ---- Pieces and speed ---- */

typedef struct {
    size_t piece, total;
    bool only_speed; /* the bytes are neither made nor checked, which takes longer than the pipe */
} Work;

static void write_pipe(void *arg)
{
    const Work *work = arg;
    char *piece = mem_alloc(work->piece);
    Stream *writer = open_stream(0, OPEN_WRITE);

    for (size_t place = 0; place < work->total; place += work->piece) {
        if (!work->only_speed)
            fill(piece, place, work->piece);
        CHECK(stream_write(writer, piece, work->piece, NULL, FOREVER) == OK);
    }
    stream_close(writer);
    mem_free(piece);
    atomic_fetch_add(&threads_ended, 1);
}

/* Reads it to the end, and returns how long it took. */
static uint64_t run_pipe(MemoryStreamOptions options, Work work)
{
    char *piece = mem_alloc(work.piece);
    Stream *reader = new_stream(options, OPEN_READ);
    uint64_t start = time_now_us();
    size_t place = 0, size;
    Error e;

    CHECK(thread_create("writer", write_pipe, &work, STACK, PRIORITY_NORMAL));
    while ((e = stream_read(reader, piece, work.piece, &size, FOREVER)) == OK) {
        CHECK(work.only_speed || is_filled(piece, place, size));
        place += size;
    }
    uint64_t took = time_now_us() - start;
    CHECK(e == ERROR_STREAM_END && place == work.total);
    wait_threads(1);
    end_stream(reader);
    mem_free(piece);
    return took > 0 ? took : 1;
}

static void test_through(void)
{
    MemoryStreamOptions bytes = { .pipe = true, .queue = 4 * KB };
    MemoryStreamOptions messages = { .pipe = true, .message = 16, .queue = 4 * KB };
    char text[100];

    run_pipe(bytes, (Work){ .piece = 4 * KB, .total = 1024 * KB });
    run_pipe(messages, (Work){ .piece = 16, .total = 16 * 1000 });
    bytes.queue = 1000;
    run_pipe(bytes, (Work){ .piece = 4 * KB, .total = 256 * KB });

    bytes.queue = 4 * KB;
    uint64_t us = run_pipe(bytes, (Work){ 4 * KB, 4096 * KB, .only_speed = true });
    snprintf(text, sizeof text, "a pipe, 4 KB at once: %u KB/s\n",
             (unsigned)(4096 * 1000000ull / us));
    test_print(text);
    us = run_pipe(messages, (Work){ 16, 16 * 10000, .only_speed = true });
    snprintf(text, sizeof text, "messages of 16 bytes: %u per second\n",
             (unsigned)(10000 * 1000000ull / us));
    test_print(text);
}

#define PIECE (10 * KB)

static void write_piece(void *arg)
{
    char *piece = mem_alloc(PIECE);
    Stream *writer = open_stream(0, OPEN_WRITE);

    memset(piece, *(const char *)arg, PIECE);
    for (int i = 0; i < 10; i++)
        CHECK(stream_write(writer, piece, PIECE, NULL, FOREVER) == OK);
    stream_close(writer);
    mem_free(piece);
    atomic_fetch_add(&threads_ended, 1);
}

/* "no" is an error, and "lost" isn't kept. The counts show when it is asked. */
static Error check_text(void *owner, const void *message, size_t size, bool *keep)
{
    atomic_fetch_add((atomic_int *)owner, 1);
    *keep = !(size == 4 && memcmp(message, "lost", 4) == 0);
    return size == 2 && memcmp(message, "no", 2) == 0 ? ERROR_NOT_SUPPORTED : OK;
}

static void count_arrived(void *owner, const void *message, size_t size)
{
    Resource *resource = created[0];
    int *arrived = owner;

    CHECK(memory_stream_has(resource, message, size) && !memory_stream_is_empty(resource)); /* it is in already */
    ++*arrived;
}

static void test_arrived(void)
{
    int arrived = 0;
    char text[8];

    CHECK(create(0, (MemoryStreamOptions){ .arrived = count_arrived, .owner = &arrived }) == ERROR_BAD_REQUEST);
    Stream *stream = new_stream((MemoryStreamOptions){ .message = 4, .queue = 4, .arrived = count_arrived,
                                                       .owner = &arrived }, OPEN_WRITE);
    CHECK(memory_stream_is_empty(created[0]));
    CHECK(stream_write(stream, "abcde", 5, NULL, 0) == ERROR_BAD_REQUEST && arrived == 0);
    int written = 0;
    while (stream_write(stream, "abcd", 4, NULL, 0) == OK)
        written++;
    CHECK(written > 0 && arrived == written);
    while (stream_read(stream, text, sizeof text, NULL, 0) == OK)
        ;
    CHECK(memory_stream_is_empty(created[0]) && arrived == written);
    end_stream(stream);
}

static void test_checked(void)
{
    static atomic_int asked;
    char text[16];
    size_t size;

    CHECK(create(0, (MemoryStreamOptions){ .check = check_text, .owner = &asked }) == ERROR_BAD_REQUEST);
    Stream *stream = new_stream((MemoryStreamOptions){ .message = 16, .queue = 16, .check = check_text,
                                                       .owner = &asked }, OPEN_WRITE);
    CHECK(stream_write(stream, "lost", 4, &size, 0) == OK && size == 4);
    CHECK(stream_write(stream, "no", 2, &size, 0) == ERROR_NOT_SUPPORTED && size == 0);
    CHECK(atomic_load(&asked) == 2);
    CHECK(stream_read(stream, text, sizeof text, &size, 0) == ERROR_TIME_LIMIT);
    while (stream_write(stream, "yes", 3, NULL, 0) == OK)
        ;
    CHECK(stream_write(stream, "lost", 4, &size, 0) == OK && size == 4); /* it needs no room */
    int before = atomic_load(&asked);
    CHECK(stream_wait(&(StreamWait){ .stream = stream, .wanted = WAIT_WRITE }, 1, 0) == ERROR_TIME_LIMIT);
    CHECK(atomic_load(&asked) == before); /* a question isn't a message */
    CHECK(stream_read(stream, text, sizeof text, &size, 0) == OK && size == 3 && memcmp(text, "yes", 3) == 0);
    CHECK(stream_close(stream) == OK);
    drop(0);
}

static void test_no_mixing(void)
{
    char *piece = mem_alloc(PIECE);
    Stream *reader = new_stream((MemoryStreamOptions){ .queue = 4 * KB }, OPEN_READ);

    CHECK(thread_create("a", write_piece, "a", STACK, PRIORITY_NORMAL));
    CHECK(thread_create("b", write_piece, "b", STACK, PRIORITY_NORMAL));
    for (int i = 0; i < 20; i++) {
        size_t count = 0, size = 0;

        while (count < PIECE) {
            Error e = stream_read(reader, piece + count, PIECE - count, &size, 60000);

            CHECK(e == OK);
            if (e != OK)
                test_end();
            count += size;
        }
        CHECK(piece[0] == 'a' || piece[0] == 'b');
        CHECK(memcmp(piece, piece + 1, PIECE - 1) == 0); /* all the same */
    }
    wait_threads(2);
    end_stream(reader);
    mem_free(piece);
}

/* ---- Removing ---- */

static void test_removed(void)
{
    Stream *reader = new_stream(pipe_options, OPEN_READ), *writer = open_stream(0, OPEN_WRITE),
           *stream;
    char got[8];
    Call read = { .stream = reader, .to = got, .size = sizeof got };

    start_waiting(&read);
    drop(0);
    CHECK(stream_open("/dev/test/0", OPEN_READ, &stream, 0) == ERROR_FILE_NOT_FOUND);
    CHECK(!atomic_load(&read.over));
    CHECK(write_text(writer, "still") == OK);
    CHECK(finish_call(&read) == OK && read.moved == 5 && memcmp(got, "still", 5) == 0);
    stream_close(writer);
    CHECK(read_error(reader) == ERROR_STREAM_END);
    stream_close(reader);
}

/* The device goes away, and who had the pipe open couldn't leave it. */
static Place *test_device_gone(Place *place)
{
    Stream *reader = new_stream(pipe_options, OPEN_READ), *writer = open_stream(0, OPEN_WRITE);

    CHECK(write_text(writer, "kept") == OK);
    resolver_remove(place);
    CHECK(read_error(reader) == ERROR_GONE && write_text(writer, "x") == ERROR_GONE);
    stream_close(reader);
    stream_close(writer);
    place = resolver_add("test", open_test, NULL);
    CHECK(place);
    reader = open_stream(0, OPEN_READ);
    CHECK(reads(reader, "kept") && read_error(reader) == ERROR_STREAM_END);
    end_stream(reader);
    return place;
}

#define ROUNDS 1000

static void create_many(void *arg)
{
    int own = (int)(intptr_t)arg;

    for (int i = 0; i < ROUNDS; i++) {
        char path[] = "/dev/test/0";
        Stream *stream;

        CHECK(create(own, (MemoryStreamOptions){ .pipe = i % 2, .queue = 16 }) == OK);
        /* Another thread's, which may go away at any moment. */
        path[sizeof path - 2] = (char)('1' + (own + i) % 3);
        Error e = stream_open(path, OPEN_WRITE, &stream, 0);
        CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
        if (i % 3 == 0)
            drop(own);
        if (e == OK) {
            e = write_text(stream, "x");
            CHECK(e == OK || e == ERROR_TIME_LIMIT);
            stream_close(stream);
        }
        drop(own);
    }
    atomic_fetch_add(&threads_ended, 1);
}

static void test_many(void)
{
    for (intptr_t i = 1; i <= 3; i++)
        CHECK(thread_create("many", create_many, (void *)i, STACK, PRIORITY_NORMAL));
    wait_threads(3);
}

static void end_at_once(void *arg)
{
    (void)arg;
    atomic_fetch_add(&threads_ended, 1);
}

/* On the Nano the stack of a thread that ended is freed when the next one is created. So this
 * always leaves one, and the results of two calls can be compared. */
static size_t free_without_threads(void)
{
    CHECK(thread_create("last", end_at_once, NULL, STACK, PRIORITY_NORMAL));
    wait_threads(1);
    return mem_free_size();
}

void kernel_main(void)
{
    lock_init(&module_lock);
    resolver_init();
    Place *place = resolver_add("test", open_test, NULL);
    waits_set_stopped(count_sleep);
    test_options();
    size_t before = free_without_threads();
    test_default_queue();
    test_no_memory();
    test_bytes();
    test_messages();
    test_wait_for_room();
    test_everyone();
    test_everyone_bytes();
    test_shared();
    test_not_pipe();
    test_pipe_writer_first();
    test_pipe_reader_first();
    test_find_is_nobody();
    test_through();
    test_checked();
    test_arrived();
    test_no_mixing();
    test_removed();
    place = test_device_gone(place);
    test_many();
    size_t after = free_without_threads();
    for (int i = 0; i < 100 && after + KB <= before; i++) { /* some may not have ended yet */
        thread_sleep(10);
        after = free_without_threads();
    }
    CHECK(after + KB > before);
    resolver_remove(place);
    waits_set_stopped(NULL);
    test_end();
}
