#include "settings/user-file.h"

#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "database.h"
#include "log.h"
#include "monocypher.h"
#include "platform.h"
#include "platform_limits.h"
#include "resolver/db-memory.h"
#include "resolver/folder.h"
#include "resolver/toml.h"
#include "settings/secrets.h"

#define CARD "/sd"
#define PATH_SIZE (sizeof USER_FOLDER + SETTINGS_NAME_SIZE)
#define KEY_SIZE (SETTINGS_NAME_SIZE + sizeof "/device")

struct UserFile {
    Database *db; /* NULL: there is no file yet, or it is the secrets */
    char path[PATH_SIZE];

    /* Only of the secrets: */
    MemoryDatabase *values; /* NULL: it isn't them */
    OpenResource *file;     /* NULL: there is no file yet */
    bool put_aside;         /* it can't be decrypted, so a save gives it another name first */
};

static bool is_secrets(const char *name)
{
    return strcmp(name, SECRETS) == 0;
}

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

/* ---- Reading the secrets ---- */

#define SECRETS_PATH USER_FOLDER "/" SECRETS

/* What the file has. */
typedef struct {
    Node *root;      /* NULL: it can't be decrypted */
    const char *why; /* it can't be */
    Error nvram;     /* what kept the key from being read, or OK */
} Secrets;

/* The same as open_file, without reading it. */
static Error open_secrets(unsigned how, OpenResource **file)
{
    Resource *resource;
    Error e = resolver_open(SECRETS_PATH, how, file);

    if (e != OK)
        return e;
    e = resolver_begin(*file, &resource);
    if (e == OK) {
        if (resource->type != RESOURCE_FILE)
            e = ERROR_FILE_NOT_FOUND;
        resolver_end(*file);
    }
    if (e != OK) {
        resolver_close(*file);
        *file = NULL;
    }
    return e;
}

/* All of it, to be freed. */
static Error read_bytes(Resource *file, uint8_t **bytes, size_t *size)
{
    NodeLimit limit = { .keep_free = MEMORY_KEPT_FREE };
    uint64_t whole;
    size_t got = 1;
    Error e = file->size(file, &whole);

    if (e != OK)
        return e;
    if (whole > DB_TEXT_MAX + SECRETS_HEADER_SIZE)
        return ERROR_FILE_TOO_BIG;
    *bytes = node_memory(&limit, (size_t)whole + 1);
    if (!*bytes)
        return ERROR_NO_MEMORY;
    for (*size = 0; e == OK && got > 0 && *size < whole; *size += got)
        e = file->read_at(file, *size, *bytes + *size, (size_t)whole - *size, &got);
    if (e != OK)
        mem_free(*bytes);
    return e;
}

/* The bytes become the text. */
static Error decrypt(uint8_t *bytes, size_t size, Secrets *s)
{
    uint8_t key[SECRETS_KEY_SIZE], *text = bytes + SECRETS_HEADER_SIZE;
    int line;
    Error e = secrets_read_key(key);

    if (e == OK) {
        s->why = secrets_decrypt(key, bytes, size, text);
    } else if (e == ERROR_NVRAM_NO_VALUE) {
        s->why = "there is no key in the NVRAM";
    } else {
        s->why = "the key can't be read from the NVRAM";
        s->nvram = e;
    }
    crypto_wipe(key, sizeof key);
    if (s->why)
        return OK;
    e = toml_read((char *)text, size - SECRETS_HEADER_SIZE, MEMORY_KEPT_FREE, &s->root, &line);
    if (e == ERROR_BAD_TEXT)
        settings_log_bad(SECRETS_PATH, line);
    return e;
}

static Error read_secrets(OpenResource *file, Secrets *s)
{
    Resource *resource;
    uint8_t *bytes;
    size_t size;

    *s = (Secrets){ .nvram = OK };
    Error e = resolver_begin(file, &resource);
    if (e != OK)
        return e;
    e = read_bytes(resource, &bytes, &size);
    resolver_end(file);
    if (e != OK)
        return e;
    if (size == 0) /* just created, by a save that failed */
        e = no_values(&s->root);
    else
        e = decrypt(bytes, size, s);
    crypto_wipe(bytes, size);
    mem_free(bytes);
    return e;
}

static Error user_secrets_read(UserFileState *state, Node **root)
{
    OpenResource *file;
    Secrets s;
    Error e = open_secrets(OPEN_READ, &file);

    if (e == OK) {
        e = read_secrets(file, &s);
        resolver_close(file);
    }
    if (e != OK)
        return is_missing(e) ? no_values(root) : e;
    *root = s.root;
    if (s.root)
        return OK;
    log_error("settings", SECRETS_PATH ": can't be decrypted: %s", s.why);
    if (s.nvram != OK)
        state->date = CLOCK_UNKNOWN; /* user_file_is_same is false then */
    return ERROR_BAD_TEXT;
}

Error user_file_read(const char *name, UserFileState *state, Node **root)
{
    char path[PATH_SIZE];
    Database *db;

    *root = NULL;
    if (is_secrets(name))
        return user_secrets_read(state, root);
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

/* *root is a copy of its values. */
static Error open_secrets_to_save(UserFile *f, bool there, Node **root)
{
    Secrets s = { .nvram = OK };
    Error e = there ? open_secrets(OPEN_WRITE, &f->file) : no_values(&s.root);

    if (e == OK && there)
        e = read_secrets(f->file, &s);
    if (e == OK)
        e = s.nvram; /* the old key may still be there */
    if (e == OK && !s.root) {
        f->put_aside = true;
        e = no_values(&s.root);
    }
    if (e != OK)
        return e;
    f->values = db_memory_create(s.root);
    if (f->values)
        *root = node_copy(db_memory_root(f->values));
    return *root ? OK : ERROR_NO_MEMORY;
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
    *f = (UserFile){ .db = NULL };
    snprintf(f->path, sizeof f->path, USER_FOLDER "/%s", name);
    if (is_secrets(name)) {
        e = open_secrets_to_save(f, there, root);
    } else {
        if (there)
            e = open_file(f->path, OPEN_WRITE, &f->db);
        if (e == OK)
            e = f->db ? copy_values(f->db, f->path, root) : no_values(root);
    }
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
    if (f->file)
        resolver_close(f->file);
    if (f->values)
        db_memory_free(f->values);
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

/* ---- Saving the secrets ---- */

/* The file that these values make, to be freed. The first one makes the key. */
static Error encrypt(const Node *root, uint8_t **bytes, size_t *size)
{
    NodeLimit limit = { .keep_free = MEMORY_KEPT_FREE };
    uint8_t key[SECRETS_KEY_SIZE];
    size_t text_size;
    char *text;
    Error e = toml_write(root, &text, &text_size);

    if (e != OK)
        return e;
    *size = SECRETS_HEADER_SIZE + text_size;
    *bytes = node_memory(&limit, *size);
    e = *bytes ? secrets_read_key(key) : ERROR_NO_MEMORY;
    if (e == ERROR_NVRAM_NO_VALUE)
        e = secrets_make_key(key);
    if (e == OK)
        secrets_encrypt(key, text, text_size, *bytes);
    crypto_wipe(key, sizeof key);
    crypto_wipe(text, text_size);
    mem_free(text);
    if (e != OK)
        mem_free(*bytes);
    return e;
}

/* The file that can't be decrypted gets the other name, and takes the place of an earlier one. */
static Error put_aside(UserFile *f)
{
    Database *folder;

    resolver_close(f->file); /* or it would be the renamed file that is written */
    f->file = NULL;
    Error e = db_open(USER_FOLDER, OPEN_WRITE, &folder, NULL, 0);
    if (e != OK)
        return e;
    e = db_move(folder, SECRETS, folder, OLD_SECRETS, true);
    if (e == OK)
        e = db_flush(folder);
    db_abandon(folder);
    if (e == OK) {
        f->put_aside = false;
        log_info("settings", SECRETS_PATH ": it couldn't be decrypted, and is now " OLD_SECRETS);
    }
    return e;
}

static Error write_secrets(UserFile *f, const uint8_t *bytes, size_t size)
{
    Resource *resource;
    Error e = f->put_aside ? put_aside(f) : OK;

    if (e == OK && !f->file) {
        e = create_folder();
        if (e == OK)
            e = open_secrets(OPEN_WRITE | OPEN_CREATE, &f->file);
    }
    if (e == OK)
        e = resolver_begin(f->file, &resource);
    if (e == OK) {
        e = resource->replace ? resource->replace(resource, bytes, size) : ERROR_FILE_READ_ONLY;
        resolver_end(f->file);
    }
    return is_missing(e) ? ERROR_SETTINGS_NO_CARD : e;
}

static Error save_secrets(UserFile *f, const DbChange *changes)
{
    uint8_t *bytes;
    size_t size;
    Node *next;
    Error e = db_memory_prepare(f->values, changes, &next);

    if (e != OK)
        return e;
    e = encrypt(next, &bytes, &size);
    if (e == OK) {
        e = write_secrets(f, bytes, size);
        mem_free(bytes);
    }
    if (e == OK)
        db_memory_accept(f->values, next);
    else
        db_memory_drop(f->values, next);
    return e;
}

/* ---- Saving any of them ---- */

Error user_file_save(UserFile *f, const DbChange *changes)
{
    if (f->values)
        return save_secrets(f, changes);
    Error e = f->db ? OK : create_file(f);

    for (; changes->action && e == OK; changes++)
        e = db_change(f->db, changes);
    if (e == OK)
        e = db_flush(f->db);
    return e == ERROR_GONE ? ERROR_SETTINGS_NO_CARD : e;
}

Error user_file_values(UserFile *f, Node **root)
{
    if (f->values) {
        *root = node_copy(db_memory_root(f->values));
        return *root ? OK : ERROR_NO_MEMORY;
    }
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
