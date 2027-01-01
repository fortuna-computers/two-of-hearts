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

/* Whether the input is that of this pty. */
static bool is_input(const char *folder)
{
    Stream *input = b2h_program_input();
    char path[PATH_SIZE], wanted[PATH_SIZE];
    Res2hInfo info = { .path = path, .path_size = sizeof path };

    return input && res2h_info(HANDLE(input), &info) == OK &&
           snprintf(wanted, sizeof wanted, "%s/input", folder) < (int)sizeof wanted && strcmp(path, wanted) == 0;
}

Error terminal_begin(void)
{
    const char *folder = b2h_pty_own();
    char path[PATH_SIZE + 16];

    if (!folder || !is_input(folder))
        return OK;
    snprintf(path, sizeof path, "%s/settings", folder);

    Error e = res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_subscribe(settings, "columns", &size_changes);
    if (e == OK && atexit(terminal_give) != 0)
        e = ERROR_NO_MEMORY;
    return e;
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

unsigned terminal_columns(void)
{
    int64_t columns = 80;

    res2h_db_get_int(settings, "columns", &columns);
    return (unsigned)columns;
}

Stream *terminal_size_changes(void)
{
    return size_changes;
}
