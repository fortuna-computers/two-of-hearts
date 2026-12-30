/* A module of the kernel that is in /proc as if it were a program (process_add_module), and the calls that it
 * makes with the kernel's memory. Its children are signals.c of test/programs/. */
#include "process-tests.h"

#include "block.h"
#include "log.h"
#include "platform_limits.h"
#include "process/locks.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "resolver.h"
#include "stream.h"

#define PROGRAM "/tmp/signals.prog"
#define ROUNDS 200

static int number; /* the module's */
static Process *module;
static char *log_text;

/* ---- Help ---- */

static void put_program(void)
{
    size_t size;
    void *file = program_file("signals", &size);
    Block *block = NULL;

    CHECK(block_open(PROGRAM, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    if (!block)
        test_end();
    CHECK(block_write(block, 0, file, size, NULL) == OK && block_close(block) == OK);
    mem_free(file);
}

static int start_child(bool ends_with_parent, const char *how, const char *value)
{
    const char *args[] = { "signals", how, value, NULL };
    int child = 0;

    CHECK(process_start_from(number, &(ProcessDescription){ .path = PROGRAM, .args = args,
                                                            .ends_with_parent = ends_with_parent },
                             &child) == OK);
    if (!child)
        test_end();
    return child;
}

static bool is_running(int child)
{
    Process *process = process_use(child);

    if (process)
        process_leave(process);
    return process;
}

static void wait_gone(int child)
{
    WAIT_SOON(!is_running(child));
    CHECK(!is_running(child));
}

/* Whether it has logged that. */
static bool is_ready(int child)
{
    char line[40];

    snprintf(line, sizeof line, " signals: ready %d\n", child);
    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    return strstr(log_text, line);
}

static int parent_of(int child)
{
    Process *process = process_use(child);
    ProcessState state;
    int parent = -1;

    CHECK(process != NULL);
    if (process) {
        process_look(process, &state, &parent);
        process_leave(process);
    }
    return parent;
}

static const char *path_of(const char *inside)
{
    static char path[40];

    snprintf(path, sizeof path, "/proc/%d%s", number, inside);
    return path;
}

static long open_signals(void)
{
    long handle = 0;

    CHECK(process_stream_open(module, path_of("/signals"), OPEN_READ, 0, &handle) == OK && handle);
    return handle;
}

/* Whether this is the next message, from this sender. */
static bool comes(long handle, const char *message, const char *from)
{
    char text[SIGNAL_SIZE], sender[SENDER_SIZE] = "";
    size_t got;
    Error e = process_stream_read(module, handle,
                                  &(StreamReadFrom){ .to = text, .size = sizeof text, .sender = sender,
                                                     .sender_size = sizeof sender,
                                                     .limit_ms = SOON_US / 1000 }, &got);

    return e == OK && got == strlen(message) && memcmp(text, message, got) == 0 &&
           strcmp(sender, from) == 0;
}

static bool is_empty(long handle)
{
    char text[SIGNAL_SIZE];
    size_t got;

    return process_stream_read(module, handle, &(StreamReadFrom){ .to = text, .size = sizeof text },
                               &got) == ERROR_TIME_LIMIT;
}

static bool ended_comes(long handle, int child, const char *how)
{
    char message[SIGNAL_SIZE];

    snprintf(message, sizeof message, "ended %d %s", child, how);
    return comes(handle, message, "");
}

/* ---- What it looks like ---- */

static void test_info(void)
{
    Database *db = open_db(path_of("/info"), OPEN_READ);
    ProcessInfo list[2];
    int64_t value;
    char text[40];
    size_t needed;

    CHECK(strcmp(names_in(path_of("")), "info jobs shared signals ") == 0);
    CHECK(strcmp(names_in(path_of("/info")), "name path state memory parent cpu ") == 0);
    CHECK(db_get_text(db, "name", text, sizeof text, &needed) == OK && strcmp(text, "module") == 0);
    CHECK(db_get_text(db, "path", text, sizeof text, &needed) == OK && strcmp(text, "") == 0);
    CHECK(db_get_text(db, "state", text, sizeof text, &needed) == OK && strcmp(text, "running") == 0);
    CHECK(db_get_int(db, "memory", &value) == OK && value == 0);
    CHECK(db_get_int(db, "parent", &value) == OK && value == 0);
    CHECK(db_get_int(db, "cpu", &value) == OK && value == -1);
    CHECK(open_error(path_of("/settings"), OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(path_of("/pause"), OPEN_READ) == ERROR_FILE_NOT_FOUND);

    CHECK(processes_list(list, 2) == 1 && list[0].number == number && list[0].module);
    CHECK(!list[0].thread && !list[0].ending && strcmp(list[0].name, "module") == 0);

    processes_pause(); /* it isn't paused */
    CHECK(db_get_text(db, "state", text, sizeof text, &needed) == OK && strcmp(text, "running") == 0);
    processes_resume();
    CHECK(db_close(db) == OK);
    CHECK(!process_self());
}

static void test_refused(void)
{
    char name[12];

    snprintf(name, sizeof name, "%d", number);
    CHECK(update("/proc", (DbChange[]){ { .action = DB_REMOVE, .key = name }, { 0 } }) ==
          ERROR_NOT_SUPPORTED);
    CHECK(update(path_of(""), (DbChange[]){ { .action = DB_SET, .key = "pause",
                                              .value = { .type = DB_OBJECT } }, { 0 } }) ==
          ERROR_NOT_SUPPORTED);
    CHECK(update(path_of(""), (DbChange[]){ { .action = DB_REMOVE, .key = "pause" }, { 0 } }) ==
          ERROR_NOT_SUPPORTED);
    CHECK(process_change_pause(module, true) == ERROR_NOT_SUPPORTED);
    CHECK(process_change_pause(module, false) == ERROR_NOT_SUPPORTED);
    CHECK(process_end(number) == ERROR_NOT_SUPPORTED);
    CHECK(is_running(number));
}

/* ---- Its signals ---- */

static void test_signals(void)
{
    char own[12], from[12];

    /* Before anybody has opened them, too. */
    CHECK(process_tell(number, "stop") == OK);
    long heard = open_signals();
    CHECK(comes(heard, "stop", ""));

    snprintf(own, sizeof own, "%d", number);
    int child = start_child(false, "S", own); /* writes "stop" to it */
    snprintf(from, sizeof from, "%d", child);
    CHECK(comes(heard, "stop", from) && ended_comes(heard, child, "0"));

    child = start_child(false, "r", "7");
    CHECK(parent_of(child) == number || !is_running(child));
    CHECK(ended_comes(heard, child, "7"));
    child = start_child(false, "z", "0");
    CHECK(parent_of(child) == number);
    CHECK(process_end(child) == OK && ended_comes(heard, child, "stopped"));
    CHECK(is_empty(heard) && is_running(number));
    CHECK(process_close(module, heard, HANDLE_STREAM) == OK);
    wait_programs(1);
}

/* ---- Its calls ---- */

static void test_streams_and_blocks(void)
{
    long stream, block;
    char text[8] = "";
    size_t count;
    uint64_t position;

    CHECK(process_stream_open(module, "/tmp/none", OPEN_READ, 0, &stream) == ERROR_FILE_NOT_FOUND &&
          stream == 0);
    CHECK(process_stream_open(module, "/tmp/a", OPEN_READ | OPEN_WRITE | OPEN_CREATE, 0, &stream) == OK);
    CHECK(process_stream_write(module, stream, "hello", 5, &count, 0) == OK && count == 5);
    CHECK(process_stream_move(module, stream, 1, FROM_START, &position) == OK && position == 1);
    CHECK(process_stream_move(module, stream, 1, (MoveFrom)9, &position) == ERROR_BAD_REQUEST);
    CHECK(process_stream_read(module, stream, &(StreamReadFrom){ .to = text, .size = 3 }, &count) == OK &&
          count == 3 && memcmp(text, "ell", 3) == 0);
    int line = 7;
    CHECK(process_res_flush(module, stream, &line) == OK && line == 0);
    CHECK(process_close(module, stream, HANDLE_BLOCK) == ERROR_BAD_REQUEST); /* another type */
    CHECK(process_close(module, stream, HANDLE_STREAM) == OK);
    CHECK(process_stream_write(module, stream, "x", 1, &count, 0) == ERROR_BAD_REQUEST && count == 0);

    CHECK(process_block_open(module, "/tmp/none", OPEN_READ, &block) == ERROR_FILE_NOT_FOUND && block == 0);
    CHECK(process_block_open(module, "/tmp/a", OPEN_READ | OPEN_WRITE, &block) == OK);
    CHECK(process_block_write(module, block, 4, "y!", 2, &count) == OK && count == 2);
    CHECK(process_block_size(module, block, &position) == OK && position == 6);
    CHECK(process_block_resize(module, block, 5) == OK);
    CHECK(process_block_read(module, block, 0, text, sizeof text, &count) == OK && count == 5 &&
          memcmp(text, "helly", 5) == 0);
    CHECK(process_close(module, block, HANDLE_BLOCK) == OK);
    CHECK(process_block_size(module, block, &position) == ERROR_BAD_REQUEST);
}

static void test_databases(void)
{
    long db, keys, inside;
    char text[20], name[20];
    int line;
    size_t needed;
    DbType type;
    DbValue value;

    CHECK(process_db_open(module, "/tmp/none.toml", OPEN_READ, 0, &db, &line) == ERROR_FILE_NOT_FOUND &&
          db == 0);
    CHECK(process_db_open(module, "/tmp/a.toml", OPEN_WRITE | OPEN_CREATE, 0, &db, &line) == OK);
    CHECK(process_db_set(module, db, "n", &(DbValue){ .type = DB_INT, .integer = INT64_MIN }) == OK);
    CHECK(process_db_set(module, db, "b", &(DbValue){ .type = DB_BOOL, .boolean = true }) == OK);
    CHECK(process_db_set(module, db, "d", &(DbValue){ .type = DB_DECIMAL, .decimal = 1.5 }) == OK);
    CHECK(process_db_set(module, db, "o", &(DbValue){ .type = DB_OBJECT }) == OK);
    CHECK(process_db_set(module, db, "o/t", &(DbValue){ .type = DB_TEXT, .text = "four" }) == OK);

    CHECK(process_db_get_type(module, db, "o", &type) == OK && type == DB_OBJECT);
    value = (DbValue){ .type = DB_INT };
    CHECK(process_db_get(module, db, "n", &value, &needed) == OK && value.integer == INT64_MIN && !needed);
    value.type = DB_BOOL;
    CHECK(process_db_get(module, db, "b", &value, &needed) == OK && value.boolean);
    value.type = DB_DECIMAL;
    CHECK(process_db_get(module, db, "d", &value, &needed) == OK && value.decimal == 1.5);
    value.type = DB_OBJECT;
    CHECK(process_db_get(module, db, "o", &value, &needed) == ERROR_BAD_REQUEST);
    value = (DbValue){ .type = DB_TEXT, .text = text, .text_size = 4 };
    CHECK(process_db_get(module, db, "o/t", &value, &needed) == ERROR_BAD_REQUEST && needed == 5);
    value.text_size = sizeof text;
    CHECK(process_db_get(module, db, "o/t", &value, &needed) == OK && strcmp(text, "four") == 0);

    CHECK(process_db_set_comment(module, db, "n", "small") == OK);
    CHECK(process_db_get_comment(module, db, "n", text, sizeof text, &needed) == OK && needed == 6 &&
          strcmp(text, "small") == 0);
    CHECK(process_db_move(module, db, "n", db, "m", false) == OK);
    CHECK(process_db_get_type(module, db, "n", &type) == ERROR_NOT_FOUND);
    CHECK(process_db_remove(module, db, "m") == OK && process_db_remove(module, db, "b") == OK &&
          process_db_remove(module, db, "d") == OK);

    CHECK(process_db_keys_start(module, db, "", &keys) == OK);
    CHECK(process_db_keys_enter(module, keys, &inside) == ERROR_BAD_REQUEST && inside == 0);
    value = (DbValue){ .text = text, .text_size = sizeof text };
    CHECK(process_db_keys_next(module, keys, name, sizeof name, &value) == OK &&
          strcmp(name, "o") == 0 && value.type == DB_OBJECT);
    CHECK(process_db_keys_enter(module, keys, &inside) == OK);
    CHECK(process_db_keys_next(module, inside, name, sizeof name, &value) == OK &&
          strcmp(name, "t") == 0 && strcmp(text, "four") == 0);
    CHECK(process_db_keys_next(module, inside, name, sizeof name, &value) == ERROR_KEYS_END);
    CHECK(process_close(module, inside, HANDLE_KEYS) == OK && process_close(module, keys, HANDLE_KEYS) == OK);
    CHECK(process_db_undo(module, db) == OK);
    CHECK(process_db_get_type(module, db, "o", &type) == ERROR_NOT_FOUND);
    CHECK(process_close(module, db, HANDLE_DATABASE) == OK);
}

static void test_waiting(void)
{
    long heard = open_signals(), db, changes;
    Wait waits[] = { { .handle = (Handle *)heard, .wanted = WAIT_READ } };
    int line;

    CHECK(process_res_wait(module, waits, 1, 0) == ERROR_TIME_LIMIT && !waits[0].ready);
    CHECK(process_tell(number, "hello") == OK);
    CHECK(process_res_wait(module, waits, 1, FOREVER) == OK && waits[0].ready);
    CHECK(process_res_wait(module, NULL, 0, 1) == ERROR_TIME_LIMIT);
    CHECK(process_res_wait(module, waits, -1, 0) == ERROR_BAD_REQUEST);
    CHECK(process_res_wait(module, waits, WAIT_MOST + 1, 0) == ERROR_BAD_REQUEST);
    CHECK(comes(heard, "hello", "") && process_close(module, heard, HANDLE_STREAM) == OK);

    CHECK(process_db_open(module, "/tmp", OPEN_READ, 0, &db, &line) == OK);
    CHECK(process_db_subscribe(module, db, "", &changes) == OK && changes);
    CHECK(process_close(module, changes, HANDLE_STREAM) == OK);
    CHECK(process_close(module, db, HANDLE_DATABASE) == OK);
}

/* ---- Forgetting all ---- */

static atomic_int reader_error; /* -1: still waiting */

static void read_for_ever(void *arg)
{
    char text[SIGNAL_SIZE];
    size_t got;

    atomic_store(&reader_error, (int)process_stream_read(module, *(long *)arg,
                                                         &(StreamReadFrom){ .to = text, .size = sizeof text,
                                                                            .limit_ms = FOREVER }, &got));
}

static void test_forget(void)
{
    long heard = open_signals(), db, file, keys, new;
    int line;
    size_t written;
    OpenResource *locked;
    bool died;

    CHECK(process_db_open(module, "/tmp/lost.toml", OPEN_WRITE | OPEN_CREATE, 0, &db, &line) == OK);
    CHECK(process_db_set(module, db, "a", &(DbValue){ .type = DB_INT, .integer = 1 }) == OK);
    CHECK(process_db_keys_start(module, db, "", &keys) == OK);
    CHECK(process_stream_open(module, "/tmp/kept", OPEN_WRITE | OPEN_CREATE, 0, &file) == OK);
    CHECK(process_stream_write(module, file, "kept", 4, &written, 0) == OK);
    CHECK(resolver_open("/tmp/kept", OPEN_READ, &locked) == OK);
    CHECK(resource_lock(module, locked, 0, &died) == OK && !died);

    int stays = start_child(false, "z", "0"), simple = start_child(true, "z", "0");
    int ignores = start_child(true, "i", "0");
    WAIT_SOON(is_ready(ignores)); /* it has opened its signals, so "stop" doesn't end it */
    CHECK(is_ready(ignores));
    Stream *other; /* somebody else who writes to it */
    CHECK(stream_open(path_of("/signals"), OPEN_WRITE, &other, 0) == OK);
    atomic_store(&reader_error, -1);
    CHECK(thread_create("reader", read_for_ever, &heard, 16 * KB, PRIORITY_NORMAL));
    thread_sleep(50);
    CHECK(atomic_load(&reader_error) == -1);

    uint64_t start = time_now_us();
    process_forget_all(number);
    CHECK(time_now_us() - start < 1000000); /* it didn't wait for `ignores` */
    WAIT_SOON(atomic_load(&reader_error) != -1);
    CHECK(atomic_load(&reader_error) == ERROR_GONE);
    CHECK(process_close(module, db, HANDLE_DATABASE) == ERROR_BAD_REQUEST);
    CHECK(process_close(module, keys, HANDLE_KEYS) == ERROR_BAD_REQUEST);
    CHECK(process_close(module, file, HANDLE_STREAM) == ERROR_BAD_REQUEST);
    CHECK(resource_unlock(locked) == ERROR_BAD_REQUEST);
    CHECK(resource_lock(module, locked, 0, &died) == OK && died && resource_unlock(locked) == OK);
    resolver_close(locked);
    CHECK(stream_write(other, "late", 4, NULL, 0) == ERROR_GONE && stream_close(other) == OK);

    wait_gone(simple);
    CHECK(is_running(stays) && parent_of(stays) == 0);
    wait_gone(ignores); /* by force, after 2 seconds */
    CHECK(time_now_us() - start > 1900000);

    /* It goes on, and old handles stay wrong. */
    new = open_signals();
    CHECK(new != heard && is_running(number));
    CHECK(process_end(stays) == OK);
    wait_gone(stays);
    CHECK(is_empty(new)); /* it was told of none of the old ones */
    int child = start_child(false, "r", "3");
    CHECK(ended_comes(new, child, "3") && process_close(module, new, HANDLE_STREAM) == OK);

    Database *lost = open_db("/tmp/lost.toml", OPEN_READ);
    DbType type;
    CHECK(db_get_type(lost, "a", &type) == ERROR_NOT_FOUND && db_close(lost) == OK);
    Block *kept;
    char text[5] = "";
    CHECK(block_open("/tmp/kept", OPEN_READ, &kept) == OK);
    CHECK(block_read(kept, 0, text, 4, NULL) == OK && strcmp(text, "kept") == 0 && block_close(kept) == OK);
    wait_programs(1);
}

/* It is only for modules. */
static void test_forget_others(void)
{
    int child = start_child(false, "z", "0");

    process_forget_all(child);
    process_forget_all(child + 1000);
    CHECK(is_running(child) && parent_of(child) == number && process_end(child) == OK);
    wait_gone(child);
    process_forget_all(number); /* what it was told */
}

static atomic_bool enough;
static atomic_int working;

static void open_and_close(void *arg)
{
    (void)arg;
    while (!atomic_load(&enough)) {
        char text[SIGNAL_SIZE];
        size_t got;
        long handle;

        if (process_stream_open(module, "/tmp/kept", OPEN_READ, 0, &handle) != OK) {
            CHECK(!"it opens");
            break;
        }
        Error e = process_stream_read(module, handle, &(StreamReadFrom){ .to = text, .size = 4 }, &got);
        CHECK(e == OK || e == ERROR_GONE || e == ERROR_BAD_REQUEST);
        e = process_close(module, handle, HANDLE_STREAM);
        CHECK(e == OK || e == ERROR_BAD_REQUEST);
    }
    atomic_fetch_sub(&working, 1);
}

static void test_forget_while_used(void)
{
    atomic_store(&working, 4);
    for (int i = 0; i < 4; i++)
        CHECK(thread_create("worker", open_and_close, NULL, 16 * KB, PRIORITY_NORMAL));
    for (int i = 0; i < ROUNDS; i++) {
        process_forget_all(number);
        thread_sleep(1);
    }
    atomic_store(&enough, true);
    WAIT_SOON(atomic_load(&working) == 0);
    CHECK(atomic_load(&working) == 0);
    process_forget_all(number);
}

static atomic_bool in_call;

/* What a thread does for one request of the PC, which waits without any handle. */
static void wait_without_handle(void *arg)
{
    HandleUse call;

    (void)arg;
    process_call_begin(module, &call);
    atomic_store(&in_call, true);
    Error e = process_res_wait(module, NULL, 0, FOREVER);
    CHECK(process_res_wait(module, NULL, 0, FOREVER) == ERROR_GONE); /* nor does it wait again */
    process_call_end(&call);
    CHECK(process_res_wait(module, NULL, 0, 1) == ERROR_TIME_LIMIT);
    atomic_store(&reader_error, (int)e);
}

static void test_stop_calls(void)
{
    process_stop_calls(module); /* there are none, and later ones aren't stopped */
    atomic_store(&reader_error, -1);
    CHECK(thread_create("waiter", wait_without_handle, NULL, 16 * KB, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&in_call));
    process_forget_all(number); /* only what is open */
    thread_sleep(50);
    CHECK(atomic_load(&in_call) && atomic_load(&reader_error) == -1);
    process_stop_calls(module);
    WAIT_SOON(atomic_load(&reader_error) != -1);
    CHECK(atomic_load(&reader_error) == ERROR_GONE);
}

/* ---- The computer stops ---- */

static void test_computer_stops(void)
{
    long heard = open_signals();
    int child = start_child(false, "z", "0"), refused = 0;
    const char *args[] = { "signals", "z", "0", NULL };
    uint64_t start = time_now_us();

    processes_end();
    CHECK(time_now_us() - start < 1500000); /* it isn't waited for */
    CHECK(!is_running(child) && is_running(number));
    CHECK(ended_comes(heard, child, "stopped") && is_empty(heard)); /* nor asked to stop */
    CHECK(process_close(module, heard, HANDLE_STREAM) == OK);
    CHECK(process_start_from(number, &(ProcessDescription){ .path = PROGRAM, .args = args }, &refused) ==
          ERROR_STOPPED);
}

void kernel_main(void)
{
    CHECK(process_add_module("module", &number) == ERROR_NOT_SUPPORTED && number == 0);
    log_text = mem_alloc(LOG_SIZE + 1);
    CHECK(log_text != NULL);
    if (!log_text)
        test_end();
    processes_init();
    mem_free(program_file("answer", &(size_t){ 0 })); /* on the board it registers the resolver and /rom */
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    ramdisk_init();
    process_folder_init();
    processes_start_thread();
    put_program();
    CHECK(process_add_module("module", &number) == OK && number > 0);
    module = process_use(number);
    if (!module)
        test_end();

    test_info();
    test_refused();
    test_signals();
    test_streams_and_blocks();
    test_databases();
    test_waiting();
    test_forget();
    test_forget_others();
    test_forget_while_used();
    test_stop_calls();
    test_computer_stops();
    process_leave(module);
    test_end();
}
