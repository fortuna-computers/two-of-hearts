/* The threads that programs start, and /proc/12/threads. The programs are use-threads.c of test/programs/. */
#include "program-tests.h"

#include <stdlib.h>

#include "block.h"
#include "process/locks.h"
#include "process/process_internal.h"
#include "stream.h"

#define FILE_PATH "/tmp/file"

#ifdef ESP_PLATFORM /* with memory protection, one of the 8 areas for each */
#define AT_ONCE "7"
#define COUNTING 7
#define COUNTING_TEXT "7"
#define PROGRAMS 200
#else
#define AT_ONCE "32"
#define COUNTING 8
#define COUNTING_TEXT "8"
#define PROGRAMS 1000
#endif

/* ThreadSanitizer delays the signal that stops a thread until it calls something. */
#ifdef __SANITIZE_THREAD__
#define STUCK ""
#else
#define STUCK "s"
#endif

/* Only for the thread of the test. */
static const char *path_of(int number, const char *inside)
{
    static char path[60];

    snprintf(path, sizeof path, "/proc/%d%s", number, inside);
    return path;
}

/* ---- The end ---- */

/* The next one to take the lock of the file is told that a thread ended with it. */
static bool lock_was_left(void)
{
    static const Process own = { .name = "own", .number = 77 };
    OpenResource *open;
    bool died = false;

    CHECK(resolver_open(FILE_PATH, OPEN_READ, &open) == OK);
    CHECK(resource_lock(&own, open, "", 0, &died) == OK && resource_unlock(open) == OK);
    resolver_close(open);
    return died;
}

/* The file stays open, or what its lock says would be forgotten. */
static ProcessEnd end_with(const char *how)
{
    char text[3];
    OpenResource *open;

    CHECK(resolver_open(FILE_PATH, OPEN_READ, &open) == OK);
    snprintf(text, sizeof text, "%s%s", how, STUCK);
    ProcessEnd end = run_program("x", FILE_PATH, text);
    CHECK(lock_was_left());
    resolver_close(open);
    return end;
}

static void test_ends(void)
{
    Started s;
    ProcessEnd end = end_with("r");

    CHECK(end.reason == PROCESS_FINISHED && end.result == 5);
    end = end_with("e");
    CHECK(end.reason == PROCESS_FINISHED && end.result == 6);
    end = end_with("c");
    check_crashed(&end, "write to 0x8");
    check_crashed(&end, " (thread decode)\n");
    end = end_with("b");
    check_crashed(&end, "bad address 0x8 in call 10 (stream_write) (thread decode)\n");
    end = end_with("f");
    check_crashed(&end, "bad function 0x8");
    check_crashed(&end, " (thread decode)\n");
    end = end_with("m");
    check_crashed(&end, "write to 0x8");
    CHECK(logged_times("(thread decode)") == 3); /* the main one isn't named */
    end = end_with("2");
    check_crashed(&end, "write to 0x8");

    start_waiting(&s, "x", FILE_PATH, "w" STUCK);
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    wait_programs(0);
}

static void test_wrong_stacks(void)
{
    ProcessEnd end = run_program("w", FILE_PATH, "1");

    check_crashed(&end, "bad address 0x10 in call 43 (thread_start)\n");
    end = run_program("w", FILE_PATH, "2");
    check_crashed(&end, "in call 43 (thread_start)\n");
    end = run_program("w", FILE_PATH, "3");
    check_crashed(&end, "in call 43 (thread_start)\n");
    wait_programs(0);
}

/* At any moment of the start and of the end of its threads. */
static void test_any_moment(void)
{
    enum { TOGETHER = 4 };
    Started s[TOGETHER];
    unsigned random = 1;

    for (int i = 0; i < PROGRAMS / TOGETHER; i++) {
        char time[TOGETHER][8];

        for (int j = 0; j < TOGETHER; j++) {
            random = random * 1103515245 + 12345;
            snprintf(time[j], sizeof time[j], "%u", (random >> 16) % 1000);
            start_program(&s[j], "r", FILE_PATH, time[j]);
        }
        process_end(s[i % TOGETHER].number);
        for (int j = 0; j < TOGETHER; j++) {
            wait_end(&s[j]);
            CHECK(s[j].end.reason != PROCESS_CRASHED);
            CHECK(s[j].end.reason == PROCESS_STOPPED || s[j].end.result == 0 || s[j].end.result == 6);
        }
    }
    wait_programs(0);
}

/* ---- The folder ---- */

static bool thread_is(int number, const char *thread, const char *key, const char *text)
{
    char inside[40];

    snprintf(inside, sizeof inside, "/threads/%s/info", thread);
    Database *db = open_db(path_of(number, inside), OPEN_READ);
    bool same = text_is(db, key, text);
    CHECK(db_close(db) == OK);
    return same;
}

static void test_folder(void)
{
    Started s;
    Stream *pipe;
    const DbChange remove[] = { { .action = DB_REMOVE, .key = "2" }, { 0 } };

    start_waiting(&s, "l", FILE_PATH, "");
    CHECK(strcmp(names_in(path_of(s.number, "")), "info jobs settings shared signals threads ") == 0);
    CHECK(strcmp(names_in(path_of(s.number, "/threads")), "1 2 3 ") == 0);
    CHECK(strcmp(names_in(path_of(s.number, "/threads/2")), "info shared ") == 0);
    CHECK(strcmp(names_in(path_of(s.number, "/threads/2/info")),
                 "name state cpu stack stack_used waits_for ") == 0);
    CHECK(open_error(path_of(s.number, "/threads/2/info"), OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    static const char *const missing[] = { "/threads/4", "/threads/0", "/threads/02", "/threads/x",
                                           "/threads/2/x", "/threads/2/info/name", "/threadsx" };
    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++)
        CHECK(open_error(path_of(s.number, missing[i]), OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(update(path_of(s.number, "/threads"), remove) == ERROR_NOT_SUPPORTED);
    CHECK(update(path_of(s.number, ""), (DbChange[]){ { .action = DB_REMOVE, .key = "threads" }, { 0 } }) ==
          ERROR_FILE_READ_ONLY);

    WAIT_SOON(thread_is(s.number, "2", "waits_for", "/shared/pipe"));
    CHECK(thread_is(s.number, "1", "name", "use-threads") && thread_is(s.number, "2", "name", "reader"));
    CHECK(thread_is(s.number, "2", "waits_for", "/shared/pipe") && thread_is(s.number, "2", "state", "waiting"));
    CHECK(thread_is(s.number, "3", "waits_for", "") && thread_is(s.number, "3", "state", "running"));
    processes_pause();
    CHECK(thread_is(s.number, "2", "state", "paused") && thread_is(s.number, "3", "state", "paused"));
    processes_resume();

    Database *info = open_db(path_of(s.number, "/threads/2/info"), OPEN_READ);
    Database *again = open_db(path_of(s.number, "/threads/2/info"), OPEN_READ);
    Database *third = open_db(path_of(s.number, "/threads/3/info"), OPEN_READ);
    CHECK(int_of(info, "stack") >= 8192 && int_of(info, "stack_used") > 0);
    WAIT_SOON(int_of(third, "cpu") > 0);
    CHECK(int_of(third, "cpu") > 0);

    /* It reads, and ends. */
    int waiting = logged_times(": waiting\n");
    CHECK(stream_open("/shared/pipe", OPEN_WRITE, &pipe, 0) == OK);
    CHECK(stream_write(pipe, "a", 1, NULL, 0) == OK && stream_close(pipe) == OK);
    WAIT_SOON(strcmp(names_in(path_of(s.number, "/threads")), "1 3 ") == 0);
    CHECK(strcmp(names_in(path_of(s.number, "/threads")), "1 3 ") == 0);
    CHECK(type_error(info, "name") == ERROR_GONE && type_error(again, "name") == ERROR_GONE);
    WAIT_SOON(logged_times(": waiting\n") > waiting);
    /* The write of its line is a wait too, on /dev/log, which may still go on when the line is there. */
    WAIT_SOON(thread_is(s.number, "1", "state", "waiting") && thread_is(s.number, "1", "waits_for", ""));
    CHECK(thread_is(s.number, "1", "state", "waiting") && thread_is(s.number, "1", "waits_for", ""));

    ProcessThreadInfo list[1];
    CHECK(process_threads_list(s.number, list, 1) == 2 && list[0].number == 1);
    CHECK(process_threads_list(s.number + 1, list, 1) == 0);
    process_end(s.number);
    wait_end(&s);
    wait_programs(0);
    CHECK(type_error(third, "name") == ERROR_GONE);
    CHECK(db_close(info) == OK && db_close(again) == OK && db_close(third) == OK);
}

/* While threads start and end all the time. */
static void test_busy_folder(void)
{
    Started s;
    int found = 0;

    start_waiting(&s, "f", FILE_PATH, "");
    for (int i = 0; i < 300 || found < 5; i++) {
        const char *names = names_in(path_of(s.number, "/threads"));
        char inside[40];
        Database *db;
        int last = 1;

        CHECK(strncmp(names, "1 ", 2) == 0);
        for (const char *at = names; *at; at = strchr(at, ' ') + 1)
            last = atoi(at);
        snprintf(inside, sizeof inside, "/threads/%d/info", last);
        Error e = db_open(path_of(s.number, inside), OPEN_READ, &db, NULL, 0);
        CHECK(e == OK || e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE);
        if (e != OK)
            continue;
        e = type_error(db, "state");
        CHECK(e == OK || e == ERROR_GONE);
        found += e == OK && last != 1;
        CHECK(db_close(db) == OK);
        if (i > 100000)
            break;
    }
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    wait_programs(0);
}

/* ---- The pause ---- */

static void read_counts(uint32_t counts[COUNTING])
{
    Block *block;

    CHECK(block_open(FILE_PATH, OPEN_READ, &block) == OK);
    CHECK(block_read(block, 0, counts, COUNTING * sizeof counts[0], NULL) == OK && block_close(block) == OK);
}

static bool all_differ(const uint32_t before[COUNTING])
{
    uint32_t now[COUNTING];

    read_counts(now);
    for (int i = 0; i < COUNTING; i++)
        if (now[i] == before[i])
            return false;
    return true;
}

static void test_pause(void)
{
    Started s;
    char zeros[COUNTING * sizeof(uint32_t) + 1];
    uint32_t before[COUNTING], after[COUNTING];

    memset(zeros, '0', sizeof zeros);
    zeros[sizeof zeros - 1] = '\0';
    put_text(FILE_PATH, zeros);
    start_waiting(&s, "p", FILE_PATH, COUNTING_TEXT);
    for (int i = 0; i < 5; i++) {
        read_counts(before);
        WAIT_SOON(all_differ(before));
        CHECK(all_differ(before));
        CHECK(update(path_of(s.number, ""),
                     (DbChange[]){ { .action = DB_SET, .key = "pause", .value.type = DB_OBJECT }, { 0 } }) == OK);
        /* A call in progress when the pause came may still end, on a busy PC some time later. */
        WAIT_SOON((read_counts(before), thread_sleep(30), read_counts(after),
                   memcmp(before, after, sizeof before) == 0));
        thread_sleep(30);
        read_counts(before);
        CHECK(memcmp(before, after, sizeof before) == 0);
        CHECK(update(path_of(s.number, ""), (DbChange[]){ { .action = DB_REMOVE, .key = "pause" }, { 0 } }) ==
              OK);
    }
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    wait_programs(0);
}

void kernel_main(void)
{
    char one[12];

    program_tests_init("use-threads");
    put_text(FILE_PATH, "hello");
    put_text("/tmp/written", "0123456789");
    create_shared("pipe", "stream", "queue", NULL, 4096);
    create_shared("block", "block", "size", NULL, 4);

    check_works("e", FILE_PATH, "");
    size_t before = settled_memory();
    check_works("s", FILE_PATH, AT_ONCE);
    check_works("e", FILE_PATH, "");
    snprintf(one, sizeof one, "%d", 4096 + THREAD_KERNEL_STACK_SIZE);
    check_works("m", FILE_PATH, one);
    check_works("c", FILE_PATH, "");
    check_works("g", FILE_PATH, "");
    check_works("o", FILE_PATH, "12"); /* on the Nano more than there are areas */
    test_wrong_stacks();
    test_ends();
    test_folder();
    test_busy_folder();
    test_any_moment();
    put_text(FILE_PATH, "hello"); /* as before */
    check_memory(before);
    test_pause();
    test_end();
}
