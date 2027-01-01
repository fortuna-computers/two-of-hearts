/* Kshell's functions that write on the screen (kshell/view.h), for the shell's terminal. They only fill stdout: who
 * shows flushes it. */
#include "kshell/view.h"

#include <stdio.h>
#include <string.h>

#include "kshell/cable-codes.h"
#include "shell.h"
#include "utilities/utf8.h"

#define LEAST_COLUMNS 20 /* in fewer, a prompt and a line have no room, and what shows is wrong */
#define LEAST_ROWS 4

unsigned view_columns(void)
{
    unsigned columns = terminal_columns();

    return columns > LEAST_COLUMNS ? columns : LEAST_COLUMNS;
}

unsigned view_rows(void)
{
    unsigned rows = terminal_rows();

    return rows > LEAST_ROWS ? rows : LEAST_ROWS;
}

void view_write(KshellColor color, const char *text, size_t size)
{
    if (color != COLOR_NORMAL)
        printf("\x1b[%um", color < 8 ? 30u + color : 82u + color);
    for (size_t at = 0; at < size;) {
        uint32_t character;
        size_t bytes = utf8_decode(text + at, size - at, &character);

        if (character == '\n' || cable_can_show(character))
            fwrite(text + at, 1, bytes, stdout);
        else
            putchar('?');
        at += bytes;
    }
    if (color != COLOR_NORMAL)
        fputs("\x1b[0m", stdout);
}

void view_print(KshellColor color, const char *text)
{
    view_write(color, text, strlen(text));
}

void view_move(unsigned column, unsigned row)
{
    printf("\x1b[%u;%uH", row + 1, column + 1);
}

void view_restart_line(void)
{
    fputs("\r\x1b[K", stdout);
}

void view_move_in_line(unsigned column)
{
    printf("\x1b[%uG", column + 1);
}

void view_clear(void)
{
    fputs("\x1b[H\x1b[2J", stdout);
}
