/* The table of what a program has open, and the calls for streams. */
#include "database-values.h"
#include "memory-cards.h"

#include "fs.h"
#include "log.h"
#include "memory-stream.h"
#include "platform_limits.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "resolver.h"
#include "stream.h"

#define KB 1024
#define QUEUE 64 /* of the streams of the test */
#define THREADS 4
#define ROUNDS 10000 /* of all of them */
#define SHARED_HANDLES 8

/* ---- /dev/test ---- */

static Resource *bytes, *messages, *queue; /* streams in memory; queue is a pipe */
static Values values = VALUES;

static Error read_nothing(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                          char *sender)
{
    (void)resource, (void)position, (void)to, (void)size, (void)got, (void)sender;
    return ERROR_STREAM_END;
}

static Error write_all(Resource *resource, const void *from, size_t size, size_t *written)
{
    (void)resource, (void)from;
    *written = size;
    return OK;
}

static Resource null = { .type = RESOURCE_STREAM, .read = read_nothing, .write = write_all };

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    const struct {
        const char *name;
        Resource *resource;
    } things[] = {
        { "bytes", bytes }, { "messages", messages }, { "pipe", queue }, { "null", &null },
        { "values", &values.resource },
    };

    (void)instance, (void)how;
    for (size_t i = 0; i < sizeof things / sizeof things[0]; i++)
        if (strcmp(things[i].name, inside) == 0) {
            *resource = things[i].resource;
            if (is_memory_stream(*resource))
                memory_stream_use(*resource);
            return OK;
        }
    return ERROR_FILE_NOT_FOUND;
}

static Stream *open_stream(const char *path, unsigned how)
{
    Stream *stream;
    Error e = stream_open(path, how, &stream, 0);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return stream;
}

static Error read_now(Stream *stream)
{
    char text[QUEUE];

    return stream_read(stream, text, sizeof text, NULL, 0);
}

/* ---- Programs ---- */

typedef struct {
    int number;
    ProcessEnd end;
    atomic_bool ended;
} Started;

static char *log_text;

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    Started *s = arg;

    (void)number;
    s->end = *end;
    atomic_store(&s->ended, true);
}

/* use-streams, with this letter. */
static void start_program(Started *s, const char *letter, const char *path, const char *more)
{
    static void *file;
    static size_t size;
    const char *args[] = { "use-streams", letter, path, more, NULL };

    if (!file)
        file = program_file("use-streams", &size);
    *s = (Started){ 0 };
    CodeStatus status = process_start_file("use-streams", file, size,
                                           &(ProcessArguments){ .args = args }, on_end, s, &s->number);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
}

static void wait_end(Started *s)
{
    WAIT_SOON(atomic_load(&s->ended));
    CHECK(atomic_load(&s->ended));
    WAIT_SOON(processes_list(NULL, 0) == 0);
}

static ProcessEnd run(const char *letter, const char *path, const char *more)
{
    Started s;

    start_program(&s, letter, path, more);
    wait_end(&s);
    return s.end;
}

/* The program's line in the log says what failed. */
static void check_works(const char *letter, const char *path)
{
    ProcessEnd end = run(letter, path, "");

    CHECK(end.reason == PROCESS_FINISHED && end.result == 0);
    if (end.result != 0)
        log_error("test", "use-streams.c:%d", end.result);
}

static int logged_times(const char *text)
{
    int times = 0;

    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    for (const char *at = log_text; (at = strstr(at, text)); at++)
        times++;
    return times;
}

/* Until it says that it waits. */
static void start_waiting(Started *s, const char *letter, const char *path, const char *more)
{
    int before = logged_times(" use-streams: waiting\n");

    start_program(s, letter, path, more);
    WAIT_SOON(logged_times(" use-streams: waiting\n") > before || atomic_load(&s->ended));
    CHECK(!atomic_load(&s->ended));
}

static void do_nothing(void *arg)
{
    (void)arg;
}

/* On the board, the memory of the threads that ended comes back only when another is created. */
static size_t free_memory(void)
{
    CHECK(thread_create("nothing", do_nothing, NULL, 4 * KB, PRIORITY_NORMAL));
    thread_sleep(2);
    return mem_free_size();
}

static size_t settled_memory(void)
{
    size_t free = 0;

    for (int same = 0; same < 10; same++) {
        size_t now = free_memory();

        if (now != free)
            same = 0;
        free = now;
    }
    return free;
}

static void check_memory(size_t before)
{
    size_t free;

    WAIT_SOON((free = free_memory()) >= before);
    CHECK(free >= before);
}

/* ---- handles.c alone, with threads of the kernel ---- */

static Process own = { .name = "own", .number = 77 };

static long add(const char *path, unsigned how)
{
    long handle = 0;

    CHECK(handle_add(&own, HANDLE_STREAM, open_stream(path, how), "", &handle) == OK && handle != 0);
    return handle;
}

static void test_table(void)
{
    enum { COUNT = 300 };
    static long handles[COUNT];
    void *open;

    for (int i = 0; i < COUNT; i++)
        handles[i] = add("/dev/test/null", OPEN_READ);
    for (int i = 0; i < COUNT; i++) {
        CHECK((handles[i] & 0xffff) == i);
        CHECK(handle_begin(&own, handles[i], HANDLE_STREAM, &open) == OK);
        handle_end(&own, handles[i]);
    }
    CHECK(handle_begin(&own, handles[7], HANDLE_BLOCK, &open) == ERROR_BAD_REQUEST);
    CHECK(handle_begin(&own, handles[7], HANDLE_DATABASE, &open) == ERROR_BAD_REQUEST);
    CHECK(handle_begin(&own, handles[7], HANDLE_KEYS, &open) == ERROR_BAD_REQUEST);

    /* The lowest free place is used first, and the old handle stays wrong. */
    CHECK(handle_close(&own, handles[7], HANDLE_DATABASE) == ERROR_BAD_REQUEST); /* still open */
    CHECK(handle_close(&own, handles[200], HANDLE_STREAM) == OK);
    CHECK(handle_close(&own, handles[7], HANDLE_STREAM) == OK);
    long again = add("/dev/test/null", OPEN_READ);
    CHECK((again & 0xffff) == 7 && again != handles[7]);
    CHECK(handle_begin(&own, handles[7], HANDLE_STREAM, &open) == ERROR_BAD_REQUEST);
    CHECK(handle_close(&own, handles[7], HANDLE_STREAM) == ERROR_BAD_REQUEST);
    CHECK((add("/dev/test/null", OPEN_READ) & 0xffff) == 200);

    handles_close_all(&own, false);
    CHECK(handle_begin(&own, again, HANDLE_STREAM, &open) == ERROR_BAD_REQUEST);
}

/* A full table, made by hand: so many streams would take too long. */
static void test_full_table(void)
{
    static Process full;
    enum { MOST = 0xffff };
    HandlePlace *places = mem_alloc(MOST * sizeof *places);
    Stream *stream = open_stream("/dev/test/null", OPEN_READ);
    long handle = 5;

    CHECK(places != NULL);
    for (int i = 0; i < MOST; i++)
        places[i] = (HandlePlace){ .shared = (Shared *)&full, .count = UINT16_MAX };
    full.handles.places = places;
    full.handles.size = MOST;
    CHECK(handle_add(&full, HANDLE_STREAM, stream, "", &handle) == ERROR_NO_MEMORY && handle == 5);
    places[MOST - 1] = (HandlePlace){ .count = UINT16_MAX - 1 };
    full.handles.first_free = 0;
    CHECK(handle_add(&full, HANDLE_STREAM, stream, "", &handle) == OK);
    CHECK((handle & 0xffffffff) == 0xfffffffe && handle != -1);
    CHECK(handle_close(&full, handle, HANDLE_STREAM) == OK);

    /* The count of a place goes around, without 0. */
    CHECK(handle_add(&full, HANDLE_STREAM, open_stream("/dev/test/null", OPEN_READ), "", &handle) == OK);
    CHECK(handle == (1 << 16 | (MOST - 1)));
    CHECK(handle_close(&full, handle, HANDLE_STREAM) == OK);
    mem_free(places);
}

typedef struct {
    long handle;
    bool holds; /* after the wait it goes on using it, until it is let go */
    atomic_bool begun, waited, let_go, over;
    Error error;
} Reader;

static void read_handle(void *arg)
{
    Reader *r = arg;
    void *stream;
    char text[4];

    CHECK(handle_begin(&own, r->handle, HANDLE_STREAM, &stream) == OK);
    atomic_store(&r->begun, true);
    r->error = stream_read(stream, text, sizeof text, NULL, FOREVER);
    atomic_store(&r->waited, true);
    while (r->holds && !atomic_load(&r->let_go))
        thread_sleep(1);
    handle_end(&own, r->handle);
    CHECK(!handle_was_closed());
    atomic_store(&r->over, true);
}

static void start_reader(Reader *r, long handle, bool holds)
{
    *r = (Reader){ .handle = handle, .holds = holds };
    CHECK(thread_create("reader", read_handle, r, 16 * KB, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&r->begun));
}

static void test_closed_while_waiting(void)
{
    static Reader readers[2], other;
    void *open;

    for (int i = 0; i < 20; i++) {
        long handle = add("/dev/test/bytes", OPEN_READ), second = add("/dev/test/bytes", OPEN_READ);

        start_reader(&readers[0], handle, false);
        start_reader(&readers[1], handle, false);
        start_reader(&other, second, false);
        thread_sleep(i % 3); /* it may close before the wait begins */
        CHECK(handle_close(&own, handle, HANDLE_STREAM) == OK);
        CHECK(handle_begin(&own, handle, HANDLE_STREAM, &open) == ERROR_BAD_REQUEST);
        for (int j = 0; j < 2; j++) {
            WAIT_SOON(atomic_load(&readers[j].over));
            CHECK(atomic_load(&readers[j].over) && readers[j].error == ERROR_STOPPED);
        }
        CHECK(!atomic_load(&other.waited)); /* another handle of the same */
        CHECK(handle_close(&own, second, HANDLE_STREAM) == OK);
        WAIT_SOON(atomic_load(&other.over));
        CHECK(atomic_load(&other.over) && other.error == ERROR_STOPPED);
    }
}

/* A pipe tells when its last writer has closed. */
static void test_last_user_closes(void)
{
    static Reader reader; /* of a stream opened to write, so its read is an error at once */
    Stream *end = open_stream("/dev/test/pipe", OPEN_READ);
    long handle = add("/dev/test/pipe", OPEN_WRITE);

    start_reader(&reader, handle, true);
    WAIT_SOON(atomic_load(&reader.waited));
    CHECK(reader.error == ERROR_BAD_REQUEST);
    CHECK(handle_close(&own, handle, HANDLE_STREAM) == OK);
    CHECK(read_now(end) == ERROR_TIME_LIMIT); /* still open */
    atomic_store(&reader.let_go, true);
    WAIT_SOON(atomic_load(&reader.over));
    CHECK(atomic_load(&reader.over) && read_now(end) == ERROR_STREAM_END);

    handle = add("/dev/test/pipe", OPEN_WRITE);
    CHECK(read_now(end) == ERROR_TIME_LIMIT);
    CHECK(handle_close(&own, handle, HANDLE_STREAM) == OK && read_now(end) == ERROR_STREAM_END);
    CHECK(stream_close(end) == OK);
}

static atomic_long shared_handles[SHARED_HANDLES];
static atomic_int threads_running, uses_done;

/* Each opens, uses and closes what the others do too. */
static void use_handles(void *arg)
{
    unsigned random = (unsigned)(uintptr_t)arg;
    void *stream;

    for (int i = 0; i < ROUNDS / THREADS; i++) {
        random = random * 1103515245 + 12345;
        atomic_long *place = &shared_handles[(random >> 16) % SHARED_HANDLES];
        long handle = atomic_load(place);

        if ((random >> 20) % 4 == 0) {
            long old = atomic_exchange(place, add("/dev/test/bytes", OPEN_WRITE));

            if (old)
                CHECK(handle_close(&own, old, HANDLE_STREAM) == OK);
        } else if (handle_begin(&own, handle, HANDLE_STREAM, &stream) == OK) {
            /* What is written may be taken by another, so the read may wait until the close. */
            Error e = (random >> 24) % 2 ? stream_write(stream, "abc", 3, NULL, 1)
                                         : stream_read(stream, (char[8]){ 0 }, 8, NULL, 1);
            CHECK(e == OK || e == ERROR_TIME_LIMIT || e == ERROR_STOPPED);
            handle_end(&own, handle);
            atomic_fetch_add(&uses_done, 1);
        }
    }
    atomic_fetch_sub(&threads_running, 1);
}

static void test_threads(void)
{
    atomic_store(&threads_running, THREADS);
    for (uintptr_t i = 0; i < THREADS; i++)
        CHECK(thread_create("user", use_handles, (void *)(i + 1), 16 * KB, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&threads_running) == 0);
    CHECK(atomic_load(&threads_running) == 0 && atomic_load(&uses_done) > ROUNDS / 4);
    handles_close_all(&own, false);
    Stream *stream = open_stream("/dev/test/bytes", OPEN_WRITE);
    read_now(stream);
    CHECK(read_now(stream) == ERROR_TIME_LIMIT);
    CHECK(stream_close(stream) == OK);
}

/* ---- The calls ---- */

static void test_calls(void)
{
    check_works("b", "/dev/test/bytes");
    check_works("0", "/dev/test/null");
    check_works("m", "/dev/test/messages");
    check_works("f", "/tmp/file");
    check_works("h", "/dev/test/bytes");
}

static void test_bad_addresses(void)
{
    static const struct {
        char letter;
        const char *call;
    } crashes[] = {
        { 'p', "6 (stream_open)" }, { 'o', "6 (stream_open)" }, { 'n', "6 (stream_open)" },
        { 'r', "8 (stream_read)" }, { 'R', "8 (stream_read)" }, { 'z', "8 (stream_read)" },
        { 'g', "8 (stream_read)" }, { 'f', "9 (stream_read_from)" }, { 't', "9 (stream_read_from)" },
        { 's', "9 (stream_read_from)" }, { 'G', "9 (stream_read_from)" }, { 'w', "10 (stream_write)" },
        { 'W', "10 (stream_write)" }, { 'm', "11 (stream_move)" },
    };
    char line[100];

    for (size_t i = 0; i < sizeof crashes / sizeof crashes[0]; i++) {
        const char *path = crashes[i].letter == 'm' ? "/tmp/file" : "/dev/test/bytes";
        Stream *stream = open_stream("/dev/test/bytes", OPEN_WRITE);

        CHECK(stream_write(stream, "abc", 3, NULL, 0) == OK);
        CHECK(run("c", path, (char[]){ crashes[i].letter, '\0' }).reason == PROCESS_CRASHED);
        snprintf(line, sizeof line, " in call %s\n", crashes[i].call);
        const char *last = logged_times(" crashed: bad address 0x") ? log_text : "";
        for (const char *next; (next = strstr(last + 1, " crashed: bad address 0x"));)
            last = next;
        CHECK(strstr(last, line));
        /* The stream goes on. */
        CHECK(read_now(stream) == OK && read_now(stream) == ERROR_TIME_LIMIT);
        CHECK(stream_write(stream, "x", 1, NULL, 0) == OK && read_now(stream) == OK);
        CHECK(stream_close(stream) == OK);
    }
}

static void test_stopped(void)
{
    static char data[QUEUE];
    Stream *stream = open_stream("/dev/test/bytes", OPEN_WRITE);
    Started s;

    start_waiting(&s, "r", "/dev/test/bytes", "");
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    CHECK(stream_write(stream, "abc", 3, NULL, 0) == OK && read_now(stream) == OK);

    /* A write that filled the stream, and has the turn. */
    start_waiting(&s, "w", "/dev/test/bytes", "");
    Error e = OK; /* it says that it waits just before it writes, so ours may still go in */
    WAIT_SOON((e = stream_write(stream, "x", 1, NULL, 20)) == ERROR_TIME_LIMIT);
    CHECK(e == ERROR_TIME_LIMIT);
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    while (read_now(stream) == OK)
        ;
    CHECK(stream_write(stream, data, sizeof data, NULL, 0) == OK && read_now(stream) == OK);
    CHECK(stream_close(stream) == OK);
}

static void test_gone(Place **place)
{
    Started readers[2];

    for (int i = 0; i < 2; i++)
        start_waiting(&readers[i], i ? "w" : "r", i ? "/dev/test/bytes" : "/dev/test/messages", "");
    resolver_remove(*place);
    for (int i = 0; i < 2; i++) {
        WAIT_SOON(atomic_load(&readers[i].ended));
        CHECK(readers[i].end.reason == PROCESS_FINISHED && readers[i].end.result == ERROR_GONE);
    }
    *place = resolver_add("test", open_test, NULL);
}

/* With 100 open, in each way of ending. */
static void test_left_open(void)
{
    static const char ways[] = "fecs";
    Stream *end = open_stream("/dev/test/pipe", OPEN_READ);

    read_now(end);
    run("o", "/dev/test/pipe", "f");
    size_t before = settled_memory();
    for (int i = 0; i < 12; i++) {
        char how[] = { ways[i % 4], '\0' };
        Started s;

        if (how[0] == 's') {
            start_waiting(&s, "o", "/dev/test/pipe", how);
            CHECK(read_now(end) == ERROR_TIME_LIMIT); /* its writers are there */
            CHECK(process_end(s.number) == OK);
        } else {
            start_program(&s, "o", "/dev/test/pipe", how);
        }
        wait_end(&s);
        CHECK(s.end.reason == (how[0] == 'c' ? PROCESS_CRASHED
                               : how[0] == 's' ? PROCESS_STOPPED : PROCESS_FINISHED));
        CHECK(s.end.reason != PROCESS_FINISHED || s.end.result == 0);
        CHECK(read_now(end) == ERROR_STREAM_END); /* all are closed */
    }
    check_memory(before);
    CHECK(stream_close(end) == OK);
}

static bool value_is(int64_t wanted)
{
    DbValue value;

    return db_memory_get(values.db, "a", &value) == OK && value.type == DB_INT && value.integer == wanted;
}

/* What was written to a database as text is saved only by a program that finishes. */
static void test_saved_at_the_end(void)
{
    static const char error[] = "): what it wrote couldn't be saved: ";
    Started s;

    fill(&values, "{\"a\": 1}");
    CHECK(run("s", "/dev/test/values", "fa = 2\n").result == 0 && value_is(2));
    CHECK(run("s", "/dev/test/values", "ea = 3\n").result == 0 && value_is(3));
    CHECK(run("s", "/dev/test/values", "ca = 4\n").reason == PROCESS_CRASHED && value_is(3));
    start_waiting(&s, "s", "/dev/test/values", "sa = 5\n");
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED && value_is(3) && logged_times(error) == 0);
    CHECK(run("s", "/dev/test/values", "fa = = 6\n").reason == PROCESS_FINISHED && value_is(3));
    CHECK(logged_times(error) == 1);
}

static void test_many_times(void)
{
    size_t before = settled_memory();
    uint64_t start = time_now_us();

    check_works("t", "/dev/test/null");
    log_info("test", "opened and closed many times in %u ms", (unsigned)((time_now_us() - start) / 1000));
    check_memory(before);
}

/* ---- The kernel's stack, on the board: a database in a file of a card, deep, saved as text ---- */

#ifdef ESP_PLATFORM
size_t code_kernel_stack_used(const Code *code); /* platform/nano/nano.h */

static void measure_stack(const char *path)
{
    Database *db;
    Started s;

    CHECK(stream_close(open_stream(path, OPEN_WRITE | OPEN_NEW)) == OK);
    CHECK(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    start_waiting(&s, "d", path, "");
    Process *process = process_use(s.number);
    CHECK(process != NULL);
    if (process) {
        size_t used = code_kernel_stack_used(process->code);

        log_info("test", "%s, deep: %u bytes of the kernel's stack", path, (unsigned)used);
        CHECK(used < 12 * KB);
        process_leave(process);
    }
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(db_close(db) == OK);
}
#else
static void measure_stack(const char *path)
{
    (void)path;
}
#endif

static void test_stack(void)
{
    Stream *stream;

    measure_stack("/tmp/deep.toml");
    drivers_start(drivers);
    fs_start();
    make_card(&cards[0], 4000, 1);
    put_in(&cards[0]);
    WAIT_SOON(fs_next(NULL) && stream_open("/sd/none", OPEN_READ, &stream, 0) == ERROR_FILE_NOT_FOUND);
    measure_stack("/sd/deep.toml");
    drivers_stop();
}

void kernel_main(void)
{
    log_text = mem_alloc(LOG_SIZE + 1);
    CHECK(log_text != NULL);
    processes_init();
    mem_free(program_file("answer", &(size_t){ 0 })); /* on the board it registers the resolver and /rom */
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    ramdisk_init();
    fs_init();
    CHECK(memory_stream_create(&(MemoryStreamOptions){ .queue = QUEUE }, &bytes) == OK);
    CHECK(memory_stream_create(&(MemoryStreamOptions){ .message = 32, .queue = 256 }, &messages) == OK);
    CHECK(memory_stream_create(&(MemoryStreamOptions){ .pipe = true, .queue = QUEUE }, &queue) == OK);
    fill(&values, "{}");
    Place *place = resolver_add("test", open_test, NULL);
    CHECK(place != NULL);

    test_table();
    test_full_table();
    test_closed_while_waiting();
    test_last_user_closes();
    test_threads();
    test_calls();
    test_bad_addresses();
    test_stopped();
    test_gone(&place);
    test_left_open();
    test_saved_at_the_end();
    test_many_times();
    test_stack();
    test_end();
}
