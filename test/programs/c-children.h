/* For the tests of core.1: NEED, and starting the same program again with pipes. */
#ifndef C_CHILDREN_H
#define C_CHILDREN_H

#include <stdbool.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

#define SOON 20000 /* a limit that only an error reaches */

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

/* Of a function that returns a line, which goes on. */
#define NEED_WORKS(call)     \
    do {                     \
        int line_ = (call);  \
        if (line_ != 0)      \
            return line_;    \
    } while (0)

/* NULL: what this program has. */
static inline bool start_child(const char *path, const char *letter, Stream *input, Stream *output, Stream *error,
                               int *number)
{
    const char *args[] = { path, letter, NULL };

    return b2h_process_start(path, args, input, output, error, number) == OK;
}

/* 0, or the line that the child gives. */
static inline int end_of(int number)
{
    B2hEnd end;

    if (b2h_process_wait(number, &end, SOON) != OK || end.how != B2H_FINISHED)
        return -1;
    return end.result;
}

/* These bytes come, in any number of parts. */
static inline bool comes(Stream *from, const char *text)
{
    for (size_t left = strlen(text), got; left > 0; left -= got, text += got) {
        char part[64];

        if (res2h_stream_read(from, part, left < sizeof part ? left : sizeof part, &got, SOON) != OK ||
            memcmp(part, text, got) != 0)
            return false;
    }
    return true;
}

static inline bool comes_nothing(Stream *from)
{
    char byte;

    return res2h_stream_read(from, &byte, 1, NULL, 50) == ERROR_TIME_LIMIT;
}

static inline bool comes_end(Stream *from)
{
    char byte;

    return res2h_stream_read(from, &byte, 1, NULL, SOON) == ERROR_STREAM_END;
}

static inline bool send(Stream *to, const char *text)
{
    return res2h_stream_write(to, text, strlen(text), NULL, SOON) == OK;
}

/* All that a file has. */
static inline bool file_is(const char *path, const char *text)
{
    char now[256];
    size_t got = 0;
    Block *file;

    if (res2h_block_open(path, OPEN_READ, &file) != OK)
        return false;

    Error e = res2h_block_read(file, 0, now, sizeof now, &got);

    return res2h_block_close(file) == OK && e == OK && got == strlen(text) && memcmp(now, text, got) == 0;
}

static inline bool make_file(const char *path, const char *text)
{
    Block *file;

    if (res2h_block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) != OK)
        return false;

    Error e = res2h_block_write(file, 0, text, strlen(text), NULL);

    return res2h_block_close(file) == OK && e == OK;
}

static inline bool is_there(const char *path)
{
    B2hFileInfo info;

    return b2h_file_info(path, &info) == OK;
}

static inline bool set_read_only(const char *folder, const char *field, bool mark)
{
    Database *db;

    return res2h_db_open(folder, OPEN_WRITE, &db, NULL, 0) == OK && res2h_db_set_bool(db, field, mark) == OK &&
           res2h_db_close(db) == OK;
}

#endif
