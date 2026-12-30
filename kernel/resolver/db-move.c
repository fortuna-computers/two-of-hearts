/* db_move, and what a flush does for it. Inside one device a move is one change of the list for
 * `update`. Between two databases that aren't folders, the other one first gets a copy, and here it is a
 * removal. */
#include <stdio.h>
#include <string.h>

#include "resolver/db-file.h"
#include "resolver/db-open.h"
#include "resolver/places.h"
#include "resolver/subscriptions.h"

struct Move {
    OpenResource *to; /* stays open until the flush */
    Move *next;

    /* Only if the value is copied: */
    char *new_key;     /* or NULL */
    ChangeList value;  /* the changes that make it, with the old key */
    size_t key_length; /* of the old key */
    bool replace;
    bool sent;
};

/* ---- The list of moves ---- */

static void free_move(Move *m)
{
    changes_free(&m->value);
    mem_free(m->new_key);
    file_database_leave(m->to);
    resolver_close(m->to);
    mem_free(m);
}

void moves_empty(Database *db)
{
    while (db->moves) {
        Move *m = db->moves;

        db->moves = m->next;
        free_move(m);
    }
}

static Move *create_move(OpenResource *to)
{
    Move *m = mem_alloc(sizeof *m);

    if (m) {
        *m = (Move){ .to = to };
        places_hold(to);
        file_database_hold(to);
    }
    return m;
}

static void add_move(Database *db, Move *m)
{
    Move **last = &db->moves;

    while (*last)
        last = &(*last)->next;
    *last = m;
}

/* ---- Locks ---- */

/* The one with the next address after `last`, of this database and of the folders that something moves to. */
static OpenResource *next_open(const Database *db, const OpenResource *last)
{
    uintptr_t after = (uintptr_t)last;
    OpenResource *next = (uintptr_t)db->open > after ? db->open : NULL;

    for (const Move *m = db->moves; m; m = m->next)
        if (!m->new_key && (uintptr_t)m->to > after && (!next || (uintptr_t)m->to < (uintptr_t)next))
            next = m->to;
    return next;
}

/* Always in the order of the addresses, or two moves in opposite directions would wait for each other. */
void moves_lock(const Database *db)
{
    for (OpenResource *o = next_open(db, NULL); o; o = next_open(db, o))
        lock(places_updating(o));
}

void moves_unlock(const Database *db)
{
    for (OpenResource *o = next_open(db, NULL); o; o = next_open(db, o))
        unlock(places_updating(o));
}

/* ---- Sending a value to another database ---- */

typedef struct {
    Names names; /* first */
    size_t count;
} Count;

static Error count_name(Names *names, const char *name, const Details *details)
{
    (void)name;
    (void)details;
    ((Count *)names)->count++;
    return OK;
}

/* The new key. A final "-" in a list becomes the position, since what is inside the value needs it. */
static Error find_new_key(const Move *m, Resource *to, char **key)
{
    static const Overlay none;
    size_t size = strlen(m->new_key) + 24; /* and a number */
    Count count = { .names.add = count_name };
    DbValue parent = { 0 };

    *key = mem_alloc(size);
    if (!*key)
        return ERROR_NO_MEMORY;
    strcpy(*key, m->new_key);
    char *slash = strrchr(*key, '/'), *name = slash ? slash + 1 : *key;
    if (strcmp(name, "-") != 0)
        return OK;
    *(slash ? slash : name) = '\0';
    Error e = overlay_get(&none, to, *key, &parent);
    if (e == OK && parent.type == DB_LIST)
        e = overlay_list(&none, to, *key, &count.names);
    strcpy(*key, m->new_key);
    if (e == OK && parent.type == DB_LIST)
        snprintf(name, size - (size_t)(name - *key), "%zu", count.count);
    return db_text_is_cut(e, &parent, 0) ? ERROR_WRONG_TYPE : e;
}

static Error check_new_key(const Move *m, Resource *to, const char *key, bool *exists)
{
    static const Overlay none;
    DbValue value = { 0 };
    Error e = overlay_get(&none, to, key, &value);

    *exists = e == OK || db_text_is_cut(e, &value, 0);
    if (*exists)
        return m->replace ? OK : ERROR_FILE_EXISTS;
    return e == ERROR_NOT_FOUND ? OK : e;
}

/* The changes of the value, with this key in place of the old one. */
static Error make_changes(const Move *m, const Resource *to, const char *key, bool exists,
                          ChangeList *changes)
{
    size_t length = strlen(key);
    Error e = OK;

    for (size_t i = 0; i < m->value.count && e == OK; i++) {
        DbChange change = m->value.items[i];
        const char *rest = change.key + m->key_length;

        if (change.action == DB_COMMENT && !to->get_comment)
            continue;
        char *new_key = mem_alloc(length + strlen(rest) + 1);
        if (!new_key)
            return ERROR_NO_MEMORY;
        strcpy(new_key, key);
        strcpy(new_key + length, rest);
        change.key = new_key;
        e = changes_add(changes, &change);
        mem_free(new_key);
        if (e == OK && i == 0 && exists && to->get_comment) /* not the comment of what was there */
            e = changes_add(changes, &(DbChange){ .action = DB_COMMENT, .key = key });
    }
    return e;
}

static Error send(const Move *m)
{
    ChangeList changes = { 0 };
    char *key = NULL;
    Resource *to;
    bool exists;
    Error e = file_database_begin(m->to, &to);

    if (e != OK)
        return e;
    e = find_new_key(m, to, &key);
    if (e == OK)
        e = check_new_key(m, to, key, &exists);
    if (e == OK)
        e = make_changes(m, to, key, exists, &changes);
    if (e == OK)
        e = to->update(to, changes.items);
    if (e == OK)
        subscriptions_tell(to, changes.items);
    resolver_end(m->to);
    changes_free(&changes);
    mem_free(key);
    return e;
}

Error moves_send(Database *db)
{
    Resource *resource;
    Error e = OK;

    for (Move *m = db->moves; m && e == OK; m = m->next)
        if (m->new_key && !m->sent) {
            e = resolver_begin(db->open, &resource);
            if (e != OK)
                return e;
            resolver_end(db->open);
            lock(places_updating(m->to));
            e = send(m);
            unlock(places_updating(m->to));
            m->sent = e == OK;
        }
    return e;
}

/* ---- db_move ---- */

/* The same database or folder, maybe opened twice. */
static Error move_inside(Database *db, Resource *resource, const DbChange *change)
{
    DbValue value = { 0 };

    if (strcmp(change->key, change->new_key) != 0)
        return overlay_change(&db->overlay, resource, change);
    Error e = overlay_get(&db->overlay, resource, change->key, &value); /* only: is it there? */
    return db_text_is_cut(e, &value, 0) ? OK : e;
}

/* To another folder of the same device. */
static Error move_to_folder(Database *db, OpenResource *to, Resource *resource,
                            const DbChange *change)
{
    Move *m = db->moves;

    while (m && m->to != to) /* one is enough for each folder */
        m = m->next;
    if (m)
        return overlay_move_out(&db->overlay, resource, change);
    m = create_move(to);
    if (!m)
        return ERROR_NO_MEMORY;
    Error e = overlay_move_out(&db->overlay, resource, change);
    if (e == OK)
        add_move(db, m);
    else
        free_move(m);
    return e;
}

/* To another database: the value is copied now. */
static Error move_copy(Database *db, OpenResource *to, Resource *resource, const DbChange *change)
{
    DbChange removal = { .action = DB_REMOVE, .key = change->key };

    Move *m = create_move(to);
    if (!m)
        return ERROR_NO_MEMORY;
    m->replace = change->replace;
    m->key_length = strlen(change->key);
    m->new_key = node_text(NULL, change->new_key, strlen(change->new_key));
    Error e = m->new_key ? OK : ERROR_NO_MEMORY;
    if (e == OK)
        e = overlay_copy(&db->overlay, resource, change->key, &m->value);
    if (e == OK)
        e = overlay_change(&db->overlay, resource, &removal);
    if (e == OK)
        add_move(db, m);
    else
        free_move(m);
    return e;
}

static Error move(Database *from, Resource *resource, const Database *to, Resource *other,
                  DbChange *change)
{
    bool folder = resource->type == RESOURCE_FOLDER, to_folder = other->type == RESOURCE_FOLDER;

    if (!from->can_write || !resource->update || !to->can_write || !other->update)
        return ERROR_FILE_READ_ONLY;
    Error e = overlay_check_move(change);
    if (e != OK)
        return e;
    change->to = other;
    if (from->open == to->open)
        return move_inside(from, resource, change);
    if (folder && to_folder && places_same_device(from->open, to->open))
        return move_to_folder(from, to->open, resource, change);
    return folder || to_folder ? ERROR_NOT_SUPPORTED
                               : move_copy(from, to->open, resource, change);
}

/* The lock of `to` isn't needed: nothing of it changes, only what is open there. */
Error db_move(Database *from, const char *key, Database *to, const char *new_key, bool replace)
{
    DbChange change = { .action = DB_MOVE, .key = key, .new_key = new_key, .replace = replace };
    Resource *resource, *other;
    Error e = database_begin(from, &resource);

    if (e != OK)
        return e;
    e = file_database_begin(to->open, &other);
    if (e == OK) {
        e = move(from, resource, to, other, &change);
        resolver_end(to->open);
    }
    database_end(from);
    return e;
}
