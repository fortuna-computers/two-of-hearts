/* posix.1: the functions with `at`. An open folder is only its path, so each makes a path from it, and calls the function
 * without `at`. */
#include "posix.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char *path_at(int folder, const char *path)
{
    char start[FOLDER_PATH_SIZE];

    if (folder == AT_FDCWD || *path == '/' || !*path) /* the function itself says ENOENT */
        return strdup(path);
    if (!descriptor_folder(folder, start, sizeof start))
        return NULL;

    /* Put together as it is: what ends in `/` or `/.` asks for a folder. */
    const size_t length = strlen(start);
    char *full = malloc(length + 1 + strlen(path) + 1);

    if (full) {
        memcpy(full, start, length);
        full[length] = '/';
        strcpy(full + length + 1, path);
    }
    return full;
}

/* The result of a call with this path, which was the last to need it. */
static long long done(char *path, long long result)
{
    const int error = errno;

    free(path);
    errno = error;
    return result;
}

static bool has_other(int flags, int known)
{
    if (!(flags & ~known))
        return false;
    errno = EINVAL;
    return true;
}

PUBLIC int fstatat(int folder, const char *restrict path, struct stat *restrict to, int flags)
{
    if (has_other(flags, AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH))
        return -1;
    if (flags & AT_EMPTY_PATH && !*path)
        return folder == AT_FDCWD ? stat(".", to) : fstat(folder, to);

    char *full = path_at(folder, path);

    return full ? done(full, (flags & AT_SYMLINK_NOFOLLOW ? lstat : stat)(full, to)) : -1;
}

PUBLIC int faccessat(int folder, const char *path, int how, int flags)
{
    if (has_other(flags, AT_SYMLINK_NOFOLLOW | AT_EACCESS))
        return -1;

    char *full = path_at(folder, path);

    return full ? done(full, access_thing(full, how, !(flags & AT_SYMLINK_NOFOLLOW))) : -1;
}

PUBLIC int fchmodat(int folder, const char *path, mode_t mode, int flags)
{
    if (has_other(flags, AT_SYMLINK_NOFOLLOW))
        return -1;

    char *full = path_at(folder, path);

    return full ? done(full, (flags ? lchmod : chmod)(full, mode)) : -1;
}

PUBLIC int fchownat(int folder, const char *path, uid_t user, gid_t group, int flags)
{
    if (has_other(flags, AT_SYMLINK_NOFOLLOW))
        return -1;

    char *full = path_at(folder, path);

    return full ? done(full, (flags ? lchown : chown)(full, user, group)) : -1;
}

PUBLIC int mkdirat(int folder, const char *path, mode_t mode)
{
    char *full = path_at(folder, path);

    return full ? done(full, mkdir(full, mode)) : -1;
}

PUBLIC int mkfifoat(int folder, const char *path, mode_t mode)
{
    char *full = path_at(folder, path);

    return full ? done(full, mkfifo(full, mode)) : -1;
}

PUBLIC int mknodat(int folder, const char *path, mode_t mode, dev_t device)
{
    char *full = path_at(folder, path);

    return full ? done(full, mknod(full, mode, device)) : -1;
}

PUBLIC int unlinkat(int folder, const char *path, int flags)
{
    if (has_other(flags, AT_REMOVEDIR))
        return -1;

    char *full = path_at(folder, path);

    return full ? done(full, (flags ? rmdir : unlink)(full)) : -1;
}

PUBLIC ssize_t readlinkat(int folder, const char *restrict path, char *restrict to, size_t size)
{
    char *full = path_at(folder, path);

    return full ? (ssize_t)done(full, readlink(full, to, size)) : -1;
}

PUBLIC int symlinkat(const char *target, int folder, const char *path)
{
    char *full = path_at(folder, path);

    return full ? done(full, symlink(target, full)) : -1;
}

PUBLIC int linkat(int folder, const char *path, int other_folder, const char *other, int flags)
{
    (void)folder;
    (void)other_folder;
    (void)flags;
    return link(path, other);
}

PUBLIC int renameat(int folder, const char *old, int new_folder, const char *new)
{
    char *from = path_at(folder, old), *to = from ? path_at(new_folder, new) : NULL;

    return done(from, to ? done(to, rename(from, to)) : -1);
}

PUBLIC int utimensat(int folder, const char *path, const struct timespec times[2], int flags)
{
    if (has_other(flags, AT_SYMLINK_NOFOLLOW))
        return -1;

    char *full = path_at(folder, path);

    return full ? done(full, set_dates(full, !flags, times)) : -1;
}
