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

/* The lock of what is open, for this thread; it only keeps out who asks for it too. limit_ms 0 only tries:
 * ERROR_TIME_LIMIT. ERROR_BAD_REQUEST: this thread has it already. *last_holder_died, which can be NULL: the
 * last one ended without res_unlock. */
Error res_lock(Handle *handle, uint32_t limit_ms, bool *last_holder_died);

/* ERROR_BAD_REQUEST: this thread doesn't have it. */
Error res_unlock(Handle *handle);

#endif
