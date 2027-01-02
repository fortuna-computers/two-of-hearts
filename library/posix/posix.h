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
typedef enum {
    NOT_SPECIAL,
    IS_NAMED_PIPE,
    IS_LOCAL_SOCKET,
} Special; /* of a link of ours, which for the program is that thing itself, also if it leads nowhere any more */

typedef struct {
    char path[FOLDER_PATH_SIZE]; /* full; after links were followed, where they lead */
    char target[FOLDER_PATH_SIZE]; /* of a link, where it leads; also of a special one */
    Special special;               /* its type is then B2H_STREAM, and it is never followed */
    B2hFileInfo info;              /* without the name */
    int64_t id, device;            /* together, which file it is. device 0: not known */
} Thing;

/* follow: if it is a link, what it leads to. NULL, and errno: to be freed after use. */
Thing *find_thing(const char *path, bool follow);

/* By where a link leads. */
Special special_of_target(const char *target);

/* Changes a full path to the same place without links: each of its names must be there. */
Error follow_all(char path[FOLDER_PATH_SIZE]);

/* Something new couldn't be created at this full path. -1, and errno: EEXIST if something is there, whatever the
 * kernel found wrong first. */
int failed_to_create(const char *full, Error e);

/* A number for what has none of its own, from its full path, which may come in parts: the first starts from
 * PATH_NUMBER_START, and each other one from the number of those before. */
#define PATH_NUMBER_START 0xcbf29ce484222325
uint64_t path_number(const char *path, uint64_t start);

/* For the functions with `at`: the path, if it is a full one or folder is AT_FDCWD, and otherwise the same from this open
 * folder. NULL, and errno: to be freed after use. */
char *path_at(int folder, const char *path);

/* ---- Named pipes: named-pipe.c ---- */

/* Whether this is the path of the stream of one. */
bool is_pipe_path(const char *path);

/* Takes away what the link of one leads to. Who has it open goes on. */
void remove_pipe(const char *target);

/* The hook `opened` of descriptors.h: of a named pipe it waits for the other side, and of a local socket it is ENXIO. */
int special_opened(const char *path, int flags, int64_t start_us, OpenStreams *streams);

/* ---- Parts: descriptor.c ---- */

struct iovec;

/* The bytes of all the parts. -1, and errno. */
ssize_t parts_size(const struct iovec *parts, int count);

/* All of them in one piece of memory, to be freed after use. NULL, and errno. */
char *parts_join(const struct iovec *parts, int count, size_t total);

/* Puts these bytes, at most parts_size, in the parts. */
void parts_fill(const struct iovec *parts, const char *from, size_t size);

/* ---- Locks ---- */

/* musl's (library/c/lock.c), for what several threads may change: only for a moment, never while a call waits. */
void __lock(volatile int *lock);
void __unlock(volatile int *lock);

/* ---- What is done to a thing ---- */

/* What is done to something open is done to its name in its folder, so it must still be at its path, which this gives.
 * 1: it is. 0: a stream, for which nothing is kept. -1, and errno. stat.c */
int find_open(int number, char path[FOLDER_PATH_SIZE]);

/* The path that something was opened with, which may not be there any more, and its device. 0, or -1 and errno. stat.c */
int path_of_open(int number, char path[FOLDER_PATH_SIZE], int64_t *device);

/* access, and also of a link itself. stat.c */
int access_thing(const char *path, int how, bool follow);

/* utimensat of a path. date.c */
int set_dates(const char *path, bool follow, const struct timespec times[2]);

/* ---- The marks: stat.c ---- */

/* Of something new, for which the program asked for these permissions: without those of umask. */
mode_t mode_of_new(mode_t mode);

/* As umask, which would change it. */
mode_t current_umask(void);

/* ---- From the parent: inherit.c ---- */

/* Before main: the umask and the ignored signals, whose variable goes. */
void inherit_take(void);

#endif
