/* The keys of a command that takes the whole screen: edit and more. See shell.h. */
#include <stdio.h>

#include "base2h/base2h.h"
#include "kshell/cable-codes.h"
#include "kshell/view.h"
#include "res2h/res2h.h"
#include "shell.h"

static Stream *keys; /* of the terminal, since the command's own input may be a pipe */
static Handle *signals;
static CableParser parser;
static unsigned columns, rows;

Error full_screen_begin(bool ctrl_c_as_key)
{
    char path[PATH_SIZE + 8];

    snprintf(path, sizeof path, "%s/input", b2h_pty_own());

    Error e = res2h_stream_open(path, OPEN_READ, &keys, 0);

    if (e == OK)
        e = b2h_signal_handle(&signals);
    if (e != OK)
        return e;
    columns = view_columns();
    rows = view_rows();
    terminal_take_screen(ctrl_c_as_key);
    return OK;
}

void full_screen_end(void)
{
    terminal_leave_screen();
    res2h_stream_close(keys);
}

static bool must_stop(void)
{
    B2hSignal signal;

    while (b2h_signal_read(&signal, 0) == OK)
        if (signal.type == B2H_SIGNAL_STOP)
            return true;
    return false;
}

static bool has_new_size(void)
{
    unsigned old_columns = columns, old_rows = rows;

    res2h_stream_read(terminal_size_changes(), NULL, 0, NULL, 0);
    columns = view_columns();
    rows = view_rows();
    return columns != old_columns || rows != old_rows;
}

/* Those that the terminal's bytes can also give, but that say something only to kshell. */
static bool is_for_kshell(KshellKey key)
{
    return key == KEY_SCRIPT || key == KEY_NEW_SCREEN;
}

static Error wait_for_something(KshellKey *key, bool *got_key)
{
    Wait waits[] = {
        { .handle = signals, .wanted = WAIT_READ },
        { .handle = HANDLE(keys), .wanted = WAIT_READ },
        { .handle = HANDLE(terminal_size_changes()), .wanted = WAIT_READ },
    };
    Error e = res2h_wait(waits, 3, parser.state == CABLE_ESCAPE ? ESCAPE_MS : FOREVER);

    *got_key = e == ERROR_TIME_LIMIT && cable_parse_silence(&parser, key);
    return e == ERROR_TIME_LIMIT ? OK : e;
}

bool full_screen_key(KshellKey *key, void (*show)(void))
{
    bool is_shown = false, got_key = false;

    while (!got_key) {
        char byte;
        /* One at a time: what comes after the last key is for the shell. */
        Error e = res2h_stream_read(keys, &byte, 1, NULL, 0);

        if (e == OK) {
            got_key = cable_parse(&parser, (unsigned char)byte, key) && !is_for_kshell(*key);
            continue;
        }
        if (e == ERROR_STREAM_END) /* Ctrl-D, typed before the command began */
            continue;
        if (e != ERROR_TIME_LIMIT || must_stop())
            return false;
        if (has_new_size()) {
            *key = KEY_NEW_SCREEN;
            return true;
        }
        if (!is_shown) {
            show();
            fflush(stdout);
            is_shown = true;
        }
        if (wait_for_something(key, &got_key) != OK)
            return false;
    }
    return true;
}
