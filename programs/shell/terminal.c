/* The terminal where the shell runs: the settings of its pty (doc/internals/pty.md). See shell.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "shell.h"

static Database *settings; /* NULL: the input isn't a terminal */
static Stream *size_changes;

/* If the terminal is gone, reading the input says so. */
static void save(void)
{
    if (res2h_flush(HANDLE(settings), NULL) != OK)
        res2h_db_undo(settings);
}

static void set_lines(bool lines)
{
    res2h_db_set_bool(settings, "lines", lines);
    res2h_db_set_bool(settings, "echo", lines);
}

/* watched: the key whose changes terminal_size_changes tells of, "" for all. */
static Error open_settings(const char *watched)
{
    char path[PATH_SIZE + 16];

    snprintf(path, sizeof path, "%s/settings", b2h_pty_own());

    Error e = res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0);

    return e == OK ? res2h_db_subscribe(settings, watched, &size_changes) : e;
}

Error terminal_begin(void)
{
    if (!stream_is_terminal(b2h_program_input(), "input"))
        return OK;

    Error e = open_settings("columns");

    if (e == OK && atexit(terminal_give) != 0)
        e = ERROR_NO_MEMORY;
    return e;
}

Error terminal_open(void)
{
    return open_settings("");
}

bool terminal_is_there(void)
{
    return settings != NULL;
}

void terminal_take(void)
{
    set_lines(false);
    save();
}

void terminal_give(void)
{
    set_lines(true);
    save();
}

void terminal_set_front(const int *numbers, int count)
{
    res2h_db_set_empty(settings, "foreground", DB_LIST);
    for (int i = 0; i < count; i++)
        res2h_db_set_int(settings, "foreground/-", numbers[i]);
    save();
}

void terminal_take_screen(bool ctrl_c_as_key)
{
    set_lines(false);
    res2h_db_set_bool(settings, "ctrl_c_as_key", ctrl_c_as_key);
    save();
    fputs("\x1b[?1049h", stdout); /* it also keeps the cursor */
}

void terminal_leave_screen(void)
{
    fputs("\x1b[?1049l", stdout);
    fflush(stdout);
    set_lines(true);
    res2h_db_set_bool(settings, "ctrl_c_as_key", false);
    save();
}

/* One that crashed put nothing back. */
void terminal_take_back(void)
{
    /* The colors, the cursor, and the normal screen. Not 1049, which moves the cursor. */
    static const char codes[] = "\x1b[0m\x1b[?25h\x1b[?1047l";

    set_lines(false);
    res2h_db_set_empty(settings, "foreground", DB_LIST);
    res2h_db_set_bool(settings, "ctrl_c_as_key", false);
    res2h_db_set_bool(settings, "newlines", true);
    save();
    fputs(codes, stdout);
    fflush(stdout);
}

static unsigned get_size(const char *key, int64_t otherwise)
{
    int64_t size = otherwise;

    res2h_db_get_int(settings, key, &size);
    return (unsigned)size;
}

unsigned terminal_columns(void)
{
    return get_size("columns", 80);
}

unsigned terminal_rows(void)
{
    return get_size("rows", 24);
}

Stream *terminal_size_changes(void)
{
    return size_changes;
}
