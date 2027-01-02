/* posix.1: how much room there is where a thing is, and what may be there. */
#include "posix.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define BLOCK_SIZE 4096

typedef struct {
    uint64_t size, free; /* in bytes; both 0: not known */
    int64_t device;
    bool read_only;
} Space;

/* The first name of a path without links says where the thing is. Only a card tells how much fits. */
static Space space_at(const char *path, int64_t device)
{
    const int length = (int)strcspn(path + 1, "/");
    Space space = { .device = device };
    char settings[FOLDER_PATH_SIZE + sizeof "/dev//settings"];
    int64_t size, free_bytes;
    Database *card;

    if (length == 3 && memcmp(path + 1, "rom", 3) == 0) {
        space.read_only = true;
        return space;
    }
    snprintf(settings, sizeof settings, "/dev/%.*s/settings", length, path + 1);
    if (length == 0 || res2h_db_open(settings, OPEN_READ, &card, NULL, 0) != OK)
        return space;
    if (res2h_db_get_int(card, "size", &size) == OK && res2h_db_get_int(card, "free", &free_bytes) == OK) {
        space.size = (uint64_t)size;
        space.free = (uint64_t)free_bytes;
        res2h_db_get_bool(card, "read_only", &space.read_only);
    }
    res2h_db_close(card);
    return space;
}

static int space_of_path(const char *path, Space *space)
{
    Thing *thing = find_thing(path, true);

    if (!thing)
        return -1;

    const Error e = follow_all(thing->path);

    if (e == OK)
        *space = space_at(thing->path, thing->device);
    free(thing);
    return result_of(e);
}

static int space_of_open(int number, Space *space)
{
    char path[FOLDER_PATH_SIZE];
    int64_t device;

    if (path_of_open(number, path, &device) < 0)
        return -1;
    follow_all(path); /* what was removed isn't found, but the links before it were followed */
    *space = space_at(path, device);
    return 0;
}

static void fill_statvfs(struct statvfs *to, const Space *space)
{
    const uint64_t free_blocks = space->free / BLOCK_SIZE;

    *to = (struct statvfs){ .f_bsize = BLOCK_SIZE, .f_frsize = BLOCK_SIZE, .f_blocks = space->size / BLOCK_SIZE,
                            .f_bfree = free_blocks, .f_bavail = free_blocks, .f_fsid = (unsigned long)space->device,
                            .f_flag = space->read_only ? ST_RDONLY : 0, .f_namemax = NAME_MAX };
}

static void fill_statfs(struct statfs *to, const Space *space)
{
    const uint64_t free_blocks = space->free / BLOCK_SIZE;

    *to = (struct statfs){ .f_bsize = BLOCK_SIZE, .f_frsize = BLOCK_SIZE, .f_blocks = space->size / BLOCK_SIZE,
                           .f_bfree = free_blocks, .f_bavail = free_blocks,
                           .f_fsid = { { (int)space->device, (int)(space->device >> 32) } },
                           .f_flags = space->read_only ? ST_RDONLY : 0, .f_namelen = NAME_MAX };
}

PUBLIC int statvfs(const char *restrict path, struct statvfs *restrict to)
{
    Space space;

    if (space_of_path(path, &space) < 0)
        return -1;
    fill_statvfs(to, &space);
    return 0;
}

PUBLIC int fstatvfs(int number, struct statvfs *to)
{
    Space space;

    if (space_of_open(number, &space) < 0)
        return -1;
    fill_statvfs(to, &space);
    return 0;
}

PUBLIC int statfs(const char *path, struct statfs *to)
{
    Space space;

    if (space_of_path(path, &space) < 0)
        return -1;
    fill_statfs(to, &space);
    return 0;
}

PUBLIC int fstatfs(int number, struct statfs *to)
{
    Space space;

    if (space_of_open(number, &space) < 0)
        return -1;
    fill_statfs(to, &space);
    return 0;
}

/* ---- Limits, the same everywhere ---- */

/* -1 without a change of errno: there is none, or it isn't known. */
static long limit(int name)
{
    switch (name) {
    case _PC_LINK_MAX: return 1;
    case _PC_NAME_MAX: return NAME_MAX;
    case _PC_PATH_MAX: return FOLDER_PATH_SIZE;
    case _PC_PIPE_BUF: return PIPE_BUF;
    case _PC_CHOWN_RESTRICTED:
    case _PC_NO_TRUNC: return 1;
    default: return name < 0 || name > _PC_2_SYMLINKS ? failed(EINVAL) : -1;
    }
}

PUBLIC long pathconf(const char *path, int name)
{
    Thing *thing = find_thing(path, true);

    if (!thing)
        return -1;
    free(thing);
    return limit(name);
}

PUBLIC long fpathconf(int number, int name)
{
    return descriptor_flags(number) < 0 ? -1 : limit(name);
}
