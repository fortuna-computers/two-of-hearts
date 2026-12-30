/* Copies and moves of files and folders between any two places, such as /tmp and /sd. For the kernel: programs get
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
typedef struct CopyProgress CopyProgress;
struct CopyProgress {
    _Atomic CopyState state;
    _Atomic int64_t done, total; /* bytes */
    /* Or NULL. Called once, when it is RUNNING, in the thread of the copy. */
    void (*running)(CopyProgress *progress);
};

#define COPY_PROGRESS_START { .total = -1 } /* not known yet */

/* A file, a link, or a folder with all that is in it. They return when it is done, so only from a thread that may wait. to: its whole new path, never the
 * folder to put it in. replace: a file or link may take the place of a file or link, and a folder that of an empty one. progress: COPY_PROGRESS_START, or
 * NULL. After an error there is nothing new at `to`, and the original is whole; only if a move fails when it removes
 * the original, the copy is there too, whole, and of a folder maybe only a part of the original.
 * ERROR_FILE_EXISTS, ERROR_FILE_READ_ONLY: at `to`; in a move, also a `from` that can't be removed.
 * ERROR_FILE_IS_FOLDER, ERROR_FILE_NOT_FOLDER: a file onto a folder, or a folder onto a file.
 * ERROR_FILE_NOT_EMPTY: the folder at `to`; or, in a move, something new in the original, which stays.
 * ERROR_WRONG_TYPE: `from` is something else, or has something else in it.
 * ERROR_BAD_REQUEST: onto or into itself, more than 64 folders inside each other, or a path that doesn't end in a
 * name. ERROR_CANCELLED. */
Error files_copy(const char *from, const char *to, bool replace, CopyProgress *progress);
Error files_move(const char *from, const char *to, bool replace, CopyProgress *progress);

/* From any thread. It is seen before the next piece, and the call then returns ERROR_CANCELLED. False: too late. A
 * move inside one device may still end well after a true. */
bool copy_cancel(CopyProgress *progress);

#endif
