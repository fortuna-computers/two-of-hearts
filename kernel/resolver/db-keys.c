/* Going through the values of a database or folder. The names are taken at once, and each value is asked
 * for when its turn comes. */
#include <stdio.h>
#include <string.h>

#include "resolver/db-key.h"
#include "resolver/db-open.h"
#include "resolver/folder.h"

typedef struct {
    size_t size; /* of all of it, so that the next one is aligned */
    bool has_details;
    Details details; /* only in a folder */
    char name[];
} Item;

/* The items are in pieces, one after the other, so that a large folder needs no large memory. */
typedef struct Piece Piece;
struct Piece {
    Piece *next;
    size_t size, used;
    _Alignas(Item) char items[];
};

#define FIRST_PIECE 512 /* most databases are small */
#define NEXT_PIECE 8192

struct Keys {
    Names names; /* first; only while they are taken */
    Database *db;
    Lock lock;
    char *inside; /* the key that this goes through */
    bool is_folder, is_list;
    bool ended;
    bool has_details; /* `inside` is a name in a folder, and these are its values, but for `to` */
    Details details;

    Piece *first, *last; /* of an object */
    Piece *piece;        /* where the next item is */
    size_t at;
    size_t position; /* the next one of a list */

    struct { /* what db_keys_next gave last */
        char *key; /* NULL: nothing yet */
        DbType type;
        bool has_details;
        Details details;
    } given;
};

/* ---- Taking the names ---- */

static bool add_piece(Keys *k, size_t needed)
{
    size_t size = k->last ? NEXT_PIECE : FIRST_PIECE;

    if (size < needed)
        size = needed;
    Piece *new = mem_alloc(sizeof *new + size);
    if (!new)
        return false;
    *new = (Piece){ .size = size };
    if (k->last)
        k->last->next = new;
    else
        k->first = k->piece = new;
    k->last = new;
    return true;
}

static Error add_item(Names *names, const char *name, const Details *details)
{
    Keys *k = (Keys *)names;
    size_t length = strlen(name) + 1, align = _Alignof(Item);
    size_t size = (sizeof(Item) + length + align - 1) / align * align;

    if ((!k->last || k->last->size - k->last->used < size) && !add_piece(k, size))
        return ERROR_NO_MEMORY;
    Item *item = (Item *)(k->last->items + k->last->used);
    *item = (Item){ .size = size, .has_details = details && k->is_folder };
    if (item->has_details)
        item->details = *details;
    memcpy(item->name, name, length);
    k->last->used += size;
    return OK;
}

static void keep_details(Names *names, const Details *details)
{
    Keys *k = (Keys *)names;

    k->has_details = true;
    k->details = *details;
}

/* Without the Database, which has no lock here. */
static void free_keys(Keys *k)
{
    while (k->first) {
        Piece *next = k->first->next;

        mem_free(k->first);
        k->first = next;
    }
    mem_free(k->given.key);
    mem_free(k->inside);
    mem_free(k);
}

/* With the database begun, as the three below. */
static Error create(Database *db, const char *inside, Keys **keys)
{
    Keys *k = mem_alloc(sizeof *k);

    if (!k)
        return ERROR_NO_MEMORY;
    *k = (Keys){ .names = { .add = add_item, .tell = keep_details }, .db = db,
                 .inside = node_text(NULL, inside, strlen(inside)) };
    lock_init(&k->lock);
    *keys = k;
    if (k->inside)
        return OK;
    free_keys(k);
    return ERROR_NO_MEMORY;
}

static Error finish(Keys *k, Error e, Keys **keys)
{
    if (e != OK) {
        free_keys(k);
        return e;
    }
    database_hold(k->db);
    *keys = k;
    return OK;
}

/* Is this only the name of something in a folder? Then it is an object, if it is there. */
static bool is_name_in_folder(const Database *db, const Resource *resource, const char *inside)
{
    return resource->type == RESOURCE_FOLDER && inside && *inside && !strchr(inside, '/') &&
           overlay_is_untouched(&db->overlay, inside);
}

/* With one search for the name, whose list also tells its details. */
static Error start_name(Database *db, Resource *resource, const char *inside, Keys **keys)
{
    Keys *k;
    Error e = create(db, inside, &k);

    return e == OK ? finish(k, overlay_list(&db->overlay, resource, inside, &k->names), keys) : e;
}

static Error start(Database *db, Resource *resource, const char *inside, Keys **keys)
{
    if (is_name_in_folder(db, resource, inside))
        return start_name(db, resource, inside, keys);

    DbValue value = { 0 };
    Keys *k;
    Error e = overlay_get(&db->overlay, resource, inside, &value);

    if (db_text_is_cut(e, &value, 0) || (e == OK && value.type != DB_LIST && value.type != DB_OBJECT))
        return ERROR_WRONG_TYPE;
    if (e == OK)
        e = create(db, inside, &k);
    if (e != OK)
        return e;
    k->is_list = value.type == DB_LIST;
    k->is_folder = resource->type == RESOURCE_FOLDER && !*inside;
    if (!k->is_list)
        e = overlay_list(&db->overlay, resource, inside, &k->names);
    return finish(k, e, keys);
}

/* What the list of a folder told is enough for the values of a file, folder or link in it. */
static Error start_details(Database *db, const char *inside, const Details *details, Keys **keys)
{
    Keys *k;
    Error e = create(db, inside, &k);

    if (e != OK)
        return e;
    return finish(k, folder_list_fields(details, &k->names), keys);
}

Error db_keys_start(Database *db, const char *inside, Keys **keys)
{
    Resource *resource;

    *keys = NULL;
    Error e = database_begin(db, &resource);
    if (e != OK)
        return e;
    e = start(db, resource, inside, keys);
    database_end(db);
    return e;
}

void db_keys_end(Keys *k)
{
    database_release(k->db);
    free_keys(k);
}

/* ---- The next value ---- */

/* The next name of an object, or NULL after the last. */
static const Item *next_item(Keys *k)
{
    if (k->piece && k->at == k->piece->used) {
        k->piece = k->piece->next;
        k->at = 0;
    }
    return k->piece ? (const Item *)(k->piece->items + k->at) : NULL;
}

static Error read_value(const Keys *k, Resource *resource, const Item *item, const char *key,
                        DbValue *value)
{
    const Overlay *o = &k->db->overlay;

    if (item && item->has_details && overlay_is_untouched(o, key)) {
        value->type = DB_OBJECT;
        return OK;
    }
    /* A list doesn't tell where a link leads. */
    if (k->has_details && strcmp(item->name, "to") != 0 && overlay_is_untouched(o, key))
        return folder_get(&k->details, NULL, item->name, value);
    return overlay_get(o, resource, key, value);
}

/* The value that was read is the last one given, and the place moves. */
static void give(Keys *k, const Item *item, char *key, DbType type)
{
    mem_free(k->given.key);
    k->given.key = key;
    k->given.type = type;
    k->given.has_details = item && item->has_details;
    if (k->given.has_details)
        k->given.details = item->details;
}

static void move_on(Keys *k, const Item *item)
{
    if (item)
        k->at += item->size;
    else
        k->position++;
}

/* The one at the place. ERROR_NOT_FOUND: it is gone. */
static Error give_next(Keys *k, Resource *resource, const Item *item, const char *name, size_t size,
                       DbValue *value)
{
    DbValue got = { .text = value->text, .text_size = value->text_size };

    if (strlen(name) >= size) {
        value->type = DB_NULL;
        value->text_size = strlen(name) + 1;
        return ERROR_BAD_REQUEST;
    }
    char *key = db_key_inside(k->inside, name);
    if (!key)
        return ERROR_NO_MEMORY;
    Error e = read_value(k, resource, item, key, &got);
    if (e == OK) {
        got.text = value->text; /* a module may have changed them */
        got.text_size = value->text_size;
        *value = got;
        give(k, item, key, got.type);
        move_on(k, item);
        return OK;
    }
    mem_free(key);
    if (db_text_is_cut(e, &got, value->text_size)) {
        value->type = DB_TEXT;
        value->text_size = got.text_size;
    }
    return e;
}

static Error next(Keys *k, Resource *resource, char *name, size_t size, DbValue *value)
{
    char number[24];

    while (!k->ended) {
        const Item *item = k->is_list ? NULL : next_item(k);
        const char *found = item ? item->name : number;

        if (!item && !k->is_list)
            break;
        if (!item)
            snprintf(number, sizeof number, "%zu", k->position);
        Error e = give_next(k, resource, item, found, name ? size : SIZE_MAX, value);
        if (e == OK && name)
            strcpy(name, found);
        if (e != ERROR_NOT_FOUND)
            return e;
        if (!item)
            break; /* the end of a list */
        move_on(k, item);
    }
    k->ended = true;
    return ERROR_KEYS_END;
}

Error db_keys_next(Keys *k, char *name, size_t size, DbValue *value)
{
    Resource *resource;

    lock(&k->lock);
    Error e = database_begin(k->db, &resource);
    if (e == OK) {
        e = next(k, resource, name, size, value);
        database_end(k->db);
    }
    unlock(&k->lock);
    return e;
}

static Error enter(const Keys *k, Resource *resource, Keys **inside)
{
    if (!k->given.key)
        return ERROR_BAD_REQUEST;
    if (k->given.has_details && folder_is_of_files(k->given.details.type) &&
        overlay_is_untouched(&k->db->overlay, k->given.key))
        return start_details(k->db, k->given.key, &k->given.details, inside);
    return start(k->db, resource, k->given.key, inside);
}

Error db_keys_enter(Keys *k, Keys **inside)
{
    Resource *resource;

    *inside = NULL;
    lock(&k->lock);
    Error e = database_begin(k->db, &resource);
    if (e == OK) {
        e = enter(k, resource, inside);
        database_end(k->db);
    }
    unlock(&k->lock);
    return e;
}
