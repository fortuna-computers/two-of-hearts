/* The terminal's core, library/terminal/, in a program with our C library: test/kernel/terminal-core.c starts it. Ends
 * with 0, or with the line of what was wrong. What it understands is tested on the PC, by test/pc/terminal.c; this is
 * for what may differ here: memory, formats, and the processor. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "program.h"
#include "res2h/res2h.h"
#include "terminal/terminal.h"

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static char sent[256];
static size_t sent_size;

static void on_send(void *data, const char *bytes, size_t size)
{
    (void)data;
    if (size > sizeof sent - sent_size)
        sent_size = 0;
    memcpy(sent + sent_size, bytes, size);
    sent_size += size;
}

static bool was_sent(const char *text)
{
    bool same = sent_size == strlen(text) && memcmp(sent, text, sent_size) == 0;

    sent_size = 0;
    return same;
}

static void put(Terminal *t, const char *text)
{
    terminal_write(t, text, strlen(text));
}

static bool cell_is(Terminal *t, int at, uint32_t character, int ink, int paper, int marks)
{
    TerminalCell c = terminal_cells(t)[at];

    return c.character == character && c.ink == ink && c.paper == paper && c.marks == marks;
}

static void press(Terminal *t, int key, unsigned held, uint32_t character)
{
    terminal_key(t, &(B2hKeyEvent){ .key = key, .action = B2H_PRESSED, .held = held, .character = character });
}

static int text_and_colors(void)
{
    Terminal *t;
    TerminalCursor cursor;
    int first, last;

    NEED(terminal_create(0, 1, on_send, NULL, &t) == ERROR_BAD_REQUEST && !t);
    NEED(terminal_create(10, 4, on_send, NULL, &t) == OK);
    NEED(terminal_changed(t, &first, &last) && first == 0 && last == 3);
    put(t, "0123456789ab\xc3\xa7\xe2\x82");
    put(t, "\xac\xe4\xb8\xadx");
    NEED(cell_is(t, 9, '9', 7, 0, 0) && cell_is(t, 10, 'a', 7, 0, 0) && cell_is(t, 12, 0xE7, 7, 0, 0));
    NEED(cell_is(t, 13, 0x20AC, 7, 0, 0) && cell_is(t, 14, 0x4E2D, 7, 0, 0) && cell_is(t, 15, ' ', 7, 0, 0));
    NEED(cell_is(t, 16, 'x', 7, 0, 0));
    terminal_cursor(t, &cursor);
    NEED(cursor.column == 7 && cursor.row == 1 && cursor.visible);
    NEED(terminal_changed(t, &first, &last) && first == 0 && last == 1);
    NEED(!terminal_changed(t, &first, &last));

    put(t, "\x1b[2J\x1b[H\x1b[1;31;44mr\x1b[0;38;5;208mo\x1b[0;7;38;2;255;0;0mR\x1b[0m\x1b[4;1Hend\r\n");
    NEED(cell_is(t, 20, 'e', 7, 0, 0) && cell_is(t, 0, ' ', 7, 0, 0)); /* all went up by one */
    put(t, "\x1b[H\x1b[1;31;44mr\x1b[0;38;5;208mo\x1b[0;7;38;2;255;0;0mR\x1b[0m");
    NEED(cell_is(t, 0, 'r', 9, 4, TERMINAL_BOLD) && cell_is(t, 1, 'o', 208, 0, 0) && cell_is(t, 2, 'R', 0, 196, 0));
    terminal_close(t);
    return 0;
}

static int keys_and_answers(void)
{
    Terminal *t;

    NEED(terminal_create(10, 4, on_send, NULL, &t) == OK);
    press(t, 'A', 0, 'a');
    NEED(was_sent("a"));
    press(t, 'C', B2H_CTRL, 0);
    NEED(was_sent("\x03"));
    press(t, B2H_KEY_ENTER, 0, 0);
    NEED(was_sent("\r"));
    press(t, B2H_KEY_F5, B2H_SHIFT, 0);
    NEED(was_sent("\x1b[15;2~"));
    put(t, "\x1b[?1h");
    press(t, B2H_KEY_UP, 0, 0);
    NEED(was_sent("\x1bOA"));
    press(t, 0xC7, 0, 0xE7);
    NEED(was_sent("\xc3\xa7"));
    put(t, "\x1b[3;5H\x1b[6n");
    NEED(was_sent("\x1b[3;5R"));
    terminal_close(t);
    return 0;
}

/* The history and the mouse. */
static int history(void)
{
    Terminal *t;
    TerminalCursor cursor;
    char line[20];

    NEED(terminal_create(10, 4, on_send, NULL, &t) == OK);
    for (int i = 0; i < 1100; i++) {
        snprintf(line, sizeof line, "\xe2\x82\xac%d\r\n", i % 10);
        put(t, line);
    }
    terminal_look_back(t, 2);
    NEED(cell_is(t, 0, 0x20AC, 7, 0, 0) && cell_is(t, 1, '5', 7, 0, 0) && cell_is(t, 31, '8', 7, 0, 0));
    terminal_cursor(t, &cursor);
    NEED(!cursor.visible);
    terminal_look_back(t, 5000);
    NEED(cell_is(t, 1, '7', 7, 0, 0)); /* 1,097 lines left, and the first 97 are lost */
    NEED(!terminal_mouse(t, &(TerminalMouse){ .wheel = 1 }) && was_sent(""));
    press(t, 'A', 0, 'a');
    NEED(was_sent("a") && cell_is(t, 1, '7', 7, 0, 0) && cell_is(t, 30, ' ', 7, 0, 0));
    put(t, "\x1b[?1002h\x1b[?1006h");
    NEED(terminal_mouse(t, &(TerminalMouse){ .column = 9, .row = 2, .button = 2, .pressed = true, .held = B2H_ALT }));
    NEED(was_sent("\x1b[<10;10;3M"));
    terminal_close(t);
    return 0;
}

static int random_bytes(int columns, int rows)
{
    Terminal *t;
    TerminalCursor cursor;
    uint32_t state = 7301;
    char bytes[200];

    NEED(terminal_create(columns, rows, on_send, NULL, &t) == OK);
    for (int i = 0; i < 100; i++) {
        for (size_t j = 0; j < sizeof bytes; j++) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            bytes[j] = state % 8 == 0 ? '\x1b' : state % 8 == 1 ? '[' : (char)(state >> 8);
        }
        terminal_write(t, bytes, sizeof bytes);
        if (i % 20 == 19) {
            const TerminalCell *cells = terminal_cells(t);

            for (int j = 0; j < columns * rows; j++)
                NEED(cells[j].character >= ' ' && cells[j].character <= 0x10FFFF);
            terminal_cursor(t, &cursor);
            NEED(cursor.column >= 0 && cursor.column < columns && cursor.row >= 0 && cursor.row < rows);
            NEED(terminal_resize(t, i % 40 == 19 ? 1 : columns, i % 40 == 19 ? 1 : rows) == OK);
            if (i % 40 == 19)
                NEED(terminal_resize(t, columns, rows) == OK);
        }
    }
    terminal_close(t);
    return 0;
}

/* With little memory a large terminal doesn't fit, and the small one goes on. */
static int no_memory(void)
{
    Terminal *t, *other;
    Database *settings;
    char path[40];

    snprintf(path, sizeof path, "/proc/%d/settings", process_own()->number);
    NEED(res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0) == OK);
    NEED(res2h_db_set_int(settings, "memory_limit", 2 * 1024 * 1024) == OK && res2h_db_close(settings) == OK);
    NEED(terminal_create(20, 5, on_send, NULL, &t) == OK);
    put(t, "still here");
    NEED(terminal_create(1000, 1000, on_send, NULL, &other) == ERROR_NO_MEMORY && !other);
    NEED(terminal_resize(t, 1000, 1000) == ERROR_NO_MEMORY);
    NEED(cell_is(t, 0, 's', 7, 0, 0) && cell_is(t, 9, 'e', 7, 0, 0) && cell_is(t, 20, ' ', 7, 0, 0));
    NEED(terminal_resize(t, 30, 6) == OK);
    NEED(cell_is(t, 9, 'e', 7, 0, 0) && cell_is(t, 30, ' ', 7, 0, 0));
    terminal_close(t);
    return 0;
}

int main(int argc, char **argv)
{
    NEED(argc >= 2);
    switch (argv[1][0]) {
    case 't':
        return text_and_colors();
    case 'k':
        return keys_and_answers();
    case 'r':
        NEED(random_bytes(1, 1) == 0);
        return random_bytes(135, 36);
    case 'h':
        return history();
    case 'm':
        return no_memory();
    default:
        return __LINE__;
    }
}
