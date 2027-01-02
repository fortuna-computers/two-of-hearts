/* base2h: folders. */
#include "folder.h"

#include <stdlib.h>
#include <string.h>

#include "date.h"
#include "entry.h"

struct B2hFolder {
    Database *db;
    Keys *keys;
};

/* ---- Details ---- */

static B2hFileType type_of(const char *text)
{
    static const char *const names[] = {
        [B2H_FILE] = "file",     [B2H_FOLDER] = "folder", [B2H_LINK] = "link",
        [B2H_STREAM] = "stream", [B2H_BLOCK] = "block",   [B2H_DATABASE] = "database", [B2H_GIVEN] = "given",
    };

    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strcmp(text, names[i]) == 0)
            return (B2hFileType)i;
    return B2H_FILE;
}

/* Puts one value in the struct. Other fields, such as `to`, have no place in it. */
static void take(B2hFileInfo *item, const char *field, const DbValue *value)
{
    if (value->type == DB_TEXT && strcmp(field, "type") == 0)
        item->type = type_of(value->text);
    else if (value->type == DB_TEXT && strcmp(field, "date") == 0)
        item->changed_us = date_from_text(value->text);
    else if (value->type == DB_INT && strcmp(field, "size") == 0)
        item->size = (uint64_t)value->integer;
    else if (value->type == DB_BOOL && strcmp(field, "executable") == 0)
        item->executable = value->boolean;
    else if (value->type == DB_BOOL && strcmp(field, "read_only") == 0)
        item->read_only = value->boolean;
}

/* All but the name, which stays. */
static void clear(B2hFileInfo *item)
{
    item->type = B2H_FILE;
    item->size = 0;
    item->changed_us = 0;
    item->executable = item->read_only = false;
}

/* Fills the struct from the values of a thing, all but the name, and ends the listing. */
static Error read_details(Keys *details, B2hFileInfo *item)
{
    Error e;

    clear(item);
    for (;;) {
        /* Room for the longest text of a thing, where a link leads: one that doesn't fit would stop the listing. */
        char name[64], text[FOLDER_PATH_SIZE];
        DbValue value = { .text = text, .text_size = sizeof text };

        e = res2h_db_keys_next(details, name, sizeof name, &value);
        if (e != OK)
            break;
        take(item, name, &value);
    }
    res2h_db_keys_end(details);
    return e == ERROR_KEYS_END ? OK : e;
}

Error b2h_file_info(const char *path, B2hFileInfo *info)
{
    char clean[FOLDER_PATH_SIZE];
    Error e = path[0] == '/' ? path_join(NULL, path, clean) : ERROR_FILE_BAD_NAME;

    if (e != OK)
        return e;
    if (strcmp(clean, "/") == 0) { /* in no folder */
        strcpy(info->name, "/");
        clear(info);
        info->type = B2H_FOLDER;
        return OK;
    }

    Entry *entry;
    Keys *details;

    e = entry_open(clean, OPEN_READ, &entry);
    if (e != OK)
        return e;
    e = res2h_db_keys_start(entry->folder, entry_key(entry, ""), &details);
    if (e == ERROR_NOT_FOUND)
        e = ERROR_FILE_NOT_FOUND;
    if (e == OK) {
        strcpy(info->name, strrchr(clean, '/') + 1);
        e = read_details(details, info);
    }
    return entry_close(entry, e);
}

/* ---- Creating ---- */

Error b2h_folder_create(const char *path)
{
    Entry *entry;
    Error e = entry_open(path, OPEN_WRITE, &entry);

    if (e != OK)
        return e;
    e = res2h_db_set_empty(entry->folder, entry_key(entry, ""), DB_OBJECT);
    if (e == OK)
        e = res2h_db_set_text(entry->folder, entry_key(entry, "/type"), "folder");
    return entry_close(entry, e);
}

/* ---- Listing ---- */

Error b2h_folder_open(const char *path, B2hFolder **folder)
{
    B2hFolder *f = malloc(sizeof *f);

    *folder = NULL;
    if (!f)
        return ERROR_NO_MEMORY;

    Error e = open_as_folder(path, OPEN_READ, &f->db);

    if (e == OK) {
        e = res2h_db_keys_start(f->db, "", &f->keys);
        if (e != OK)
            res2h_db_close(f->db);
    }
    if (e != OK) {
        free(f);
        return e;
    }
    *folder = f;
    return OK;
}

Error b2h_folder_next(B2hFolder *folder, B2hFileInfo *item)
{
    for (;;) {
        char text[1];
        Keys *details;
        DbValue value = { .text = text }; /* with text_size 0 it isn't written */
        Error e = res2h_db_keys_next(folder->keys, item->name, sizeof item->name, &value);

        if (e == OK)
            e = res2h_db_keys_enter(folder->keys, &details);
        if (e == OK)
            e = read_details(details, item);
        if (e != ERROR_NOT_FOUND) /* a name that went away in between is left out */
            return e;
    }
}

void b2h_folder_close(B2hFolder *folder)
{
    if (!folder)
        return;
    res2h_db_keys_end(folder->keys);
    res2h_db_close(folder->db);
    free(folder);
}
