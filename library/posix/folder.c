/* posix.1: creating and removing folders, and the current one. */
#include "sockets.h"
#include "start.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../base2h/program.h"

PUBLIC int mkdir(const char *path, mode_t mode)
{
    char full[FOLDER_PATH_SIZE];

    if (full_path(path, full) < 0)
        return -1;

    Error e = b2h_folder_create(full);

    if (e != OK)
        return failed_to_create(full, e);
    mode = mode_of_new(mode);
    return mode & S_IWUSR ? 0 : chmod(full, mode);
}

/* ---- Removing ---- */

/* The last name of a path, without a `/` after it. */
static bool ends_in(const char *path, const char *name)
{
    size_t length = strlen(path), wanted = strlen(name);

    while (length > 0 && path[length - 1] == '/')
        length--;
    return length >= wanted && memcmp(path + length - wanted, name, wanted) == 0 &&
           (length == wanted || path[length - wanted - 1] == '/');
}

/* The type of what is there, without following a link. 0, or -1 and errno. */
static int find_type(const char *path, B2hFileType *type)
{
    char full[FOLDER_PATH_SIZE];

    if (full_path(path, full) < 0)
        return -1;

    Thing *thing = find_thing(full, false);

    if (!thing)
        return -1;
    *type = thing->info.type;
    free(thing);
    return 0;
}

/* Of a special link, where it leads, which goes with it. */
static void remove_special(const Thing *thing)
{
    if (thing->special == IS_NAMED_PIPE)
        remove_pipe(thing->target);
    else if (thing->special == IS_LOCAL_SOCKET)
        local_remove(thing->target);
}

PUBLIC int rmdir(const char *path)
{
    B2hFileType type;

    if (find_type(path, &type) < 0)
        return -1;
    if (type != B2H_FOLDER)
        return failed(ENOTDIR);
    if (ends_in(path, "."))
        return failed(EINVAL);
    if (ends_in(path, ".."))
        return failed(ENOTEMPTY);
    if (strspn(path, "/") == strlen(path))
        return failed(EBUSY);
    return remove(path);
}

PUBLIC int unlink(const char *path)
{
    char full[FOLDER_PATH_SIZE];
    Thing *thing = full_path(path, full) < 0 ? NULL : find_thing(full, false); /* `full`: without the / at the end */
    int result = -1;

    if (!thing)
        return -1;
    if (thing->info.type == B2H_FOLDER)
        errno = EISDIR;
    else if (must_be_folder(path))
        errno = ENOTDIR;
    else
        result = remove(path);

    const int error = errno;

    if (result == 0)
        remove_special(thing);
    free(thing);
    errno = error;
    return result;
}

/* ---- The current folder ---- */

static int set_folder(const char *full)
{
    const int error = new_program_folder_check();

    return error ? failed(error) : result_of_folder(b2h_program_set_folder(full));
}

PUBLIC int chdir(const char *path)
{
    char full[FOLDER_PATH_SIZE];

    return full_path(path, full) < 0 ? -1 : set_folder(full);
}

PUBLIC int fchdir(int number)
{
    char path[FOLDER_PATH_SIZE];

    return descriptor_folder(number, path, sizeof path) ? set_folder(path) : -1;
}

/* `to` NULL: memory of `size`, or of what it needs if that is 0. */
PUBLIC char *getcwd(char *to, size_t size)
{
    const char *folder = b2h_program_folder();
    const size_t needed = strlen(folder) + 1;
    int error = 0;

    if (to && size == 0)
        error = EINVAL;
    else if (!res2h_exists(folder)) /* it was removed or renamed */
        error = ENOENT;
    else if (size > 0 && size < needed)
        error = ERANGE;
    if (error) {
        errno = error;
        return NULL;
    }
    if (!to)
        to = malloc(size ? size : needed);
    return to ? memcpy(to, folder, needed) : NULL;
}

PUBLIC char *realpath(const char *restrict path, char *restrict to)
{
    if (!path) {
        errno = EINVAL;
        return NULL;
    }

    Thing *thing = find_thing(path, true);
    Error e = thing ? follow_all(thing->path) : OK;
    char *result = NULL;

    if (thing && result_of(e) == 0)
        result = to ? strcpy(to, thing->path) : strdup(thing->path);
    free(thing);
    return result;
}

/* ---- */

PUBLIC int truncate(const char *path, off_t size)
{
    if (size < 0)
        return failed(EINVAL);

    Thing *thing = find_thing(path, true);
    Block *file;

    if (!thing)
        return -1;

    const B2hFileType type = thing->info.type;
    Error e = type == B2H_FILE ? res2h_block_open(thing->path, OPEN_WRITE, &file) : OK;

    free(thing);
    if (type != B2H_FILE)
        return failed(type == B2H_FOLDER ? EISDIR : EINVAL);
    if (e != OK)
        return result_of(e);
    e = res2h_block_resize(file, (uint64_t)size);

    Error closed = res2h_block_close(file);

    return result_of(e == OK ? closed : e);
}
