/* posix.1: what is in a folder. */
#include "posix.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>

#include "../base2h/log.h"

struct __dirstream {
    int number;           /* its descriptor */
    long given;           /* how many names, with `.` and `..`, which come first */
    B2hFolder *listing;   /* NULL after rewinddir, until the next name */
    uint64_t path_number; /* of its path, for the numbers of the names */
    B2hFileInfo item;
    struct dirent entry; /* the one given last */
    char path[FOLDER_PATH_SIZE];
};

/* ---- Opening and closing ---- */

/* `number` has the folder open, and from now on is the listing's. NULL, and errno: it is still the caller's. */
static DIR *list_open(int number)
{
    DIR *listing = malloc(sizeof *listing);

    if (!listing)
        return NULL;
    listing->number = number;
    listing->given = 0;
    listing->listing = NULL;
    if (descriptor_folder(number, listing->path, sizeof listing->path) &&
        result_of_folder(b2h_folder_open(listing->path, &listing->listing)) == 0) {
        listing->path_number = path_number(listing->path, PATH_NUMBER_START);
        if (listing->path[1])
            listing->path_number = path_number("/", listing->path_number);
        return listing;
    }
    free(listing);
    return NULL;
}

PUBLIC DIR *fdopendir(int number)
{
    return list_open(number);
}

PUBLIC DIR *opendir(const char *path)
{
    Thing *thing = find_thing(path, true);
    int number;
    DIR *listing;

    if (!thing)
        return NULL;
    if (thing->info.type != B2H_FOLDER)
        number = failed(ENOTDIR);
    else
        number = descriptor_add_folder(thing->path, O_RDONLY | O_CLOEXEC);
    free(thing);
    listing = number < 0 ? NULL : list_open(number);
    if (!listing && number >= 0) {
        const int error = errno;

        descriptor_close(number);
        errno = error;
    }
    return listing;
}

PUBLIC int closedir(DIR *listing)
{
    const int number = listing->number;

    b2h_folder_close(listing->listing);
    free(listing);
    return descriptor_close(number);
}

PUBLIC int dirfd(DIR *listing)
{
    return listing->number;
}

/* ---- Reading ---- */

static unsigned char type_of(const B2hFileInfo *item)
{
    switch (item->type) {
    case B2H_FOLDER: return item->changed_us ? DT_DIR : DT_UNKNOWN; /* in /dev all say that they are folders */
    case B2H_LINK: return DT_LNK;
    case B2H_STREAM:
    case B2H_GIVEN: return DT_CHR;
    default: return DT_REG;
    }
}

/* Of a link its folder is asked once more: a named pipe and a local socket are links of ours. */
static unsigned char type_of_link(const DIR *listing)
{
    char *paths = malloc(2 * FOLDER_PATH_SIZE), *target = paths + FOLDER_PATH_SIZE;
    unsigned char type = DT_LNK;

    if (paths && path_join(listing->path, listing->item.name, paths) == OK &&
        b2h_link_target(paths, target, FOLDER_PATH_SIZE) == OK) {
        const Special special = special_of_target(target);

        type = special == IS_NAMED_PIPE ? DT_FIFO : special == IS_LOCAL_SOCKET ? DT_SOCK : DT_LNK;
    }
    free(paths);
    return type;
}

static struct dirent *give(DIR *listing, const char *name, unsigned char type)
{
    struct dirent *entry = &listing->entry;

    strcpy(entry->d_name, name);
    entry->d_ino = path_number(name, listing->path_number);
    entry->d_off = 0;
    entry->d_reclen = sizeof *entry;
    entry->d_type = type;
    listing->given++;
    return entry;
}

PUBLIC struct dirent *readdir(DIR *listing)
{
    if (listing->given < 2)
        return give(listing, listing->given == 0 ? "." : "..", DT_DIR);
    if (!listing->listing && result_of_folder(b2h_folder_open(listing->path, &listing->listing)) < 0)
        return NULL;
    for (;;) {
        Error e = b2h_folder_next(listing->listing, &listing->item);

        if (e != OK) {
            if (e != ERROR_KEYS_END) /* at the end errno stays as it was */
                result_of(e);
            return NULL;
        }
        if (strlen(listing->item.name) < sizeof listing->entry.d_name)
            return give(listing, listing->item.name,
                        listing->item.type == B2H_LINK ? type_of_link(listing) : type_of(&listing->item));
        b2h_log("readdir: a name with more than 255 bytes was left out");
    }
}

PUBLIC void rewinddir(DIR *listing)
{
    b2h_folder_close(listing->listing);
    listing->listing = NULL;
    listing->given = 0;
}

/* The caller's own memory, and the error as the result. */
PUBLIC int readdir_r(DIR *restrict listing, struct dirent *restrict to, struct dirent **restrict result)
{
    const int before = errno;

    errno = 0;

    const struct dirent *entry = readdir(listing);
    const int error = errno;

    errno = before;
    if (entry)
        *to = *entry;
    *result = entry ? to : NULL;
    return error;
}

/* ---- The place in it ---- */

PUBLIC long telldir(DIR *listing)
{
    return listing->given;
}

/* The kernel only goes forward, so to go back it begins again. */
PUBLIC void seekdir(DIR *listing, long place)
{
    if (place < listing->given)
        rewinddir(listing);
    while (listing->given < place && readdir(listing))
        ;
}
