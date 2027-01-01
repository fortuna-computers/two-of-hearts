/* base2h: paths in /proc, and streams and blocks without a name. */
#include "own.h"

#include <string.h>

#include "gate.h"

void append_number(char *text, int number)
{
    char digits[12];
    size_t at = sizeof digits;

    digits[--at] = '\0';
    do
        digits[--at] = (char)('0' + number % 10);
    while ((number /= 10) > 0);
    strcat(text, digits + at);
}

void proc_path(char path[PROC_PATH_SIZE], int number, const char *inside)
{
    append_number(strcpy(path, "/proc/"), number);
    strcat(path, inside);
}

static void unnamed_path(char path[PROC_PATH_SIZE])
{
    proc_path(path, process_own()->number, "/shared/.base2h");
}

Error create_unnamed(const StreamOptions *options, Stream **stream, Stream **writer)
{
    char path[PROC_PATH_SIZE];

    unnamed_path(path);

    Error e = res2h_create_stream(path, options);

    if (e != OK)
        return e;
    e = res2h_stream_open(path, writer ? OPEN_READ : OPEN_WRITE, stream, 0);
    if (e == OK && writer) {
        e = res2h_stream_open(path, OPEN_WRITE, writer, 0);
        if (e != OK)
            res2h_stream_close(*stream);
    }

    Error removed = res2h_remove(path);

    if (e == OK && removed != OK) {
        res2h_stream_close(*stream);
        if (writer)
            res2h_stream_close(*writer);
        e = removed;
    }
    return e;
}

Error create_unnamed_block(uint64_t size, Block **block)
{
    char path[PROC_PATH_SIZE];

    unnamed_path(path);

    Error e = res2h_create_block(path, size);

    if (e != OK)
        return e;
    e = res2h_block_open(path, OPEN_WRITE, block);

    Error removed = res2h_remove(path);

    if (e == OK && removed != OK) {
        res2h_block_close(*block);
        e = removed;
    }
    return e;
}
