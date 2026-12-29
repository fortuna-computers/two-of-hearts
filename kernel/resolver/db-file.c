#include "resolver/db-file.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include <strings.h>

#include "platform.h"
#include "platform_limits.h"
#include "resolver/db-compare.h"
#include "resolver/db-memory.h"
#include "resolver/json.h"
#include "resolver/mapping.h"
#include "resolver/places.h"
#include "resolver/subscriptions.h"
#include "resolver/toml.h"

struct FileDatabase {
    Resource resource; /* first */
    Resource *file;
    atomic_uint users;   /* only places_updating lets it become 0, or leave 0 */
    atomic_bool is_json; /* as the name was, when it last had one */
    Lock reading;        /* covers `values` becoming something. Taken after places_updating */
    MemoryDatabase *values; /* NULL: not read yet */
    unsigned version;    /* one more at each save. With places_updating */
};

/* ---- The format ---- */

static bool is_json_name(const char *name)
{
    static const char end[] = ".json";
    size_t length = strlen(name);

    return length >= sizeof end - 1 && strcasecmp(name + length - (sizeof end - 1), end) == 0;
}

/* By the name that it has now: somebody may have renamed it. A removed file keeps its last format. */
static Error find_format(FileDatabase *f, bool *is_json)
{
    char name[NAME_SIZE];
    Error e = f->file->name(f->file, name);

    if (e == OK)
        atomic_store(&f->is_json, is_json_name(name));
    *is_json = atomic_load(&f->is_json);
    return e == ERROR_NOT_FOUND ? OK : e;
}

Error file_database_check(Resource *resource, const DbChange *change)
{
    bool is_null = change->action == DB_SET && change->value.type == DB_NULL;
    bool is_infinite = change->action == DB_SET && change->value.type == DB_DECIMAL &&
                       !isfinite(change->value.decimal);
    bool is_json;

    if (!is_null && !is_infinite && change->action != DB_COMMENT)
        return OK;
    Error e = find_format((FileDatabase *)resource, &is_json);
    if (e != OK)
        return e;
    if (is_null)
        return is_json ? OK : ERROR_NOT_SUPPORTED;
    if (is_infinite)
        return is_json ? ERROR_BAD_REQUEST : OK;
    return is_json ? ERROR_NOT_SUPPORTED : OK;
}

/* ---- Reading and saving the text ---- */

static Error read_text(Resource *file, char **text, size_t *size)
{
    NodeLimit limit = { .keep_free = MEMORY_KEPT_FREE };
    uint64_t whole;
    size_t got = 1;
    Error e = file->size(file, &whole);

    if (e != OK)
        return e;
    if (whole > DB_TEXT_MAX)
        return ERROR_FILE_TOO_BIG;
    *text = node_memory(&limit, (size_t)whole + 1);
    if (!*text)
        return ERROR_NO_MEMORY;
    for (*size = 0; e == OK && got > 0 && *size < whole; *size += got)
        e = file->read_at(file, *size, *text + *size, (size_t)whole - *size, &got);
    if (e != OK)
        mem_free(*text);
    return e;
}

/* With `reading`. */
static Error read_values(FileDatabase *f, int *bad_line)
{
    Node *root;
    char *text;
    size_t size;
    bool is_json;
    Error e = find_format(f, &is_json);

    if (e == OK)
        e = read_text(f->file, &text, &size);
    if (e != OK)
        return e;
    e = (is_json ? json_read : toml_read)(text, size, MEMORY_KEPT_FREE, &root, bad_line);
    mem_free(text);
    if (e != OK)
        return e;
    f->values = db_memory_create(root);
    return f->values ? OK : ERROR_NO_MEMORY;
}

/* Reads them, if nobody has. They stay until the last user leaves. */
static Error get_values(FileDatabase *f, MemoryDatabase **values, int *bad_line)
{
    lock(&f->reading);
    Error e = f->values ? OK : read_values(f, bad_line);
    *values = f->values;
    unlock(&f->reading);
    return e;
}

static Error save(FileDatabase *f, const Node *root)
{
    char *text;
    size_t size;
    bool is_json;
    Error e = find_format(f, &is_json);

    if (e == OK)
        e = (is_json ? json_write : toml_write)(root, &text, &size);
    if (e != OK)
        return e;
    e = f->file->replace(f->file, text, size);
    mem_free(text);
    return e;
}

/* Nobody sees the new values before they are in the file. */
static Error change(FileDatabase *f, MemoryDatabase *values, const DbChange *changes)
{
    Node *next;
    Error e = db_memory_prepare(values, changes, &next);

    if (e != OK)
        return e;
    e = save(f, next);
    if (e == OK) {
        f->version++;
        db_memory_accept(values, next);
    } else {
        db_memory_drop(values, next);
    }
    return e;
}

/* ---- The functions of the resource ---- */

static Error list(Resource *resource, const char *inside, Names *names)
{
    MemoryDatabase *values;
    int bad_line;
    Error e = get_values((FileDatabase *)resource, &values, &bad_line);

    return e == OK ? db_memory_list(values, inside, names) : e;
}

static Error get(Resource *resource, const char *key, DbValue *value)
{
    MemoryDatabase *values;
    int bad_line;
    Error e = get_values((FileDatabase *)resource, &values, &bad_line);

    return e == OK ? db_memory_get(values, key, value) : e;
}

/* A file that became JSON still has its comments here, and gets them back with its old name. */
static Error get_comment(Resource *resource, const char *key, char *text, size_t size,
                         size_t *needed)
{
    MemoryDatabase *values;
    DbValue value = { 0 };
    bool is_json;
    int bad_line;
    Error e = get_values((FileDatabase *)resource, &values, &bad_line);

    if (e == OK)
        e = find_format((FileDatabase *)resource, &is_json);
    if (e != OK)
        return e;
    if (!is_json)
        return db_memory_get_comment(values, key, text, size, needed);
    e = db_memory_get(values, key, &value);
    if (e != OK && !(e == ERROR_BAD_REQUEST && value.type == DB_TEXT))
        return e;
    if (needed)
        *needed = 1;
    if (size == 0)
        return ERROR_BAD_REQUEST;
    text[0] = '\0';
    return OK;
}

/* If the first change replaces everything, the text isn't needed, and it may be a broken one. */
static Error update(Resource *resource, const DbChange *changes)
{
    FileDatabase *f = (FileDatabase *)resource;
    bool replaces_all = changes->action == DB_SET && !*changes->key;
    int bad_line;

    lock(&f->reading);
    MemoryDatabase *new = NULL, *values = f->values;
    Error e = OK;
    if (!values && replaces_all) {
        new = db_memory_create(NULL);
        e = new ? change(f, new, changes) : ERROR_NO_MEMORY;
        if (e == OK)
            f->values = new;
        else if (new)
            db_memory_free(new);
    } else if (!values) {
        e = read_values(f, &bad_line);
        values = f->values;
    }
    unlock(&f->reading);
    return e == OK && !new ? change(f, values, changes) : e;
}

/* ---- Its users ---- */

/* With places_updating. */
static Error check_free(OpenResource *open)
{
    if (*places_writers(open) > 0)
        return ERROR_FILE_BEING_WRITTEN;
    return mapping_has_file(places_mapping(open)) ? ERROR_FILE_OPEN : OK;
}

/* With places_updating. */
static Error create(OpenResource *open)
{
    FileDatabase *f;
    Resource *file;
    bool is_json;
    Error e = resolver_begin(open, &file);

    if (e != OK)
        return e;
    if (file->type == RESOURCE_FILE) {
        e = check_free(open);
        f = e == OK ? mem_alloc(sizeof *f) : NULL;
        if (e == OK && !f)
            e = ERROR_NO_MEMORY;
        if (f) {
            *f = (FileDatabase){
                .resource = { .type = RESOURCE_DATABASE, .list = list, .get = get,
                              .get_comment = get_comment, .update = file->replace ? update : NULL },
                .file = file,
                .version = 1,
            };
            lock_init(&f->reading);
            e = find_format(f, &is_json);
        }
        if (e == OK)
            *places_database(open) = f;
        else
            mem_free(f);
    }
    resolver_end(open);
    return e;
}

Error file_database_join(OpenResource *open)
{
    FileDatabase **f = places_database(open);

    lock(places_updating(open));
    Error e = *f ? OK : create(open);
    if (e == OK)
        file_database_hold(open);
    unlock(places_updating(open));
    return e;
}

void file_database_hold(OpenResource *open)
{
    FileDatabase *f = *places_database(open);

    if (f)
        atomic_fetch_add(&f->users, 1);
}

void file_database_leave(OpenResource *open)
{
    FileDatabase *f = *places_database(open); /* it stays while we are a user */

    if (!f)
        return;
    lock(places_updating(open));
    bool last = atomic_fetch_sub(&f->users, 1) == 1;
    if (last)
        *places_database(open) = NULL;
    unlock(places_updating(open));
    if (!last)
        return;
    if (f->values)
        db_memory_free(f->values);
    mem_free(f);
}

Error file_database_begin(OpenResource *open, Resource **resource)
{
    Error e = resolver_begin(open, resource);
    FileDatabase *f = *places_database(open);

    if (e == OK && f)
        *resource = &f->resource;
    return e;
}

Error file_database_read(OpenResource *open, int *bad_line)
{
    MemoryDatabase *values;
    Resource *resource;
    Error e = file_database_begin(open, &resource);

    *bad_line = 0;
    if (e != OK)
        return e;
    e = get_values((FileDatabase *)resource, &values, bad_line);
    resolver_end(open);
    return e;
}

/* ---- The file as text ---- */

Error file_database_read_text(OpenResource *open, FileText *text)
{
    Resource *resource;
    Error e = file_database_begin(open, &resource);
    FileDatabase *f = (FileDatabase *)resource;

    if (e != OK)
        return e;
    e = find_format(f, &text->is_json);
    if (e == OK)
        e = read_text(f->file, &text->bytes, &text->size);
    text->version = f->version;
    resolver_end(open);
    return e;
}

static Error read_root(const FileText *text, Node **root, int *bad_line)
{
    return (text->is_json ? json_read : toml_read)(text->bytes, text->size, MEMORY_KEPT_FREE, root,
                                                   bad_line);
}

/* An original that isn't valid, which OPEN_EMPTY allows, has no values: then it is those in memory, or
 * none. */
static Error read_original(FileDatabase *f, const FileText *original, Node **root)
{
    static const DbChange nothing = { 0 };
    Node *shared;
    int line;
    Error e = read_root(original, root, &line);

    if (e != ERROR_BAD_TEXT)
        return e;
    lock(&f->reading);
    MemoryDatabase *values = f->values;
    unlock(&f->reading);
    if (!values) {
        *root = node_create(NULL, DB_OBJECT);
        return *root ? OK : ERROR_NO_MEMORY;
    }
    e = db_memory_prepare(values, &nothing, &shared);
    if (e != OK)
        return e;
    *root = node_copy(shared);
    db_memory_drop(values, shared);
    return *root ? OK : ERROR_NO_MEMORY;
}

/* The file becomes this text, and these its values, which it takes also after an error. */
static Error replace_all(FileDatabase *f, const FileText *text, Node *root)
{
    MemoryDatabase *new = NULL;

    lock(&f->reading);
    if (!f->values) {
        new = db_memory_create(root);
        if (!new) {
            unlock(&f->reading);
            return ERROR_NO_MEMORY;
        }
    }
    Error e = f->file->replace(f->file, text->bytes, text->size);
    if (e == OK) {
        f->version++;
        if (new)
            f->values = new;
        else
            db_memory_accept(f->values, root);
    } else if (new) {
        db_memory_free(new);
    } else {
        node_free(root);
    }
    unlock(&f->reading);
    return e;
}

/* Takes the new values, also after an error. */
static Error save_edited(FileDatabase *f, const FileText *original, FileText *text, Node *root)
{
    static const DbChange everything[] = { { .action = DB_SET, .key = "", .value.type = DB_OBJECT }, { 0 } };
    bool only_ours = original->version == f->version;
    DbChange *changes = NULL;
    Node *before;
    Error e = read_original(f, original, &before);

    if (e == OK) {
        bool other_root = before->type != root->type;

        e = db_compare(before, root, !text->is_json, &changes);
        node_free(before);
        if (other_root && only_ours) /* no list of changes does that, but the text does */
            e = OK;
        if (e == OK && only_ours) {
            e = replace_all(f, text, root);
            root = NULL;
        } else if (e == OK && changes) {
            e = update(&f->resource, changes);
        }
        if (e == OK && (changes || other_root))
            subscriptions_tell(&f->resource, other_root ? everything : changes);
    }
    node_free(root);
    db_changes_free(changes);
    text->version = only_ours ? f->version : 0;
    return e;
}

Error file_database_save_text(OpenResource *open, const FileText *original, FileText *text, int *bad_line)
{
    Resource *resource;
    Node *root;
    Error e = file_database_begin(open, &resource);
    FileDatabase *f = (FileDatabase *)resource;

    if (e != OK)
        return e;
    if (text->size == original->size && memcmp(text->bytes, original->bytes, text->size) == 0) {
        text->is_json = original->is_json;
        text->version = original->version;
        resolver_end(open);
        return OK;
    }
    e = find_format(f, &text->is_json);
    if (e == OK)
        e = read_root(text, &root, bad_line);
    if (e == OK)
        e = save_edited(f, original, text, root);
    resolver_end(open);
    return e;
}
