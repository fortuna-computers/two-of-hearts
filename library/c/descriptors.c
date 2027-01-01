#include "descriptors.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "../base2h/program.h"
#include "../res2h/res2h.h"
#include "calls.h"
#include "errors.h"
#include "features.h"
#include "folder-key.h"
#include "lock.h"

#define FIRST_SIZE 16

/* What numbers point to: with dup2 two of them will share one, so it counts them. */
typedef struct {
    Stream *stream; /* NULL: still being opened */
    int flags;
    bool is_file;
    bool move_to_end; /* before each write: it was opened without O_APPEND, so the kernel doesn't */
    int numbers;
} Opened;

/* Held only for the table itself, never while a call waits. So a call works on a copy of Opened, and another thread
 * may close the stream meanwhile: the kernel then refuses its handle, which is never used again. */
static volatile int lock[1];
static Opened **table;
static int table_size;

/* 0, 1 and 2 are asked for when first used: a program may never do it. */
static bool standard_known[3];

static int failed(int number_of_errno)
{
    errno = number_of_errno;
    return -1;
}

/* ---- The table. All of these with the lock ---- */

static bool grow(int number)
{
    int size = table_size ? table_size : FIRST_SIZE;

    while (size <= number)
        size *= 2;
    if (size == table_size)
        return true;

    Opened **larger = realloc(table, (size_t)size * sizeof *table);

    if (!larger)
        return false;
    memset(larger + table_size, 0, (size_t)(size - table_size) * sizeof *table);
    table = larger;
    table_size = size;
    return true;
}

static void fill_in(Opened *opened, Stream *stream, int flags)
{
    ResourceInfo info = { 0 };

    opened->stream = stream;
    opened->flags = flags;
    /* A database as text has a position too. */
    opened->is_file = kernel_res_info(stream, &info) == OK &&
                      (info.type == RESOURCE_FILE || info.type == RESOURCE_DATABASE);
}

/* Puts one in this number, which is free. */
static Opened *put(int number)
{
    Opened *opened = grow(number) ? calloc(1, sizeof *opened) : NULL;

    if (opened) {
        opened->numbers = 1;
        table[number] = opened;
    }
    return opened;
}

static bool know_standard(int number)
{
    if (number >= 3 || standard_known[number])
        return true;

    Stream *stream = number == 0 ? b2h_program_input() : number == 1 ? b2h_program_output() : b2h_program_error();
    Opened *opened = stream ? put(number) : NULL;

    if (!opened)
        return false;
    fill_in(opened, stream, number == 0 ? O_RDONLY : O_WRONLY);
    standard_known[number] = true;
    return true;
}

/* NULL, and errno: not open. */
static Opened *find(int number)
{
    if (number < 0 || number >= DESCRIPTORS_MOST) {
        errno = EBADF;
        return NULL;
    }
    if (!know_standard(number)) {
        errno = ENOMEM;
        return NULL;
    }

    Opened *opened = number < table_size ? table[number] : NULL;

    if (!opened || !opened->stream) {
        errno = EBADF;
        return NULL;
    }
    return opened;
}

/* The number is free. Returns the stream to close, if no other number has it. */
static Stream *take_out(int number)
{
    Opened *opened = table[number];
    Stream *stream = NULL;

    table[number] = NULL;
    if (--opened->numbers == 0) {
        stream = opened->stream;
        free(opened);
    }
    return stream;
}

/* ---- What a call needs ---- */

static bool look(int number, Opened *copy)
{
    LOCK(lock);

    Opened *opened = find(number);

    if (opened)
        *copy = *opened;
    UNLOCK(lock);
    return opened != NULL;
}

/* After an error of a call on this stream: EBADF if another thread has closed the number. */
static int failed_on(int number, const Stream *stream, Error e)
{
    Opened now;

    if (!look(number, &now) || now.stream != stream)
        return failed(EBADF);
    return failed(error_to_errno(e));
}

/* ---- Opening and closing ---- */

static unsigned how_to_open(int flags)
{
    unsigned how = (flags & O_ACCMODE) == O_RDONLY && !(flags & (O_CREAT | O_TRUNC)) ? OPEN_READ : OPEN_WRITE;

    if (flags & O_CREAT)
        how |= flags & O_EXCL ? OPEN_NEW : OPEN_CREATE;
    if (flags & O_TRUNC)
        how |= OPEN_EMPTY;
    if (flags & O_APPEND && how & OPEN_WRITE)
        how |= OPEN_END;
    return how;
}

/* The kernel says only that it isn't a stream. */
static bool is_folder(const char *path)
{
    Res2hInfo info = { 0 };

    return res2h_info_at(path, &info) == OK && info.type == RES2H_DATABASE;
}

static Error open_stream(const char *path, int flags, Stream **stream)
{
    char *full = malloc(FOLDER_PATH_SIZE); /* much for the stack of a thread */

    if (!full)
        return ERROR_NO_MEMORY;

    Error e = b2h_program_full_path(path, full, FOLDER_PATH_SIZE);

    if (e == OK) {
        /* Creating needs OPEN_WRITE, which a file that is there may not allow. */
        bool only_read = (flags & (O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC)) == (O_RDONLY | O_CREAT);

        e = only_read ? res2h_stream_open(full, OPEN_READ, stream, FOREVER) : ERROR_FILE_NOT_FOUND;
        if (e == ERROR_FILE_NOT_FOUND)
            e = res2h_stream_open(full, how_to_open(flags), stream, FOREVER);
        if (e == ERROR_WRONG_TYPE && is_folder(full))
            e = ERROR_FILE_IS_FOLDER;
    }
    free(full);
    return e;
}

/* -1, and errno: none is free, or no memory. */
static int reserve(void)
{
    for (int i = 0; i < DESCRIPTORS_MOST; i++) {
        bool is_free = (i >= 3 || standard_known[i]) && (i >= table_size || !table[i]);

        if (is_free)
            return put(i) ? i : failed(ENOMEM);
    }
    return failed(EMFILE);
}

int descriptor_open(const char *path, int flags)
{
    if (!*path)
        return failed(ENOENT);

    /* The number first: without one, no file is created or emptied. */
    LOCK(lock);

    int number = reserve();

    UNLOCK(lock);
    if (number < 0)
        return -1;

    Stream *stream = NULL;
    Error e = open_stream(path, flags, &stream);

    LOCK(lock);
    if (e == OK)
        fill_in(table[number], stream, flags);
    else
        take_out(number);
    UNLOCK(lock);
    return e == OK ? number : failed(error_to_errno(e));
}

int descriptor_close(int number)
{
    LOCK(lock);

    bool is_open = find(number) != NULL;
    Stream *stream = is_open ? take_out(number) : NULL;

    UNLOCK(lock);
    if (!is_open)
        return -1;

    Error e = stream ? res2h_stream_close(stream) : OK;

    return e == OK ? 0 : failed(error_to_errno(e));
}

int descriptor_replace(int from, int to)
{
    if (to < 0 || to >= DESCRIPTORS_MOST)
        return failed(EBADF);
    LOCK(lock);

    Stream *old = NULL;
    Opened *opened = find(from);
    int error = opened ? 0 : errno;

    if (!error && from != to) {
        if (!know_standard(to) || !grow(to))
            error = ENOMEM;
        else if (table[to] && !table[to]->stream)
            error = EBUSY; /* another thread is opening it */
    }
    if (!error && from != to) {
        if (table[to])
            old = take_out(to);
        table[to] = opened;
        table[from] = NULL;
    }
    UNLOCK(lock);
    if (error)
        return failed(error);
    if (old)
        res2h_stream_close(old); /* as dup2: an error of what was written there isn't told */
    return to;
}

/* ---- Reading and writing ---- */

ssize_t descriptor_read(int number, void *to, size_t size)
{
    Opened opened;
    size_t got = 0;

    if (!look(number, &opened))
        return -1;
    if ((opened.flags & O_ACCMODE) == O_WRONLY)
        return failed(EBADF);
    if (size == 0)
        return 0;

    Error e = res2h_stream_read(opened.stream, to, size < SSIZE_MAX ? size : SSIZE_MAX, &got, FOREVER);

    if (e == ERROR_STREAM_END)
        return 0;
    return e == OK ? (ssize_t)got : failed_on(number, opened.stream, e);
}

ssize_t descriptor_write(int number, const void *from, size_t size)
{
    Opened opened;
    size_t written = 0;

    if (!look(number, &opened))
        return -1;
    if ((opened.flags & O_ACCMODE) == O_RDONLY)
        return failed(EBADF);
    if (size == 0)
        return 0;

    Error e = opened.move_to_end ? res2h_stream_move(opened.stream, 0, FROM_END, NULL) : OK;

    if (e == OK)
        e = res2h_stream_write(opened.stream, from, size < SSIZE_MAX ? size : SSIZE_MAX, &written, FOREVER);
    return e == OK || written > 0 ? (ssize_t)written : failed_on(number, opened.stream, e);
}

off_t descriptor_move(int number, off_t distance, int whence)
{
    Opened opened;
    uint64_t position = 0;
    MoveFrom from;

    if (!look(number, &opened))
        return -1;
    switch (whence) {
    case SEEK_SET: from = FROM_START; break;
    case SEEK_CUR: from = FROM_HERE; break;
    case SEEK_END: from = FROM_END; break;
    default: return failed(EINVAL);
    }
    if (!opened.is_file)
        return failed(ESPIPE);

    Error e = res2h_stream_move(opened.stream, distance, from, &position);

    return e == OK ? (off_t)position : failed_on(number, opened.stream, e);
}

/* ---- What it is ---- */

int descriptor_flags(int number)
{
    Opened opened;

    return look(number, &opened) ? opened.flags : -1;
}

int descriptor_add_flags(int number, int flags)
{
    LOCK(lock);

    Opened *opened = find(number);

    if (opened) {
        if (flags & O_APPEND && !(opened->flags & O_APPEND))
            opened->move_to_end = opened->is_file;
        opened->flags |= flags & (O_APPEND | O_CLOEXEC);
    }
    UNLOCK(lock);
    return opened ? 0 : -1;
}

bool descriptor_is_file(int number)
{
    Opened opened;

    return look(number, &opened) && opened.is_file;
}
