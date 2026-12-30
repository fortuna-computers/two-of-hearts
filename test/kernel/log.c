/* test/pc/log.sh also checks what this prints. */
#include "log.h"

#include <ctype.h>
#include <stdlib.h>

#include "kernel.h"
#include "test.h"

#define THREADS 4
#define LINES 1000
#define BURST 20000 /* several times what the memory has */

#define TEXT_SIZE (64 * 1024 + 1)
static char *text; /* not an array: the board's tests share its small internal memory */

/* Leaves the newest line alone in text, without its newline. Returns what follows the time. */
static const char *last_line(void)
{
    size_t size = log_read(text, LOG_LINE_MAX + 1);

    CHECK(size > 0 && text[size - 1] == '\n');
    text[size ? size - 1 : 0] = '\0';
    char *before = strrchr(text, '\n');
    if (before)
        memmove(text, before + 1, strlen(before + 1) + 1);

    char *p = text;
    while (isdigit((unsigned char)*p))
        p++;
    CHECK(p > text && p[0] == '.');
    CHECK(isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[2]) &&
          isdigit((unsigned char)p[3]));
    CHECK(p[4] == ' ');
    return p + 5;
}

static void test_format(void)
{
    log_info("test", "number %d", 7);
    CHECK(strcmp(last_line(), "test: number 7") == 0);
    log_error("test", "number %d", 7);
    CHECK(strcmp(last_line(), "test: ERROR: number 7") == 0);
    log_info("test", "one\ntwo\x7f");
    CHECK(strcmp(last_line(), "test: one?two?") == 0);
    log_info("test", "%s", "");
    CHECK(strcmp(last_line(), "test: ") == 0);
}

static void test_longest_line(void)
{
    log_info("test", "%s", "");
    const char *line = last_line();
    int room = LOG_LINE_MAX - (int)(line - text) - (int)strlen(line);

    log_info("test", "%0*d", room, 0);
    line = last_line();
    CHECK(strlen(text) == LOG_LINE_MAX);
    CHECK(line[strlen(line) - 1] == '0');

    log_info("test", "%0*d", room + 1, 0);
    line = last_line();
    CHECK(strlen(text) == LOG_LINE_MAX);
    CHECK(strcmp(line + strlen(line) - 4, "0...") == 0);
}

/* The lines in text must be numbered in order and end with the newest. Returns how many. */
static int check_numbered(size_t size, int newest)
{
    int count = 0, wrong = 0, expected = -1;

    text[size] = '\0';
    for (char *line = text; *line; count++) {
        char *end = strchr(line, '\n');
        int number = -1;

        if (!end)
            break;
        *end = '\0';
        if (sscanf(line, "%*u.%*3u test: numbered %d", &number) != 1 ||
            (expected >= 0 && number != expected))
            wrong++;
        expected = number + 1;
        line = end + 1;
    }
    CHECK(wrong == 0);
    CHECK(count == 0 || expected == newest + 1);
    return count;
}

static void test_ring(void)
{
    int newest = 3999; /* over 100 KB */

    for (int i = 0; i <= newest; i++)
        log_info("test", "numbered %d", i);

    size_t size = log_read(text, TEXT_SIZE - 1);
    CHECK(size > 63 * 1024);
    CHECK(check_numbered(size, newest) > 1000);

    size = log_read(text, 100);
    int few = check_numbered(size, newest);
    CHECK(few >= 2 && few <= 4);

    CHECK(log_read(text, 5) == 0);
    CHECK(log_read(text, 0) == 0);
}

static Thread *main_thread;
static atomic_int done;

static void log_many(void *arg)
{
    for (int i = 0; i < LINES; i++) {
        log_info("test", "thread %d line %d", *(int *)arg, i);
        if (i % 100 == 99) /* or some may be lost before the log's thread gets to them */
            log_drain();
    }
    atomic_fetch_add(&done, 1);
    thread_wake(main_thread);
}

static void test_threads(void)
{
    static int numbers[THREADS];

    main_thread = thread_self();
    for (int i = 0; i < THREADS; i++) {
        numbers[i] = i;
        CHECK(thread_create("log", log_many, &numbers[i], 4096, PRIORITY_NORMAL) != NULL);
    }
    while (atomic_load(&done) < THREADS)
        thread_sleep(FOREVER);
}

/* log.sh checks that they come in this order. */
static void test_text_after_lines(void)
{
    for (int i = 0; i < 100; i++)
        log_info("test", "early %d", i);
    test_print("MARK: early\n");
    log_drain(); /* nothing to send */
    log_drain();
}

/* log.sh checks what comes to the terminal, and when. */
static void test_console_off(void)
{
    log_set_console(true); /* already on */
    log_set_console(false);
    log_info("test", "hidden 0");
    log_set_console(false); /* twice is as once */
    log_info("test", "hidden 1");
    CHECK(strcmp(last_line(), "test: hidden 1") == 0);
    test_print("MARK: on\n");
    log_set_console(true);
    log_info("test", "shown");
    log_drain();

    /* More than the memory has. */
    log_set_console(false);
    for (int i = 0; i < 4000; i++)
        log_info("test", "many %d", i);
    test_print("MARK: many\n");
    log_set_console(true);
    test_print("MARK: end\n");
}

/* log.sh doesn't read meanwhile, and then counts the lines and those that were lost. */
static void test_burst(void)
{
    for (int i = 0; i < BURST; i++)
        log_info("test", "burst %d", i);
}

/* After an empty start the log's thread has already started. Alone, TEST_CASE says what to do: thread
 * starts it, and burst also tests only that. */
void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE");

    if (wanted)
        log_start();
    if (wanted && strcmp(wanted, "burst") == 0) {
        test_burst();
        test_end();
    }
    text = mem_alloc(TEXT_SIZE);
    CHECK(text != NULL);
    test_format();
    test_longest_line();
    test_ring();
    test_threads();
    test_text_after_lines();
    test_console_off();
    test_end();
}
