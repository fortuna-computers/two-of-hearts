/* A program uses the small devices, the whole way from its calls to the module. Its restart, through
 * /dev/power, is in test/pc/power.c and test/nano/power.c. */
#include <stdlib.h>

#include "program-tests.h"

#include "clock.h"
#include "process/process_internal.h"

#define SECOND INT64_C(1000000)
#define PARTS 4 /* the log keeps the lines of one */
#define LINES 250
#define WRITERS 2

static void test_clock(void)
{
    int64_t before = clock_now() - (int64_t)time_now_us();

    check_works("c", "", NULL);
    int64_t moved = clock_now() - (int64_t)time_now_us() - before;
    CHECK(moved > -5 * SECOND && moved < 5 * SECOND); /* the program put it back */
}

static void test_others(void)
{
    static const char *const letters[] = { "r", "n", "l", "p" };

    for (size_t i = 0; i < sizeof letters / sizeof letters[0]; i++)
        check_works(letters[i], "", NULL);
}

/* ---- Two programs that write at once ---- */

static const char *const writers[WRITERS] = { "first", "second" };

static void start_writer(Started *s, const char *name, int from)
{
    char from_text[8], count[8];
    const char *args[] = { name, "w", from_text, count, NULL };

    snprintf(from_text, sizeof from_text, "%d", from);
    snprintf(count, sizeof count, "%d", LINES);
    *s = (Started){ 0 };
    CHECK(process_start_file(name, program, program_size, &(ProcessArguments){ .args = args }, on_end, s,
                             &s->number) == CODE_OK);
}

/* The text must be the 79 bytes that the program wrote, with this number. */
static bool is_whole(const char *text, int number)
{
    char expected[80];

    memset(expected, 'a' + number % 26, sizeof expected);
    snprintf(expected, 5, "%04d", number);
    expected[4] = ' ';
    expected[79] = '\0';
    return strcmp(text, expected) == 0;
}

/* Each one's lines, all and in their order. */
static void check_lines(int from)
{
    int next[WRITERS] = { from, from }, wrong = 0;

    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    for (char *line = log_text, *end; (end = strchr(line, '\n')); line = end + 1) {
        *end = '\0';
        for (int i = 0; i < WRITERS; i++) {
            char start[16];
            size_t length = (size_t)snprintf(start, sizeof start, " %s: ", writers[i]);
            const char *found = strstr(line, start);

            if (!found || atoi(found + length) < from)
                continue; /* another's, or of the part before */
            if (is_whole(found + length, next[i]))
                next[i]++;
            else
                wrong++;
        }
    }
    CHECK(wrong == 0);
    CHECK(next[0] == from + LINES && next[1] == from + LINES);
}

static void test_two_writers(void)
{
    for (int part = 0; part < PARTS; part++) {
        Started started[WRITERS];

        for (int i = 0; i < WRITERS; i++)
            start_writer(&started[i], writers[i], part * LINES);
        for (int i = 0; i < WRITERS; i++) {
            wait_end(&started[i]);
            check_worked("w", &started[i].end);
        }
        check_lines(part * LINES);
    }
}

/* ---- Stopped in the middle of a long write ---- */

#ifdef ESP_PLATFORM
size_t code_kernel_stack_used(const Code *code); /* platform/nano/nano.h */
#endif

/* The resolver and the log are in the kernel's stack together. Only the board can measure it. */
static void check_stack(int number)
{
#ifdef ESP_PLATFORM
    Process *process = process_use(number);
    size_t used = code_kernel_stack_used(process->code);

    log_info("test", "writing in /dev/log: %u bytes of the kernel's stack", (unsigned)used);
    CHECK(used < 8 * KB);
    process_leave(process);
#else
    (void)number;
#endif
}

static void test_stopped(void)
{
    Started s;

    start_program(&s, "f", "", NULL);
    WAIT_SOON(logged_times(" devices: 0100 ") > 0 || atomic_load(&s.ended));
    CHECK(!atomic_load(&s.ended));
    check_stack(s.number);
    uint64_t start_us = time_now_us();
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    CHECK(time_now_us() - start_us < 2 * (uint64_t)SECOND);
    check_works("l", "", NULL); /* the turn is free */
}

void kernel_main(void)
{
    program_tests_init("devices");
    test_clock();
    test_others();
    test_two_writers();
    test_stopped();
    processes_end();
    test_end();
}
