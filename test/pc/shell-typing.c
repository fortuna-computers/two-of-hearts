/* What the program `shell` has of kshell for its prompt, with the shell's sizes and alone: bytes to keys, and the line.
 * With kshell's sizes: test/kshell/cable.c and line.c. */
#include <stdio.h>
#include <string.h>

#include "kshell/cable-codes.h"
#include "kshell/line.h"
#include "kshell/view.h"

static int failures;

static void check(bool good, int line, const char *what)
{
    if (good)
        return;
    failures++;
    printf("shell-typing.c:%d: %s\n", line, what);
}
#define CHECK(condition) check((condition), __LINE__, #condition)

/* ---- The screen ---- */

static unsigned columns = 20;
static char row[200];
static unsigned cursor;

unsigned view_columns(void)
{
    return columns;
}

void view_write(KshellColor color, const char *text, size_t size)
{
    (void)color;
    strncat(row, text, size);
}

void view_print(KshellColor color, const char *text)
{
    view_write(color, text, strlen(text));
}

void view_restart_line(void)
{
    row[0] = '\0';
}

void view_move_in_line(unsigned column)
{
    cursor = column;
}

/* ---- Keys ---- */

static const struct {
    const char *bytes;
    KshellKey key;
} keys[] = {
    { "a", 'a' }, { "\u00e9", 0xe9 }, { "\u2665", 0x2665 }, { "\U0001f600", 0x1f600 },
    { "\r", KEY_ENTER }, { "\n", KEY_ENTER }, { "\t", KEY_TAB }, { "\x7f", KEY_BACKSPACE }, { "\b", KEY_BACKSPACE },
    { "\x03", KEY_CTRL('C') }, { "\x04", KEY_CTRL('D') }, { "\x0c", KEY_CTRL('L') }, { "\x15", KEY_CTRL('U') },
    { "\033[A", KEY_UP }, { "\033[B", KEY_DOWN }, { "\033[C", KEY_RIGHT }, { "\033[D", KEY_LEFT },
    { "\033OA", KEY_UP }, { "\033OB", KEY_DOWN }, { "\033OC", KEY_RIGHT }, { "\033OD", KEY_LEFT },
    { "\033[H", KEY_HOME }, { "\033[F", KEY_END }, { "\033OH", KEY_HOME }, { "\033OF", KEY_END },
    { "\033[1~", KEY_HOME }, { "\033[4~", KEY_END }, { "\033[3~", KEY_DELETE }, { "\033[1;5D", KEY_LEFT },
};
enum { KEYS = sizeof keys / sizeof *keys };

/* As the program does: between two reads, each of these bytes may be the last one for a while. */
static void test_split(void)
{
    for (int i = 0; i < KEYS; i++) {
        size_t size = strlen(keys[i].bytes);

        for (size_t split = 0; split < size; split++) {
            CableParser parser = { 0 };
            KshellKey key = 0;
            unsigned count = 0;

            for (size_t at = 0; at < size; at++) {
                if (at == split && at != 1) /* after an ESC alone it would be Escape: test_escape */
                    CHECK(!cable_parse_silence(&parser, &key));
                count += cable_parse(&parser, (unsigned char)keys[i].bytes[at], &key);
                CHECK(count == (at == size - 1));
            }
            CHECK(key == keys[i].key && !cable_parse_silence(&parser, &key));
        }
    }
}

/* One after the other, each in the state that the one before left. */
static void test_in_a_row(void)
{
    CableParser parser = { 0 };

    for (int i = 0; i < KEYS; i++)
        for (int k = 0; k < KEYS; k++) {
            KshellKey got[2] = { 0, 0 };
            unsigned count = 0;

            for (const char *at = keys[i].bytes; *at; at++)
                count += cable_parse(&parser, (unsigned char)*at, &got[count]);
            for (const char *at = keys[k].bytes; *at && count < 2; at++)
                count += cable_parse(&parser, (unsigned char)*at, &got[count]);
            CHECK(count == 2 && got[0] == keys[i].key && got[1] == keys[k].key);
        }
}

static void test_escape(void)
{
    CableParser parser = { 0 };
    KshellKey key = 0;

    CHECK(!cable_parse(&parser, 0x1b, &key) && parser.state == CABLE_ESCAPE);
    CHECK(cable_parse_silence(&parser, &key) && key == KEY_ESCAPE && parser.state == CABLE_TEXT);
}

/* ---- The line ---- */

static KshellLine line;

static void test_longest(void)
{
    static KshellHistory history;
    char text[LINE_BYTES + 1];

    CHECK(LINE_BYTES == 1000 && KSHELL_HISTORY_LINES == 100);
    line_set(&line, "");
    for (int i = 0; i < 499; i++)
        CHECK(line_key(&line, 0xe9));
    CHECK(line_key(&line, 'a') && line.size == 999);
    CHECK(!line_key(&line, 0xe9) && line.size == 999); /* half of it would fit */
    CHECK(line_key(&line, 'b') && !line_key(&line, 'c') && line.size == 1000);
    line_key(&line, KEY_HOME);
    CHECK(!line_key(&line, 'c') && line_key(&line, KEY_DELETE) && line.size == 998);
    CHECK(line_key(&line, 0xe9) && line.size == 1000 && line.cursor == 2);
    strcpy(text, line.text);
    history_add(&history, text);
    line_set(&line, "");
    history_up(&history, &line);
    CHECK(strcmp(line.text, text) == 0 && line.cursor == 1000);
}

static void check_shown(const char *wanted, unsigned wanted_cursor, int at)
{
    view_restart_line();
    view_print(COLOR_NORMAL, "/ > ");
    line_show_after(&line, 4);
    check(strcmp(row, wanted) == 0 && cursor == wanted_cursor, at, row);
}
#define SHOWN(wanted, cursor) check_shown(wanted, cursor, __LINE__)

/* 20 columns, less 4 of the prompt and the last one: 15. */
static void test_shown(void)
{
    line_set(&line, "");
    SHOWN("/ > ", 4);
    line_set(&line, "\u00e9abcdefghijklm");
    SHOWN("/ > \u00e9abcdefghijklm", 18);
    line_key(&line, 'n');
    SHOWN("/ > abcdefghijklmn", 18);
    line_key(&line, KEY_HOME);
    SHOWN("/ > \u00e9abcdefghijklmn", 4);
    columns = 24;
    line_key(&line, KEY_END);
    SHOWN("/ > \u00e9abcdefghijklmn", 19);
    columns = 20;
}

int main(void)
{
    test_split();
    test_in_a_row();
    test_escape();
    test_longest();
    test_shown();
    printf("RESULT: %s\n", failures ? "failed" : "ok");
    return failures != 0;
}
