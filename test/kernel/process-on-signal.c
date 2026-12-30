/* process_on_signal: a function of the program runs when its signals get a message, and calls that wait end early.
 * The programs are on-signal.c of test/programs/. */
#include "program-tests.h"

#include "../programs/on-signal.h"
#include "block.h"
#include "copy-places.h"
#include "process/process_internal.h"
#include "stream.h"

#define FILE_SIZE (300 * KB) /* several pieces of a copy */

#ifdef ESP_PLATFORM
#define STORM 500
#define ENDS 200
#define RACES 50
#define DELAY 100 /* turns of an empty loop */
#else
#define STORM 5000
#define ENDS 200
#define RACES 300
#define DELAY 20
#endif

/* Whether this kernel has it. */
#if defined ESP_PLATFORM && !PROTECT_PROGRAMS
#define SUPPORTED false
#else
#define SUPPORTED true
#endif

/* ---- /dev/test: a file whose reads wait while the test says so, and opens that never finish ---- */

static atomic_bool hold;
static atomic_int reads, writes, opens, closes;

static Error read_file(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    (void)resource;
    atomic_fetch_add(&reads, 1);
    while (atomic_load(&hold))
        thread_sleep(1);
    *got = position >= FILE_SIZE ? 0 : size < FILE_SIZE - position ? size : (size_t)(FILE_SIZE - position);
    for (size_t i = 0; i < *got; i++)
        ((uint8_t *)to)[i] = byte_at((size_t)position + i, 1);
    return OK;
}

static Error write_file(Resource *resource, uint64_t position, const void *from, size_t size, size_t *written)
{
    (void)resource, (void)position, (void)from;
    atomic_fetch_add(&writes, 1);
    while (atomic_load(&hold))
        thread_sleep(1);
    *written = size;
    return OK;
}

static Error size_file(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = FILE_SIZE;
    return OK;
}

static Error never_opened(Resource *resource)
{
    (void)resource;
    return ERROR_NOTHING_NOW;
}

static void close_slow(Resource *resource)
{
    (void)resource;
    atomic_fetch_add(&closes, 1);
}

static Resource file = { .type = RESOURCE_FILE, .read_at = read_file, .write_at = write_file, .size = size_file };
static Resource slow = { .type = RESOURCE_STREAM, .opened = never_opened, .close = close_slow };
static Resource slow_database = { .type = RESOURCE_DATABASE, .opened = never_opened, .close = close_slow };

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance, (void)how;
    *resource = strcmp(inside, "file") == 0 ? &file : strcmp(inside, "slow") == 0 ? &slow : &slow_database;
    if (*resource != &file)
        atomic_fetch_add(&opens, 1);
    return OK;
}

/* ---- Help ---- */

static Seen *seen;

static void map_seen(void)
{
    Block *block;
    void *memory = NULL;

    create_shared("seen", "block", "size", NULL, sizeof(Seen));
    CHECK(block_open("/shared/seen", OPEN_WRITE, &block) == OK && block_map(block, &memory) == OK);
    if (!memory)
        test_end();
    seen = memory;
}

static void put_file(void)
{
    Block *block;

    CHECK(block_open("/tmp/on-signal.prog", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    CHECK(block_write(block, 0, program, program_size, NULL) == OK && block_close(block) == OK);
}

/* Until the program is at its first step. */
static void start_step(Started *s, const char *how, const char *path)
{
    memset(seen, 0, sizeof *seen);
    start_program(s, how, path, "");
    WAIT_SOON(atomic_load(&seen->step) >= 1 || atomic_load(&s->ended));
    if (atomic_load(&s->ended))
        check_worked(how, &s->end);
    CHECK(!atomic_load(&s->ended));
}

static void wait_worked(Started *s, const char *how)
{
    wait_end(s);
    check_worked(how, &s->end);
    wait_programs(0);
}

static void tell(const Started *s, const char *message)
{
    CHECK(process_tell(s->number, message) == OK);
}

static bool waits(const Started *s)
{
    Process *process = process_use(s->number);
    ThreadLook look = { .state = THREAD_RUNNING };

    if (!process)
        return false;
    if (process_thread_look(process, 1, &look) && look.waits_for)
        shared_leave(process, look.waits_for);
    process_leave(process);
    return look.state == THREAD_WAITING;
}

/* The main thread is in the call of this step: before the step it made no call since the last one. */
static void wait_step(const Started *s, int step)
{
    WAIT_SOON((atomic_load(&seen->step) == step && waits(s)) || atomic_load(&s->ended));
    CHECK(atomic_load(&seen->step) == step && !atomic_load(&s->ended));
}

static void wait_number(const atomic_int *number, int least)
{
    WAIT_SOON(atomic_load(number) >= least);
    CHECK(atomic_load(number) >= least);
}

/* ---- Calculating ---- */

static void test_calculation(void)
{
    Started s;

    start_step(&s, "c", "");
    tell(&s, "stop");
    wait_worked(&s, "c");

    start_step(&s, "l", "");
    for (int i = 1; i <= TIMES && !atomic_load(&s.ended); i++) {
        WAIT_SOON(atomic_load(&seen->step) == i || atomic_load(&s.ended));
        if (i < TIMES || !atomic_load(&s.ended))
            tell(&s, "stop");
    }
    wait_worked(&s, "l");
    CHECK(atomic_load(&seen->stops) == TIMES);

    start_step(&s, "b", "");
    for (int i = 1; i <= BURST; i++) {
        char text[8];

        snprintf(text, sizeof text, "%d", i);
        tell(&s, text);
    }
    wait_worked(&s, "b");
}

/* ---- Calls that wait ---- */

/* The programs of the next test leave it full. */
static void empty_full(void)
{
    static char text[PIPE_SIZE];
    Stream *pipe;

    CHECK(stream_open("/shared/full", OPEN_READ, &pipe, 0) == OK);
    while (stream_read(pipe, text, sizeof text, NULL, 0) == OK)
        ;
    CHECK(stream_close(pipe) == OK);
}

static void test_waits(void)
{
    Started s;

    start_step(&s, "w", "");
    for (int step = 1; step <= 14 && !atomic_load(&s.ended); step++) {
        wait_step(&s, step);
        tell(&s, "hello");
    }
    wait_worked(&s, "w");
    CHECK(atomic_load(&opens) == 4 && atomic_load(&closes) == 4);
    empty_full();

    start_step(&s, "t", "");
    for (int i = 0; i < STORM; i++) {
        process_tell(s.number, "hello");
        if (i % 20 == 0)
            thread_sleep(1); /* or most are lost: its signals are full */
    }
    WAIT_SOON(process_tell(s.number, "stop") == OK);
    wait_worked(&s, "t");
    empty_full();
}

/* The program writes in a pipe that this one reads. Returns how much it had, all in the right order. */
static size_t read_pipe(Stream *pipe, size_t from, size_t most)
{
    static char text[PIPE_SIZE];
    size_t all = 0, got;

    while (all < most && stream_read(pipe, text, sizeof text, &got, 0) == OK) {
        for (size_t i = 0; i < got; i++)
            CHECK(text[i] == (char)((from + all + i) % 251));
        all += got;
    }
    return all;
}

static void test_part(const char *how)
{
    Started s;
    Stream *pipe;

    CHECK(stream_open("/shared/full", OPEN_READ, &pipe, 0) == OK);
    start_step(&s, how, "");
    wait_step(&s, 1);
    size_t first = read_pipe(pipe, 0, PIPE_SIZE);
    CHECK(first == PIPE_SIZE);
    thread_sleep(20); /* more goes in; how much doesn't matter */
    tell(&s, "hello");
    wait_worked(&s, how);
    size_t all = first + read_pipe(pipe, first, PART_SIZE);
    CHECK(all < PART_SIZE);
    if (*how == 'p')
        CHECK(atomic_load(&seen->result) == (int)all);
    CHECK(stream_close(pipe) == OK);
}

static atomic_bool written;

static void write_first(void *arg)
{
    Block *block;

    (void)arg;
    CHECK(block_open("/dev/test/file", OPEN_WRITE, &block) == OK);
    CHECK(block_write(block, 0, "x", 1, NULL) == OK && block_close(block) == OK);
    atomic_store(&written, true);
}

static void test_file(void)
{
    Started s;

    atomic_store(&hold, true);
    CHECK(thread_create("writer", write_first, NULL, 16 * KB, PRIORITY_NORMAL));
    wait_number(&writes, 1);
    start_step(&s, "F", "/dev/test/file");
    wait_step(&s, 1);
    tell(&s, "hello");
    thread_sleep(50);
    CHECK(!atomic_load(&s.ended) && atomic_load(&seen->runs) == 0 && atomic_load(&writes) == 1);
    atomic_store(&hold, false);
    wait_worked(&s, "F");
    WAIT_SOON(atomic_load(&written));
    CHECK(atomic_load(&written));
}

static void test_own_signals(void)
{
    Started s;

    start_step(&s, "o", "");
    for (int i = 1; i <= TIMES && !atomic_load(&s.ended); i++) {
        wait_step(&s, i);
        tell(&s, "hello");
    }
    wait_worked(&s, "o");
}

static void test_further(void)
{
    Started s;
    Stream *pipe;

    CHECK(stream_open("/shared/empty", OPEN_WRITE, &pipe, 0) == OK);
    start_step(&s, "f", "");
    wait_number(&seen->further, 1);
    for (int i = 1; i <= 20; i++) {
        tell(&s, "hello");
        wait_number(&seen->messages, i);
    }
    CHECK(atomic_load(&seen->further) == 1);
    CHECK(stream_write(pipe, "x", 1, NULL, 0) == OK);
    wait_worked(&s, "f");
    CHECK(stream_close(pipe) == OK);
}

/* ---- Giving the function ---- */

static void test_giving(void)
{
    Started s;

    start_step(&s, "g", "");
    tell(&s, "a");
    atomic_store(&seen->go, 1);
    wait_number(&seen->step, 2);
    tell(&s, "b");
    atomic_store(&seen->go, 2);
    wait_worked(&s, "g");
}

/* ---- Copies ---- */

/* It is in the middle of the copy when the message comes. */
static void interrupt_copy(Started *s, const char *how, int step, const char *message)
{
    atomic_store(&hold, true);
    atomic_store(&reads, 0);
    start_step(s, how, "/dev/test/file");
    if (step > 1) {
        tell(s, message); /* the function makes the copy */
        wait_number(&seen->step, step);
    }
    wait_number(&reads, 1);
    tell(s, message);
    thread_sleep(20);
}

static void check_copied(bool copied)
{
    CHECK(is_there("/tmp", "copy") == copied && is_clean("/tmp"));
    if (copied) {
        CHECK(file_is("/tmp/copy", FILE_SIZE, 1));
        remove_name("/tmp", "copy");
    }
}

static void test_copies(void)
{
    Started s;

    interrupt_copy(&s, "k", 1, "ended 14 0");
    CHECK(atomic_load(&seen->runs) == 0);
    atomic_store(&hold, false);
    wait_worked(&s, "k");
    CHECK(atomic_load(&seen->result) == OK);
    check_copied(true);

    interrupt_copy(&s, "k", 1, "stop");
    CHECK(atomic_load(&seen->runs) == 0);
    atomic_store(&hold, false);
    wait_worked(&s, "k");
    CHECK(atomic_load(&seen->result) == ERROR_INTERRUPTED && atomic_load(&seen->stops) == 1);
    check_copied(false);

    interrupt_copy(&s, "i", 2, "stop");
    atomic_store(&hold, false);
    wait_worked(&s, "i");
    check_copied(true);

    interrupt_copy(&s, "K", 1, "stop");
    wait_number(&seen->stops, 1); /* the main thread isn't in the copy */
    atomic_store(&hold, false);
    wait_worked(&s, "K");
    CHECK(atomic_load(&seen->result) == OK);
    check_copied(true);
}

/* At any moment of the call, also before its job is on the list. */
static void test_copy_races(void)
{
    int interrupted = 0;

    make_file("/tmp/original", FILE_SIZE, 1);
    for (int i = 0; i < RACES; i++) {
        Started s;

        start_step(&s, i % 2 ? "m" : "k", "/tmp/original");
        for (volatile int delay = i * DELAY; delay > 0; delay--)
            ;
        tell(&s, "stop");
        wait_worked(&s, "k or m");
        Error e = (Error)atomic_load(&seen->result);
        CHECK(e == OK || e == ERROR_INTERRUPTED);
        interrupted += e == ERROR_INTERRUPTED;
        /* A move inside one device is only a change of name, which may still end well. */
        if (!is_there("/tmp", "original")) {
            CHECK(i % 2 == 1);
            CHECK(is_there("/tmp", "copy"));
            check_copied(true);
            make_file("/tmp/original", FILE_SIZE, 1);
        } else {
            CHECK(file_is("/tmp/original", FILE_SIZE, 1));
            check_copied(e == OK);
        }
    }
    log_info("test", "%d of %d copies were interrupted", interrupted, RACES);
    remove_name("/tmp", "original");
}

/* ---- Pausing, turning into another, and the end ---- */

static void change_pause(const Started *s, bool pause)
{
    Process *process = process_use(s->number);

    CHECK(process != NULL);
    if (process) {
        CHECK(process_change_pause(process, pause) == OK);
        process_leave(process);
    }
}

static void test_paused(void)
{
    Started s;

    start_step(&s, "c", "");
    change_pause(&s, true);
    tell(&s, "stop");
    thread_sleep(50);
    CHECK(atomic_load(&seen->runs) == 0 && !atomic_load(&s.ended));
    change_pause(&s, false); /* which also tells it "continue" */
    wait_end(&s);
    wait_programs(0);
    CHECK(s.end.reason == PROCESS_FINISHED && atomic_load(&seen->stops) == 1);
}

static void test_replaced(void)
{
    Started s;

    start_step(&s, "r", "");
    wait_number(&seen->step, 2);
    for (int i = 0; i < 20; i++) {
        tell(&s, "hello");
        thread_sleep(1);
    }
    CHECK(!atomic_load(&s.ended) && atomic_load(&seen->runs) == 0);
    tell(&s, "stop");
    wait_end(&s);
    wait_programs(0);
    CHECK(s.end.reason == PROCESS_STOPPED);
}

static void test_ended(void)
{
    size_t before = 0;

    for (int i = 0; i < ENDS; i++) {
        Started s;

        if (i == 1) /* the first may take memory that stays */
            before = settled_memory();
        start_step(&s, "e", "");
        for (int j = 0; j < i % 4; j++)
            tell(&s, "hello");
        if (i % 3 == 0)
            thread_sleep((uint32_t)(i % 5));
        CHECK(process_end(s.number) == OK);
        process_tell(s.number, "hello"); /* it may be gone */
        wait_end(&s);
        wait_programs(0);
        CHECK(s.end.reason == PROCESS_STOPPED);
    }
    check_memory(before);
}

void kernel_main(void)
{
    program_tests_init("on-signal");
    processes_start_thread();
    CHECK(resolver_add("test", open_test, NULL));
    put_file();
    map_seen();
    create_shared("empty", "stream", "queue", NULL, PIPE_SIZE);
    create_shared("full", "stream", "queue", NULL, PIPE_SIZE);
    create_shared("lock", "block", "size", NULL, 0);

    if (!SUPPORTED) {
        check_works("n", "", "");
        test_end();
    }
    test_calculation();
    test_waits();
    test_part("p");
    test_part("P");
    test_file();
    test_own_signals();
    test_further();
    test_giving();
    test_copies();
    test_copy_races();
    test_paused();
    test_replaced();
    test_ended();
    test_end();
}
