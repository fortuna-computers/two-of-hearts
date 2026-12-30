#include "settings/layers.h"

#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "resolver/db-key.h"

/* One place in both layers; NULL where a layer doesn't have it. `standard` is also NULL where the user's value
 * hides it, since only two objects are combined. */
typedef struct {
    const Node *standard, *user;
    bool in_list; /* inside a list, which belongs whole to one of the layers */
} Pair;

static bool is_object(const Node *node)
{
    return node && node->type == DB_OBJECT;
}

static bool is_combined(const Pair *p)
{
    return is_object(p->standard) && is_object(p->user);
}

/* The value that is seen, but for what is inside a combined object. NULL: nothing is there. */
static const Node *seen(const Pair *p)
{
    return p->user ? p->user : p->standard;
}

/* ---- Combining ---- */

static bool take_default_comment(Node *node, const Node *standard)
{
    if (node->comment || !standard || !standard->comment)
        return true;
    node->comment = node_text(NULL, standard->comment, strlen(standard->comment));
    return node->comment;
}

/* Of two combined objects, only the object itself. */
static Node *copy_pair(const Pair *p)
{
    Node *copy;

    if (is_combined(p)) {
        copy = node_create(NULL, DB_OBJECT);
        if (copy && p->user->name)
            copy->name = node_text(NULL, p->user->name, strlen(p->user->name));
        if (copy && p->user->comment)
            copy->comment = node_text(NULL, p->user->comment, strlen(p->user->comment));
        if (copy && ((p->user->name && !copy->name) || (p->user->comment && !copy->comment))) {
            node_free(copy);
            return NULL;
        }
    } else {
        copy = node_copy(seen(p));
    }
    if (copy && !take_default_comment(copy, p->standard)) {
        node_free(copy);
        return NULL;
    }
    return copy;
}

/* The item of two combined objects after `*next`: those of the defaults, and then the user's new ones. False: there
 * are no more. */
static bool next_pair(const Pair *parent, size_t *next, Pair *item)
{
    const Node *standard = parent->standard, *user = parent->user;

    if (*next < standard->count) {
        item->standard = standard->items[(*next)++];
        size_t position = node_find(user, item->standard->name);
        item->user = position < user->count ? user->items[position] : NULL;
        return true;
    }
    while (*next - standard->count < user->count) {
        item->standard = NULL;
        item->user = user->items[(*next)++ - standard->count];
        if (node_find(standard, item->user->name) == standard->count)
            return true;
    }
    return false;
}

static Node *combine(const Pair *root)
{
    struct {
        Pair pair;
        Node *result;
        size_t next;
    } path[DB_LEVELS + 1];
    Pair item = { 0 };
    int level = 0;

    Node *result = copy_pair(root);
    if (!result || !is_combined(root))
        return result;
    path[0].pair = *root;
    path[0].result = result;
    path[0].next = 0;
    while (level >= 0) {
        if (!next_pair(&path[level].pair, &path[level].next, &item)) {
            level--;
            continue;
        }
        Node *copy = copy_pair(&item);
        if (!copy || !node_add(NULL, path[level].result, copy)) {
            node_free(copy);
            node_free(result);
            return NULL;
        }
        if (is_combined(&item)) {
            level++;
            path[level].pair = item;
            path[level].result = copy;
            path[level].next = 0;
        }
    }
    return result;
}

Node *layers_combine(const Node *defaults, const Node *user)
{
    return combine(&(Pair){ .standard = defaults, .user = user });
}

/* ---- Finding ---- */

typedef struct {
    const Node *defaults;
    MemoryDatabase *user; /* with the changes made so far */
    ChangeList *changes;  /* the same changes */
} Translation;

static const Node *item_of(const Node *parent, const char *name)
{
    if (!parent || !node_has_items(parent))
        return NULL;
    size_t position = node_position(parent, name);
    return position < parent->count ? parent->items[position] : NULL;
}

/* Both NULL if nothing is there. The key was checked. */
static Error find(const Translation *t, const char *key, Pair *found)
{
    size_t size = strlen(key) + 1;
    char *name = mem_alloc(size);

    if (!name)
        return ERROR_NO_MEMORY;
    *found = (Pair){ .standard = t->defaults, .user = db_memory_root(t->user) };
    for (const char *rest = *key ? key : NULL; rest && seen(found);) {
        Error e = db_key_next(&rest, name, size);

        if (e != OK) {
            mem_free(name);
            return e;
        }
        bool hidden = found->user && !is_combined(found);
        found->in_list |= seen(found)->type == DB_LIST;
        found->standard = hidden ? NULL : item_of(found->standard, name);
        found->user = item_of(found->user, name);
    }
    mem_free(name);
    return OK;
}

/* The key of what this one is in, "" for the root. To be freed; NULL without memory. */
static char *parent_key(const char *key)
{
    const char *slash = strrchr(key, '/');

    return node_text(NULL, key, slash ? (size_t)(slash - key) : 0);
}

static const char *last_name(const char *key)
{
    const char *slash = strrchr(key, '/');

    return slash ? slash + 1 : key;
}

/* ---- Changing the user's layer ---- */

static Error make_all(Translation *t, const ChangeList *list)
{
    Error e = list->count > 0 ? db_memory_update(t->user, list->items) : OK;

    for (size_t i = 0; i < list->count && e == OK; i++)
        e = changes_add(t->changes, &list->items[i]);
    return e;
}

static Error make(Translation *t, const DbChange *change)
{
    DbChange one[2] = { *change };

    return make_all(t, &(ChangeList){ .items = one, .count = 1 });
}

static Error add_value(ChangeList *list, const char *key, const Node *node, bool with_comment)
{
    DbChange change = { .action = DB_SET, .key = key, .value.type = node->type };

    if (node->type == DB_BOOL)
        change.value.boolean = node->boolean;
    else if (node->type == DB_INT)
        change.value.integer = node->integer;
    else if (node->type == DB_DECIMAL)
        change.value.decimal = node->decimal;
    else if (node->type == DB_TEXT)
        change.value.text = node->text;
    Error e = changes_add(list, &change);
    if (e == OK && with_comment && node->comment)
        e = changes_add(list, &(DbChange){ .action = DB_COMMENT, .key = key, .value.text = node->comment });
    return e;
}

/* The key of an item, to be freed. */
static char *item_key(const char *parent, const Node *node, size_t position)
{
    char number[24];

    snprintf(number, sizeof number, "%zu", position);
    return db_key_inside(parent, node->type == DB_LIST ? number : node->items[position]->name);
}

/* The changes that make this value, with all that is inside it. with_comment: also its own comment. */
static Error add_tree(ChangeList *list, const char *key, const Node *node, bool with_comment)
{
    struct {
        const Node *node;
        char *key;
        size_t next;
    } path[DB_LEVELS + 1];
    int level = 0;
    Error e = add_value(list, key, node, with_comment);

    path[0].node = node;
    path[0].key = node_text(NULL, key, strlen(key));
    path[0].next = 0;
    if (!path[0].key)
        return ERROR_NO_MEMORY;
    while (level >= 0) {
        const Node *parent = path[level].node;

        if (e != OK || !node_has_items(parent) || path[level].next == parent->count) {
            mem_free(path[level--].key);
            continue;
        }
        if (level == DB_LEVELS) {
            e = ERROR_BAD_REQUEST;
            continue;
        }
        size_t position = path[level].next++;
        const Node *item = parent->items[position];
        char *inside = item_key(path[level].key, parent, position);

        e = inside ? add_value(list, inside, item, true) : ERROR_NO_MEMORY;
        level++;
        path[level].node = item;
        path[level].key = inside;
        path[level].next = 0;
    }
    return e;
}

static Error make_tree(Translation *t, const char *key, const Node *node, bool with_comment)
{
    ChangeList list = { 0 };
    Error e = add_tree(&list, key, node, with_comment);

    if (e == OK)
        e = make_all(t, &list);
    changes_free(&list);
    return e;
}

/* The user gets what is at this key, if only the defaults have it: an object empty, since the rest still comes
 * from the defaults, and anything else whole. The comment still comes from the defaults too. */
static Error own_one(Translation *t, const char *key)
{
    Pair here;
    Error e = find(t, key, &here);

    if (e != OK || here.user)
        return e;
    if (!here.standard)
        return ERROR_NOT_FOUND;
    if (here.standard->type == DB_OBJECT)
        return make(t, &(DbChange){ .action = DB_SET, .key = key, .value.type = DB_OBJECT });
    return make_tree(t, key, here.standard, false);
}

/* The same for all that is above it, from the outside. "" is always there. */
static Error own(Translation *t, const char *key)
{
    Error e = OK;

    for (size_t end = 0; key[end] && e == OK;) {
        end += key[end] == '/';
        end += strcspn(key + end, "/");
        char *part = node_text(NULL, key, end);

        e = part ? own_one(t, part) : ERROR_NO_MEMORY;
        mem_free(part);
    }
    return e;
}

static Error own_parent(Translation *t, const char *key)
{
    char *parent = parent_key(key);
    Error e = parent ? own(t, parent) : ERROR_NO_MEMORY;

    mem_free(parent);
    return e;
}

/* What the key is in, which must be able to have it. */
static Error find_parent(const Translation *t, const char *key, Pair *parent)
{
    char *above = parent_key(key);
    Error e = above ? find(t, above, parent) : ERROR_NO_MEMORY;

    mem_free(above);
    if (e == OK && !seen(parent))
        return ERROR_NOT_FOUND;
    return e == OK && !node_has_items(seen(parent)) ? ERROR_WRONG_TYPE : e;
}

/* ---- Each kind of change ---- */

static Error set(Translation *t, const DbChange *change)
{
    Pair parent;

    if (!*change->key)
        return change->value.type == DB_OBJECT ? make(t, change) : ERROR_NOT_SUPPORTED;
    Error e = find_parent(t, change->key, &parent);
    if (e == OK)
        e = own_parent(t, change->key);
    return e == OK ? make(t, change) : e;
}

/* A default can't be removed, but for what is inside a list. */
static Error remove_key(Translation *t, const char *key)
{
    Pair here;

    if (!*key)
        return ERROR_BAD_REQUEST;
    Error e = find(t, key, &here);
    if (e != OK)
        return e;
    if (!seen(&here))
        return ERROR_NOT_FOUND;
    if (!here.user && !here.in_list)
        return OK;
    e = own_parent(t, key);
    return e == OK ? make(t, &(DbChange){ .action = DB_REMOVE, .key = key }) : e;
}

static Error set_comment(Translation *t, const DbChange *change)
{
    Pair here;
    Error e = find(t, change->key, &here);

    if (e != OK)
        return e;
    if (!seen(&here))
        return ERROR_NOT_FOUND;
    if (!change->value.text && !here.user && !here.in_list)
        return OK; /* the default's stays */
    e = own(t, change->key);
    return e == OK ? make(t, change) : e;
}

/* Into an object. */
static Error put_in_object(Translation *t, const DbChange *move, const Node *value)
{
    Pair there;
    Error e = find(t, move->new_key, &there);

    if (e == OK && seen(&there) && !move->replace)
        e = ERROR_FILE_EXISTS;
    if (e == OK)
        e = own_parent(t, move->new_key);
    if (e == OK && there.user) /* with its comment */
        e = make(t, &(DbChange){ .action = DB_REMOVE, .key = move->new_key });
    return e == OK ? make_tree(t, move->new_key, value, true) : e;
}

/* Into a list: at its end, and from there to its place. */
static Error put_in_list(Translation *t, const char *new_key, const Node *list, const Node *value)
{
    size_t position = node_position(list, last_name(new_key)), count = list->count;
    char number[24];

    if (position == NODE_NOWHERE)
        return ERROR_NOT_FOUND;
    Error e = own_parent(t, new_key); /* `list` may be gone after it */
    char *parent = parent_key(new_key);
    snprintf(number, sizeof number, "%zu", count);
    char *end = parent ? db_key_inside(parent, number) : NULL;
    if (e == OK && !end)
        e = ERROR_NO_MEMORY;
    if (e == OK)
        e = make_tree(t, end, value, true);
    if (e == OK && position < count)
        e = make(t, &(DbChange){ .action = DB_MOVE, .key = end, .new_key = new_key });
    mem_free(parent);
    mem_free(end);
    return e;
}

/* As in db-memory.c, the new key counts after the value was taken out. */
static Error move_copy(Translation *t, const DbChange *change, const Pair *from)
{
    Pair parent;
    Node *value = combine(from);
    Error e = value ? remove_key(t, change->key) : ERROR_NO_MEMORY;

    if (e == OK)
        e = find_parent(t, change->new_key, &parent);
    if (e == OK)
        e = seen(&parent)->type == DB_LIST ? put_in_list(t, change->new_key, seen(&parent), value)
                                           : put_in_object(t, change, value);
    node_free(value);
    return e;
}

/* Do both keys have the same parent? */
static bool are_together(const char *key, const char *other)
{
    size_t length = (size_t)(last_name(key) - key);

    return length == (size_t)(last_name(other) - other) && memcmp(key, other, length) == 0;
}

static Error move(Translation *t, const DbChange *change)
{
    const char *key = change->key, *new_key = change->new_key;
    size_t length = strlen(key);
    Pair from, parent;

    if (!*key || !*new_key)
        return ERROR_BAD_REQUEST;
    Error e = find(t, key, &from);
    if (e != OK)
        return e;
    if (!seen(&from))
        return ERROR_NOT_FOUND;
    if (strcmp(key, new_key) == 0)
        return OK;
    if (strncmp(key, new_key, length) == 0 && new_key[length] == '/')
        return ERROR_BAD_REQUEST;
    e = find_parent(t, key, &parent);
    if (e != OK)
        return e;
    if (seen(&parent)->type != DB_LIST || !are_together(key, new_key))
        return move_copy(t, change, &from);
    e = own_parent(t, key);
    return e == OK ? make(t, &(DbChange){ .action = DB_MOVE, .key = key, .new_key = new_key }) : e;
}

static Error translate(Translation *t, const DbChange *change)
{
    if (!db_key_is_valid(change->key) || (change->action == DB_MOVE && !db_key_is_valid(change->new_key)))
        return ERROR_BAD_REQUEST;
    switch (change->action) {
    case DB_SET: return set(t, change);
    case DB_REMOVE: return remove_key(t, change->key);
    case DB_MOVE: return move(t, change);
    case DB_COMMENT: return set_comment(t, change);
    }
    return ERROR_BAD_REQUEST;
}

Error layers_translate(const Node *defaults, const Node *user, const DbChange *changes, ChangeList *translated)
{
    Node *copy = node_copy(user);
    Translation t = { .defaults = defaults, .changes = translated,
                      .user = copy ? db_memory_create(copy) : NULL };
    Error e = t.user ? OK : ERROR_NO_MEMORY;

    for (; e == OK && changes->action; changes++)
        e = translate(&t, changes);
    if (t.user)
        db_memory_free(t.user);
    if (e != OK)
        changes_free(translated);
    return e;
}
