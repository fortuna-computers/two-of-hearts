/* What the terminal's core, library/terminal/, takes of memory and of time: test/nano/terminal-speed.c starts it, on the
 * board. In the log. Ends with 0, or with the line of what was wrong. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"
#include "terminal/terminal.h"

enum { COLUMNS = 135, ROWS = 36, SIZE = 1024 * 1024, PIECE = 4096 };

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static void on_send(void *data, const char *bytes, size_t size)
{
    (void)data;
    (void)bytes;
    (void)size;
}

static int64_t now(void)
{
    int64_t us = 0;

    b2h_clock_uptime(&us);
    return us;
}

static int64_t own_memory(void)
{
    char path[32];
    Database *info;
    int64_t bytes = 0;

    snprintf(path, sizeof path, "/proc/%d/info", process_own()->number);
    if (res2h_db_open(path, OPEN_READ, &info, NULL, 0) != OK)
        return 0;
    res2h_db_get_int(info, "memory", &bytes);
    res2h_db_close(info);
    return bytes;
}

static char text[PIECE + 200];

/* Each fills text with whole lines or codes, at most PIECE bytes and a bit, and returns how many. */
static size_t plain(void)
{
    size_t size = 0;

    for (int i = 0; size < PIECE; i++)
        size += (size_t)sprintf(text + size, "%4d  a line of a long file, as cat or a compiler writes it\r\n", i);
    return size;
}

static size_t colored(void)
{
    size_t size = 0;

    for (int i = 0; size < PIECE; i++)
        size += (size_t)sprintf(text + size, "\x1b[1;%dmname%d\x1b[0m \x1b[38;5;%dmsome\x1b[0m text\r\n", 31 + i % 7, i,
                                i % 256);
    return size;
}

/* As an editor draws: each line from its place, without scrolling. */
static size_t whole_screen(void)
{
    static int row;
    size_t size = 0;

    while (size < PIECE) {
        size += (size_t)sprintf(text + size, "\x1b[%d;1H\x1b[3%dm", row + 1, row % 8);
        memset(text + size, 'a' + row % 26, COLUMNS);
        size += COLUMNS;
        row = (row + 1) % ROWS;
    }
    return size;
}

/* The history with as much as it can have. */
static void fill_history(Terminal *t)
{
    memset(text, 'x', COLUMNS);
    memcpy(text + COLUMNS, "\r\n", 2);
    for (int i = 0; i < 1000 + ROWS; i++)
        terminal_write(t, text, COLUMNS + 2);
}

static int measure(Terminal *t, const char *name, size_t (*fill)(void))
{
    char line[120];
    int64_t writing = 0, reading = 0;
    size_t size = 0;
    int reads = 0;

    while (size < SIZE) {
        size_t now_size = fill();
        int64_t start = now(), written;

        terminal_write(t, text, now_size);
        written = now();
        writing += written - start;
        NEED(terminal_cells(t)[0].character >= ' ');
        reading += now() - written;
        reads++;
        size += now_size;
    }
    writing = writing * SIZE / (int64_t)size;
    snprintf(line, sizeof line, "%s: 1 MB in %d ms, %d KB/s; reading the cells, %d us each time", name,
             (int)(writing / 1000), (int)((int64_t)1024 * 1000000 / (writing ? writing : 1)), (int)(reading / reads));
    NEED(b2h_log(line) == OK);
    return 0;
}

int main(void)
{
    char line[80];
    Terminal *t;
    int64_t before = own_memory();

    NEED(before > 0 && terminal_create(COLUMNS, ROWS, on_send, NULL, &t) == OK);
    snprintf(line, sizeof line, "%dx%d: %d bytes", COLUMNS, ROWS, (int)(own_memory() - before));
    NEED(b2h_log(line) == OK);

    int failed = measure(t, "plain lines", plain);

    snprintf(line, sizeof line, "with a history of these: %d bytes", (int)(own_memory() - before));
    NEED(b2h_log(line) == OK);
    fill_history(t);
    snprintf(line, sizeof line, "with a history of whole lines: %d bytes", (int)(own_memory() - before));
    NEED(b2h_log(line) == OK);
    if (!failed)
        failed = measure(t, "colored lines", colored);
    if (!failed)
        failed = measure(t, "whole screens", whole_screen);
    terminal_close(t);
    return failed;
}
