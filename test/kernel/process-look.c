/* What kshell sees of a program: process_details, process_open_thing, process_thread_details and
 * process_thread_lock. After a crash: test/pc/look-crash.c. */
#include "look-tests.h"

#include "block.h"
#include "memory-stream.h"
#include "process/locks.h"
#include "stream.h"

#define STREAMS 3 /* use-waits.c has it too */

static void end(Started *s)
{
    CHECK(process_end(s->number) == OK);
    wait_end(s);
}

static void send_byte(void)
{
    Stream *pipe;

    CHECK(stream_open(PIPE_PATH, OPEN_WRITE, &pipe, 0) == OK);
    CHECK(stream_write(pipe, "a", 1, NULL, 0) == OK && stream_close(pipe) == OK);
}

/* ---- Waits ---- */

static Resource *streams[STREAMS];

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance, (void)how;
    if (inside[0] < '0' || inside[0] >= '0' + STREAMS)
        return ERROR_FILE_NOT_FOUND;
    *resource = streams[inside[0] - '0'];
    memory_stream_use(*resource);
    return OK;
}

/* A wait that goes on keeps its start. */
static void check_since(int number, int thread)
{
    uint64_t before = time_now_us(), since_us = thread_of(number, thread).since_us;

    CHECK(since_us > 0 && since_us <= before);
    thread_sleep(100);
    CHECK(thread_of(number, thread).since_us == since_us && time_now_us() - since_us >= 100000);
}

static void test_waits(void)
{
    ProcessThreadDetails details;
    Started s;

    use_program("use-threads");
    start_waiting(&s, "l", FILE_PATH, "");
    WAIT_SOON(waits_for(s.number, 2, THREAD_WAITS_THING, PIPE_PATH));
    details = thread_of(s.number, 2);
    CHECK(details.wait == THREAD_WAITS_THING && details.more == 0 && details.holder == 0);
    CHECK(details.has_position && details.position.position > 0 && details.position.position < program_size);
    CHECK(!details.position.library[0]);
    check_since(s.number, 2);
    CHECK(waits_for(s.number, 3, THREAD_WAITS_NOT, "")); /* it calculates */

    send_byte();
    WAIT_SOON(process_thread_details(s.number, 2, &details) == LOOK_NONE);
    CHECK(process_thread_details(s.number, 2, &details) == LOOK_NONE);
    /* The main thread slept for 1 ms many times, and now for ever. */
    uint64_t now = time_now_us();
    WAIT_SOON(thread_of(s.number, 1).wait == THREAD_WAITS_TIME && time_now_us() - now > 100000);
    CHECK(waits_for(s.number, 1, THREAD_WAITS_TIME, ""));
    check_since(s.number, 1);

    /* In its own instructions the place is known only while it is paused. */
    processes_pause();
    WAIT_SOON(thread_of(s.number, 3).has_position);
    CHECK(thread_of(s.number, 3).has_position && thread_of(s.number, 3).position.position < program_size);
    processes_resume();
    end(&s);

    for (int i = 0; i < STREAMS; i++)
        CHECK(memory_stream_create(&(MemoryStreamOptions){ .queue = 64 }, &streams[i]) == OK);
    resolver_add("test", open_test, NULL);
    use_program("use-waits");
    start_waiting(&s, "w", "/dev/test/0", "");
    WAIT_SOON(waits_for(s.number, 1, THREAD_WAITS_THING, "/dev/test/0"));
    details = thread_of(s.number, 1);
    CHECK(strcmp(details.path, "/dev/test/0") == 0 && details.more == 2);
    end(&s);
    wait_programs(0);
}

/* ---- Locks ---- */

/* Whether it waits for a thing, and no longer in the wait that began at since_us. From one look: between the
 * two waits it has none, and since_us is 0. */
static bool waits_since_other(int number, int thread, uint64_t since_us)
{
    ProcessThreadDetails details = thread_of(number, thread);

    return details.wait == THREAD_WAITS_THING && details.since_us != since_us;
}

static void test_locks(void)
{
    static const Process own = { .name = "own", .number = 77 }; /* not on the list: as if it had ended */
    Started s, other;
    OpenResource *open;
    bool died, file_locked, other_locked;

    use_program("use-locks");
    start_holder(&s);
    CHECK(holder_is(s.number, 2, s.number, 1));
    check_since(s.number, 2);
    CHECK(locks_of(s.number, 1, &file_locked, &other_locked) == 2 && file_locked && other_locked);
    CHECK(locks_of(s.number, 2, &file_locked, &other_locked) == 0);
    start_waiting(&other, "w", FILE_PATH, "");
    WAIT_SOON(waits_for(other.number, 1, THREAD_WAITS_LOCK, FILE_PATH));
    CHECK(waits_for(other.number, 1, THREAD_WAITS_LOCK, FILE_PATH) && holder_is(other.number, 1, s.number, 1));

    /* It gives one back, and waits again for the same pipe. */
    uint64_t since_us = thread_of(s.number, 1).since_us, sent_us = time_now_us();
    send_byte();
    WAIT_SOON(waits_since_other(s.number, 1, since_us));
    CHECK(thread_of(s.number, 1).since_us >= sent_us);
    CHECK(locks_of(s.number, 1, &file_locked, &other_locked) == 1 && file_locked);

    /* And the other one, which the thread gets, by its own path. */
    send_byte();
    WAIT_SOON(holder_is(other.number, 1, s.number, 2));
    CHECK(holder_is(other.number, 1, s.number, 2));
    CHECK(locks_of(s.number, 1, &file_locked, &other_locked) == 0);
    char path[LOOK_PATH_SIZE];
    CHECK(process_thread_lock(s.number, 2, 0, path) == LOOK_OK && strcmp(path, LINK_PATH) == 0);
    CHECK(process_thread_lock(s.number, 2, 1, path) == LOOK_NONE);
    end(&s);
    wait_end(&other);
    CHECK(other.end.reason == PROCESS_FINISHED && other.end.result == 1);

    CHECK(resolver_open(FILE_PATH, OPEN_READ, &open) == OK);
    CHECK(resource_lock(&own, open, FILE_PATH, 0, &died) == OK);
    start_waiting(&other, "w", FILE_PATH, "");
    WAIT_SOON(holder_is(other.number, 1, 0, 0));
    CHECK(holder_is(other.number, 1, 0, 0));
    CHECK(resource_unlock(open) == OK);
    wait_end(&other);
    resolver_close(open);
    wait_programs(0);
}

/* A module has a lock: it has no threads, so none is said. */
static void test_module_lock(Process *module)
{
    OpenResource *open;
    Started s;
    bool died;

    CHECK(resolver_open(FILE_PATH, OPEN_READ, &open) == OK);
    CHECK(resource_lock(module, open, FILE_PATH, 0, &died) == OK);
    start_waiting(&s, "w", FILE_PATH, "");
    WAIT_SOON(holder_is(s.number, 1, process_number(module), 0));
    CHECK(holder_is(s.number, 1, process_number(module), 0));
    CHECK(resource_unlock(open) == OK);
    resolver_close(open);
    wait_end(&s);
    wait_programs(1);
}

/* ---- What is open ---- */

static ProcessOpenThing thing_of(Process *process, size_t index)
{
    ProcessOpenThing thing = { 0 };

    CHECK(process_open_thing(process_number(process), index, &thing) == LOOK_OK);
    return thing;
}

static bool thing_is(Process *process, size_t index, HandleType type, const char *path)
{
    ProcessOpenThing thing = thing_of(process, index);

    return thing.type == type && strcmp(thing.path, path) == 0 && !thing.inherited;
}

static void test_types(Process *module)
{
    ProcessOpenThing thing;
    long handles[4];
    int bad_line;

    CHECK(process_open_thing(process_number(module), 0, &thing) == LOOK_NONE);
    CHECK(process_stream_open(module, FILE_PATH, OPEN_READ, 0, &handles[0]) == OK);
    CHECK(process_block_open(module, LINK_PATH, OPEN_READ, &handles[1]) == OK);
    CHECK(process_db_open(module, "/tmp", OPEN_READ, 0, &handles[2], &bad_line) == OK);
    CHECK(process_db_keys_start(module, handles[2], "", &handles[3]) == OK);
    CHECK(thing_is(module, 0, HANDLE_STREAM, FILE_PATH) && thing_is(module, 1, HANDLE_BLOCK, LINK_PATH));
    CHECK(thing_is(module, 2, HANDLE_DATABASE, "/tmp") && thing_of(module, 3).type == HANDLE_KEYS);
    CHECK(process_open_thing(process_number(module), 4, &thing) == LOOK_NONE);

    /* The place of a closed one doesn't count. */
    CHECK(process_close(module, handles[0], HANDLE_STREAM) == OK);
    CHECK(thing_is(module, 0, HANDLE_BLOCK, LINK_PATH));
    CHECK(process_open_thing(process_number(module), 3, &thing) == LOOK_NONE);
    process_forget_all(process_number(module));
    CHECK(process_open_thing(process_number(module), 0, &thing) == LOOK_NONE);
}

/* Something open with any text as its path. */
static long add_with_path(Process *module, const char *path)
{
    Stream *stream;
    long handle = 0;

    CHECK(stream_open(FILE_PATH, OPEN_READ, &stream, 0) == OK);
    CHECK(handle_add(module, HANDLE_STREAM, stream, path, &handle) == OK);
    return handle;
}

static void check_path(Process *module, const char *path, const char *shown)
{
    long handle = add_with_path(module, path);

    CHECK(strcmp(thing_of(module, 0).path, shown) == 0);
    CHECK(process_close(module, handle, HANDLE_STREAM) == OK);
}

static void test_paths(Process *module)
{
    char path[201], shown[LOOK_PATH_SIZE] = "...";

    for (size_t i = 0; i < sizeof path - 1; i++)
        path[i] = (char)('a' + i % 26);
    path[200] = '\0';
    char *end63 = path + 200 - 63, *end64 = end63 - 1, *last60 = path + 200 - 60;
    check_path(module, "", "");
    check_path(module, end63, end63);
    strcpy(shown + 3, last60);
    CHECK(strlen(shown) == 63);
    check_path(module, end64, shown);
    check_path(module, path, shown);

    /* The cut is inside the "é", which so goes too, and then right before it. */
    memcpy(last60 - 1, "\xc3\xa9", 2);
    strcpy(shown + 3, last60 + 1);
    check_path(module, path, shown);
    memcpy(last60 - 1, "x\xc3\xa9", 3);
    strcpy(shown + 3, last60);
    check_path(module, path, shown);
}

static void test_inherited(Process *module)
{
    long handle = add_with_path(module, OTHER_PATH), inherited;
    Shared *shared = handle_share(module, handle);

    CHECK(shared && handle_inherit(module, shared, &inherited));
    shared_leave(module, shared);
    CHECK(thing_is(module, 0, HANDLE_STREAM, OTHER_PATH));
    ProcessOpenThing thing = thing_of(module, 1);
    CHECK(thing.inherited && thing.type == HANDLE_STREAM && strcmp(thing.path, OTHER_PATH) == 0);
    process_forget_all(process_number(module));
}

/* ---- A program ---- */

static int64_t memory_in_info(int number)
{
    char path[32];

    snprintf(path, sizeof path, "/proc/%d/info", number);
    Database *db = open_db(path, OPEN_READ);
    int64_t memory = int_of(db, "memory");

    CHECK(db_close(db) == OK);
    return memory;
}

static void test_details(void)
{
    ProcessDetails details, none;
    Started with, without;
    size_t pieces_memory = start_two_pieces(&with);

    CHECK(process_details(with.number, &details) == LOOK_OK && !details.paused);
    CHECK((int64_t)details.memory == memory_in_info(with.number));
    start_waiting(&without, "w", "", "");
    CHECK(process_details(without.number, &none) == LOOK_OK && none.pieces == 0 && none.pieces_memory == 0);
    CHECK(details.memory == none.memory + pieces_memory);

    processes_pause();
    CHECK(process_details(without.number, &details) == LOOK_OK && !details.paused);
    processes_resume();
    Process *process = process_use(without.number);
    CHECK(process && process_change_pause(process, true) == OK);
    CHECK(process_details(without.number, &details) == LOOK_OK && details.paused);
    CHECK(process_change_pause(process, false) == OK);
    CHECK(process_details(without.number, &details) == LOOK_OK && !details.paused);
    process_leave(process);

    ProcessThreadDetails thread;
    char path[LOOK_PATH_SIZE];
    CHECK(process_thread_details(without.number, 2, &thread) == LOOK_NONE);
    CHECK(process_thread_details(without.number, 0, &thread) == LOOK_NONE);
    CHECK(process_thread_lock(without.number, 2, 0, path) == LOOK_NONE);
    end(&with);
    end(&without);
    wait_programs(0);
}

static void test_no_program(void)
{
    ProcessDetails details;
    ProcessOpenThing thing;
    ProcessThreadDetails thread;
    char path[LOOK_PATH_SIZE];

    CHECK(process_details(9999, &details) == LOOK_NONE && process_open_thing(9999, 0, &thing) == LOOK_NONE);
    CHECK(process_thread_details(9999, 1, &thread) == LOOK_NONE);
    CHECK(process_thread_lock(9999, 1, 0, path) == LOOK_NONE);
}

static void test_module(void)
{
    ProcessThreadDetails thread;
    ProcessDetails details;
    int number;

    CHECK(process_add_module("module", &number) == OK);
    Process *module = process_use(number);
    CHECK(process_details(number, &details) == LOOK_OK);
    CHECK(!details.paused && details.memory == 0 && details.pieces == 0);
    CHECK(process_thread_details(number, 1, &thread) == LOOK_NONE);
    test_types(module);
    test_paths(module);
    test_inherited(module);
    use_program("use-locks");
    test_module_lock(module);
    process_leave(module);
}

/* Programs come and go while others look at them, as kshell does. */
static atomic_bool enough;
static atomic_int lookers;

static void look_all_the_time(void *arg)
{
    ProcessInfo list[8];
    ProcessDetails details;
    ProcessOpenThing thing;
    ProcessThreadDetails thread;
    char path[LOOK_PATH_SIZE];

    (void)arg;
    while (!atomic_load(&enough)) {
        size_t count = processes_list(list, 8);

        for (size_t i = 0; i < count && i < 8; i++) {
            int number = list[i].number;

            CHECK(process_details(number, &details) != LOOK_DAMAGED);
            for (size_t index = 0; process_open_thing(number, index, &thing) == LOOK_OK; index++)
                CHECK(memchr(thing.path, 0, sizeof thing.path));
            CHECK(process_thread_details(number, 1, &thread) != LOOK_DAMAGED);
            CHECK(process_thread_details(number, 2, &thread) != LOOK_DAMAGED);
            CHECK(process_thread_lock(number, 1, 0, path) != LOOK_DAMAGED);
        }
        thread_sleep(0);
    }
    atomic_fetch_sub(&lookers, 1);
}

static void test_meanwhile(void)
{
    atomic_store(&lookers, 2);
    for (int i = 0; i < 2; i++)
        CHECK(thread_create("looker", look_all_the_time, NULL, 32 * KB, PRIORITY_NORMAL));
    for (int i = 0; i < 20; i++) {
        use_program("use-locks");
        check_works("a", FILE_PATH, "");
        use_program("use-memory");
        check_works("s", "", "");
    }
    atomic_store(&enough, true);
    WAIT_SOON(atomic_load(&lookers) == 0);
    CHECK(atomic_load(&lookers) == 0);
}

void kernel_main(void)
{
    look_tests_init();
    test_no_program();
    test_waits();
    test_locks();
    test_details();
    size_t before = settled_memory();
    test_meanwhile();
    use_program("use-memory");
    check_memory(before);
    test_module();
    test_end();
}
