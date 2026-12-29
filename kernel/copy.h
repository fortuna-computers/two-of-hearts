/* Copies and moves of files between any two places, such as /tmp and /sd. For the kernel: programs get
 * file_copy and file_move, which are other calls.
 * Full description: doc/internals/copy.md */
#ifndef COPY_H
#define COPY_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "error.h"

/* PREPARING: until it is known that bytes must be copied; a move inside one device never leaves it.
 * FINISHING: from just before the copy gets its final name, when it is too late to cancel. */
typedef enum { COPY_PREPARING, COPY_RUNNING, COPY_FINISHING, COPY_CANCELLED } CopyState;

/* What others see of a copy or move while it runs. */
typedef struct {
    _Atomic CopyState state;
    _Atomic int64_t done, total; /* bytes */
} CopyProgress;

#define COPY_PROGRESS_START { .total = -1 } /* not known yet */

/* A file or link. They return when it is done, so only from a thread that may wait. to: its whole new path, never the
 * folder to put it in. replace: may take the place of a file or link. progress: COPY_PROGRESS_START, or
 * NULL. After an error there is nothing new at `to`, and the original is whole; only if a move fails when it removes
 * the original, both are there.
 * ERROR_FILE_EXISTS, ERROR_FILE_READ_ONLY: at `to`; in a move, also a `from` that can't be removed.
 * ERROR_FILE_IS_FOLDER: one of the two. ERROR_WRONG_TYPE: `from` is something else.
 * ERROR_BAD_REQUEST: onto itself, or a path that doesn't end in a name. ERROR_CANCELLED. */
Error files_copy(const char *from, const char *to, bool replace, CopyProgress *progress);
Error files_move(const char *from, const char *to, bool replace, CopyProgress *progress);

/* From any thread. It is seen before the next piece, and the call then returns ERROR_CANCELLED. False: too late. A
 * move inside one device may still end well after a true. */
bool copy_cancel(CopyProgress *progress);

#endif
