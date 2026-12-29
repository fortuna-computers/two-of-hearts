/* Programs that start with what their parent has open. The parent is a program that only sleeps: the test
 * opens, starts and closes in its name, as its calls would. */
#include "block.h"
#include "log.h"
#include "memory-stream.h"
#include "platform_limits.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "resolver.h"
#include "stream.h"
#include "test.h"

#define KB 1024
#define PROGRAM "/tmp/inherit.prog"
#define OUT "/tmp/out.txt"

/* ---- /dev/test ---- */

static Resource *bytes, *queue; /* streams in memory; queue is a pipe */

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance, (void)how;
    *resource = strcmp(inside, "pipe") == 0 ? queue : bytes;
    memory_stream_use(*resource);
    return OK;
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
    char text[64];

    return stream_read(stream, text, sizeof text, NULL, 0);
}

static bool file_is(const char *path, const char *text)
{
    char content[100] = "";
    size_t got = 0;
    Block *block;

    CHECK(block_open(path, OPEN_READ, &block) == OK);
    if (!block)
        return false;
    CHECK(block_read(block, 0, content, sizeof content - 1, &got) == OK && block_close(block) == OK);
    return got == strlen(text) && strcmp(content, text) == 0;
}

static void put_program(void)
{
    size_t size;
    void *file = program_file("inherit", &size);
    Block *block;

    CHECK(block_open(PROGRAM, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK && block);
    if (!block)
        test_end();
    CHECK(block_write(block, 0, file, size, NULL) == OK && block_close(block) == OK);
    mem_free(file);
}

/* ---- The log ---- */

static char *log_text;

static int logged_times(const char *text)
{
    int times = 0;

    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    for (const char *at = log_text; (at = strstr(at, text)); at++)
        times++;
    return times;
}

/* ---- The parent ---- */

static Process *parent;

static void start_parent(void)
{
    const char *args[] = { "inherit", "s", "", "", NULL };
    int number;

    CHECK(process_start_from(0, &(ProcessDescription){ .path = PROGRAM, .args = args }, &number) == OK);
    parent = process_use(number);
    CHECK(parent != NULL);
    if (!parent)
        test_end();
}

static long give(Stream *stream)
{
    long handle = 0;

    CHECK(handle_add(parent, HANDLE_STREAM, stream, "", &handle) == OK);
    return handle;
}

static long open_in_parent(const char *path, unsigned how)
{
    return give(open_stream(path, how));
}

static void close_in_parent(long handle)
{
    CHECK(handle_close(parent, handle, HANDLE_STREAM) == OK);
}

static int child; /* the last one started */

static Error start(const char *const args[4], const InheritedResource *resources, int count)
{
    const char *all[6] = { "inherit" };

    for (int i = 0; i < 4 && args[i]; i++)
        all[i + 1] = args[i];
    return process_start_from(parent->number,
                              &(ProcessDescription){ .path = PROGRAM, .args = all,
                                                     .resources = resources, .resource_count = count },
                              &child);
}

/* With one resource. */
static Error start_one(const char *how, const char *first, const char *second, const char *label,
                       long handle)
{
    return start((const char *const[4]){ how, first, second },
                 &(InheritedResource){ label, (Handle *)handle }, 1);
}

static void wait_children(void)
{
    WAIT_SOON(processes_list(NULL, 0) == 1);
    CHECK(processes_list(NULL, 0) == 1);
}

static bool is_running(int number)
{
    Process *process = process_use(number);

    if (process)
        process_leave(process);
    return process;
}

/* ---- Memory ---- */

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

/* ---- The tests ---- */

static void test_labels(void)
{
    long handle = open_in_parent("/dev/test/bytes", OPEN_WRITE);
    const InheritedResource two[] = { { "output", (Handle *)handle }, { "a stream", (Handle *)handle } };

    CHECK(start((const char *const[4]){ "l", "", "" }, two, 2) == OK);
    wait_children();
    CHECK(start_one("u", "/dev/test/bytes", "", "output", handle) == OK);
    wait_children();
    CHECK(start_one("w", "1234567890123456789012345678901", "x", "1234567890123456789012345678901",
                    handle) == OK); /* 31 bytes */
    wait_children();
    CHECK(start_one("w", "saída", "y", "saída", handle) == OK);
    wait_children();
    Stream *stream = open_stream("/dev/test/bytes", OPEN_READ);
    char text[4];
    size_t got;
    CHECK(stream_read(stream, text, sizeof text, &got, 0) == OK && got == 2 && memcmp(text, "xy", 2) == 0);
    CHECK(stream_close(stream) == OK);
    close_in_parent(handle);
}

/* The parent and two children, one after the other, on one file: "(date; ls) > out.txt". */
static void test_one_position(void)
{
    long out = open_in_parent(OUT, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY);
    void *stream;

    CHECK(handle_begin(parent, out, HANDLE_STREAM, &stream) == OK);
    CHECK(stream_write(stream, "parent ", 7, NULL, 0) == OK);
    CHECK(start_one("w", "output", "date ", "output", out) == OK);
    wait_children();
    CHECK(start_one("w", "output", "ls ", "output", out) == OK);
    wait_children();
    CHECK(stream_write(stream, "end", 3, NULL, 0) == OK);
    handle_end(parent, out);
    CHECK(file_is(OUT, "parent date ls end"));

    /* A child that crashes: the parent's goes on. */
    CHECK(start_one("c", "output", "!", "output", out) == OK);
    wait_children();
    CHECK(logged_times(" crashed: ") == 1);
    CHECK(handle_begin(parent, out, HANDLE_STREAM, &stream) == OK);
    CHECK(stream_write(stream, "?", 1, NULL, 0) == OK);
    handle_end(parent, out);
    close_in_parent(out);
    CHECK(file_is(OUT, "parent date ls end!?"));
}

/* All by the calls of programs, and each closes its own as soon as it has started the next. */
static void test_grandchild(void)
{
    const char *args[] = { "inherit", "o", OUT, "inherit", "g", "inherit", "w", "output", "deep", NULL };
    int number;

    CHECK(process_start_from(0, &(ProcessDescription){ .path = PROGRAM, .args = args }, &number) == OK);
    wait_children();
    CHECK(file_is(OUT, "deep"));
}

/* "a | b" */
static void test_pipe(void)
{
    long to = open_in_parent("/dev/test/pipe", OPEN_WRITE);
    long from = open_in_parent("/dev/test/pipe", OPEN_READ);

    CHECK(start_one("a", "", "", "output", to) == OK);
    int a = child;
    CHECK(start_one("b", "", "", "input", from) == OK);
    int b = child;
    close_in_parent(from);
    WAIT_SOON(!is_running(a));
    thread_sleep(100);
    CHECK(!is_running(a) && is_running(b)); /* the parent hasn't closed its end */
    CHECK(logged_times(" inherit: all came\n") == 0);
    close_in_parent(to);
    wait_children();
    CHECK(logged_times(" inherit: all came\n") == 1);

    /* The other order: the parent closes first. */
    to = open_in_parent("/dev/test/pipe", OPEN_WRITE);
    from = open_in_parent("/dev/test/pipe", OPEN_READ);
    CHECK(start_one("b", "", "", "input", from) == OK && start_one("a", "", "", "output", to) == OK);
    close_in_parent(to);
    close_in_parent(from);
    wait_children();
    CHECK(logged_times(" inherit: all came\n") == 2);
}

static void check_refused(const char *label, long handle)
{
    child = -1;
    CHECK(start_one("w", "output", "x", label, handle) == ERROR_BAD_REQUEST && child == -1);
}

static void test_refused(void)
{
    static InheritedResource many[INHERITED_MOST + 1];
    static char labels[INHERITED_MOST + 1][8];
    static int thing;
    const char *const args[4] = { "w", "7", "x" };
    Stream *end = open_stream("/dev/test/pipe", OPEN_READ);
    long to = open_in_parent("/dev/test/pipe", OPEN_WRITE), closed = open_in_parent(OUT, OPEN_READ), keys;
    size_t before = settled_memory();

    close_in_parent(closed);
    check_refused("output", 0);
    check_refused("output", -1);
    check_refused("output", closed);
    check_refused("", to);
    check_refused(NULL, to);
    check_refused("12345678901234567890123456789012", to);
    check_refused("\xff", to);
    const InheritedResource twice[] = { { "a", (Handle *)to }, { "b", (Handle *)to }, { "a", (Handle *)to } };
    CHECK(start(args, twice, 3) == ERROR_BAD_REQUEST);
    CHECK(start(args, twice, -1) == ERROR_BAD_REQUEST);
    CHECK(start(args, NULL, 1) == ERROR_BAD_REQUEST);

    CHECK(handle_add(parent, HANDLE_KEYS, &thing, "", &keys) == OK);
    check_refused("output", keys);
    HandlePlace *place = &parent->handles.places[keys & 0xffff]; /* closed by hand: there are no keys yet */
    mem_free(place->shared);
    place->shared = NULL;
    parent->handles.first_free = 0;

    for (int i = 0; i <= INHERITED_MOST; i++) {
        snprintf(labels[i], sizeof labels[i], "%d", i);
        many[i] = (InheritedResource){ labels[i], (Handle *)to };
    }
    CHECK(start(args, many, INHERITED_MOST + 1) == ERROR_BAD_REQUEST);
    CHECK(start(args, many, INHERITED_MOST) == OK);
    wait_children();
    CHECK(read_now(end) == OK && read_now(end) == ERROR_TIME_LIMIT); /* its "x"; the parent is a writer yet */

    /* The program can't start, once what it would get is held. */
    const char *none[] = { "none", NULL };
    CHECK(process_start_from(parent->number,
                             &(ProcessDescription){ .path = "/tmp/none", .args = none, .resources = many,
                                                    .resource_count = 10 },
                             &child) == ERROR_FILE_NOT_FOUND);
    CHECK(process_start_from(parent->number,
                             &(ProcessDescription){ .path = OUT, .args = none, .resources = many,
                                                    .resource_count = 10 },
                             &child) == ERROR_NOT_A_PROGRAM);
    CHECK(process_start_from(0,
                             &(ProcessDescription){ .path = PROGRAM, .args = none, .resources = many,
                                                    .resource_count = 1 },
                             &child) == ERROR_BAD_REQUEST);
    check_memory(before);
    close_in_parent(to);
    CHECK(read_now(end) == ERROR_STREAM_END); /* nobody else has it */
    CHECK(stream_close(end) == OK);
}

static long to_close;
static unsigned close_after_us;
static atomic_bool closed;

static void close_soon(void *arg)
{
    uint64_t end = time_now_us() + close_after_us;

    (void)arg;
    while (time_now_us() < end)
        ;
    CHECK(handle_close(parent, to_close, HANDLE_STREAM) == OK);
    atomic_store(&closed, true);
}

/* The parent closes in another thread while it starts the program, which has it all or doesn't start. */
static void test_closed_meanwhile(void)
{
    Stream *end = open_stream("/dev/test/pipe", OPEN_READ);
    unsigned time = 1;
    int started = 0;

    for (int i = 0; i < 100; i++) {
        to_close = open_in_parent("/dev/test/pipe", OPEN_WRITE);
        time = time * 1103515245 + 12345;
        close_after_us = (time >> 16) % 300;
        atomic_store(&closed, false);
        CHECK(thread_create("closer", close_soon, NULL, 16 * KB, PRIORITY_NORMAL));
        for (uint64_t end = time_now_us() + (time >> 8) % 300; time_now_us() < end;)
            ; /* so that either may come first */
        Error e = start_one("w", "output", "x", "output", to_close);
        CHECK(e == OK || e == ERROR_BAD_REQUEST);
        started += e == OK;
        WAIT_SOON(atomic_load(&closed));
        wait_children();
        if (e == OK)
            CHECK(read_now(end) == OK);
        CHECK(read_now(end) == ERROR_STREAM_END);
    }
    log_info("test", "%d of 100 started", started);
    CHECK(stream_close(end) == OK);
}

static void test_bad_addresses(void)
{
    long handle = open_in_parent("/dev/test/bytes", OPEN_WRITE);

    CHECK(start_one("x", "l", "", "output", handle) == OK);
    wait_children();
    CHECK(start_one("x", "s", "", "output", handle) == OK);
    wait_children();
    CHECK(logged_times(" in call 13 (get_inherited)\n") == 2);
    close_in_parent(handle);
}

/* The parent is stopped: what it had goes on in the child, and it can start nothing more. */
static void test_parent_ends(void)
{
    Stream *end = open_stream("/dev/test/pipe", OPEN_READ);
    long to = open_in_parent("/dev/test/pipe", OPEN_WRITE);

    CHECK(start_one("s", "", "", "output", to) == OK);
    CHECK(process_end(parent->number) == OK);
    wait_children(); /* now it is the only one */
    CHECK(read_now(end) == ERROR_TIME_LIMIT);
    CHECK(start_one("s", "", "", "output", to) == ERROR_STOPPED);
    CHECK(process_end(child) == OK);
    WAIT_SOON(processes_list(NULL, 0) == 0);
    CHECK(read_now(end) == ERROR_STREAM_END);
    CHECK(stream_close(end) == OK);
    process_leave(parent);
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
    CHECK(memory_stream_create(&(MemoryStreamOptions){ .queue = 64 }, &bytes) == OK);
    CHECK(memory_stream_create(&(MemoryStreamOptions){ .pipe = true, .queue = 4 * KB }, &queue) == OK);
    CHECK(resolver_add("test", open_test, NULL));
    put_program();
    start_parent();

    test_labels();
    test_one_position();
    test_grandchild();
    test_pipe();
    test_refused();
    test_closed_meanwhile();
    test_bad_addresses();
    test_parent_ends();
    CHECK(logged_times(" inherit: failed in line ") == 0);
    test_end();
}
