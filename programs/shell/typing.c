/* Reading a line at the prompt, key by key. See shell.h. The line and the earlier ones are kshell's line.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "kshell/cable-codes.h"
#include "res2h/res2h.h"
#include "typing.h"
#include "utilities/utf8.h"

#define ESCAPE_MS 50 /* without a byte for so long, an ESC was the key, and not the start of a code */

static KshellLine line;
static bool is_shown; /* the screen has the line as it is */
static KshellHistory *history;
static CableParser parser;

/* ---- Showing ---- */

/* The folder, only its end if it takes over a third of the row, a heart and ">". Returns the columns. */
static unsigned show_prompt(void)
{
    const char *folder = b2h_program_folder();
    size_t size = strlen(folder), from = size;
    unsigned room = view_columns() / 3, columns = 0;

    for (; from > 0 && columns < room; columns++)
        from = utf8_previous(folder, from);
    if (from > 0) {
        view_print(COLOR_NORMAL, "...");
        for (int i = 0; i < 3; i++)
            from = utf8_next(folder, size, from);
    }
    view_write(COLOR_NORMAL, folder + from, size - from);
    view_print(COLOR_NORMAL, " ");
    view_print(COLOR_DARK_RED, "\u2665");
    view_print(COLOR_NORMAL, "> ");
    return columns + 4;
}

static void show_line(void)
{
    if (is_shown)
        return;
    view_restart_line();
    line_show_after(&line, show_prompt());
    fflush(stdout);
    is_shown = true;
}

/* The next row, if there is something in this one, such as the end of what a program wrote: showing the line would
 * erase it. So many spaces end exactly in this row only if it was empty. */
static void begin_row(void)
{
    printf("%*s\r", (int)terminal_columns(), "");
}

/* ---- Keys ---- */

static bool take_size_change(void)
{
    return res2h_stream_read(terminal_size_changes(), NULL, 0, NULL, 0) == OK;
}

/* The line shows only when nothing more has come: a long text may come at once. */
static Error read_key(KshellKey *key)
{
    for (;;) {
        char byte;
        /* One at a time: what comes after Enter may be for the program that the line starts. */
        Error e = res2h_stream_read(b2h_program_input(), &byte, 1, NULL, 0);

        if (e == OK) {
            if (cable_parse(&parser, (unsigned char)byte, key))
                return OK;
            continue;
        }
        if (e == ERROR_STREAM_END) { /* Ctrl-D, typed while a program ran */
            *key = KEY_CTRL('D');
            return OK;
        }
        if (e != ERROR_TIME_LIMIT)
            return e;
        if (take_size_change())
            is_shown = false;
        show_line();
        e = run_wait_input(terminal_size_changes(), parser.state == CABLE_ESCAPE ? ESCAPE_MS : FOREVER);
        if (e == ERROR_TIME_LIMIT && cable_parse_silence(&parser, key))
            return OK;
        if (e != OK && e != ERROR_TIME_LIMIT)
            return e;
    }
}

static void press_tab(bool again)
{
    TextList candidates = { 0 };
    TabResult result = line_complete(&line, &candidates);

    if (result == TAB_CHANGED)
        history_changed(history);
    if (result == TAB_SEVERAL && again) {
        show_line();
        putchar('\n');
        for (int i = 0; i < candidates.count; i++) {
            view_print(COLOR_NORMAL, candidates.items[i]);
            view_print(COLOR_NORMAL, "  ");
        }
        putchar('\n');
    }
    list_free(&candidates);
}

static void press(KshellKey key, KshellKey before)
{
    if (key == KEY_UP) {
        history_up(history, &line);
    } else if (key == KEY_DOWN) {
        history_down(history, &line);
    } else if (key == KEY_TAB) {
        press_tab(before == KEY_TAB);
    } else if (key == KEY_CTRL('L')) {
        view_clear();
    } else if (key == KEY_CTRL('C')) {
        line_set(&line, "");
        history_changed(history);
    } else if (line_key(&line, key)) {
        history_changed(history);
    }
    is_shown = false;
}

Error typing_read(const char **text)
{
    KshellKey key = 0, before;
    Error e;

    if (!history && !(history = calloc(1, sizeof *history)))
        return ERROR_NO_MEMORY;
    line_set(&line, "");
    parser = (CableParser){ 0 };
    terminal_take();
    begin_row();
    is_shown = false;
    for (;;) {
        before = key;
        e = read_key(&key);
        if (e != OK)
            return e;
        if (key == KEY_ENTER || (key == KEY_CTRL('D') && line.size == 0))
            break;
        press(key, before);
    }
    show_line();
    putchar('\n');
    fflush(stdout);
    if (key != KEY_ENTER)
        return ERROR_STREAM_END;
    history_add(history, line.text);
    *text = line.text;
    return OK;
}
