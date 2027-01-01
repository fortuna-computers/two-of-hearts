/* res2h: what is done by a path, with nothing open. */
#include "res2h.h"

#include <stdlib.h>
#include <string.h>

#include "calls.h"
#include "folder-key.h"
#include "folder.h"
#include "resource-info.h"

#define MOST_LINKS 8 /* as the kernel */

Error res2h_move(const char *from, const char *to, bool replace)
{
    return (Error)kernel_call(CALL_FILE_MOVE, (long)from, (long)to, replace, 0, 0, 0);
}

Error res2h_copy(const char *from, const char *to, bool replace)
{
    return (Error)kernel_call(CALL_FILE_COPY, (long)from, (long)to, replace, 0, 0, 0);
}

Error open_folder(const char *path, unsigned how, Database **folder)
{
    ResourceInfo info = { 0 };
    Error e = res2h_db_open(path, how, folder, NULL, 0);

    switch (e) {
    case ERROR_BAD_TEXT:
    case ERROR_WRONG_TYPE:
    case ERROR_FILE_TOO_BIG:
    case ERROR_FILE_OPEN:
    case ERROR_FILE_BEING_WRITTEN: return ERROR_FILE_NOT_FOLDER;
    case OK: break;
    default: return e;
    }
    e = (Error)kernel_call(CALL_RES_INFO, (long)*folder, (long)&info, 0, 0, 0, 0);
    if (e == OK && info.type != RESOURCE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    if (e != OK) {
        res2h_db_close(*folder);
        *folder = NULL;
    }
    return e;
}

Error close_folder(Database *folder, Error e)
{
    if (e != OK)
        res2h_db_undo(folder);

    Error closed = res2h_db_close(folder);

    return e != OK ? e : closed;
}

Error res2h_remove(const char *path)
{
    char *folder = malloc(FOLDER_PATH_SIZE + FOLDER_KEY_SIZE);
    char *key = folder + FOLDER_PATH_SIZE;
    Database *db;

    if (!folder)
        return ERROR_NO_MEMORY;

    Error e = folder_key(path, folder, key);

    if (e == OK)
        e = open_folder(folder, OPEN_WRITE, &db);
    if (e == OK) {
        e = close_folder(db, res2h_db_remove(db, key));
        if (e == ERROR_NOT_FOUND)
            e = ERROR_FILE_NOT_FOUND;
    }
    free(folder);
    return e;
}

/* ---- What a path leads to ---- */

/* All that looking takes: too much for the stack of a thread. */
typedef struct {
    char path[FOLDER_PATH_SIZE]; /* where it leads so far */
    char folder[FOLDER_PATH_SIZE];
    char key[FOLDER_KEY_SIZE + sizeof "/type"];
    char to[FOLDER_PATH_SIZE]; /* of a link */
    char target[FOLDER_PATH_SIZE]; /* a link's, while its folder is looked for */
    char prefix[FOLDER_PATH_SIZE], next[FOLDER_PATH_SIZE];
    char type[16];
    int64_t size;
    int links;
} Look;

/* Asks the folder of `path` what is there: its type, size, and where it leads. */
static Error ask(Look *look, const char *path)
{
    Database *db;
    Error e = folder_key(path, look->folder, look->key);

    if (e == OK)
        e = open_folder(look->folder, OPEN_READ, &db);
    if (e != OK)
        return e;

    char *field = look->key + strlen(look->key);

    strcpy(field, "/type");
    e = res2h_db_get_text(db, look->key, look->type, sizeof look->type, NULL);
    look->size = 0;
    if (e == OK && strcmp(look->type, "link") == 0) {
        strcpy(field, "/to");
        e = res2h_db_get_text(db, look->key, look->to, sizeof look->to, NULL);
    } else if (e == OK) {
        strcpy(field, "/size"); /* only some things have one */
        if (res2h_db_get_int(db, look->key, &look->size) != OK)
            look->size = 0;
    }
    res2h_db_close(db);
    return e == ERROR_NOT_FOUND ? ERROR_FILE_NOT_FOUND : e;
}

/* Puts in look->path the same place without links, as the kernel goes: each name from the first, and a link's target in
 * its place. It is for a `..` after a link, which is of where the link leads, not of the text. */
static Error follow_all(Look *look)
{
    size_t at = 1;

    while (look->path[at]) {
        size_t end = at + strcspn(look->path + at, "/");

        memcpy(look->prefix, look->path, end);
        look->prefix[end] = '\0';

        Error e = ask(look, look->prefix);

        if (e != OK)
            return e;
        if (strcmp(look->type, "link") != 0) {
            at = end + (look->path[end] == '/');
            continue;
        }
        if (++look->links > MOST_LINKS)
            return ERROR_FILE_TOO_MANY_LINKS;
        e = path_join(look->folder, look->to, look->next);
        if (e == OK && look->path[end])
            e = path_join(look->next, look->path + end + 1, look->next);
        if (e != OK)
            return e;
        strcpy(look->path, look->next);
        at = 1;
    }
    return OK;
}

/* Goes on from link to link, to what is at the end. */
static Error look_at(Look *look, const char *path)
{
    Error e = path_join(NULL, path, look->path);

    while (e == OK) {
        if (strcmp(look->path, "/") == 0) { /* in no folder */
            strcpy(look->type, "folder");
            look->size = 0;
            return OK;
        }
        e = ask(look, look->path);
        if (e != OK || strcmp(look->type, "link") != 0)
            return e;
        if (++look->links > MOST_LINKS)
            return ERROR_FILE_TOO_MANY_LINKS;
        if (look->to[0] != '/' && strstr(look->to, "..")) {
            /* The link's folder as it really is. Finding it asks other folders, so the link is kept aside. */
            strcpy(look->target, look->to);
            strcpy(look->path, look->folder);
            e = follow_all(look);
            if (e == OK)
                e = path_join(look->path, look->target, look->path);
        } else {
            e = path_join(look->folder, look->to, look->path);
        }
    }
    return e;
}

Error res2h_info_at(const char *path, Res2hInfo *info)
{
    Look *look = calloc(1, sizeof *look);

    if (!look)
        return ERROR_NO_MEMORY;

    Error e = look_at(look, path);

    if (e == OK) {
        info->type = strcmp(look->type, "stream") == 0 ? RES2H_STREAM
                     : strcmp(look->type, "block") == 0 || strcmp(look->type, "file") == 0 ? RES2H_BLOCK
                                                                                          : RES2H_DATABASE;
        info->size = (uint64_t)look->size;

        const size_t needed = strlen(path) + 1;

        if (info->path && info->path_size < needed)
            e = ERROR_BAD_REQUEST;
        else if (info->path)
            memcpy(info->path, path, needed);
        info->path_size = needed;
    }
    free(look);
    return e;
}

bool res2h_exists(const char *path)
{
    Res2hInfo info = { 0 };

    return res2h_info_at(path, &info) == OK;
}
