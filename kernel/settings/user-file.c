#include "settings/user-file.h"

#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "database.h"
#include "log.h"
#include "platform.h"
#include "resolver/folder.h"

#define CARD "/sd"
#define PATH_SIZE (sizeof USER_FOLDER + SETTINGS_NAME_SIZE)
#define KEY_SIZE (SETTINGS_NAME_SIZE + sizeof "/device")

struct UserFile {
    Database *db; /* NULL: there is no file yet */
    char path[PATH_SIZE];
};

void settings_log_bad(const char *path, int line)
{
    if (line > 0)
        log_error("settings", "%s: line %d isn't valid", path, line);
    else
        log_error("settings", "%s: it isn't an object", path);
}

/* ---- What is there ---- */

typedef enum { NOTHING, THE_RIGHT_THING, ANOTHER_THING } Found;

/* What a folder says of a name in it. */
static Error find_in(Database *folder, const char *name, const char *type, Found *found)
{
    char key[KEY_SIZE], got[16];

    *found = NOTHING;
    snprintf(key, sizeof key, "%s/type", name);
    Error e = db_get_text(folder, key, got, sizeof got, NULL);
    if (e == OK)
        *found = strcmp(got, type) == 0 ? THE_RIGHT_THING : ANOTHER_THING;
    return e == ERROR_NOT_FOUND ? OK : e;
}

/* An error that says only that it isn't there, or not any more. */
static bool is_missing(Error e)
{
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_NOT_FOUND || e == ERROR_GONE || e == ERROR_FILE_NOT_FOLDER;
}

/* /sd/settings, or NULL if it isn't there, and why. */
static Error open_folder(unsigned how, Database **folder, Found *found)
{
    Database *card;
    Error e = db_open(CARD, OPEN_READ, &card, NULL, 0);

    *folder = NULL;
    *found = NOTHING;
    if (e != OK)
        return e;
    e = find_in(card, "settings", "folder", found);
    db_abandon(card);
    if (e != OK || *found != THE_RIGHT_THING)
        return e;
    return db_open(USER_FOLDER, how, folder, NULL, 0);
}

static Error read_state(Database *folder, const char *name, UserFileState *state)
{
    char key[KEY_SIZE], date[DATE_SIZE];
    int64_t device = 0;

    snprintf(key, sizeof key, "%s/date", name);
    Error e = db_get_text(folder, key, date, sizeof date, NULL);
    if (e == OK && !folder_date_from_text(date, &state->date))
        state->date = CLOCK_UNKNOWN;
    snprintf(key, sizeof key, "%s/size", name);
    if (e == OK)
        e = db_get_int(folder, key, &state->size);
    snprintf(key, sizeof key, "%s/device", name);
    if (e == OK && db_get_int(folder, key, &device) == OK)
        state->device = (uint64_t)device;
    state->there = e == OK;
    return e;
}

Error user_file_look(const char *name, UserFileState *state)
{
    Database *folder;
    Found found;
    Error e = open_folder(OPEN_READ, &folder, &found);

    memset(state, 0, sizeof *state);
    if (folder) {
        e = find_in(folder, name, "file", &found);
        if (e == OK && found == THE_RIGHT_THING)
            e = read_state(folder, name, state);
        db_abandon(folder);
    }
    if (e != OK)
        memset(state, 0, sizeof *state);
    if (e == OK && found == ANOTHER_THING)
        log_error("settings", USER_FOLDER "/%s: ignored, since it or its folder is a link, or isn't a file", name);
    return is_missing(e) ? OK : e;
}

bool user_file_is_same(const UserFileState *a, const UserFileState *b)
{
    if (!a->there && !b->there)
        return true;
    return a->there && b->there && a->device == b->device && a->size == b->size && a->date == b->date &&
           a->date != CLOCK_UNKNOWN;
}

/* ---- Opening ---- */

/* The database of a real file. ERROR_FILE_NOT_FOUND also if something else took its place meanwhile. */
static Error open_file(const char *path, unsigned how, Database **db)
{
    Details details;
    int line;
    Error e = db_open(path, how, db, &line, 0);

    if (e == ERROR_BAD_TEXT)
        settings_log_bad(path, line);
    if (e != OK)
        return e;
    e = db_info(*db, &details);
    if (e == OK && details.type != RESOURCE_FILE)
        e = ERROR_FILE_NOT_FOUND;
    if (e != OK) {
        db_abandon(*db);
        *db = NULL;
    }
    return e;
}

static Error copy_values(Database *db, const char *path, Node **root)
{
    Error e = db_copy(db, root);

    if (e == OK && (*root)->type != DB_OBJECT) { /* a list in a JSON file */
        node_free(*root);
        *root = NULL;
        settings_log_bad(path, 0);
        e = ERROR_BAD_TEXT;
    }
    return e;
}

static Error no_values(Node **root)
{
    *root = node_create(NULL, DB_OBJECT);
    return *root ? OK : ERROR_NO_MEMORY;
}

Error user_file_read(const char *name, Node **root)
{
    char path[PATH_SIZE];
    Database *db;

    *root = NULL;
    snprintf(path, sizeof path, USER_FOLDER "/%s", name);
    Error e = open_file(path, OPEN_READ, &db);
    if (e == OK) {
        e = copy_values(db, path, root);
        db_abandon(db);
    }
    return is_missing(e) ? no_values(root) : e;
}

/* Is there a file to change? OK without one, if it can be created. */
static Error look_to_save(const char *name, bool *there)
{
    Database *folder;
    Found found;
    Error e = open_folder(OPEN_READ, &folder, &found);

    *there = false;
    if (is_missing(e))
        return ERROR_SETTINGS_NO_CARD;
    if (folder) {
        e = find_in(folder, name, "file", &found);
        *there = e == OK && found == THE_RIGHT_THING;
        db_abandon(folder);
    }
    return e == OK && found == ANOTHER_THING ? ERROR_WRONG_TYPE : e;
}

Error user_file_open(const char *name, UserFile **file, Node **root)
{
    bool there;
    Error e = look_to_save(name, &there);

    *file = NULL;
    *root = NULL;
    if (e != OK)
        return e;
    UserFile *f = mem_alloc(sizeof *f);
    if (!f)
        return ERROR_NO_MEMORY;
    f->db = NULL;
    snprintf(f->path, sizeof f->path, USER_FOLDER "/%s", name);
    if (there)
        e = open_file(f->path, OPEN_WRITE, &f->db);
    if (e == OK)
        e = f->db ? copy_values(f->db, f->path, root) : no_values(root);
    if (e != OK) {
        user_file_close(f);
        return e;
    }
    *file = f;
    return OK;
}

void user_file_close(UserFile *f)
{
    if (f->db)
        db_abandon(f->db);
    mem_free(f);
}

/* ---- Saving ---- */

static Error create_folder(void)
{
    Database *card;
    Found found;
    Error e = db_open(CARD, OPEN_WRITE, &card, NULL, 0);

    if (e != OK)
        return e;
    e = find_in(card, "settings", "folder", &found);
    if (e == OK && found == NOTHING) {
        e = db_set_empty(card, "settings", DB_OBJECT);
        if (e == OK)
            e = db_set_text(card, "settings/type", "folder");
        if (e == OK)
            e = db_flush(card);
        if (e == ERROR_FILE_EXISTS) /* somebody else did it meanwhile */
            e = OK;
    }
    db_abandon(card);
    return e;
}

static Error create_file(UserFile *f)
{
    Error e = create_folder();

    if (e == OK)
        e = open_file(f->path, OPEN_WRITE | OPEN_CREATE, &f->db);
    return is_missing(e) ? ERROR_SETTINGS_NO_CARD : e;
}

Error user_file_save(UserFile *f, const DbChange *changes)
{
    Error e = f->db ? OK : create_file(f);

    for (; changes->action && e == OK; changes++)
        e = db_change(f->db, changes);
    if (e == OK)
        e = db_flush(f->db);
    return e == ERROR_GONE ? ERROR_SETTINGS_NO_CARD : e;
}

Error user_file_values(UserFile *f, Node **root)
{
    return copy_values(f->db, f->path, root);
}

/* ---- The folders ---- */

typedef struct {
    Names names; /* first */
    Names *to;
} Files;

static Error add_file(Names *names, const char *name, const Details *details)
{
    return details && details->type == RESOURCE_FILE ? names_add(((Files *)names)->to, name, details) : OK;
}

static Error list_files(const char *path, Names *names)
{
    Files files = { .names.add = add_file, .to = names };
    OpenResource *open;
    Resource *folder;
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e != OK)
        return is_missing(e) ? OK : e;
    e = resolver_begin(open, &folder);
    if (e == OK) {
        if (folder->type == RESOURCE_FOLDER)
            e = folder->list(folder, "", &files.names);
        resolver_end(open);
    }
    resolver_close(open);
    return is_missing(e) ? OK : e;
}

Error settings_list_defaults(Names *names)
{
    return list_files(DEFAULTS_FOLDER, names);
}

Error user_files_list(Names *names)
{
    Database *folder;
    Found found;
    Error e = open_folder(OPEN_READ, &folder, &found);

    if (!folder) /* or it is a link */
        return is_missing(e) ? OK : e;
    db_abandon(folder);
    return list_files(USER_FOLDER, names);
}

Error user_files_remove(const Node *files)
{
    Database *folder;
    Found found;
    Error e = open_folder(OPEN_WRITE, &folder, &found);

    if (!folder)
        return e == OK ? ERROR_NOT_FOUND : e;
    for (size_t i = 0; i < files->count && e == OK; i++)
        e = db_remove(folder, files->items[i]->name);
    if (e == OK)
        e = db_flush(folder);
    db_abandon(folder);
    return e;
}
