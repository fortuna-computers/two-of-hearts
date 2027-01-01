/* The calls for what is at a path, as functions for the test programs, until there is a library. They
 * are declared, and described, in kernel/stream.h, kernel/block.h and kernel/database.h: a program's
 * Stream *, Block *, Database * or Keys * is only a number, so a wrong one is ERROR_BAD_REQUEST. */
#ifndef PROGRAM_RESOURCES_H
#define PROGRAM_RESOURCES_H

#include "block.h"
#include "database.h"
#include "program.h"
#include "resource-info.h"
#include "stream.h"
#include "wait.h"

/* What a Stream, Block or Database is for the calls that take any of them. */
#define HANDLE(x) \
    _Generic((x), Stream *: (Handle *)(x), Block *: (Handle *)(x), Database *: (Handle *)(x))

/* What the parent gave with this label. The same each time, and to be closed once; after that, and if it
 * wasn't given, ERROR_NOT_FOUND. ERROR_WRONG_TYPE. After an error it is NULL. */
Error get_inherited_stream(const char *label, Stream **stream);
Error get_inherited_block(const char *label, Block **block);
Error get_inherited_database(const char *label, Database **db);

/* ---- Files ---- */

/* A file, a link, or a folder with all that is in it, between any two places; they return when it is done. to: its
 * whole new path. replace: a file or link may take the place of a file or link, and a folder that of an empty one.
 * After an error the original stays, and what was copied is removed. Meanwhile it is in /proc/12/jobs, and removing
 * it there cancels it: ERROR_CANCELLED. The other errors: files_copy in kernel/copy.h. */
Error file_copy(const char *from, const char *to, bool replace);

/* Inside one device only the name changes, without a job. */
Error file_move(const char *from, const char *to, bool replace);

/* ---- Any of them ---- */

/* Until at least one of these streams is ready, and marks all that are; takes nothing from them. 64 at most.
 * With 0 it only sleeps, and then it is ERROR_TIME_LIMIT. ERROR_WRONG_TYPE: a block or a database. */
Error res_wait(Wait *waits, int count, uint32_t limit_ms);

/* As stream_flush, block_flush and db_flush. bad_line can be NULL. */
Error res_flush(Handle *handle, int *bad_line);

/* What is open, and the path that it was opened with, by this program or its parent. info->path and
 * info->path_size must be set before. ERROR_BAD_REQUEST: also a path that doesn't fit; the rest is filled in,
 * and info->path_size is what it needs. ERROR_WRONG_TYPE: Keys. */
Error res_info(Handle *handle, ResourceInfo *info);

/* Puts what is open under this new name in a `shared` folder, where the first program that opens the path takes it:
 * the same open thing. This handle stays, to be closed as any other. ERROR_WRONG_TYPE: Keys. ERROR_NOT_SUPPORTED:
 * not a `shared` folder. ERROR_FILE_EXISTS. */
Error res_give(Handle *handle, const char *path);

/* The lock of what is open, for this thread; it only keeps out who asks for it too. limit_ms 0 only tries:
 * ERROR_TIME_LIMIT. ERROR_BAD_REQUEST: this thread has it already. *last_holder_died, which can be NULL: the
 * last one ended without res_unlock. */
Error res_lock(Handle *handle, uint32_t limit_ms, bool *last_holder_died);

/* ERROR_BAD_REQUEST: this thread doesn't have it. */
Error res_unlock(Handle *handle);

/* ---- Creating ---- */

/* Begins it: an object with a `type`, whose key is left in `key`, with room for one of its options at the
 * address that it returns. */
static inline char *create_start(Database *db, const char *name, const char *type, char key[80], Error *e)
{
    size_t size = 0;

    while (name[size] && size < 60) {
        key[size] = name[size];
        size++;
    }
    key[size] = '\0';
    *e = db_set_empty(db, key, DB_OBJECT);
    key[size++] = '/';
    __builtin_memcpy(key + size, "type", 5);
    if (*e == OK)
        *e = db_set_text(db, key, type);
    return key + size;
}

/* Flushes and closes. e: of what was set. */
static inline Error create_end(Database *db, Error e)
{
    if (e == OK)
        e = res_flush(HANDLE(db), NULL);
    if (e != OK)
        db_undo(db);
    Error closed = db_close(db);
    return e == OK ? closed : e;
}

/* Creates a stream in this folder: /shared, or the `shared` of a program or thread. message: the largest, or 0
 * for plain bytes. It can hold 4 KB. */
static inline Error create_stream(const char *folder, const char *name, bool pipe, int message)
{
    char key[80];
    Database *db;
    Error e = db_open(folder, OPEN_WRITE, &db, NULL, FOREVER);

    if (e != OK)
        return e;
    char *option = create_start(db, name, "stream", key, &e);
    __builtin_memcpy(option, "pipe", 5);
    if (e == OK)
        e = db_set_bool(db, key, pipe);
    __builtin_memcpy(option, "message", 8);
    if (e == OK)
        e = db_set_int(db, key, message);
    return create_end(db, e);
}

/* The same, a block of zeros. With size 0 it is only good for its lock. */
static inline Error create_block(const char *folder, const char *name, int size)
{
    char key[80];
    Database *db;
    Error e = db_open(folder, OPEN_WRITE, &db, NULL, FOREVER);

    if (e != OK)
        return e;
    __builtin_memcpy(create_start(db, name, "block", key, &e), "size", 5);
    if (e == OK)
        e = db_set_int(db, key, size);
    return create_end(db, e);
}

#endif
