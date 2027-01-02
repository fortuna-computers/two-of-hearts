/* posix.1: paths. */
#include "posix.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "../base2h/details.h"
#include "../base2h/entry.h"
#include "../base2h/program.h"
#include "calls.h"
#include "sockets.h"

#define MOST_LINKS 8 /* as the kernel */

/* A name has at most 255 characters, as FAT counts them: one of four bytes is two. The kernel only says that the path
 * isn't valid. */
static bool has_long_name(const char *path)
{
    int length = 0;

    for (; *path && length <= NAME_MAX; path++) {
        const unsigned char c = (unsigned char)*path;

        length = c == '/' ? 0 : length + ((c & 0xC0) != 0x80) + (c >= 0xF0);
    }
    return length > NAME_MAX;
}

int full_path(const char *path, char full[FOLDER_PATH_SIZE])
{
    if (!*path)
        return failed(ENOENT);
    if (has_long_name(path))
        return failed(ENAMETOOLONG);

    Error e = b2h_program_full_path(path, full, FOLDER_PATH_SIZE);

    return e == ERROR_FILE_BAD_NAME ? failed(ENAMETOOLONG) : result_of(e);
}

bool must_be_folder(const char *path)
{
    const size_t length = strlen(path);

    if (length > 0 && path[length - 1] == '/')
        return true;
    return length > 0 && path[length - 1] == '.' && (length == 1 || path[length - 2] == '/');
}

/* ---- What is there ---- */

Special special_of_target(const char *target)
{
    return is_pipe_path(target)                                                    ? IS_NAMED_PIPE
           : local_kind(target) == LOCAL_SERVER || local_kind(target) == LOCAL_MESSAGES ? IS_LOCAL_SOCKET
                                                                                   : NOT_SPECIAL;
}

/* Fills in all but the path, from one listing of its values in its folder, which finds the name once. */
static Error ask_folder(Thing *thing)
{
    Entry *entry;
    Keys *values;

    details_clear(&thing->info);
    *thing->target = '\0';
    thing->id = thing->device = 0;
    thing->special = NOT_SPECIAL;
    if (strcmp(thing->path, "/") == 0) { /* in no folder */
        thing->info.type = B2H_FOLDER;
        return OK;
    }
    if (strcmp(thing->path, "/dev/tty") == 0) { /* a name of ours, which the kernel doesn't know */
        thing->info.type = B2H_STREAM;
        return OK;
    }

    Error e = entry_open(thing->path, OPEN_READ, &entry);

    if (e != OK)
        return e;
    e = res2h_db_keys_start(entry->folder, entry_key(entry, ""), &values);
    if (e == ERROR_NOT_FOUND)
        e = ERROR_FILE_NOT_FOUND;
    if (e == OK) {
        do {
            char field[64], text[FOLDER_PATH_SIZE]; /* the longest text is where a link leads */
            DbValue value = { .text = text, .text_size = sizeof text };

            e = res2h_db_keys_next(values, field, sizeof field, &value);
            if (e != OK)
                break;
            if (value.type == DB_INT && strcmp(field, "id") == 0)
                thing->id = value.integer;
            else if (value.type == DB_INT && strcmp(field, "device") == 0)
                thing->device = value.integer;
            else if (value.type == DB_TEXT && strcmp(field, "to") == 0)
                strcpy(thing->target, text);
            else
                details_take(&thing->info, field, &value);
        } while (true);
        res2h_db_keys_end(values);
        if (e == ERROR_KEYS_END)
            e = OK;
    }
    if (e == OK && thing->info.type == B2H_LINK)
        thing->special = special_of_target(thing->target);
    if (thing->special) {
        thing->info.type = B2H_STREAM;
        thing->id = thing->device = 0;
    }
    return entry_close(entry, e);
}

/* ---- Links ---- */

/* Changes the path of a link to where it leads, which its folder's place decides if the target isn't a full path. */
static Error follow(char path[FOLDER_PATH_SIZE], const char *target)
{
    char *slash = strrchr(path, '/');

    slash[slash == path] = '\0'; /* of "/tmp" the folder is "/" */
    return path_join(path, target, path);
}

/* Name by name from the first, and again from the start after each link. */
static Error walk(char path[FOLDER_PATH_SIZE], Thing *step)
{
    size_t at = 1;
    int links = 0;

    while (path[at]) {
        const size_t end = at + strcspn(path + at, "/");

        memcpy(step->path, path, end);
        step->path[end] = '\0';

        Error e = ask_folder(step);

        if (e == OK && step->info.type != B2H_LINK) {
            at = end + (path[end] == '/');
            continue;
        }
        if (e == OK && ++links > MOST_LINKS)
            e = ERROR_FILE_TOO_MANY_LINKS;
        if (e == OK)
            e = follow(step->path, step->target);
        if (e == OK && path[end])
            e = path_join(step->path, path + end + 1, step->path);
        if (e != OK)
            return e;
        strcpy(path, step->path);
        at = 1;
    }
    return OK;
}

Error follow_all(char path[FOLDER_PATH_SIZE])
{
    Thing *step = malloc(sizeof *step);
    Error e = step ? walk(path, step) : ERROR_NO_MEMORY;

    free(step);
    return e;
}

/* From a link to the next thing. */
static Error follow_thing(Thing *thing)
{
    if (*thing->target == '/' || !strstr(thing->target, ".."))
        return follow(thing->path, thing->target);

    /* `..` takes a name from where the folder really is, which may have been reached by another link. */
    char *name = strrchr(thing->path, '/');
    Error e = OK;

    *name = '\0';
    if (name != thing->path)
        e = follow_all(thing->path);
    return e == OK ? path_join(*thing->path ? thing->path : "/", thing->target, thing->path) : e;
}

/* In / and /dev all say that they are folders, and have no date: only opening one tells. */
static void look_closer(Thing *thing)
{
    ResourceInfo info = { 0 };
    Stream *stream;
    Error e = res2h_stream_open(thing->path, OPEN_READ, &stream, 0);

    if (e == ERROR_WRONG_TYPE)
        return;
    thing->info.type = B2H_STREAM; /* also one that doesn't open now */
    if (e != OK)
        return;
    if (kernel_res_info(stream, &info) == OK && info.type == RESOURCE_DATABASE)
        thing->info.type = B2H_DATABASE;
    res2h_stream_close(stream);
}

static Error look(Thing *thing, bool follow)
{
    for (int links = 0; links <= MOST_LINKS; links++) {
        Error e = ask_folder(thing);

        if (e != OK)
            return e;
        if (thing->info.type == B2H_FOLDER && !thing->device && thing->info.changed_us == 0 && strcmp(thing->path, "/") != 0)
            look_closer(thing);
        if (thing->info.type != B2H_LINK || !follow)
            return OK;
        e = follow_thing(thing);
        if (e != OK)
            return e;
    }
    return ERROR_FILE_TOO_MANY_LINKS;
}

Thing *find_thing(const char *path, bool follow)
{
    const bool is_folder = must_be_folder(path);
    Thing *thing = malloc(sizeof *thing);

    if (!thing || full_path(path, thing->path) < 0) {
        free(thing);
        return NULL;
    }

    Error e = look(thing, follow || is_folder);

    if (e == OK && is_folder && thing->info.type != B2H_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    if (e == OK)
        return thing;
    free(thing);
    result_of(e);
    return NULL;
}

/* FNV-1a, of 64 bits. */
uint64_t path_number(const char *path, uint64_t start)
{
    for (; *path; path++)
        start = (start ^ (unsigned char)*path) * 0x100000001b3;
    return start;
}

int failed_to_create(const char *full, Error e)
{
    B2hFileInfo *info = malloc(sizeof *info);

    if (info && b2h_file_info(full, info) == OK)
        e = ERROR_FILE_EXISTS;
    free(info);
    return result_of(e);
}
