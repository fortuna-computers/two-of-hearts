/* The calls res_wait and res_flush, with use-waits.c of test/programs. */
#include "program-tests.h"

#include "memory-stream.h"
#include "process/process_internal.h"
#include "stream.h"

#define COUNT 3
#define QUEUE 64 /* use-waits.c has it too */
#define PATH "/dev/test/0"

static Resource *streams[COUNT];

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance, (void)how;
    if (inside[0] < '0' || inside[0] >= '0' + COUNT)
        return ERROR_FILE_NOT_FOUND;
    *resource = streams[inside[0] - '0'];
    memory_stream_use(*resource);
    return OK;
}

static void create_streams(void)
{
    for (int i = 0; i < COUNT; i++)
        CHECK(memory_stream_create(&(MemoryStreamOptions){ .queue = QUEUE }, &streams[i]) == OK);
}

static Stream *open_stream(const char *path)
{
    Stream *stream;

    CHECK(stream_open(path, OPEN_WRITE, &stream, 0) == OK);
    return stream;
}

static void test_calls(void)
{
    size_t before;

    put_text("/tmp/empty", "");
    check_works("s", PATH, "");
    before = settled_memory();
    check_works("s", PATH, "");
    check_works("l", PATH, "");
    check_works("t", "/tmp/empty", "");
    check_memory(before);
    check_works("f", "/tmp/values.toml", "");
}

static void test_bad_addresses(void)
{
    static const char *const crashes[][2] = {
        { "w", " in call 36 (res_wait)" }, { "c", " in call 36 (res_wait)" },
        { "f", " in call 37 (res_flush)" }, { "l", " in call 38 (res_lock)" },
    };

    for (size_t i = 0; i < sizeof crashes / sizeof crashes[0]; i++) {
        ProcessEnd end = run_program("c", PATH, crashes[i][0]);

        check_crashed(&end, crashes[i][1]);
    }
}

/* The program sleeps, and something comes from outside. */
static void test_woken(Place **place)
{
    Stream *second = open_stream("/dev/test/1");
    Started s;
    char byte;

    start_waiting(&s, "w", PATH, "");
    CHECK(stream_write(second, "x", 1, NULL, 0) == OK);
    wait_end(&s);
    wait_programs(0);
    CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == 1);
    CHECK(stream_read(second, &byte, 1, NULL, 0) == OK && stream_close(second) == OK);

    start_waiting(&s, "w", PATH, "");
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    wait_programs(0);
    CHECK(s.end.reason == PROCESS_STOPPED);

    /* All are ready, to say that they are gone. */
    start_waiting(&s, "w", PATH, "");
    resolver_remove(*place);
    wait_end(&s);
    wait_programs(0);
    CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == -ERROR_GONE);
    create_streams();
    *place = resolver_add("test", open_test, NULL);
}

/* ---- One of the handles is closed: with threads of the kernel, since a program has only one ---- */

static Process own = { .name = "own", .number = 77 };

typedef struct {
    long handles[COUNT];
    Error error;
    atomic_bool begun, over;
} Waiting;

static void wait_for_all(void *arg)
{
    Waiting *w = arg;
    StreamWait waits[COUNT];
    HandleType type;
    void *open;

    for (int i = 0; i < COUNT; i++) {
        CHECK(handle_begin_any(&own, w->handles[i], &type, &open) == OK && type == HANDLE_STREAM);
        waits[i] = (StreamWait){ .stream = open, .wanted = WAIT_READ };
    }
    atomic_store(&w->begun, true);
    w->error = stream_wait(waits, COUNT, FOREVER);
    for (int i = 0; i < COUNT; i++)
        handle_end(&own, w->handles[i]);
    CHECK(!handle_was_closed());
    atomic_store(&w->over, true);
}

static void test_closed(void)
{
    static Waiting waiting;

    for (int round = 0; round < 12; round++) {
        waiting = (Waiting){ 0 };
        for (int i = 0; i < COUNT; i++)
            CHECK(handle_add(&own, HANDLE_STREAM, open_stream((char[]){ "/dev/test/0" }), "",
                             &waiting.handles[i]) == OK);
        CHECK(thread_create("waiting", wait_for_all, &waiting, 16 * KB, PRIORITY_NORMAL));
        WAIT_SOON(atomic_load(&waiting.begun));
        thread_sleep(round % 2); /* it may close before the wait begins */
        CHECK(!atomic_load(&waiting.over));
        CHECK(handle_close(&own, waiting.handles[round % COUNT], HANDLE_STREAM) == OK);
        WAIT_SOON(atomic_load(&waiting.over));
        CHECK(atomic_load(&waiting.over) && waiting.error == ERROR_STOPPED);
        handles_close_all(&own, false);
    }
}

void kernel_main(void)
{
    program_tests_init("use-waits");
    create_streams();
    Place *place = resolver_add("test", open_test, NULL);
    CHECK(place != NULL);

    test_calls();
    test_bad_addresses();
    test_woken(&place);
    test_closed();
    test_end();
}
