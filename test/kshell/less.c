/* The output of a command, its rows, and the less mode. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "internal.h"
#include "kernel.h"
#include "platform_limits.h"
#include "test.h"

#define MARK(color) (char)(COLOR_MARK + (color))

static bool ends_in(OutputText output, const char *end)
{
    size_t size = strlen(end);

    return output.size >= size && memcmp(output.text + output.size - size, end, size) == 0;
}

/* ---- The output ---- */

static size_t fill_with_text(char *buf, size_t size)
{
    CHECK(size > 10);
    memcpy(buf, "x\ny\x11z\n", 6);
    return 6;
}

static void test_output(void)
{
    static const char wanted[] = { 'a', '\n', MARK(COLOR_ERROR), 'b', '?', 'c', '1',
                                   MARK(COLOR_NORMAL), 'x', '\n', 'y', '?', 'z', '\n' };

    output_clear();
    kshell_print(COLOR_NORMAL, "a\n");
    kshell_print(COLOR_ERROR, "b\x1b%s", "c");
    kshell_print(COLOR_ERROR, "%d", 1);
    kshell_print_log(fill_with_text);
    output_finish();
    OutputText output = output_text();
    CHECK(output.size == sizeof wanted && memcmp(output.text, wanted, sizeof wanted) == 0);
    CHECK(!output.show_end);

    output_clear();
    kshell_print(COLOR_NORMAL, "a");
    output_show_end();
    output_finish();
    output_finish();
    kshell_print(COLOR_NORMAL, "too late");
    output = output_text();
    CHECK(output.size == 2 && ends_in(output, "a\n") && output.show_end);

    output_clear();
    output_finish();
    CHECK(output_text().size == 0);
}

/* ---- The log ---- */

static const char *log_lines; /* what fill_with_lines gives */

static size_t fill_with_lines(char *buf, size_t size)
{
    size_t length = strlen(log_lines);

    CHECK(length <= size);
    memcpy(buf, log_lines, length);
    return length;
}

static void check_log(const char *lines, const char *wanted, size_t wanted_size, int line)
{
    log_lines = lines;
    output_clear();
    kshell_print_log(fill_with_lines);
    OutputText output = output_text();
    test_check(output.size == wanted_size && memcmp(output.text, wanted, wanted_size) == 0,
               __FILE__, line, lines);
}

#define LOGS(lines, wanted) check_log(lines, wanted, sizeof wanted - 1, __LINE__)

/* The marks: "\x18" dim, "\x1e" the source, "\x17" normal, "\x19" an error. */
static void test_log(void)
{
    static_assert(COLOR_MARK + COLOR_DIM == 0x18 && COLOR_MARK + COLOR_SOURCE == 0x1e &&
                      COLOR_MARK + COLOR_NORMAL == 0x17 && COLOR_MARK + COLOR_ERROR == 0x19,
                  "the marks below");

    LOGS("0.001 fs: mounted\n",
         "\x18" "0.001 " "\x1e" "fs: " "\x17" "mounted\n");
    LOGS("12.345 net: ERROR: no answer\n13.000 net: up\n",
         "\x18" "12.345 " "\x1e" "net: " "\x19" "ERROR: no answer\n"
         "\x18" "13.000 " "\x1e" "net: " "\x17" "up\n");
    LOGS("1.000 sd: said ERROR: twice\n",
         "\x18" "1.000 " "\x1e" "sd: " "\x17" "said ERROR: twice\n");
    LOGS("(12 older lines were lost)\n", "(12 older lines were lost)\n");
    LOGS("unted: yes\n1.00 sd: short\n.000 sd: none\n",
         "unted: yes\n1.00 sd: short\n.000 sd: none\n");
    LOGS("2.000 no part here\n", "2.000 no part here\n");
    LOGS("", "");
}

/* As long as the log, of the shortest lines, each with its number. */
#define SHORT_LINE 11 /* "0.000 a: x\n" */

static size_t fill_with_short_lines(char *buf, size_t size)
{
    size_t lines = (LOG_SIZE < size ? LOG_SIZE : size) / SHORT_LINE;

    for (size_t i = 0; i < lines; i++) {
        char line[SHORT_LINE + 1];

        snprintf(line, sizeof line, "0.%03u a: %c\n", (unsigned)(i % 1000), 'a' + (int)(i % 26));
        memcpy(buf + i * SHORT_LINE, line, SHORT_LINE);
    }
    return lines * SHORT_LINE;
}

static void test_long_log(void)
{
    output_clear();
    kshell_print_log(fill_with_short_lines);
    OutputText output = output_text();
    /* All of the log, if the output is at least twice its size. */
    size_t room = KSHELL_OUTPUT_SIZE / 2 < LOG_SIZE ? KSHELL_OUTPUT_SIZE / 2 : LOG_SIZE;
    size_t lines = room / SHORT_LINE, at = 0;

    CHECK(output.size == lines * (SHORT_LINE + 3));
    if (output.size != lines * (SHORT_LINE + 3))
        return;
    for (size_t i = 0; i < lines; i++, at += SHORT_LINE + 3) {
        char wanted[SHORT_LINE + 4];

        snprintf(wanted, sizeof wanted, "\x18" "0.%03u " "\x1e" "a: " "\x17" "%c\n",
                 (unsigned)(i % 1000), 'a' + (int)(i % 26));
        if (memcmp(output.text + at, wanted, SHORT_LINE + 3) != 0) {
            CHECK(!"the line");
            return;
        }
    }
}

/* Prints lines of 64 bytes until only this many are free. */
static void fill_output(int left)
{
    output_clear();
    for (int i = 0; i < KSHELL_OUTPUT_SIZE / 64 - 1; i++)
        kshell_print(COLOR_NORMAL, "%063d\n", i);
    kshell_print(COLOR_NORMAL, "%0*d", 64 - left, 0);
}

static void test_output_limit(void)
{
    char too_long[64];
    int length = snprintf(too_long, sizeof too_long, "\n\x18(the rest didn't fit in %d KB)\n",
                          KSHELL_OUTPUT_SIZE / 1024);

    fill_output(1);
    kshell_print(COLOR_NORMAL, "\n");
    output_finish();
    CHECK(output_text().size == KSHELL_OUTPUT_SIZE && ends_in(output_text(), "0\n"));

    fill_output(1);
    kshell_print(COLOR_NORMAL, "zy");
    kshell_print(COLOR_NORMAL, "x");
    output_finish();
    OutputText output = output_text();
    CHECK(output.size == KSHELL_OUTPUT_SIZE + (size_t)length);
    CHECK(output.text[KSHELL_OUTPUT_SIZE - 1] == 'z');
    CHECK(output.text[KSHELL_OUTPUT_SIZE] == MARK(COLOR_DIM) && ends_in(output, too_long + 2));

    fill_output(0);
    kshell_print(COLOR_ERROR, "x"); /* not even its color fits */
    output_finish();
    CHECK(ends_in(output_text(), too_long + 2));

    fill_output(1);
    kshell_print(COLOR_NORMAL, "\u00e3"); /* half of it would fit */
    output_finish();
    output = output_text();
    CHECK(output.text[KSHELL_OUTPUT_SIZE - 2] == '0');
    CHECK(output.text[KSHELL_OUTPUT_SIZE - 1] == MARK(COLOR_DIM));
}

/* ---- Rows ---- */

static void check_row(const char *text, size_t from, unsigned columns, size_t end, size_t next)
{
    size_t got;

    CHECK(text_row(text, strlen(text), from, columns, &got) == next && got == end);
}

static void test_rows(void)
{
    check_row("abc\nd", 0, 5, 3, 4);
    check_row("abc\nd", 4, 5, 5, 5);
    check_row("abcde\nf", 0, 5, 5, 6); /* full, but only one row */
    check_row("abcdef\n", 0, 5, 5, 5);
    check_row("abcdef\n", 5, 5, 6, 7);
    check_row("\n\n", 0, 5, 0, 1);
    check_row("\u00e1\u00e9\u00ed", 0, 2, 4, 4);
    check_row("\x19" "ab\x17\n", 0, 2, 4, 5); /* colors take no room */
    CHECK(text_count_rows("", 0, 5) == 0);
    CHECK(text_count_rows("abcdef\n\ng", 9, 5) == 4);
}

/* ---- Less ---- */

static char lines[4096];
static Less less;

/* "line 1\nline 2\n...", 20 columns and a page of 9 rows. */
static void open_lines(int count, bool at_end)
{
    int size = 0;

    for (int i = 1; i <= count; i++)
        size += snprintf(lines + size, sizeof lines - (size_t)size, "line %d\n", i);
    less_open(&less, lines, (size_t)size, 20, 10, at_end);
}

static void test_moving(void)
{
    open_lines(10, false); /* one more than the page */
    CHECK(less.total == 10 && less.page == 9 && less.top == 0);
    CHECK(less_key(&less, KEY_UP) && less.top == 0);
    CHECK(less_key(&less, KEY_DOWN) && less.top == 1);
    CHECK(less_key(&less, KEY_DOWN) && less.top == 1);

    open_lines(100, false);
    CHECK(less_key(&less, KEY_PAGE_DOWN) && less.top == 9);
    CHECK(less_key(&less, KEY_DOWN) && less.top == 10);
    CHECK(less_key(&less, KEY_PAGE_UP) && less.top == 1);
    CHECK(less_key(&less, KEY_PAGE_UP) && less.top == 0);
    CHECK(less_key(&less, KEY_END) && less.top == 91);
    CHECK(less_key(&less, KEY_PAGE_DOWN) && less.top == 91);
    CHECK(less_key(&less, KEY_HOME) && less.top == 0);
    CHECK(less_key(&less, 'x') && less.top == 0);
    CHECK(!less_key(&less, 'q'));
    CHECK(!less_key(&less, KEY_ESCAPE));
    CHECK(!less_key(&less, KEY_SCRIPT));

    open_lines(100, true);
    CHECK(less.top == 91);
}

static void type(const char *text)
{
    CHECK(less_key(&less, '/'));
    for (; *text; text++)
        CHECK(less_key(&less, (unsigned char)*text)); /* also q and n */
    CHECK(less.typing);
    CHECK(less_key(&less, KEY_ENTER) && !less.typing);
}

static bool found(const char *text)
{
    return less.found_end - less.found == strlen(text) &&
           memcmp(less.text + less.found, text, strlen(text)) == 0;
}

static void test_search(void)
{
    open_lines(100, false);
    type("line 5");
    CHECK(found("line 5") && less.top == 4 && !less.message);
    CHECK(less_key(&less, 'n') && less.top == 49); /* line 50 */
    CHECK(less_key(&less, 'n') && less.top == 50);
    less_key(&less, KEY_HOME); /* having moved away, from what shows */
    CHECK(less_key(&less, 'n') && less.top == 4);

    /* On the last page the top can't be the row that was found. */
    type("line 9");
    for (int i = 0; i < 9; i++)
        less_key(&less, 'n');
    CHECK(less.top == 91 && less.found > 0);
    less_key(&less, 'n');
    CHECK(less.top == 91 && found("line 9"));
    less_key(&less, 'n'); /* after line 99, around */
    CHECK(less.top == 8 && less.message && strstr(less.message, "from the top"));
    less_key(&less, KEY_DOWN);
    CHECK(!less.message);

    type("LINE");
    CHECK(less.top == 9 && less.found_end == 0 && strcmp(less.message, "not found") == 0);
    type("line 100");
    CHECK(less.top == 91);
    type("line 1"); /* it is at the top of no page after this one */
    CHECK(found("line 1"));

    /* ESC only leaves the search; Enter alone searches for nothing. */
    CHECK(less_key(&less, '/') && less_key(&less, 'q') && less_key(&less, KEY_BACKSPACE));
    CHECK(!less_key(&less, KEY_SCRIPT)); /* also while typing */
    CHECK(less_key(&less, KEY_ESCAPE) && !less.typing);
    unsigned top = less.top;
    type("");
    CHECK(less_key(&less, 'n') && less.top == top && !less.message);
}

/* The screen becomes narrower and lower, and back. */
static void test_resize(void)
{
    static const char text[] = "0123456789\n0123456789\nabcdefghij\n1\n2\n3\n4\n5\n";

    less_open(&less, text, sizeof text - 1, 20, 5, false);
    less_key(&less, KEY_DOWN);
    less_key(&less, KEY_DOWN);
    CHECK(less.total == 8 && less.top == 2);
    less_resize(&less, 5, 4);
    CHECK(less.total == 11 && less.page == 3 && less.top == 4);
    less_resize(&less, 20, 5);
    CHECK(less.total == 8 && less.page == 4 && less.top == 2);
    less_resize(&less, 20, 30);
    CHECK(less.top == 0);
}

/* A row that wraps, and a color in the middle of what is searched. */
static void test_search_in_colors(void)
{
    static const char text[] = "0123456789abc\x19" "def\x17ghijklmnop\n1\n2\n3\n4\n5\n6\n7\n8\n9\n";

    less_open(&less, text, sizeof text - 1, 10, 4, false);
    CHECK(less.total == 12);
    type("cdefg");
    CHECK(less.top == 1 && less.found == 12 && less.found_end == 19);
    type("p1"); /* not across lines */
    CHECK(less.found_end == 0);
    type("9");
    CHECK(less.top == 9 && less.found == sizeof text - 3);
}

void kernel_main(void)
{
    test_output();
    test_output_limit();
    test_log();
    test_long_log();
    test_rows();
    test_moving();
    test_search();
    test_search_in_colors();
    test_resize();
    test_end();
}
