/* See source.h. */
#include "source.h"

#include <stdlib.h>
#include <string.h>

#define UNKNOWN UINT64_MAX /* the file's position, after an error */

Error source_open(Source *source, const char *path)
{
    *source = (Source){ 0 };
    Error e = res2h_stream_open(path, OPEN_READ, &source->file, FOREVER);

    if (e != OK)
        return e;
    e = res2h_stream_move(source->file, 0, FROM_END, &source->size);
    if (e != OK) {
        source_close(source);
        return e;
    }
    source->position = source->size;
    return OK;
}

void source_open_memory(Source *source, const void *from, size_t size)
{
    *source = (Source){ .memory = from, .size = size };
}

Error source_read(Source *source, uint64_t at, void *to, size_t size, size_t *got)
{
    *got = 0;
    if (!source->file) {
        if (at < source->size) {
            *got = source->size - at < size ? (size_t)(source->size - at) : size;
            memcpy(to, source->memory + at, *got);
        }
        return OK;
    }
    if (source->position != at) {
        Error e = res2h_stream_move(source->file, (int64_t)at, FROM_START, NULL);

        if (e != OK) {
            source->position = UNKNOWN;
            return e;
        }
        source->position = at;
    }
    while (*got < size) {
        size_t piece = 0;
        Error e = res2h_stream_read(source->file, (uint8_t *)to + *got, size - *got, &piece, FOREVER);

        *got += piece;
        source->position += piece;
        if (e == ERROR_STREAM_END)
            break;
        if (e != OK && e != ERROR_INTERRUPTED) {
            source->position = UNKNOWN;
            return e;
        }
    }
    return OK;
}

Error source_load(Source *source, size_t limit, uint8_t **to, size_t *size)
{
    uint8_t *all = NULL;
    size_t got = 0;
    Error e = ERROR_FILE_TOO_BIG;

    if (source->size <= limit) {
        all = malloc(source->size ? (size_t)source->size : 1);
        e = all ? source_read(source, 0, all, (size_t)source->size, &got) : ERROR_NO_MEMORY;
    }
    source_close(source);
    if (e != OK) {
        free(all);
        all = NULL;
        got = 0;
    }
    *to = all;
    *size = got;
    return e;
}

void source_close(Source *source)
{
    if (source->file)
        res2h_stream_close(source->file);
    source->file = NULL;
}
