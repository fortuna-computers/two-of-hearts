/* All the places where kshell shows, as one. Now only the cable; the display comes with 4.2e. */
#include <string.h>

#include "internal.h"
#include "platform.h"

void view_open(void)
{
    cable_open();
}

/* Without an answer from the terminal, the size that most have. */
unsigned view_columns(void)
{
    return cable_columns() ? cable_columns() : 80;
}

unsigned view_rows(void)
{
    return cable_rows() ? cable_rows() : 24;
}

KshellKey view_wait_key(void)
{
    KshellKey key;

    while (!cable_read_key(&key))
        thread_sleep(10);
    return key;
}

void view_write(KshellColor color, const char *text, size_t size)
{
    cable_write(color, text, size);
}

void view_print(KshellColor color, const char *text)
{
    view_write(color, text, strlen(text));
}

void view_move(unsigned column, unsigned row)
{
    cable_move(column, row);
}

void view_restart_line(void)
{
    cable_restart_line();
}

void view_move_in_line(unsigned column)
{
    cable_move_in_line(column);
}
