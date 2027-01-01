/* posix.1: the programs that get "stop" at Ctrl-C, in the list `foreground` of the terminal: doc/internals/pty.md. A
 * child belongs there if this program does. */
#include "start.h"

#include <stdio.h>
#include <string.h>

#include "../base2h/log.h"
#include "../base2h/pty.h"
#include "gate.h"

#define TRIES 10

/* The terminal's settings. NULL: there is no terminal, or it is gone. */
static Database *open_settings(void)
{
    const char *terminal = b2h_pty_own();
    char path[FOLDER_PATH_SIZE];
    Database *settings;

    if (!terminal || snprintf(path, sizeof path, "%s/settings", terminal) >= (int)sizeof path)
        return NULL;
    return res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0) == OK ? settings : NULL;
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

bool foreground_add(int number)
{
    Database *settings = open_settings();

    if (!settings)
        return false;
    if (place_of(settings, process_own()->number) < 0) {
        res2h_db_close(settings);
        return false;
    }

    Error e = res2h_db_set_int(settings, "foreground/-", number);

    if (e == OK)
        e = res2h_flush(HANDLE(settings), NULL);
    if (e != OK) {
        char text[100];

        snprintf(text, sizeof text, "Ctrl-C won't reach program %d: the terminal's list `foreground`: %s", number,
                 res2h_error_text(e));
        b2h_log(text);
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
