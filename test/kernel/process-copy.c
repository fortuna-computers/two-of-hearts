/* Copies and moves by programs, and /proc/12/jobs. The programs are use-files.c of test/programs/. */
#include "copy-places.h"
#include "program-tests.h"

#include "block.h"
#include "fs.h"
#include "process/process_internal.h"
#include "stream.h"

#define BIG MB
#define FEW 40 /* files in a folder */
#ifdef __SANITIZE_THREAD__
#define ROUNDS 100
#define SOON_MS 2000
#elif defined ESP_PLATFORM
#define ROUNDS 200
#define SOON_MS 200
#else
#define ROUNDS 1000
#define SOON_MS 200
#endif

/* Only for the thread of the test. */
static const char *path_of(int number, const char *inside)
{
    static char paths[4][40];
    static int last;

    last = (last + 1) % 4;
    snprintf(paths[last], sizeof paths[last], "/proc/%d%s", number, inside);
    return paths[last];
}

/* What the program returned, which is an Error. */
static int result_of(const char *letter, const char *path, const char *more)
{
    ProcessEnd end = run_program(letter, path, more);

    CHECK(end.reason == PROCESS_FINISHED);
    return end.result;
}

/* The same, while the program that it is about may end. */
static int result_beside(const char *letter, const char *path, const char *more)
{
    Started s;

    start_program(&s, letter, path, more);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED);
    return s.end.result;
}

static int64_t done_of(int number, const char *job)
{
    Database *db;
    int64_t done = -1;
    char path[60];

    snprintf(path, sizeof path, "%s/%s", path_of(number, "/jobs"), job);
    if (db_open(path, OPEN_READ, &db, NULL, 0) != OK)
        return -1;
    db_get_int(db, "done", &done);
    db_close(db);
    return done;
}

static void wait_done(int number, const char *job)
{
    WAIT_SOON(done_of(number, job) > 0);
    CHECK(done_of(number, job) > 0);
}

static void set_slow(bool slow)
{
    atomic_store(&cards[0].slow_writes, slow);
    atomic_store(&cards[1].slow_writes, slow);
}

/* For the one that turns into itself. */
static void put_program(void)
{
    Block *block;

    CHECK(block_open("/tmp/use-files.prog", OPEN_WRITE | OPEN_CREATE, &block) == OK);
    CHECK(block_write(block, 0, program, program_size, NULL) == OK && block_close(block) == OK);
}

/* ---- The calls ---- */

static void test_calls(void)
{
    make_file("/tmp/a", 100000, 1);
    CHECK(result_of("c", "/tmp/a", "/sd/a") == OK && file_is("/sd/a", 100000, 1));
    CHECK(result_of("c", "/tmp/a", "/sd/a") == ERROR_FILE_EXISTS);
    make_file("/tmp/a", 1000, 2);
    CHECK(result_of("C", "/tmp/a", "/sd/a") == OK && file_is("/sd/a", 1000, 2));
    CHECK(result_of("m", "/tmp/a", "/sd/a") == ERROR_FILE_EXISTS);
    CHECK(result_of("m", "/sd/a", "/tmp/b") == OK && !is_there("/sd", "a"));
    CHECK(result_of("M", "/tmp/b", "/tmp/a") == OK && !is_there("/tmp", "b"));
    CHECK(file_is("/tmp/a", 1000, 2));

    CHECK(result_of("c", "/tmp/none", "/sd/a") == ERROR_FILE_NOT_FOUND);
    CHECK(result_of("m", "/tmp/none", "/sd/a") == ERROR_FILE_NOT_FOUND);
    CHECK(result_of("c", "/tmp/a", "/none/a") == ERROR_FILE_NOT_FOUND);
    CHECK(result_of("c", "/tmp/a", "/proc/a") == ERROR_FILE_NOT_FOUND);
    CHECK(result_of("c", "/proc", "/tmp/b") == ERROR_WRONG_TYPE);
    CHECK(result_of("C", "/tmp/a", "/tmp/a") == ERROR_BAD_REQUEST);
    CHECK(is_clean("/tmp") && is_clean("/sd"));
}

static void test_folder(void)
{
    char path[40];

    make("/tmp", "f", "folder", NULL);
    make("/tmp/f", "in", "folder", NULL);
    for (int i = 0; i < 5; i++) {
        snprintf(path, sizeof path, "/tmp/f/in/%d", i);
        make_file(path, 1000 * (size_t)i, i);
    }
    CHECK(result_of("c", "/tmp/f", "/sd/f") == OK);
    CHECK(result_of("c", "/tmp/f", "/tmp/f/in/f") == ERROR_BAD_REQUEST);
    CHECK(result_of("m", "/tmp/f", "/sd/g") == OK && !is_there("/tmp", "f"));
    CHECK(result_of("m", "/sd/g", "/tmp/f") == OK && !is_there("/sd", "g"));
    for (int i = 0; i < 5; i++) {
        snprintf(path, sizeof path, "/tmp/f/in/%d", i);
        CHECK(file_is(path, 1000 * (size_t)i, i));
        snprintf(path, sizeof path, "/sd/f/in/%d", i);
        CHECK(file_is(path, 1000 * (size_t)i, i));
        remove_name("/sd/f/in", path + sizeof "/sd/f/in/" - 1);
        remove_name("/tmp/f/in", path + sizeof "/sd/f/in/" - 1);
    }
    remove_name("/sd/f", "in");
    remove_name("/sd", "f");
    remove_name("/tmp/f", "in");
    remove_name("/tmp", "f");
}

/* A path of so many bytes, with "/" at its end. */
static const char *long_path(const char *path, size_t length)
{
    static char text[1100];

    memset(text, '/', length);
    memcpy(text, path, strlen(path));
    text[length] = '\0';
    return text;
}

static void test_addresses(void)
{
    ProcessEnd end = run_program("b", "/tmp/a", "/tmp/b");

    check_crashed(&end, "bad address 0x8 in call 46 (file_copy)");
    end = run_program("B", "/tmp/a", "/tmp/b");
    check_crashed(&end, "bad address 0x8 in call 47 (file_move)");

    CHECK(result_of("c", "/tmp/a", long_path("/sd/a", 1023)) == OK && file_is("/sd/a", 1000, 2));
    CHECK(result_of("c", long_path("/tmp/a", 1023), "/sd/b") == OK && file_is("/sd/b", 1000, 2));
    remove_name("/sd", "a");
    CHECK(result_of("c", "/tmp/a", long_path("/sd/a", 1024)) == ERROR_FILE_BAD_NAME);
    CHECK(result_of("c", long_path("/tmp/a", 1024), "/sd/a") == ERROR_FILE_BAD_NAME);
    CHECK(!is_there("/sd", "a") && is_clean("/sd"));
    remove_name("/sd", "b");
}

/* ---- Jobs ---- */

static void test_watched(const char *letter, const char *action)
{
    Started s;

    make_file("/tmp/a", BIG, 3);
    set_slow(true);
    start_program(&s, letter, "/tmp/a", "/sd/a");
    wait_done(s.number, "1");
    CHECK(strcmp(names_in(path_of(s.number, "/jobs")), "1 ") == 0);
    CHECK(open_error(path_of(s.number, "/jobs/1"), OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(open_error(path_of(s.number, "/jobs/2"), OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(path_of(s.number, "/jobs/01"), OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(path_of(s.number, "/jobs/1/x"), OPEN_READ) != OK);
    CHECK(result_beside("w", path_of(s.number, "/jobs/1"), action) == 0);
    set_slow(false);
    wait_end(&s);
    check_worked(letter, &s.end);
    CHECK(file_is("/sd/a", BIG, 3) && is_there("/tmp", "a") == (*letter == 'c'));
    remove_name("/sd", "a");
    wait_programs(0);
}

static void test_wrong_changes(int number)
{
    const DbChange wrong[] = {
        { .action = DB_SET, .key = "1", .value.type = DB_OBJECT },
        { .action = DB_SET, .key = "2", .value.type = DB_OBJECT },
        { .action = DB_SET, .key = "1/done", .value = { .type = DB_INT, .integer = 1 } },
        { .action = DB_REMOVE, .key = "1/done" },
        { .action = DB_MOVE, .key = "1", .new_key = "2" },
    };
    const DbChange remove = { .action = DB_REMOVE, .key = "1" };
    const char *jobs = path_of(number, "/jobs");

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(update(jobs, (DbChange[]){ remove, wrong[i], { 0 } }) == ERROR_NOT_SUPPORTED);
    CHECK(update(jobs, (DbChange[]){ remove, { .action = DB_REMOVE, .key = "2" }, { 0 } }) ==
          ERROR_FILE_NOT_FOUND);
    CHECK(update(path_of(number, ""), (DbChange[]){ { .action = DB_REMOVE, .key = "jobs" }, { 0 } }) ==
          ERROR_FILE_READ_ONLY);
}

static void test_cancel(void)
{
    Started s;

    make_file("/tmp/a", BIG, 3);
    set_slow(true);
    for (int i = 0; i < 2; i++) {
        start_program(&s, i ? "m" : "c", "/tmp/a", "/sd/a");
        wait_done(s.number, "1");
        test_wrong_changes(s.number); /* and none of them did its part that was right */
        CHECK(done_of(s.number, "1") > 0 && !atomic_load(&s.ended));
        const char *jobs = path_of(s.number, "/jobs");
        CHECK(result_beside("r", jobs, "2") == ERROR_NOT_FOUND);
        CHECK(result_beside("r", jobs, "1") == OK);
        Error again = update(jobs, (DbChange[]){ { .action = DB_REMOVE, .key = "1" }, { 0 } });
        CHECK(again == OK || again == ERROR_FILE_NOT_FOUND || again == ERROR_GONE);
        wait_end(&s);
        CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == ERROR_CANCELLED);
        CHECK(file_is("/tmp/a", BIG, 3) && !is_there("/sd", "a") && is_clean("/sd"));
        wait_programs(0);
    }

    /* One of two. */
    start_program(&s, "t", "/tmp/a", "/sd/a");
    wait_done(s.number, "1");
    wait_done(s.number, "2");
    CHECK(strcmp(names_in(path_of(s.number, "/jobs")), "1 2 ") == 0);
    Database *job = open_db(path_of(s.number, "/jobs/1"), OPEN_READ);
    char to[20] = "";
    CHECK(db_get_text(job, "to", to, sizeof to, NULL) == OK && db_close(job) == OK);
    /* The main thread's is the one that may be cancelled: the program checks the other. */
    CHECK(result_beside("r", path_of(s.number, "/jobs"), strcmp(to, "/sd2/a") == 0 ? "1" : "2") == OK);
    set_slow(false);
    wait_end(&s);
    CHECK(s.end.result == ERROR_CANCELLED && file_is("/sd/a", BIG, 3) && !is_there("/sd2", "a"));
    CHECK(is_clean("/sd") && is_clean("/sd2"));
    remove_name("/sd", "a");
    wait_programs(0);
}

/* ---- The end of a program ---- */

static void test_stop(void)
{
    static const char *const letters[] = { "c", "m", "t" };
    Started s;

    set_slow(true);
    for (int i = 0; i < 6; i++) {
        start_program(&s, letters[i % 3], "/tmp/a", "/sd/a");
        wait_done(s.number, "1");
        if (i % 3 == 2)
            wait_done(s.number, "2");
        Database *job = open_db(path_of(s.number, "/jobs/1"), OPEN_READ);
        int64_t done;
        uint64_t start = time_now_us();
        if (i < 3)
            CHECK(process_end(s.number) == OK);
        else
            CHECK(update("/proc", (DbChange[]){ { .action = DB_REMOVE,
                                                  .key = path_of(s.number, "") + 6 }, { 0 } }) == OK);
        wait_end(&s);
        uint32_t ms = (uint32_t)((time_now_us() - start) / 1000);
        log_info("test", "%s: ended after %u ms", letters[i % 3], (unsigned)ms);
        CHECK(ms < SOON_MS);
        CHECK(s.end.reason == PROCESS_STOPPED);
        CHECK(db_get_int(job, "done", &done) == ERROR_GONE && db_close(job) == OK);
        CHECK(file_is("/tmp/a", BIG, 3) && !is_there("/sd", "a") && !is_there("/sd2", "a"));
        CHECK(is_clean("/sd") && is_clean("/sd2"));
        wait_programs(0);
    }
    set_slow(false);
}

/* The program turns into another, which makes the same copy again. */
static void test_replace(void)
{
    static const char *const letters[] = { "p", "P" };

    set_slow(true);
    for (int i = 0; i < 2; i++) {
        CHECK(result_of(letters[i], "/tmp/a", "/sd/a") == OK);
        CHECK(file_is("/tmp/a", BIG, 3) && file_is("/sd/a", BIG, 3) && !is_there("/sd2", "a"));
        CHECK(is_clean("/sd") && is_clean("/sd2"));
        remove_name("/sd", "a");
    }
    set_slow(false);
}

/* While a move removes the originals. */
static void test_too_late(void)
{
    Started s;
    char path[40];

    for (int round = 0; round < 2; round++) {
        make("/sd", "f", "folder", NULL);
        for (int i = 0; i < FEW; i++) {
            snprintf(path, sizeof path, "/sd/f/%d", i);
            make_file(path, 10, i);
        }
        set_slow(true);
        start_program(&s, "m", "/sd/f", "/tmp/f");
        WAIT_SOON(is_there("/tmp", "f"));
        CHECK(!atomic_load(&s.ended));
        CHECK(update(path_of(s.number, "/jobs"), (DbChange[]){ { .action = DB_REMOVE, .key = "1" }, { 0 } }) ==
              ERROR_NOT_SUPPORTED);
        if (round)
            CHECK(process_end(s.number) == OK);
        wait_end(&s);
        set_slow(false);
        CHECK(s.end.reason == (round ? PROCESS_STOPPED : PROCESS_FINISHED));
        CHECK(!is_there("/sd", "f"));
        for (int i = 0; i < FEW; i++) {
            snprintf(path, sizeof path, "/tmp/f/%d", i);
            CHECK(file_is(path, 10, i));
            remove_name("/tmp/f", path + sizeof "/tmp/f/" - 1);
        }
        remove_name("/tmp", "f");
        wait_programs(0);
    }
}

/* ---- A module ---- */

typedef struct {
    Process *process;
    const char *from, *to;
    bool moves;
    atomic_int result;
} ModuleWork;

static void do_module_work(void *arg)
{
    ModuleWork *w = arg;

    atomic_store(&w->result, w->moves ? process_file_move(w->process, w->from, w->to, false)
                                      : process_file_copy(w->process, w->from, w->to, false));
}

static void start_module_work(ModuleWork *w)
{
    atomic_store(&w->result, -1);
    CHECK(thread_create("copier", do_module_work, w, STACK, PRIORITY_NORMAL) != NULL);
}

static Error end_of_module(ModuleWork *w)
{
    WAIT_SOON(atomic_load(&w->result) != -1);
    return (Error)atomic_load(&w->result);
}

/* Also what who subscribed to the folder hears. */
static void test_module(void)
{
    ModuleWork w = { .from = "/tmp/a", .to = "/sd/a" };
    Stream *changes;
    char message[8];
    size_t got;
    int number;

    CHECK(process_add_module("module", &number) == OK);
    w.process = process_use(number);
    Database *jobs = open_db(path_of(number, "/jobs"), OPEN_READ);
    CHECK(db_subscribe(jobs, "", &changes) == OK);

    set_slow(true);
    start_module_work(&w);
    CHECK(stream_read(changes, message, sizeof message, &got, 5000) == OK);
    CHECK(strcmp(names_in(path_of(number, "/jobs")), "1 ") == 0);
    CHECK(stream_read(changes, message, sizeof message, &got, 0) == ERROR_TIME_LIMIT); /* not of `done` */
    wait_done(number, "1");
    process_forget_all(number);
    CHECK(end_of_module(&w) == ERROR_CANCELLED);
    CHECK(stream_read(changes, message, sizeof message, &got, 5000) == OK);
    CHECK(strcmp(names_in(path_of(number, "/jobs")), "") == 0);
    CHECK(!is_there("/sd", "a") && is_clean("/sd"));
    set_slow(false);

    start_module_work(&w); /* it can still copy */
    CHECK(end_of_module(&w) == OK && file_is("/sd/a", BIG, 3));
    remove_name("/sd", "a");
    while (stream_read(changes, message, sizeof message, &got, 0) == OK)
        ;
    w = (ModuleWork){ .process = w.process, .from = "/tmp/a", .to = "/tmp/b", .moves = true };
    start_module_work(&w);
    CHECK(end_of_module(&w) == OK && file_is("/tmp/b", BIG, 3));
    CHECK(stream_read(changes, message, sizeof message, &got, 0) == ERROR_TIME_LIMIT); /* it had no job */
    remove_name("/tmp", "b");
    CHECK(stream_close(changes) == OK && db_close(jobs) == OK);
    process_leave(w.process);
}

/* ---- At any moment ---- */

static void test_any_moment(void)
{
    enum { TOGETHER = 4 };
    static Started s[TOGETHER];
    int stopped = 0;
    unsigned random = 1;

    make_file("/tmp/a", 200000, 4);
    for (int i = 0; i < ROUNDS / TOGETHER; i++) {
        size_t others = processes_list(NULL, 0);
        char to[TOGETHER][20], text[TOGETHER][12];

        for (int j = 0; j < TOGETHER; j++) {
            random = random * 1103515245 + 12345;
            snprintf(text[j], sizeof text[j], "%u", random >> 16);
            snprintf(to[j], sizeof to[j], "%s/x%d", i % 2 ? "/tmp" : "/sd", j);
            start_program(&s[j], "d", to[j], text[j]);
        }
        for (int j = 0; j < TOGETHER; j++) {
            wait_end(&s[j]);
            CHECK(s[j].end.reason == PROCESS_STOPPED ||
                  (s[j].end.reason == PROCESS_FINISHED && s[j].end.result == 0));
            stopped += s[j].end.reason == PROCESS_STOPPED;
        }
        wait_programs(others);
        CHECK(is_clean(i % 2 ? "/tmp" : "/sd"));
        for (int j = 0; j < TOGETHER; j++)
            if (is_there(i % 2 ? "/tmp" : "/sd", to[j] + (i % 2 ? 5 : 4))) {
                CHECK(file_is(to[j], 200000, 4));
                remove_name(i % 2 ? "/tmp" : "/sd", to[j] + (i % 2 ? 5 : 4));
            }
    }
    CHECK(stopped > 0);
}

void kernel_main(void)
{
    make_card(&cards[0], 5000, 4);
    make_card(&cards[1], 5000, 4);
    program_tests_init("use-files");
    process_folder_init();
    fs_init();
    drivers_start(drivers);
    fs_start();
    put_in(&cards[0]);
    wait_for("/sd");
    put_in(&cards[1]);
    wait_for("/sd2");

    test_calls();
    test_addresses();
    put_program();
    size_t before = settled_memory();
    make_file("/tmp/a", 1000, 2);
    test_folder();
    test_watched("c", "copy");
    test_watched("m", "move");
    test_cancel();
    test_stop();
    test_replace();
    test_too_late();
    test_any_moment();
    make_file("/tmp/a", 1000, 2); /* as before */
    check_memory(before);
    make_file("/tmp/a", BIG, 3);
    test_module();
    drivers_stop();
    test_end();
}
