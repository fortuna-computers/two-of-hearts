/* base2h: a thing as it is in its folder. */
#include "entry.h"

#include <stdlib.h>
#include <string.h>

#include "calls.h"

Error open_as_folder(const char *path, unsigned how, Database **folder)
{
    ResourceInfo info = { 0 };
    Error e = res2h_db_open(path, how, folder, NULL, 0);

    if (e != OK) {
        /* A file is opened as a database by reading its text, and a stream or block isn't one: then the error
         * doesn't say what is wrong. Asked only now, so that a folder costs one open. */
        Res2hInfo there = { 0 };

        if (res2h_info_at(path, &there) == OK && there.type != RES2H_DATABASE)
            return ERROR_FILE_NOT_FOLDER;
        return e;
    }
    e = kernel_res_info(*folder, &info);
    if (e == OK && info.type != RESOURCE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    if (e != OK) {
        res2h_db_close(*folder);
        *folder = NULL;
    }
    return e;
}

Error entry_open(const char *path, unsigned how, Entry **entry)
{
    Entry *n = malloc(sizeof *n);

    *entry = NULL;
    if (!n)
        return ERROR_NO_MEMORY;

    Error e = folder_key(path, n->path, n->key);

    if (e == OK)
        e = open_as_folder(n->path, how, &n->folder);
    if (e != OK) {
        free(n);
        return e;
    }
    n->name = strlen(n->key);
    *entry = n;
    return OK;
}

const char *entry_key(Entry *entry, const char *field)
{
    strcpy(entry->key + entry->name, field);
    return entry->key;
}

Error entry_close(Entry *entry, Error e)
{
    if (e != OK)
        res2h_db_undo(entry->folder);

    Error closed = res2h_db_close(entry->folder);

    free(entry);
    return e != OK ? e : closed;
}

Error entry_type(Entry *entry, char *type, size_t size)
{
    Error e = res2h_db_get_text(entry->folder, entry_key(entry, "/type"), type, size, NULL);

    return e == ERROR_NOT_FOUND ? ERROR_FILE_NOT_FOUND : e;
}
