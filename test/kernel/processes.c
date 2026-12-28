/* The list of programs and the kernel calls. A stuck program is in test/platform/stuck.c. */
#include <stdlib.h>

#include "log.h"
#include "process.h"
#include "test.h"

#define MANY 20
#define MB (1024 * 1024)

/* ---- Starting programs and waiting for their end ---- */

typedef struct {
    int number;
    ProcessEnd end;
    int event_number;
    atomic_int events;
} Started;

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    Started *s = arg;

    s->end = *end;
    s->event_number = number;
    atomic_fetch_add(&s->events, 1);
}

static void start_as(Started *s, const char *file_name, const char *name)
{
    size_t size;
    void *file = program_file(file_name, &size);

    *s = (Started){ 0 };
    CodeStatus status = process_start_file(name, file, size, on_end, s, &s->number);
    mem_free(file);
    CHECK(status == CODE_OK);
    if (status != CODE_OK)
        test_end();
    CHECK(s->number > 0);
}

static void start(Started *s, const char *name)
{
    start_as(s, name, name);
}

/* Until it is off the list too. */
static void wait_end(Started *s)
{
    while (atomic_load(&s->events) == 0)
        thread_sleep(1);
    CHECK(atomic_load(&s->events) == 1);
    CHECK(s->event_number == s->number);
    CHECK(!process_end(s->number));
}

static void check_result(const char *name, int result)
{
    Started s;

    start(&s, name);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED);
    CHECK(s.end.result == result);
}

/* ---- The log ---- */

#define LOG_TEXT_SIZE (64 * 1024 + 1)

static char *log_text; /* not a plain array: the Nano's internal memory has no room for it */

/* How many lines of the log end in this text. */
static int count_lines(const char *text)
{
    size_t length = strlen(text);
    int count = 0;

    log_text[log_read(log_text, LOG_TEXT_SIZE - 1)] = '\0';
    for (const char *p = log_text; (p = strstr(p, text)); p += length)
        if (p[length] == '\n')
            count++;
    return count;
}

/* Whether the log tells this crash once. On the board only the start of the reason is known: it
 * ends in a position in the program, which the PC tool explains. */
static bool crash_logged(const char *name, int number, const char *reason, bool whole)
{
    char text[200];

    snprintf(text, sizeof text, " program: ERROR: %s (%d) crashed: %s", name, number, reason);
    if (whole)
        return count_lines(text) == 1;
    log_text[log_read(log_text, LOG_TEXT_SIZE - 1)] = '\0';
    const char *found = strstr(log_text, text);
    return found && !strstr(found + 1, text);
}

static void wait_line(const char *text)
{
    while (count_lines(text) == 0)
        thread_sleep(1);
}

/* ---- Finished ---- */

static void test_finished(void)
{
    check_result("answer", 42);
    check_result("negative", -7);
    check_result("exit-deep", -5);
}

static void test_not_started(void)
{
    static const char text[] = "This is only a text, long enough to have the header of a program.";
    int number = -1;

    CHECK(process_start_file("text", text, sizeof text, on_end, NULL, &number) ==
          CODE_NOT_A_PROGRAM);
    CHECK(number == -1);
}

/* ---- Crashed ---- */

static void check_crash(const char *name, const char *reason, bool whole)
{
    Started s;

    start(&s, name);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_CRASHED);
    CHECK(crash_logged(name, s.number, reason, whole));
    char text[64];
    snprintf(text, sizeof text, " %s: still here", name);
    CHECK(count_lines(text) == 0);
}

static void test_crashed(void)
{
    Started other;

    start_as(&other, "sleep-forever", "other");
    wait_line(" other: sleeping");

#ifdef ESP_PLATFORM
    check_crash("bad-write", "write to 0x8, in position 0x", false);
#else
    check_crash("bad-write", "write to 0x8, in crash, bad-write.c:8", true);
#endif
    check_crash("log-bad-address", "bad address 0x8 in call 3 (log)", true);
    check_crash("call-unknown", "unknown call 77", true);
    check_crash("call-zero", "unknown call 0", true);
    check_crash("call-negative", "unknown call -1", true);

    Started s;
    start(&s, "log-too-long");
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_CRASHED);

    CHECK(atomic_load(&other.events) == 0);
    CHECK(process_end(other.number));
    wait_end(&other);
    CHECK(other.end.reason == PROCESS_STOPPED);
    CHECK(count_lines(" other: woke up") == 0);
}

/* ---- Stopped ---- */

static void check_stop(Started *s)
{
    uint64_t start_us = time_now_us();

    CHECK(process_end(s->number));
    wait_end(s);
    CHECK(s->end.reason == PROCESS_STOPPED);
    CHECK(time_now_us() - start_us < SOON_US);
}

static void test_stopped(void)
{
    Started s;

    start_as(&s, "sleep-long", "long");
    wait_line(" long: sleeping");
    thread_sleep(20);
    check_stop(&s);

    start_as(&s, "sleep-forever", "forever");
    wait_line(" forever: sleeping");
    thread_sleep(20);
    check_stop(&s);

    start(&s, "call-loop");
    thread_sleep(20);
    check_stop(&s);

    for (int i = 0; i < 50; i++) {
        start(&s, "call-loop");
        check_stop(&s);
    }

    CHECK(!process_end(0));
    CHECK(!process_end(-1));
    CHECK(!process_end(s.number + 1));
}

/* ---- Many ---- */

static size_t memory_left(void)
{
    size_t fits = 0, too_much = 64 * MB;

    while (too_much - fits > 1) {
        size_t size = fits + (too_much - fits) / 2;
        void *p = mem_alloc(size);

        if (p)
            fits = size;
        else
            too_much = size;
        mem_free(p);
    }
    return fits;
}

/* The last threads may still be ending. */
static void check_memory_left(size_t expected)
{
    WAIT_SOON(memory_left() == expected);
    CHECK(memory_left() == expected);
}

static void test_numbers(void)
{
    size_t before = memory_left();
    int last = 0;

    for (int i = 0; i < 100; i++) {
        Started s;

        start(&s, "answer");
        CHECK(s.number > last);
        last = s.number;
        wait_end(&s);
    }
    check_memory_left(before);
}

static void test_many_at_once(void)
{
    static Started all[MANY];
    char name[8], line[32];

    for (int i = 0; i < MANY; i++) {
        snprintf(name, sizeof name, "many%02d", i);
        start_as(&all[i], "log-many", name);
    }
    for (int i = 0; i < MANY; i++) {
        wait_end(&all[i]);
        CHECK(all[i].end.reason == PROCESS_FINISHED);
    }
    for (int i = 0; i < MANY; i++)
        for (int j = 0; j < 50; j++) {
            snprintf(line, sizeof line, " many%02d: line %02d", i, j);
            CHECK(count_lines(line) == 1);
        }
}

/* ---- The calls ---- */

static void test_log(void)
{
    Started s;
    char xs[201];

    start_as(&s, "log-texts", "texts");
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED);

    memset(xs, 'x', 200);
    xs[200] = '\0';
    CHECK(count_lines(" texts: constant") == 1);
    CHECK(count_lines(" texts: ") == 2);
    CHECK(count_lines(" texts: two?lines") == 1);
    CHECK(count_lines(" texts: end") == 1);
    CHECK(count_lines("xxx...") == 2); /* 256 and 257 don't fit beside the name */

    char whole[220];
    snprintf(whole, sizeof whole, " texts: %s", xs);
    CHECK(count_lines(whole) == 1);

    /* Cut lines are exactly as long as allowed. */
    int cut = 0;
    for (char *line = log_text, *end; (end = strchr(line, '\n')); line = end + 1)
        if (end - line >= 6 && memcmp(end - 6, "xxx...", 6) == 0) {
            CHECK(end - line == LOG_LINE_MAX);
            cut++;
        }
    CHECK(cut == 2);
}

static void test_sleep(void)
{
    uint64_t start_us = time_now_us();
    Started s;

    start(&s, "sleep-short");
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED);
    CHECK(time_now_us() - start_us >= 50000);
}

/* ---- Paused ---- */

/* The last number that log-count logged, or -1. Also checks that none is missing. */
static int last_count(const char *name)
{
    char text[32];
    int last = -1;

    int length = snprintf(text, sizeof text, " %s: count ", name);
    log_text[log_read(log_text, LOG_TEXT_SIZE - 1)] = '\0';
    for (const char *p = log_text; (p = strstr(p, text)); p += length) {
        int count = atoi(p + length);

        CHECK(last < 0 || count == last + 1);
        last = count;
    }
    return last;
}

static void wait_count(const char *name, int count)
{
    while (last_count(name) < count)
        thread_sleep(1);
}

static void test_paused(void)
{
    Started before, after, sleeping;

    start_as(&before, "log-count", "before");
    wait_count("before", 5);
    processes_pause();
    processes_pause(); /* twice is as once */
    thread_sleep(20); /* a call may be ending */
    int count = last_count("before");

    start_as(&after, "log-count", "after");
    thread_sleep(100);
    CHECK(last_count("before") == count);
    CHECK(last_count("after") == -1);

    processes_resume();
    wait_count("before", count + 5);
    wait_count("after", 5);

    /* The time goes on for a program that sleeps. */
    start_as(&sleeping, "sleep-short", "sleeping");
    thread_sleep(10);
    processes_pause();
    thread_sleep(150);
    CHECK(atomic_load(&sleeping.events) == 0);
    check_stop(&before); /* also while paused */
    uint64_t start_us = time_now_us();
    processes_resume();
    wait_end(&sleeping);
    CHECK(sleeping.end.reason == PROCESS_FINISHED);
    CHECK(time_now_us() - start_us < 45000);
    check_stop(&after);

    processes_pause(); /* with none */
    processes_resume();
}

/* Pauses at any moment of a short life. */
static void test_paused_at_the_end(void)
{
    unsigned time = 1;

    for (int i = 0; i < 220; i++) {
        bool crashes = i >= 200;
        Started s;

        start(&s, crashes ? "bad-write" : "answer");
        time = time * 1103515245 + 12345;
        uint64_t end = time_now_us() + (time >> 16) % 300;
        while (time_now_us() < end)
            ;
        processes_pause();
        processes_resume();
        wait_end(&s);
        CHECK(s.end.reason == (crashes ? PROCESS_CRASHED : PROCESS_FINISHED));
    }
}

/* ---- The end of all ---- */

static void test_stop_all(void)
{
    static const char *const names[] = {
        "sleep-long", "sleep-forever", "call-loop", "answer", "call-loop"
    };
    static Started all[5];
    int number;
    size_t size;

    for (int i = 0; i < 5; i++) {
        start(&all[i], names[i]);
        if (i == 3)
            while (atomic_load(&all[i].events) == 0) /* this one has ended */
                thread_sleep(1);
    }
    processes_end();
    for (int i = 0; i < 5; i++) {
        CHECK(atomic_load(&all[i].events) == 1); /* also waited for */
        CHECK(all[i].end.reason == (i == 3 ? PROCESS_FINISHED : PROCESS_STOPPED));
        CHECK(!process_end(all[i].number));
    }
    processes_end(); /* with none */

    void *file = program_file("answer", &size);
    size_t before = memory_left();
    CHECK(process_start_file("answer", file, size, on_end, NULL, &number) == CODE_REFUSED);
    CHECK(memory_left() == before);
    mem_free(file);
}

void kernel_main(void)
{
    log_text = mem_alloc(LOG_TEXT_SIZE);
    CHECK(log_text != NULL);
    if (!log_text)
        test_end();
    processes_init();
    test_finished();
    test_not_started();
    test_crashed();
    test_stopped();
    test_numbers();
    test_log(); /* before the log is full of other lines */
    test_many_at_once();
    test_sleep();
    test_paused();
    test_paused_at_the_end();
    test_stop_all();
    test_end();
}
