/* posix.1: for its own code. What programs see are musl's headers. Full description: doc/internals/posix.md */
#ifndef POSIX_H
#define POSIX_H

#include <errno.h>
#include <sys/stat.h>

#include "../base2h/folder.h"
#include "../c/descriptors.h"
#include "../c/errors.h"
#include "../res2h/res2h.h"
#include "folder-key.h"

/* The library exports the functions that have this, and library/posix/names.txt lists them. */
#define PUBLIC __attribute__((visibility("default")))

#define OWNER 1000 /* the only user, and the group */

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

/* The same of opening a folder: of a stream or a block the kernel says only that it is no database. */
static inline int result_of_folder(Error e)
{
    return result_of(e == ERROR_WRONG_TYPE ? ERROR_FILE_NOT_FOLDER : e);
}

/* ---- Paths: path.c ---- */

/* From the current folder, or a full one. 0, or -1 and errno. */
int full_path(const char *path, char full[FOLDER_PATH_SIZE]);

/* "a/" and "a/.": only a folder may be there, and a link is followed. full_path takes the end away. */
bool must_be_folder(const char *path);

/* What is at a path. Much for the stack of a thread, so it comes from malloc. */
typedef struct {
    char path[FOLDER_PATH_SIZE]; /* full; after links were followed, where they lead */
    B2hFileInfo info;
} Thing;

/* follow: if it is a link, what it leads to. NULL, and errno: to be freed after use. */
Thing *find_thing(const char *path, bool follow);

/* Changes a full path to the same place without links: each of its names must be there. */
Error follow_all(char path[FOLDER_PATH_SIZE]);

/* Something new couldn't be created at this full path. -1, and errno: EEXIST if something is there, whatever the
 * kernel found wrong first. */
int failed_to_create(const char *full, Error e);

/* A number for what has none of its own, from its full path, which may come in parts: the first starts from
 * PATH_NUMBER_START, and each other one from the number of those before. */
#define PATH_NUMBER_START 0xcbf29ce484222325
uint64_t path_number(const char *path, uint64_t start);

/* ---- Locks ---- */

/* musl's (library/c/lock.c), for what several threads may change: only for a moment, never while a call waits. */
void __lock(volatile int *lock);
void __unlock(volatile int *lock);

/* ---- The marks: stat.c ---- */

/* Of something new, for which the program asked for these permissions: without those of umask. */
mode_t mode_of_new(mode_t mode);

#endif
