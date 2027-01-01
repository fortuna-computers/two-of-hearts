/* posix.1: for its own code. What programs see are musl's headers. Full description: doc/internals/posix.md */
#ifndef POSIX_H
#define POSIX_H

#include <errno.h>

#include "../c/descriptors.h"
#include "../c/errors.h"
#include "../res2h/res2h.h"
#include "folder-key.h"

/* The library exports the functions that have this, and library/posix/names.txt lists them. */
#define PUBLIC __attribute__((visibility("default")))

static inline int failed(int number_of_errno)
{
    errno = number_of_errno;
    return -1;
}

/* 0, or -1 and errno. */
static inline int result_of(Error e)
{
    return e == OK ? 0 : failed(error_to_errno(e));
}

/* From the current folder, or a full one. 0, or -1 and errno. */
int full_path(const char *path, char full[FOLDER_PATH_SIZE]);

#endif
