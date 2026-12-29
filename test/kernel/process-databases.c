/* The calls for databases and folders, from programs: use-databases of test/programs. */
#include "process-tests.h"

#include <stdlib.h>

#include "memory-cards.h"

#include "fs.h"
#include "log.h"
#include "platform_limits.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "resolver.h"
#include "stream.h"

#ifdef ESP_PLATFORM
#define PROGRAMS 20
#else
#define PROGRAMS 100
#endif
#define FILES 1000
#define THREADS 4

/* ---- /dev/test/values ---- */

static Values values = VALUES;

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance, (void)how;
    *resource = &values.resource;
    return strcmp(inside, "values") == 0 ? OK : ERROR_FILE_NOT_FOUND;
}

#define MODULE "/dev/test/values"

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

/* use-databases, with this letter. */
static void start_program(Started *s, const char *letter, const char *path, const char *more)
{
    static void *file;
    static size_t size;
    const char *args[] = { "use-databases", letter, path, more, NULL };

    if (!file)
        file = program_file("use-databases", &size);
    *s = (Started){ 0 };
    CodeStatus status = process_start_file("use-databases", file, size,
                                           &(ProcessArguments){ .args = args }, on_end, s, &s->number);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
}

static void wait_end(Started *s)
{
    WAIT_SOON(atomic_load(&s->ended));
    CHECK(atomic_load(&s->ended));
}

static ProcessEnd run(const char *letter, const char *path, const char *more)
{
    Started s;

    start_program(&s, letter, path, more);
    wait_end(&s);
    wait_programs(0);
    return s.end;
}

/* The program's line in the log says what failed. */
static void check_works(const char *letter, const char *path, const char *more)
{
    ProcessEnd end = run(letter, path, more);

    CHECK(end.reason == PROCESS_FINISHED && end.result == 0);
    if (end.result != 0)
        log_error("test", "%s %s: use-databases.c:%d", letter, path, end.result);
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
    int before = logged_times(" use-databases: waiting\n");

    start_program(s, letter, path, more);
    WAIT_SOON(logged_times(" use-databases: waiting\n") > before || atomic_load(&s->ended));
    CHECK(!atomic_load(&s->ended));
}

static void make_folder(const char *parent, const char *name)
{
    Database *db = open_db(parent, OPEN_WRITE);
    char type[20];

    snprintf(type, sizeof type, "%s/type", name);
    CHECK(db_set_empty(db, name, DB_OBJECT) == OK && db_set_text(db, type, "folder") == OK);
    CHECK(db_close(db) == OK);
}

/* ---- The calls ---- */

static void test_calls(void)
{
    fill(&values, "{}");
    check_works("v", MODULE, "m");
    check_works("v", "/tmp/values.toml", "t");
    check_works("v", "/tmp/values.json", "j");
    check_works("o", "/tmp/bad.toml", "");
    check_works("k", "/tmp/keys.toml", "");
    check_works("t", "/tmp/long.toml", "");
    fill(&values, "{\"a\": 1}");
    check_works("h", MODULE, "");
    check_works("s", MODULE, "");
    CHECK(has(&values, "{\"a\": 2}"));
    fill(&values, "{\"n\": 5, \"text\": \"hello\", \"list\": [1.5, true]}");
    check_works("l", MODULE, "");
    make_folder("/tmp", "m");
    check_works("m", "/tmp/m", "");
}

static void test_folder(void)
{
    char path[40];
    Stream *stream;
    size_t written = 0;

    make_folder("/tmp", "many");
    for (int i = 0; i < FILES; i++) {
        snprintf(path, sizeof path, "/tmp/many/%04d", i);
        Error e = stream_open(path, OPEN_WRITE | OPEN_NEW, &stream, 0);
        if (e == OK) {
            e = stream_write(stream, "123456789", (size_t)(i % 10), NULL, 0);
            written += e == OK;
            stream_close(stream);
        }
    }
    CHECK(written == FILES);
    snprintf(path, sizeof path, "%d", FILES);
    uint64_t start = time_now_us();
    check_works("f", "/tmp/many", path);
    log_info("test", "went through %d files in %u ms", FILES, (unsigned)((time_now_us() - start) / 1000));
}

static void test_bad_addresses(void)
{
    static const struct {
        const char *letters, *call;
    } crashes[] = {
        { "abc", "14 (db_open)" }, { "de", "17 (db_get_type)" }, { "fghijk", "18 (db_get)" },
        { "lm", "19 (db_get_comment)" }, { "nopqr", "20 (db_set)" }, { "s", "21 (db_set_comment)" },
        { "t", "22 (db_remove)" }, { "uv", "23 (db_move)" }, { "w", "24 (db_subscribe)" },
        { "xy", "25 (db_keys_start)" }, { "zAB", "26 (db_keys_next)" }, { "C", "27 (db_keys_enter)" },
    };
    char line[60];

    fill(&values, "{\"a\": 1, \"text\": \"x\"}");
    for (size_t i = 0; i < sizeof crashes / sizeof crashes[0]; i++) {
        snprintf(line, sizeof line, " in call %s\n", crashes[i].call);
        for (const char *letter = crashes[i].letters; *letter; letter++) {
            int before = logged_times(line);
            ProcessEnd end = run("x", MODULE, (char[]){ *letter, '\0' });

            CHECK(end.reason == PROCESS_CRASHED && logged_times(line) == before + 1);
            if (end.reason != PROCESS_CRASHED)
                log_error("test", "crash %c: use-databases.c:%d", *letter, end.result);
            CHECK(has(&values, "{\"a\": 1, \"text\": \"x\"}")); /* what it changed is lost */
        }
    }
}

/* ---- The end of a program ---- */

static bool file_has(const char *path, int64_t wanted)
{
    Database *db = open_db(path, OPEN_READ);
    bool same = int_of(db, "a") == wanted;

    CHECK(db_close(db) == OK);
    return same;
}

/* What it changed is saved only if it finishes. */
static void test_saved_at_the_end(void)
{
    static const char error[] = "): what it wrote couldn't be saved: ", path[] = "/tmp/end.toml";
    Started s;

    CHECK(run("c", path, "f2").result == 0 && file_has(path, 2));
    CHECK(run("c", path, "e3").result == 0 && file_has(path, 3));
    CHECK(run("c", path, "c4").reason == PROCESS_CRASHED && file_has(path, 3));
    start_waiting(&s, "c", path, "s5");
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED && file_has(path, 3) && logged_times(error) == 0);

    fill(&values, "{\"a\": 1}");
    values.refuse = ERROR_NO_MEMORY;
    CHECK(run("c", MODULE, "f2").reason == PROCESS_FINISHED && logged_times(error) == 1);
    CHECK(run("c", MODULE, "c2").reason == PROCESS_CRASHED && logged_times(error) == 1);
    values.refuse = OK;
    CHECK(has(&values, "{\"a\": 1}"));
}

/* A child with the database of its parent: they see each other's changes, and only the last of them to end
 * saves, or not. */
static void test_shared(void)
{
    static const struct {
        const char *ways; /* how the child ends, and then the parent */
        const char *saved;
    } cases[] = {
        { "ff", "{\"a\": 3, \"b\": 4}" }, { "cf", "{\"a\": 3, \"b\": 4}" },
        { "fc", "{\"a\": 1}" }, { "cc", "{\"a\": 1}" },
    };

    size_t size;
    void *file = program_file("use-databases", &size);
    Stream *copy; /* for the parent to start */

    CHECK(stream_open("/tmp/use-databases", OPEN_WRITE | OPEN_NEW, &copy, 0) == OK);
    CHECK(stream_write(copy, file, size, NULL, 0) == OK && stream_close(copy) == OK);
    mem_free(file);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        fill(&values, "{\"a\": 1}");
        ProcessEnd end = run("p", MODULE, cases[i].ways);
        if (cases[i].ways[1] == 'c')
            CHECK(end.reason == PROCESS_CRASHED);
        else
            CHECK(end.reason == PROCESS_FINISHED && end.result == 0);
        if (end.result != 0)
            log_error("test", "shared: use-databases.c:%d", end.result);
        CHECK(has(&values, cases[i].saved));
    }
}

/* A program ends another. */
static void test_ends_another(void)
{
    char number[12];
    Started waiting, other;

    start_waiting(&waiting, "c", "/tmp/end.toml", "s6");
    snprintf(number, sizeof number, "%d", waiting.number);
    start_program(&other, "e", "", number);
    wait_end(&other);
    CHECK(other.end.reason == PROCESS_FINISHED && other.end.result == 0);
    wait_end(&waiting);
    CHECK(waiting.end.reason == PROCESS_STOPPED && file_has("/tmp/end.toml", 3));
    wait_programs(0);
}

/* Without the module's values: on the board, the same values may take a few bytes more another time, in
 * blocks that were left larger. */
static size_t memory_without_values(void)
{
    db_memory_free(values.db);
    values.db = NULL;
    size_t free = settled_memory();
    fill(&values, "{\"a\": {\"x\": 1}, \"b\": 0}");
    return free;
}

/* Databases, listings and subscriptions left open, in each way of ending. */
static void test_left_open(void)
{
    static const char ways[] = "fecs";
    size_t before = 0;

    fill(&values, "{\"a\": {\"x\": 1}, \"b\": 0}");
    for (int i = 0; i < PROGRAMS + 4; i++) {
        char how[] = { ways[i % 4], '\0' };
        Started s;

        if (i == 4)
            before = memory_without_values();
        if (how[0] == 's') {
            start_waiting(&s, "n", MODULE, how);
            CHECK(process_end(s.number) == OK);
        } else {
            start_program(&s, "n", MODULE, how);
        }
        wait_end(&s);
        CHECK(s.end.reason == (how[0] == 'c' ? PROCESS_CRASHED
                               : how[0] == 's' ? PROCESS_STOPPED : PROCESS_FINISHED));
        CHECK(s.end.reason != PROCESS_FINISHED || s.end.result == 0);
        wait_programs(0);
        fill(&values, "{\"a\": {\"x\": 1}, \"b\": 0}"); /* the same memory each time */
    }
    CHECK(memory_without_values() >= before);
}

/* ---- Threads of the kernel, with the handles of one program ---- */

static Process own = { .name = "own", .number = 77 };
static atomic_int running, taken[FILES];

/* Each value of the listing goes to one of them. */
static void take_values(void *arg)
{
    long handle = (long)arg;
    char name[NAME_SIZE];
    DbValue value = { 0 };
    void *keys;
    Error e;

    do {
        CHECK(handle_begin(&own, handle, HANDLE_KEYS, &keys) == OK);
        e = db_keys_next(keys, name, sizeof name, &value);
        handle_end(&own, handle);
        if (e == OK)
            atomic_fetch_add(&taken[atoi(name)], 1);
    } while (e == OK);
    CHECK(e == ERROR_KEYS_END);
    atomic_fetch_sub(&running, 1);
}

static void test_threads(void)
{
    Database *db = open_db("/tmp/many", OPEN_READ);
    Keys *keys;
    long db_handle, keys_handle;
    int once = 0;

    CHECK(db_keys_start(db, "", &keys) == OK);
    CHECK(handle_add(&own, HANDLE_DATABASE, db, "", &db_handle) == OK);
    CHECK(handle_add(&own, HANDLE_KEYS, keys, "", &keys_handle) == OK);
    CHECK(handle_close(&own, keys_handle, HANDLE_DATABASE) == ERROR_BAD_REQUEST);
    atomic_store(&running, THREADS);
    for (int i = 0; i < THREADS; i++)
        CHECK(thread_create("taker", take_values, (void *)keys_handle, 16 * KB, PRIORITY_NORMAL));
    CHECK(handle_close(&own, db_handle, HANDLE_DATABASE) == OK); /* the listing goes on */
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0);
    for (int i = 0; i < FILES; i++)
        once += atomic_load(&taken[i]) == 1;
    CHECK(once == FILES);
    handles_close_all(&own, false);
}

/* A database that a call is still using is closed, and saved or not, when that call ends. */
static void test_last_user_closes(void)
{
    for (int abandon = 0; abandon < 2; abandon++) {
        Database *db;
        void *open;
        long handle;

        fill(&values, "{\"a\": 1}");
        db = open_db(MODULE, OPEN_WRITE);
        CHECK(handle_add(&own, HANDLE_DATABASE, db, "", &handle) == OK);
        CHECK(db_set_int(db, "a", 2) == OK);
        if (abandon) {
            handles_close_all(&own, true);
        } else {
            CHECK(handle_begin(&own, handle, HANDLE_DATABASE, &open) == OK && open == db);
            CHECK(handle_close(&own, handle, HANDLE_DATABASE) == OK);
            CHECK(has(&values, "{\"a\": 1}")); /* not yet */
            handle_end(&own, handle);
        }
        CHECK(has(&values, abandon ? "{\"a\": 1}" : "{\"a\": 2}"));
    }
}

/* ---- Deep values, and on the board how much of the kernel's stack they take ---- */

#ifdef ESP_PLATFORM
size_t code_kernel_stack_used(const Code *code); /* platform/nano/nano.h */

static void check_stack(int number, const char *path)
{
    Process *process = process_use(number);

    CHECK(process != NULL);
    if (process) {
        size_t used = code_kernel_stack_used(process->code);

        log_info("test", "%s, deep: %u bytes of the kernel's stack", path, (unsigned)used);
        CHECK(used < 12 * KB);
        process_leave(process);
    }
}
#else
static void check_stack(int number, const char *path)
{
    (void)number, (void)path;
}
#endif

static void run_deep(const char *path, const char *other)
{
    Started s;

    start_waiting(&s, "d", path, other);
    check_stack(s.number, path);
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
}

static void test_deep(void)
{
    Stream *stream;

    run_deep("/tmp/deep.toml", "/tmp/deep.json");
    drivers_start(drivers);
    fs_start();
    make_card(&cards[0], 4000, 1);
    put_in(&cards[0]);
    WAIT_SOON(fs_next(NULL) && stream_open("/sd/none", OPEN_READ, &stream, 0) == ERROR_FILE_NOT_FOUND);
    run_deep("/sd/deep.toml", "/sd/deep2.toml");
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
    process_folder_init();
    fill(&values, "{}");
    CHECK(resolver_add("test", open_test, NULL) != NULL);

    test_calls();
    test_folder();
    test_bad_addresses();
    test_saved_at_the_end();
    test_shared();
    test_ends_another();
    test_threads();
    test_last_user_closes();
    test_left_open();
    test_deep();
    test_end();
}
