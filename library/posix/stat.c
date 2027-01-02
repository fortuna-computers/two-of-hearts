/* posix.1: what a file is, and its two marks. */
#include "posix.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../base2h/entry.h"
#include "calls.h"
#include "sockets.h"

#define BLOCK_SIZE 4096
#define ALL_MAY_WRITE (S_IWUSR | S_IWGRP | S_IWOTH)
#define ALL_MAY_RUN (S_IXUSR | S_IXGRP | S_IXOTH)

static mode_t not_for_new = S_IWGRP | S_IWOTH; /* umask */

/* ---- stat ---- */

static mode_t permissions(mode_t type, bool executable, bool read_only)
{
    if (type == S_IFLNK || type == S_IFSOCK)
        return 0777;
    if (type == S_IFCHR || type == S_IFIFO)
        return 0666;
    return (executable || type == S_IFDIR ? 0755 : 0644) & ~(read_only ? ALL_MAY_WRITE : 0u);
}

/* All but which file it is. */
static void fill(struct stat *to, mode_t type, uint64_t size, int64_t changed_us, bool executable, bool read_only)
{
    struct timespec changed = { .tv_sec = changed_us / 1000000, .tv_nsec = (long)(changed_us % 1000000) * 1000 };

    if (changed.tv_nsec < 0) { /* before 1970 */
        changed.tv_sec--;
        changed.tv_nsec += 1000000000;
    }
    *to = (struct stat){ .st_mode = type | permissions(type, executable, read_only), .st_nlink = 1, .st_uid = OWNER,
                         .st_gid = OWNER, .st_size = (off_t)size, .st_blksize = BLOCK_SIZE,
                         .st_blocks = (blkcnt_t)((size + 511) / 512), .st_atim = changed, .st_mtim = changed,
                         .st_ctim = changed };
}

static mode_t type_of(B2hFileType type)
{
    switch (type) {
    case B2H_FOLDER: return S_IFDIR;
    case B2H_LINK: return S_IFLNK;
    case B2H_STREAM:
    case B2H_GIVEN: return S_IFCHR;
    default: return S_IFREG;
    }
}

static int stat_path(const char *path, bool follow, struct stat *to)
{
    Thing *thing = find_thing(path, follow);

    if (!thing)
        return -1;

    const B2hFileInfo *info = &thing->info;
    const uint64_t size = info->type == B2H_LINK ? strlen(thing->target) : info->size;

    const mode_t type = thing->special == IS_NAMED_PIPE     ? S_IFIFO
                        : thing->special == IS_LOCAL_SOCKET ? S_IFSOCK
                                                            : type_of(info->type);

    fill(to, type, size, info->changed_us, info->executable, info->read_only);
    if (!thing->device && !thing->special)
        follow_all(thing->path); /* one number for each thing, however it was reached */
    /* Of a named pipe it is that of its stream, as in fstat. */
    to->st_ino = thing->device ? (ino_t)thing->id
                               : path_number(thing->special ? thing->target : thing->path, PATH_NUMBER_START);
    to->st_dev = (dev_t)thing->device;
    free(thing);
    return 0;
}

PUBLIC int stat(const char *restrict path, struct stat *restrict to)
{
    return stat_path(path, true, to);
}

PUBLIC int lstat(const char *restrict path, struct stat *restrict to)
{
    return stat_path(path, false, to);
}

/* What a number has open, and the path that it was opened with, "" for a socket without one. 0, or -1 and errno. */
static int look_at_open(int number, ResourceInfo *info, char path[FOLDER_PATH_SIZE])
{
    Stream *stream = descriptor_stream(number);

    *path = '\0';
    *info = (ResourceInfo){ .path = path, .path_size = FOLDER_PATH_SIZE };
    if (stream)
        return result_of(kernel_res_info(stream, info));
    if (errno == ENOTCONN) {
        info->type = RESOURCE_STREAM;
        return 0;
    }
    if (errno != EISDIR || !descriptor_folder(number, path, FOLDER_PATH_SIZE))
        return -1;
    info->type = RESOURCE_FOLDER;
    return 0;
}

int path_of_open(int number, char path[FOLDER_PATH_SIZE], int64_t *device)
{
    ResourceInfo info;

    if (look_at_open(number, &info, path) < 0)
        return -1;
    *device = (int64_t)info.device;
    return 0;
}

int find_open(int number, char path[FOLDER_PATH_SIZE])
{
    ResourceInfo info;
    struct stat there;

    if (look_at_open(number, &info, path) < 0)
        return -1;
    if (info.type == RESOURCE_STREAM)
        return 0;
    if (info.type == RESOURCE_FOLDER)
        return 1;
    if (stat(path, &there) < 0)
        return -1;
    if (info.device && (there.st_ino != (ino_t)info.id || there.st_dev != (dev_t)info.device))
        return failed(ENOENT);
    return 1;
}

PUBLIC int fstat(int number, struct stat *to)
{
    char path[FOLDER_PATH_SIZE];
    ResourceInfo info;
    mode_t type = S_IFREG;

    if (look_at_open(number, &info, path) < 0)
        return -1;
    if (info.type == RESOURCE_FOLDER)
        return stat_path(path, true, to);
    if (info.type == RESOURCE_STREAM)
        type = is_socket_path(path) ? S_IFSOCK
               : is_pipe_path(path) ? S_IFIFO
               : res2h_exists(path) ? S_IFCHR
                                    : S_IFIFO; /* a pipe's name is gone once both ends are open */
    fill(to, type, info.size, info.changed, info.executable, info.read_only);
    if (!info.device && *path)
        follow_all(path);
    to->st_ino = info.device ? (ino_t)info.id : path_number(path, PATH_NUMBER_START);
    to->st_dev = (dev_t)info.device;
    return 0;
}

/* ---- access ---- */

/* After its links were followed. Changes the path. */
static bool is_in_rom(Thing *thing)
{
    return follow_all(thing->path) == OK && strncmp(thing->path, "/rom", 4) == 0 &&
           (!thing->path[4] || thing->path[4] == '/');
}

int access_thing(const char *path, int how, bool follow)
{
    if (how & ~(R_OK | W_OK | X_OK))
        return failed(EINVAL);

    Thing *thing = find_thing(path, follow);
    int error = 0;

    if (!thing)
        return -1;
    if (how & X_OK && !thing->info.executable && thing->info.type != B2H_FOLDER && thing->info.type != B2H_LINK)
        error = EACCES;
    if (how & W_OK && (thing->info.read_only || strcmp(thing->path, "/rom") == 0))
        error = is_in_rom(thing) ? EROFS : EACCES;
    free(thing);
    return error ? failed(error) : 0;
}

PUBLIC int access(const char *path, int how)
{
    return access_thing(path, how, true);
}

/* There is only one user, so the other one that these ask for is the same. */
PUBLIC int eaccess(const char *path, int how)
{
    return access(path, how);
}

PUBLIC int euidaccess(const char *path, int how)
{
    return access(path, how);
}

/* ---- The marks ---- */

PUBLIC mode_t umask(mode_t mode)
{
    const mode_t old = not_for_new;

    not_for_new = mode & 0777;
    return old;
}

mode_t current_umask(void)
{
    return not_for_new;
}

mode_t mode_of_new(mode_t mode)
{
    return mode & ~not_for_new;
}

/* Only what changed is written. */
static Error change_marks(const Thing *thing, mode_t mode)
{
    const bool read_only = !(mode & S_IWUSR), executable = mode & S_IXUSR;
    const bool runs_changes = thing->info.type == B2H_FILE && executable != thing->info.executable;
    const bool write_changes = read_only != thing->info.read_only;
    Entry *entry;

    if ((!runs_changes && !write_changes) || thing->special) /* the permissions of a special one are always the same */
        return OK;

    Error e = entry_open(thing->path, OPEN_WRITE, &entry);

    if (e != OK)
        return e;
    if (runs_changes)
        e = res2h_db_set_bool(entry->folder, entry_key(entry, "/executable"), executable);
    if (e == OK && write_changes)
        e = res2h_db_set_bool(entry->folder, entry_key(entry, "/read_only"), read_only);
    return entry_close(entry, e);
}

static int chmod_path(const char *path, mode_t mode, bool follow)
{
    Thing *thing = find_thing(path, follow);

    if (!thing)
        return -1;

    /* A link's permissions are always all. */
    const Error e = thing->info.type == B2H_LINK ? ERROR_NOT_SUPPORTED : change_marks(thing, mode);

    free(thing);
    return result_of(e);
}

PUBLIC int chmod(const char *path, mode_t mode)
{
    return chmod_path(path, mode, true);
}

PUBLIC int lchmod(const char *path, mode_t mode)
{
    return chmod_path(path, mode, false);
}

PUBLIC int fchmod(int number, mode_t mode)
{
    char path[FOLDER_PATH_SIZE];
    const int found = find_open(number, path);

    return found > 0 ? chmod(path, mode) : found;
}
