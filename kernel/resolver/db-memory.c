#include "resolver/db-memory.h"

#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "resolver/db-key.h"
#include "utilities/utf8.h"

/* An update makes a new root, which shares with the old one the values of the first level that it
 * doesn't change. Nothing below a root changes while others can see it. */
struct MemoryDatabase {
    Lock lock; /* for reading the values, and for changing the root */
    Node *root;
};

MemoryDatabase *db_memory_create(Node *root)
{
    MemoryDatabase *db = mem_alloc(sizeof *db);

    if (!root)
        root = node_create(NULL, DB_OBJECT);
    if (!db || !root) {
        mem_free(db);
        node_free(root);
        return NULL;
    }
    lock_init(&db->lock);
    db->root = root;
    return db;
}

void db_memory_free(MemoryDatabase *db)
{
    node_free(db->root);
    mem_free(db);
}

/* ---- Finding ---- */

#define NOWHERE SIZE_MAX

/* The position in a list, in its shortest form; "-" is the one after the last. */
static size_t list_position(const Node *list, const char *name)
{
    size_t position = 0;

    if (strcmp(name, "-") == 0)
        return list->count;
    if (!*name || (name[0] == '0' && name[1]))
        return NOWHERE;
    for (; *name; name++) {
        if (*name < '0' || *name > '9')
            return NOWHERE;
        position = position * 10 + (size_t)(*name - '0');
        if (position > list->count)
            return NOWHERE;
    }
    return position;
}

/* Where this name is. The count: it isn't there, but can be added. */
static size_t position_of(const Node *parent, const char *name)
{
    return parent->type == DB_LIST ? list_position(parent, name) : node_find(parent, name);
}

/* With the lock held. */
static Error find(const Node *root, const char *key, const Node **found)
{
    if (!*key) {
        *found = root;
        return OK;
    }
    size_t size = strlen(key) + 1;
    char *name = mem_alloc(size);
    Error e = name ? OK : ERROR_NO_MEMORY;

    while (e == OK && key) { /* to the end also if it isn't there: the key may be wrong */
        e = db_key_next(&key, name, size);
        if (e != OK || !root)
            continue;
        size_t position = node_has_items(root) ? position_of(root, name) : NOWHERE;
        root = position != NOWHERE && position < root->count ? root->items[position] : NULL;
    }
    mem_free(name);
    *found = root;
    return e == OK && !root ? ERROR_NOT_FOUND : e;
}

/* ---- Reading ---- */

Error db_memory_get(MemoryDatabase *db, const char *key, DbValue *value)
{
    const Node *node;

    lock(&db->lock);
    Error e = find(db->root, key, &node);
    if (e == OK) {
        value->type = node->type;
        if (node->type == DB_BOOL)
            value->boolean = node->boolean;
        else if (node->type == DB_INT)
            value->integer = node->integer;
        else if (node->type == DB_DECIMAL)
            value->decimal = node->decimal;
        else if (node->type == DB_TEXT)
            e = db_value_set_text(value, node->text);
    }
    unlock(&db->lock);
    return e;
}

Error db_memory_get_comment(MemoryDatabase *db, const char *key, char *text, size_t size,
                            size_t *needed)
{
    const Node *node;

    lock(&db->lock);
    Error e = find(db->root, key, &node);
    if (e == OK) {
        const char *comment = node->comment ? node->comment : "";
        size_t length = strlen(comment) + 1;

        if (needed)
            *needed = length;
        if (length <= size)
            memcpy(text, comment, length);
        else
            e = ERROR_BAD_REQUEST;
    }
    unlock(&db->lock);
    return e;
}

/* The names of an object, one after the other, each with its zero. */
static Error copy_names(const Node *object, char **copy)
{
    size_t size = 0;

    for (size_t i = 0; i < object->count; i++)
        size += strlen(object->items[i]->name) + 1;
    char *to = *copy = mem_alloc(size + 1);
    if (!to)
        return ERROR_NO_MEMORY;
    for (size_t i = 0; i < object->count; i++) {
        size_t length = strlen(object->items[i]->name) + 1;

        memcpy(to, object->items[i]->name, length);
        to += length;
    }
    return OK;
}

/* names_add belongs to others, who may take locks or write to a slow place: it is called on a copy,
 * without the lock. */
Error db_memory_list(MemoryDatabase *db, const char *inside, Names *names)
{
    const Node *node;
    char *copy = NULL;
    size_t count = 0;

    lock(&db->lock);
    Error e = find(db->root, inside, &node);
    if (e == OK && !node_has_items(node))
        e = ERROR_WRONG_TYPE;
    if (e == OK) {
        count = node->count;
        if (node->type == DB_OBJECT)
            e = copy_names(node, &copy);
    }
    unlock(&db->lock);
    const char *name = copy;
    for (size_t i = 0; i < count && e == OK; i++) {
        char position[24];

        if (copy) {
            e = names_add(names, name, NULL);
            name += strlen(name) + 1;
        } else {
            snprintf(position, sizeof position, "%zu", i);
            e = names_add(names, position, NULL);
        }
    }
    mem_free(copy);
    return e;
}

/* ---- Changing ---- */

typedef struct {
    const Node *old; /* what others see */
    Node *root;      /* the new one */
    char *name;      /* the last name of the key in use; has name_size bytes */
    size_t name_size;
} Update;

/* Is this item also in the other root? Then it can't be changed, nor freed. */
static bool is_shared(const Node *other, const Node *item)
{
    if (other->type != DB_OBJECT || !item->name)
        return false;
    size_t position = node_find(other, item->name);
    return position < other->count && other->items[position] == item;
}

/* Frees a root, but for what the other one has too. */
static void free_root(Node *root, const Node *other)
{
    if (node_has_items(root)) {
        for (size_t i = 0; i < root->count; i++)
            if (!is_shared(other, root->items[i]))
                node_free(root->items[i]);
        root->count = 0;
    }
    node_free(root);
}

/* Frees what was taken out of the new root. */
static void free_item(const Update *u, Node *item)
{
    if (!is_shared(u->old, item))
        node_free(item);
}

typedef struct {
    Node *parent;
    size_t position; /* its count: nothing is there yet */
    int level;
} Spot;

/* Where a key that isn't "" is or would be, with its last name in u->name. All on the way to it can then
 * be changed. The key was checked. */
static Error locate(Update *u, const char *key, Spot *spot)
{
    Node *node = u->root;

    for (spot->level = 1;; spot->level++) {
        Error e = db_key_next(&key, u->name, u->name_size);

        if (e != OK)
            return e;
        if (!node_has_items(node))
            return key ? ERROR_NOT_FOUND : ERROR_WRONG_TYPE;
        spot->parent = node;
        spot->position = position_of(node, u->name);
        if (spot->position == NOWHERE || (key && spot->position == node->count))
            return ERROR_NOT_FOUND;
        if (!key)
            return OK;
        Node **item = &node->items[spot->position];
        if (is_shared(u->old, *item)) {
            Node *copy = node_copy(*item);

            if (!copy)
                return ERROR_NO_MEMORY;
            *item = copy;
        }
        node = *item;
    }
}

static bool exists(const Spot *spot)
{
    return spot->position < spot->parent->count;
}

/* Puts the item there, in place of what is there, and names it. Frees it if it can't. */
static Error put(Update *u, const Spot *spot, Node *item)
{
    mem_free(item->name);
    item->name = NULL;
    if (spot->parent->type == DB_OBJECT)
        item->name = node_text(NULL, u->name, strlen(u->name));
    if (spot->parent->type == DB_OBJECT && !item->name) {
        node_free(item);
        return ERROR_NO_MEMORY;
    }
    if (exists(spot)) {
        Node *before = spot->parent->items[spot->position];

        spot->parent->items[spot->position] = item;
        free_item(u, before);
    } else if (!node_add(NULL, spot->parent, item)) {
        node_free(item);
        return ERROR_NO_MEMORY;
    }
    return OK;
}

/* A node with this value, and with the comment of what it replaces, which can be NULL. */
static Error node_of(const DbValue *value, const Node *before, Node **result)
{
    if ((unsigned)value->type > DB_OBJECT ||
        (value->type == DB_TEXT && !utf8_valid(value->text, strlen(value->text))))
        return ERROR_BAD_REQUEST;
    Node *node = node_create(NULL, value->type);
    if (!node)
        return ERROR_NO_MEMORY;
    if (value->type == DB_BOOL)
        node->boolean = value->boolean;
    else if (value->type == DB_INT)
        node->integer = value->integer;
    else if (value->type == DB_DECIMAL)
        node->decimal = value->decimal;
    else if (value->type == DB_TEXT)
        node->text = node_text(NULL, value->text, strlen(value->text));
    if (before && before->comment)
        node->comment = node_text(NULL, before->comment, strlen(before->comment));
    if ((value->type == DB_TEXT && !node->text) || (before && before->comment && !node->comment)) {
        node_free(node);
        return ERROR_NO_MEMORY;
    }
    *result = node;
    return OK;
}

static Error set(Update *u, const DbChange *change)
{
    Spot spot;
    Node *node;
    Error e;

    if (!*change->key) {
        e = node_of(&change->value, u->root, &node);
        if (e == OK) {
            free_root(u->root, u->old);
            u->root = node;
        }
        return e;
    }
    e = locate(u, change->key, &spot);
    if (e == OK)
        e = node_of(&change->value,
                    exists(&spot) ? spot.parent->items[spot.position] : NULL, &node);
    return e == OK ? put(u, &spot, node) : e;
}

/* Finds what must be there. */
static Error locate_item(Update *u, const char *key, Spot *spot)
{
    if (!*key)
        return ERROR_BAD_REQUEST;
    Error e = locate(u, key, spot);
    return e == ERROR_WRONG_TYPE || (e == OK && !exists(spot)) ? ERROR_NOT_FOUND : e;
}

static Error remove_item(Update *u, const DbChange *change)
{
    Spot spot;
    Error e = locate_item(u, change->key, &spot);

    if (e == OK)
        free_item(u, node_take(spot.parent, spot.position));
    return e;
}

/* The second half of a move: the item was taken out, and is freed if it can't go there. */
static Error put_moved(Update *u, const DbChange *change, Node *item)
{
    Spot spot;
    Error e = locate(u, change->new_key, &spot);

    if (e == OK && spot.level + node_height(item) > DB_LEVELS)
        e = ERROR_BAD_REQUEST;
    if (e == OK && spot.parent->type == DB_OBJECT && exists(&spot) && !change->replace)
        e = ERROR_FILE_EXISTS;
    if (e == OK && (spot.parent->type == DB_OBJECT || !exists(&spot)))
        return put(u, &spot, item);
    if (e == OK) {
        mem_free(item->name);
        item->name = NULL;
        if (node_insert(spot.parent, spot.position, item))
            return OK;
        e = ERROR_NO_MEMORY;
    }
    node_free(item);
    return e;
}

static Error move(Update *u, const DbChange *change)
{
    size_t length = strlen(change->key);
    Spot spot;
    Error e = locate_item(u, change->key, &spot);

    /* A name has only one form in a key, so the texts can be compared. */
    if (e != OK || strcmp(change->key, change->new_key) == 0)
        return e;
    if (!*change->new_key ||
        (strncmp(change->key, change->new_key, length) == 0 && change->new_key[length] == '/'))
        return ERROR_BAD_REQUEST;
    Node *item = node_take(spot.parent, spot.position);
    if (is_shared(u->old, item)) {
        item = node_copy(item);
        if (!item)
            return ERROR_NO_MEMORY;
    }
    return put_moved(u, change, item);
}

static bool is_comment(const char *text)
{
    if (!utf8_valid(text, strlen(text)))
        return false;
    for (; *text; text++)
        if (((unsigned char)*text < ' ' && *text != '\n' && *text != '\t') || *text == 0x7f)
            return false;
    return true;
}

static Error set_comment(Update *u, const DbChange *change)
{
    const char *text = change->value.text;
    Node *node = u->root;
    char *copy = NULL;

    if (text && !is_comment(text))
        return ERROR_BAD_REQUEST;
    if (*change->key) {
        Spot spot;
        Error e = locate_item(u, change->key, &spot);

        if (e != OK)
            return e;
        node = spot.parent->items[spot.position];
        if (is_shared(u->old, node)) {
            node = node_copy(node);
            if (!node)
                return ERROR_NO_MEMORY;
            spot.parent->items[spot.position] = node;
        }
    }
    if (text) {
        copy = node_text(NULL, text, strlen(text));
        if (!copy)
            return ERROR_NO_MEMORY;
    }
    mem_free(node->comment);
    node->comment = copy;
    return OK;
}

/* Only how it is written. name is as large as the key. */
static Error check_key(const char *key, char *name, size_t size)
{
    if (!utf8_valid(key, strlen(key)))
        return ERROR_BAD_REQUEST;
    if (!*key)
        return OK;
    for (int level = 1; key; level++) {
        Error e = db_key_next(&key, name, size);

        if (e != OK || level > DB_LEVELS)
            return ERROR_BAD_REQUEST;
    }
    return OK;
}

static Error make_change(Update *u, const DbChange *change)
{
    static Error (*const functions[])(Update *, const DbChange *) = {
        [DB_SET] = set, [DB_REMOVE] = remove_item, [DB_MOVE] = move, [DB_COMMENT] = set_comment,
    };
    size_t size = strlen(change->key) + 1;

    if ((unsigned)change->action > DB_COMMENT)
        return ERROR_BAD_REQUEST;
    if (change->action == DB_MOVE && strlen(change->new_key) >= size)
        size = strlen(change->new_key) + 1;
    u->name = mem_alloc(size);
    u->name_size = size;
    if (!u->name)
        return ERROR_NO_MEMORY;
    Error e = check_key(change->key, u->name, size);
    if (e == OK && change->action == DB_MOVE)
        e = check_key(change->new_key, u->name, size);
    if (e == OK)
        e = functions[change->action](u, change);
    mem_free(u->name);
    return e;
}

/* The lock isn't needed to read the root: only an update changes it, and there is one at a time. */
Error db_memory_prepare(MemoryDatabase *db, const DbChange *changes, Node **next)
{
    /* The items of a list have no names, by which is_shared could find them. */
    Update u = { .old = db->root,
                 .root = db->root->type == DB_LIST ? node_copy(db->root)
                                                   : node_copy_top(db->root) };
    Error e = u.root ? OK : ERROR_NO_MEMORY;

    for (; e == OK && changes->action; changes++)
        e = make_change(&u, changes);
    if (e != OK && u.root)
        free_root(u.root, u.old);
    *next = e == OK ? u.root : NULL;
    return e;
}

void db_memory_accept(MemoryDatabase *db, Node *next)
{
    Node *old = db->root;

    lock(&db->lock);
    db->root = next;
    unlock(&db->lock);
    free_root(old, next);
}

void db_memory_drop(MemoryDatabase *db, Node *next)
{
    free_root(next, db->root);
}

Error db_memory_update(MemoryDatabase *db, const DbChange *changes)
{
    Node *next;
    Error e = db_memory_prepare(db, changes, &next);

    if (e == OK)
        db_memory_accept(db, next);
    return e;
}
