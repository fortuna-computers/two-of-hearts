/* posix.1: links. */
#include "posix.h"

#include <string.h>
#include <unistd.h>

PUBLIC int symlink(const char *target, const char *path)
{
    char full[FOLDER_PATH_SIZE];

    if (!*target)
        return failed(ENOENT);
    if (strlen(target) >= FOLDER_PATH_SIZE)
        return failed(ENAMETOOLONG);
    if (full_path(path, full) < 0)
        return -1;
    if (must_be_folder(path)) /* a link isn't one, so there is none to create with this name */
        return failed_to_create(full, ERROR_FILE_NOT_FOUND);

    Error e = b2h_link_create(full, target);

    return e == OK ? 0 : failed_to_create(full, e);
}

/* What doesn't fit is cut, and there is no zero at the end. */
PUBLIC ssize_t readlink(const char *restrict path, char *restrict to, size_t size)
{
    char full[FOLDER_PATH_SIZE], target[FOLDER_PATH_SIZE];

    if (size == 0)
        return failed(EINVAL);
    if (must_be_folder(path)) { /* then it is no link, but it may not be there */
        struct stat there;

        return stat(path, &there) < 0 ? -1 : failed(EINVAL);
    }
    if (full_path(path, full) < 0)
        return -1;

    Error e = b2h_link_target(full, target, sizeof target);

    if (e != OK)
        return result_of(e); /* not a link: EINVAL */
    if (special_of_target(target))
        return failed(EINVAL);

    const size_t length = strlen(target);

    if (size > length)
        size = length;
    memcpy(to, target, size);
    return (ssize_t)size;
}

/* A file has one name here. */
PUBLIC int link(const char *path, const char *other)
{
    (void)path;
    (void)other;
    return failed(EPERM);
}
