/* posix.1: what a file is, and its two marks. */
#include "posix.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "calls.h"

#define OWNER 1000 /* the only user, and the group */
#define BLOCK_SIZE 4096
#define ALL_MAY_WRITE (S_IWUSR | S_IWGRP | S_IWOTH)
#define ALL_MAY_RUN (S_IXUSR | S_IXGRP | S_IXOTH)

static mode_t not_for_new = S_IWGRP | S_IWOTH; /* umask */

/* ---- stat ---- */

static mode_t permissions(mode_t type, bool executable, bool read_only)
{
    if (type == S_IFLNK)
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

/* What else its folder tells: which file it is, and how long the target of a link is. */
static void ask_folder(Thing *thing, struct stat *to)
{
    typedef struct {
        char folder[FOLDER_PATH_SIZE], key[FOLDER_KEY_SIZE + sizeof "/device"];
    } Place;
    Place *place = malloc(sizeof *place);
    Database *folder;
    int64_t id = 0, device = 0;

    if (place && folder_key(thing->path, place->folder, place->key) == OK &&
        res2h_db_open(place->folder, OPEN_READ, &folder, NULL, 0) == OK) {
        char *field = place->key + strlen(place->key);

        strcpy(field, "/id");
        if (res2h_db_get_int(folder, place->key, &id) == OK) {
            strcpy(field, "/device");
            res2h_db_get_int(folder, place->key, &device);
        }
        if (thing->info.type == B2H_LINK) {
            char none[1];
            size_t needed = 1;

            strcpy(field, "/to");
            res2h_db_get_text(folder, place->key, none, sizeof none, &needed); /* it doesn't fit, and says so */
            to->st_size = (off_t)needed - 1;
        }
        res2h_db_close(folder);
    }
    free(place);
    if (!device)
        follow_all(thing->path); /* one number for each thing, however it was reached */
    to->st_ino = device ? (ino_t)id : path_number(thing->path, PATH_NUMBER_START);
    to->st_dev = (dev_t)device;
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

    fill(to, type_of(info->type), info->size, info->changed_us, info->executable, info->read_only);
    ask_folder(thing, to);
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

/* What a number has open, and the path that it was opened with. 0, or -1 and errno. */
static int look_at_open(int number, ResourceInfo *info, char path[FOLDER_PATH_SIZE])
{
    Stream *stream = descriptor_stream(number);

    *path = '\0';
    *info = (ResourceInfo){ .path = path, .path_size = FOLDER_PATH_SIZE };
    if (stream)
        return result_of(kernel_res_info(stream, info));
    if (errno != EISDIR || !descriptor_folder(number, path, FOLDER_PATH_SIZE))
        return -1;
    info->type = RESOURCE_FOLDER;
    return 0;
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
        type = res2h_exists(path) ? S_IFCHR : S_IFIFO; /* a pipe's name is gone once both ends are open */
    fill(to, type, info.size, info.changed, info.executable, info.read_only);
    if (!info.device)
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

PUBLIC int access(const char *path, int how)
{
    if (how & ~(R_OK | W_OK | X_OK))
        return failed(EINVAL);

    Thing *thing = find_thing(path, true);
    int error = 0;

    if (!thing)
        return -1;
    if (how & X_OK && !thing->info.executable && thing->info.type != B2H_FOLDER)
        error = EACCES;
    if (how & W_OK && (thing->info.read_only || strcmp(thing->path, "/rom") == 0))
        error = is_in_rom(thing) ? EROFS : EACCES;
    free(thing);
    return error ? failed(error) : 0;
}

/* ---- The marks ---- */

PUBLIC mode_t umask(mode_t mode)
{
    const mode_t old = not_for_new;

    not_for_new = mode & 0777;
    return old;
}

mode_t mode_of_new(mode_t mode)
{
    return mode & ~not_for_new;
}

typedef struct {
    char folder[FOLDER_PATH_SIZE], key[FOLDER_KEY_SIZE + sizeof "/executable"];
} Marked;

static Error set_mark(Database *folder, char *key, const char *mark, bool value)
{
    char *field = key + strlen(key);

    strcpy(field, mark);

    Error e = res2h_db_set_bool(folder, key, value);

    *field = '\0';
    return e;
}

/* Only what changed is written. */
static Error change_marks(const Thing *thing, Marked *marked, mode_t mode)
{
    const bool read_only = !(mode & S_IWUSR), executable = mode & S_IXUSR;
    const bool runs_changes = thing->info.type == B2H_FILE && executable != thing->info.executable;
    const bool write_changes = read_only != thing->info.read_only;
    Database *folder;

    if (!runs_changes && !write_changes)
        return OK;

    Error e = folder_key(thing->path, marked->folder, marked->key);

    if (e == OK)
        e = res2h_db_open(marked->folder, OPEN_WRITE, &folder, NULL, 0);
    if (e != OK)
        return e;
    if (runs_changes)
        e = set_mark(folder, marked->key, "/executable", executable);
    if (e == OK && write_changes)
        e = set_mark(folder, marked->key, "/read_only", read_only);
    if (e != OK)
        res2h_db_undo(folder);

    Error closed = res2h_db_close(folder);

    return e == OK ? closed : e;
}

PUBLIC int chmod(const char *path, mode_t mode)
{
    Thing *thing = find_thing(path, true);
    Marked *marked = thing ? malloc(sizeof *marked) : NULL;
    Error e = marked ? change_marks(thing, marked, mode) : ERROR_NO_MEMORY;
    const bool was_found = thing;

    free(marked);
    free(thing);
    return was_found ? result_of(e) : -1;
}

/* The mark is its folder's, so what is open must still be at its path. */
PUBLIC int fchmod(int number, mode_t mode)
{
    char path[FOLDER_PATH_SIZE];
    ResourceInfo info;

    if (look_at_open(number, &info, path) < 0)
        return -1;
    if (info.type == RESOURCE_STREAM)
        return 0; /* has none */
    if (info.type != RESOURCE_FOLDER) {
        struct stat there;

        if (stat(path, &there) < 0)
            return -1;
        if (info.device && (there.st_ino != (ino_t)info.id || there.st_dev != (dev_t)info.device))
            return failed(ENOENT);
    }
    return chmod(path, mode);
}
