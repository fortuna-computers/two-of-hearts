/* posix.1: the programs that get "stop" at Ctrl-C, in the list `foreground` of the terminal: doc/internals/pty.md. A
 * child belongs there if its group does. */
#include "start.h"
#include "terminal.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "../base2h/log.h"
#include "../base2h/pty.h"
#include "gate.h"

#define TRIES 10
#define PROGRAMS_MOST 16 /* in the list */

/* The settings of this program's terminal. NULL: there is none, or it is gone. */
static Database *open_settings(void)
{
    const char *terminal = b2h_pty_own();
    Database *settings;

    return terminal && terminal_settings(terminal, OPEN_WRITE, &settings) == OK ? settings : NULL;
}

/* -1: it isn't there. */
static int place_of(Database *settings, int number)
{
    char key[sizeof "foreground/2147483647"];
    int64_t value;

    for (int i = 0;; i++) {
        snprintf(key, sizeof key, "foreground/%d", i);
        if (res2h_db_get_int(settings, key, &value) != OK)
            return -1;
        if (value == number)
            return i;
    }
}

/* Whether Ctrl-C reaches this group: of its own, this program is the one that counts. */
static bool is_in_front(Database *settings, pid_t group)
{
    if (group == own_group())
        return place_of(settings, process_own()->number) >= 0;
    for (int number = 0; (number = child_of_group(group, number));)
        if (place_of(settings, number) >= 0)
            return true;
    return false;
}

static void log_left_out(int number, Error e)
{
    char text[100];

    snprintf(text, sizeof text, "Ctrl-C won't reach program %d: the terminal's list `foreground`: %s", number,
             res2h_error_text(e));
    b2h_log(text);
}

bool foreground_add(int number, pid_t group)
{
    if (group != own_group() && !child_of_group(group, 0))
        return false; /* a new one */

    Database *settings = open_settings();

    if (!settings)
        return false;
    if (!is_in_front(settings, group)) {
        res2h_db_close(settings);
        return false;
    }

    Error e = res2h_db_set_int(settings, "foreground/-", number);

    if (e == OK)
        e = res2h_flush(HANDLE(settings), NULL);
    if (e != OK) {
        log_left_out(number, e);
        res2h_db_undo(settings);
    }
    res2h_db_close(settings);
    return e == OK;
}

/* The list knows its items only by their place, which another program may change between the look and the flush. So it
 * looks again after each, with what the terminal has then. */
void foreground_remove(int number)
{
    for (int i = 0; i < TRIES; i++) {
        Database *settings = open_settings();
        const int place = settings ? place_of(settings, number) : -1;
        char key[sizeof "foreground/2147483647"];

        if (place >= 0) {
            snprintf(key, sizeof key, "foreground/%d", place);
            if (res2h_db_remove(settings, key) != OK || res2h_flush(HANDLE(settings), NULL) != OK)
                res2h_db_undo(settings);
        }
        if (settings)
            res2h_db_close(settings);
        if (place < 0)
            return;
    }
}

/* ---- The group in front ---- */

static Error write_group(Database *settings, pid_t group)
{
    const int own = group == own_group() ? process_own()->number : 0;
    int count = 0;
    Error e = res2h_db_set_empty(settings, "foreground", DB_LIST);

    for (int number = own ? own : child_of_group(group, 0); number && e == OK;
         number = child_of_group(group, number == own ? 0 : number)) {
        if (count < PROGRAMS_MOST) {
            e = res2h_db_set_int(settings, "foreground/-", number);
            count++;
        } else {
            log_left_out(number, ERROR_BAD_REQUEST);
        }
    }
    return e == OK ? res2h_flush(HANDLE(settings), NULL) : e;
}

int foreground_set(const char *folder, pid_t group)
{
    Database *settings;

    if (group != own_group() && !child_of_group(group, 0))
        return failed(EPERM);

    Error e = terminal_settings(folder, OPEN_WRITE, &settings);

    if (e != OK)
        return result_of_settings(e);
    e = write_group(settings, group);
    if (e != OK)
        res2h_db_undo(settings);
    res2h_db_close(settings);
    if (e == OK)
        children_in_front(group);
    return result_of_settings(e);
}

pid_t foreground_group(const char *folder)
{
    Database *settings;
    const Error e = terminal_settings(folder, OPEN_READ, &settings);
    int64_t first = INT_MAX; /* a group that nobody has, as in Linux */
    pid_t group;

    if (e != OK)
        return result_of_settings(e);
    if (place_of(settings, process_own()->number) >= 0)
        group = own_group();
    else if (res2h_db_get_int(settings, "foreground/0", &first) != OK || !child_group((int)first, &group))
        group = (pid_t)first;
    res2h_db_close(settings);
    return group;
}
