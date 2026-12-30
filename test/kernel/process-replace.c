/* A program that turns into another. The programs are replace.c of test/programs/. */
#include "program-tests.h"

#include "block.h"
#include "process/locks.h"
#include "process/process_internal.h"
#include "stream.h"

#define PROGRAM "/tmp/replace.prog"
#define IN_A_ROW "1000"

#ifdef ESP_PLATFORM
#define PROGRAMS 200
#else
#define PROGRAMS 600
#endif

/* ThreadSanitizer delays the signal that stops a thread until it calls something. */
#ifdef __SANITIZE_THREAD__
#define STUCK ""
#else
#define STUCK "s"
#endif

/* ---- A file whose reads wait ---- */

static atomic_bool slow_waits;
static atomic_int slow_reads;

static Error slow_read_at(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    (void)resource;
    (void)position;
    atomic_fetch_add(&slow_reads, 1);
    while (atomic_load(&slow_waits))
        thread_sleep(1);
    memset(to, 'x', size);
    *got = size;
    return OK;
}

static Error slow_size(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = 256 * KB;
    return OK;
}

static Error open_slow(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource file = { .type = RESOURCE_FILE, .read_at = slow_read_at, .size = slow_size };

    (void)instance, (void)inside, (void)how;
    *resource = &file;
    return OK;
}

/* ---- Help ---- */

static void put_file(const char *path)
{
    Block *block;

    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    CHECK(block_write(block, 0, program, program_size, NULL) == OK && block_close(block) == OK);
}

static const char *path_of(int number, const char *inside)
{
    static char path[60];

    snprintf(path, sizeof path, "/proc/%d%s", number, inside);
    return path;
}

static Error change_pause(int number, DbAction action)
{
    return update(path_of(number, ""),
                  (DbChange[]){ { .action = action, .key = "pause", .value.type = DB_OBJECT }, { 0 } });
}

static bool info_is(int number, const char *key, const char *text)
{
    Database *db = open_db(path_of(number, "/info"), OPEN_READ);
    bool same = text_is(db, key, text);

    CHECK(db_close(db) == OK);
    return same;
}

static void write_pipe(void)
{
    Stream *pipe;

    CHECK(stream_open("/shared/pipe", OPEN_WRITE, &pipe, 0) == OK);
    CHECK(stream_write(pipe, "a", 1, NULL, 0) == OK && stream_close(pipe) == OK);
}

static void check_stopped(Started *s)
{
    wait_end(s);
    CHECK(s->end.reason == PROCESS_STOPPED);
    wait_programs(0);
}

/* ---- The tests ---- */

static void test_kept(void)
{
    Started s;
    Stream *pipe;
    char text[4] = "";
    ProcessInfo list[2];
    const ProcessSettings change = { .priority = PRIORITY_PROGRAM_LOW, .memory_limit = 64 * 1024 * KB };
    ProcessSettings settings;
    int waiting = logged_times(": waiting\n");

    put_text("/tmp/mapped", "mapped");
    CHECK(stream_open("/shared/pipe", OPEN_READ, &pipe, 0) == OK);
    start_program(&s, "k", "", "");
    Process *process = process_use(s.number);
    CHECK(process && process_change_settings(process, &change));
    /* Its child too. */
    WAIT_SOON(logged_times(": waiting\n") == waiting + 2 || atomic_load(&s.ended));
    if (atomic_load(&s.ended))
        check_worked("k", &s.end);
    CHECK(!atomic_load(&s.ended));

    CHECK(processes_list(list, 2) == 2 && list[0].parent == s.number && list[1].number == s.number);
    CHECK(strcmp(list[1].name, "other name") == 0 && info_is(s.number, "path", "/tmp/other name.prog"));
    CHECK(process && process_settings(process, &settings));
    CHECK(settings.priority == change.priority && settings.memory_limit == change.memory_limit);
    if (process)
        process_leave(process);
    CHECK(stream_read(pipe, text, sizeof text, NULL, 0) == OK && strcmp(text, "new") == 0);
    CHECK(stream_close(pipe) == OK);

    Database *saved = open_db("/tmp/saved.toml", OPEN_READ);
    CHECK(int_of(saved, "number") == 14 && db_close(saved) == OK);
    Block *block;
    CHECK(block_open("/tmp/mapped", OPEN_READ, &block) == OK);
    CHECK(block_read(block, 0, text, 1, NULL) == OK && text[0] == 'M' && block_close(block) == OK);

    CHECK(process_end(s.number) == OK); /* and its child ends with it */
    check_stopped(&s);
}

static void test_errors(void)
{
    ProcessEnd end;

    check_works("e", "", "");
    end = run_program("b", "", "");
    check_crashed(&end, "bad address 0x8 in call 45 (process_replace)");
    end = run_program("s", "", ""); /* it is read whole, and isn't a program */
    CHECK(end.reason == PROCESS_FINISHED && end.result == 3);
    end = run_program("x", "", "");
    check_crashed(&end, "write to 0x8");
    CHECK(logged_times(" other name (") == 1);
}

/* The parent hears only of the end of the last one. */
static void test_parent(void)
{
    const char *args[] = { "replace", "a", "3", NULL };
    char text[SIGNAL_SIZE] = "", expected[SIGNAL_SIZE];
    Started s;
    Stream *heard;
    int number = 0;

    start_waiting(&s, "w", "", "");
    CHECK(stream_open(path_of(s.number, "/signals"), OPEN_READ, &heard, 0) == OK);
    CHECK(process_start_from(s.number, &(ProcessDescription){ .path = PROGRAM, .args = args }, &number) == OK);
    CHECK(stream_read(heard, text, sizeof text, NULL, SOON_US / 1000) == OK);
    snprintf(expected, sizeof expected, "ended %d 7", number);
    CHECK(strcmp(text, expected) == 0);
    CHECK(stream_read(heard, text, sizeof text, NULL, 0) == ERROR_TIME_LIMIT);
    CHECK(stream_close(heard) == OK && process_end(s.number) == OK);
    check_stopped(&s);
}

static void test_threads(void)
{
    static const char *const ways[] = { "m", "o", "2", "m" STUCK, "o" STUCK, "2" STUCK };
    static const Process own = { .name = "own", .number = 77 };

    for (size_t i = 0; i < sizeof ways / sizeof ways[0]; i++) {
        OpenResource *open;
        bool died = false;

        CHECK(resolver_open("/tmp/mapped", OPEN_READ, &open) == OK); /* or its lock would be forgotten */
        ProcessEnd end = run_program("t", ways[i], "");
        CHECK(end.reason == PROCESS_FINISHED && end.result == 5);
        if (end.result != 5)
            log_error("test", "threads %s: line %d", ways[i], end.result);
        CHECK(resource_lock(&own, open, 0, &died) == OK && died && resource_unlock(open) == OK);
        resolver_close(open);
    }
}

static void test_signals(void)
{
    Started s;

    /* It opened its signals, but the next program hasn't. */
    start_waiting(&s, "l", "w", "");
    CHECK(process_tell(s.number, "stop") == OK);
    thread_sleep(50);
    CHECK(!atomic_load(&s.ended));
    write_pipe();
    check_stopped(&s);

    int waiting = logged_times(": waiting\n");
    start_waiting(&s, "l", "w", "");
    write_pipe();
    WAIT_SOON(logged_times(": waiting\n") == waiting + 2);
    CHECK(!atomic_load(&s.ended));
    CHECK(process_tell(s.number, "stop") == OK);
    check_stopped(&s);

    start_waiting(&s, "l", "o", "");
    CHECK(process_tell(s.number, "hello") == OK);
    write_pipe();
    wait_end(&s);
    check_worked("o", &s.end);
    wait_programs(0);
}

/* Paused before it turns into another: the new one doesn't begin until it continues. */
static void test_paused(void)
{
    Started s;

    start_waiting(&s, "l", "r", "");
    CHECK(change_pause(s.number, DB_SET) == OK);
    write_pipe();
    thread_sleep(50);
    CHECK(!atomic_load(&s.ended) && info_is(s.number, "state", "paused"));
    CHECK(change_pause(s.number, DB_REMOVE) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == 0);
    wait_programs(0);
}

static void test_ended_while_loading(void)
{
    Started s;

    atomic_store(&slow_waits, true);
    atomic_store(&slow_reads, 0);
    start_program(&s, "s", "", "");
    WAIT_SOON(atomic_load(&slow_reads) == 1);
    CHECK(process_end(s.number) == OK);
    atomic_store(&slow_waits, false);
    check_stopped(&s);
    CHECK(atomic_load(&slow_reads) == 1);
}

static void pause_shortly(int number)
{
    Process *process = process_use(number);

    if (!process)
        return;
    if (process_change_pause(process, true) == OK) {
        thread_sleep(1);
        Error e = process_change_pause(process, false);
        CHECK(e == OK || e == ERROR_GONE); /* it had just finished when the pause came */
    }
    process_leave(process);
}

/* Something happens to one that turns into another all the time. */
static void test_any_moment(void)
{
    unsigned random = 1;

    for (int i = 0; i < PROGRAMS; i++) {
        Started s;
        bool with_threads = i % 4 == 3;

        start_program(&s, with_threads ? "t" : "a", with_threads ? "2" : "20", "");
        random = random * 1103515245 + 12345;
        uint64_t end = time_now_us() + (random >> 16) % 5000;
        while (time_now_us() < end)
            ;
        switch (i % 3) {
        case 0:
            process_end(s.number);
            break;
        case 1:
            process_tell(s.number, "stop");
            break;
        case 2:
            pause_shortly(s.number);
        }
        wait_end(&s);
        CHECK(s.end.reason == PROCESS_STOPPED ? i % 3 != 2
              : s.end.reason == PROCESS_FINISHED && s.end.result == (with_threads ? 5 : 7));
    }
    wait_programs(0);
}

static void test_many(void)
{
    size_t before = settled_memory();
    ProcessEnd end = run_program("a", IN_A_ROW, "");

    CHECK(end.reason == PROCESS_FINISHED && end.result == 7);
    check_memory(before);
}

static void test_computer_stops(void)
{
    Started s;

    start_program(&s, "a", "1000000", "");
    thread_sleep(20);
    processes_end();
    CHECK(atomic_load(&s.ended) && s.end.reason == PROCESS_STOPPED);
}

void kernel_main(void)
{
    program_tests_init("replace");
    process_folder_init();
    processes_start_thread();
    CHECK(resolver_add("slow", open_slow, NULL));
    put_file(PROGRAM);
    put_file("/tmp/other name.prog");
    create_shared("pipe", "stream", "queue", NULL, 4096);

    test_kept();
    test_errors();
    test_parent();
    test_threads();
    size_t before = settled_memory();
    test_signals();
    test_paused();
    test_ended_while_loading();
    test_any_moment();
    check_memory(before);
    test_many();
    test_computer_stops();
    test_end();
}
