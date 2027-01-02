#include "resolver/db-overlay.h"

#include <string.h>

#include "platform.h"
#include "resolver/db-key.h"
#include "resolver/folder.h"
#include "utilities/utf8.h"

/* ---- Lists of changes ---- */

static bool has_items(DbType type)
{
    return type == DB_LIST || type == DB_OBJECT;
}

void changes_free(ChangeList *list)
{
    for (size_t i = 0; i < list->count; i++) {
        mem_free((char *)list->items[i].key);
        mem_free((char *)list->items[i].new_key);
        mem_free(list->items[i].value.text);
    }
    mem_free(list->items);
    *list = (ChangeList){ 0 };
}

/* The value with a text of its own. Only a text or a comment has one. */
static Error copy_value(const DbChange *change, DbValue *copy)
{
    const DbValue *value = &change->value;
    bool has_text = change->action == DB_COMMENT || value->type == DB_TEXT;

    *copy = *value;
    copy->text = NULL;
    copy->text_size = 0;
    if (has_text && value->text)
        copy->text = node_text(NULL, value->text, strlen(value->text));
    return has_text && value->text && !copy->text ? ERROR_NO_MEMORY : OK;
}

Error changes_add(ChangeList *list, const DbChange *change)
{
    if (list->count + 2 > list->capacity) {
        size_t capacity = list->capacity ? list->capacity * 2 : 4;
        DbChange *items = mem_alloc(capacity * sizeof *items);

        if (!items)
            return ERROR_NO_MEMORY;
        if (list->count > 0)
            memcpy(items, list->items, list->count * sizeof *items);
        mem_free(list->items);
        list->items = items;
        list->capacity = capacity;
        list->items[list->count] = (DbChange){ 0 };
    }
    DbChange copy = *change;
    Error e = copy_value(change, &copy.value);
    if (e != OK)
        return e;
    copy.key = node_text(NULL, change->key, strlen(change->key));
    if (change->new_key)
        copy.new_key = node_text(NULL, change->new_key, strlen(change->new_key));
    if (!copy.key || (change->new_key && !copy.new_key)) {
        mem_free((char *)copy.key);
        mem_free((char *)copy.new_key);
        mem_free(copy.value.text);
        return ERROR_NO_MEMORY;
    }
    list->items[list->count++] = copy;
    list->items[list->count] = (DbChange){ 0 };
    return OK;
}

/* ---- Keys ---- */

/* The first name of a key. */
typedef struct {
    char *key;  /* as it is in the key; to be freed */
    char *name; /* without its "~"; in the same memory */
    bool alone; /* nothing is after it */
} First;

/* Checks how all of the key is written. For "" both are empty. */
static Error read_first(const char *key, First *first)
{
    *first = (First){ 0 };
    if (!key || !utf8_valid(key, strlen(key)))
        return ERROR_BAD_REQUEST;
    size_t size = strlen(key) + 1, length = strcspn(key, "/");
    char *memory = mem_alloc(2 * size);
    if (!memory)
        return ERROR_NO_MEMORY;

    Error e = OK;
    *first = (First){ .key = memory, .name = memory + size, .alone = !key[length] };
    first->name[0] = '\0';
    for (const char *rest = key; *key && rest && e == OK;)
        e = db_key_next(&rest, first->name, size);
    if (e == OK && *key)
        e = db_key_next(&(const char *){ key }, first->name, size);
    memcpy(first->key, key, length);
    first->key[length] = '\0';
    if (e != OK) {
        mem_free(memory);
        *first = (First){ 0 };
    }
    return e;
}

/* ---- What the module has ---- */

typedef struct {
    Names names; /* first */
    const char *name;
    Details details;
    bool found;
} Search;

static Error compare_name(Names *names, const char *name, const Details *details)
{
    Search *search = (Search *)names;

    if (strcmp(name, search->name) != 0)
        return OK;
    search->found = true;
    if (details)
        search->details = *details;
    return ERROR_KEYS_END; /* enough */
}

/* Of a folder that has only `list`. field: what comes after the name in the key. */
static Error find_in_list(Resource *folder, const char *key, const char **field, Details *details)
{
    char *name = mem_alloc(NAME_SIZE);

    if (!name)
        return ERROR_NO_MEMORY;
    Search search = { .names.add = compare_name, .name = name };
    Error e = folder_split(key, name, field);
    if (e == OK)
        e = folder->list(folder, "", &search.names);
    mem_free(name);
    if (search.found) {
        *details = search.details;
        return OK;
    }
    return e == OK ? ERROR_NOT_FOUND : e;
}

static Error get_from_list(Resource *folder, const char *key, DbValue *value)
{
    const char *field;
    Details details;
    Error e = find_in_list(folder, key, &field, &details);

    return e == OK ? folder_get(&details, NULL, field, value) : e;
}

static Error module_get(Resource *resource, const char *key, DbValue *value)
{
    bool is_folder = resource->type == RESOURCE_FOLDER;
    Error e = ERROR_NOT_FOUND;

    if (*key || !is_folder) {
        if (!resource->get && !(is_folder && resource->list))
            return ERROR_NOT_SUPPORTED;
        e = resource->get ? resource->get(resource, key, value)
                          : get_from_list(resource, key, value);
    }
    if (*key || e != ERROR_NOT_FOUND)
        return e;
    value->type = DB_OBJECT;
    return OK;
}

static Error module_list(Resource *resource, const char *inside, Names *names)
{
    const char *field;
    Details details;

    if (!resource->list)
        return ERROR_NOT_SUPPORTED;
    if (!*inside || resource->type != RESOURCE_FOLDER || resource->get)
        return resource->list(resource, inside, names);
    Error e = find_in_list(resource, inside, &field, &details);
    if (e != OK)
        return e;
    return *field ? ERROR_NOT_FOUND : folder_list_fields(&details, names);
}

/* Without get_comment, there are no comments. */
static Error module_get_comment(Resource *resource, const char *key, char *text, size_t size,
                                size_t *needed)
{
    DbValue value = { 0 };

    if (resource->get_comment)
        return resource->get_comment(resource, key, text, size, needed);
    Error e = module_get(resource, key, &value);
    if (e != OK && !db_text_is_cut(e, &value, 0))
        return e;
    *needed = 1;
    if (size == 0)
        return ERROR_BAD_REQUEST;
    text[0] = '\0';
    return OK;
}

/* ---- Copying from the module ----
 * As changes that make the same values, since an update makes all of them or none. What goes away
 * meanwhile is left out. */

static Error load_comment(ChangeList *loads, Resource *resource, const char *key)
{
    char *text = NULL;
    size_t size = 0, needed = 0;
    Error e = resource->get_comment(resource, key, NULL, 0, &needed);

    while (e == ERROR_BAD_REQUEST && needed > size) {
        mem_free(text);
        size = needed;
        text = mem_alloc(size);
        if (!text)
            return ERROR_NO_MEMORY;
        e = resource->get_comment(resource, key, text, size, &needed);
    }
    if (e == OK && text && *text)
        e = changes_add(loads, &(DbChange){ .action = DB_COMMENT, .key = key, .value.text = text });
    mem_free(text);
    return e;
}

/* Without what is inside it. */
static Error load_value(ChangeList *loads, Resource *resource, const char *key)
{
    char small[64], *large = NULL;
    size_t size = sizeof small;
    DbValue value = { .text = small, .text_size = size };
    Error e = module_get(resource, key, &value);

    while (db_text_is_cut(e, &value, size)) {
        mem_free(large);
        size = value.text_size;
        large = mem_alloc(size);
        if (!large)
            return ERROR_NO_MEMORY;
        value = (DbValue){ .text = large, .text_size = size };
        e = module_get(resource, key, &value);
    }
    if (e == OK)
        e = changes_add(loads, &(DbChange){ .action = DB_SET, .key = key, .value = value });
    mem_free(large);
    if (e == OK && resource->get_comment)
        e = load_comment(loads, resource, key);
    return e == ERROR_NOT_FOUND ? OK : e;
}

typedef struct {
    Names names; /* first */
    const char *parent;
    bool of_file;     /* the parent is a name in a folder */
    ChangeList *keys; /* only their keys are used */
} Inside;

static Error add_inside(Names *names, const char *name, const Details *details)
{
    Inside *inside = (Inside *)names;

    (void)details;
    if (inside->of_file && folder_is_identity(name))
        return OK; /* no change can make them, and they may be others after the flush */
    char *key = db_key_inside(inside->parent, name);
    if (!key)
        return ERROR_NO_MEMORY;
    Error e = changes_add(inside->keys, &(DbChange){ .action = DB_SET, .key = key });
    mem_free(key);
    return e;
}

static Error load_items(ChangeList *loads, Resource *resource, const char *parent)
{
    ChangeList keys = { 0 };
    Inside inside = { .names.add = add_inside, .parent = parent, .keys = &keys,
                      .of_file = *parent && resource->type == RESOURCE_FOLDER };

    Error e = module_list(resource, parent, &inside.names);
    if (e == ERROR_NOT_FOUND || e == ERROR_WRONG_TYPE)
        e = OK; /* it has just changed */
    for (size_t i = 0; i < keys.count && e == OK; i++)
        e = load_value(loads, resource, keys.items[i].key);
    changes_free(&keys);
    return e;
}

/* Level after level, so that nothing is recursive. */
static Error load(ChangeList *loads, Resource *resource, const char *key, bool with_items)
{
    size_t at = loads->count;
    Error e = load_value(loads, resource, key);

    for (; with_items && e == OK && at < loads->count; at++)
        if (loads->items[at].action == DB_SET && has_items(loads->items[at].value.type))
            e = load_items(loads, resource, loads->items[at].key);
    return e;
}

/* ---- Where a value is ---- */

typedef enum { IN_MODULE, IN_VALUES, REMOVED } Where;

static bool was_removed(const Overlay *o, const char *name)
{
    return o->removed && node_find(o->removed, name) < o->removed->count;
}

static Error find_where(const Overlay *o, const First *first, Where *where)
{
    DbValue value = { 0 };

    *where = o->whole ? IN_VALUES : IN_MODULE;
    if (o->whole || !o->values || !*first->key)
        return OK;
    Error e = db_memory_get(o->values, first->key, &value);
    if (e == OK || db_text_is_cut(e, &value, 0))
        *where = IN_VALUES;
    else if (e != ERROR_NOT_FOUND)
        return e;
    else if (was_removed(o, first->name))
        *where = REMOVED;
    return OK;
}

/* The key is checked too. */
static Error find_key(const Overlay *o, const char *key, Where *where)
{
    First first;
    Error e = read_first(key, &first);

    if (e == OK)
        e = find_where(o, &first, where);
    mem_free(first.key);
    return e;
}

Error overlay_get(const Overlay *o, Resource *resource, const char *key, DbValue *value)
{
    Where where;
    Error e = find_key(o, key, &where);

    value->type = DB_NULL;
    if (e != OK)
        return e;
    if (where == REMOVED)
        return ERROR_NOT_FOUND;
    return where == IN_VALUES ? db_memory_get(o->values, key, value)
                              : module_get(resource, key, value);
}

Error overlay_get_comment(const Overlay *o, Resource *resource, const char *key, char *text,
                          size_t size, size_t *needed)
{
    Where where;
    size_t needs = 0;
    Error e = find_key(o, key, &where);

    if (e != OK)
        return e;
    if (where == REMOVED)
        return ERROR_NOT_FOUND;
    e = where == IN_VALUES ? db_memory_get_comment(o->values, key, text, size, &needs)
                           : module_get_comment(resource, key, text, size, &needs);
    if (needed && needs > 0)
        *needed = needs;
    return e;
}

bool overlay_is_untouched(const Overlay *o, const char *key)
{
    Where where;

    return !o->values || (find_key(o, key, &where) == OK && where == IN_MODULE);
}

/* ---- Listing ---- */

/* An object that is only a set of names. */
static Error add_to_set(Node **set, const char *name)
{
    if (!*set)
        *set = node_create(NULL, DB_OBJECT);
    Node *item = node_create(NULL, DB_BOOL);
    if (item)
        item->name = node_text(NULL, name, strlen(name));
    if (*set && item && item->name && node_add(NULL, *set, item))
        return OK;
    node_free(item);
    return ERROR_NO_MEMORY;
}

typedef struct {
    Names names; /* first */
    Names *to;
    const Overlay *o;
    Node *here; /* the names in `values`; true: it was given already */
} Merge;

static Error add_here(Names *names, const char *name, const Details *details)
{
    (void)details;
    return add_to_set(&((Merge *)names)->here, name);
}

static Error add_from_module(Names *names, const char *name, const Details *details)
{
    Merge *merge = (Merge *)names;

    if (was_removed(merge->o, name))
        return OK; /* if it was made again, it comes with the new ones */
    size_t position = merge->here ? node_find(merge->here, name) : 0;
    if (merge->here && position < merge->here->count) {
        merge->here->items[position]->boolean = true;
        details = NULL;
    }
    return names_add(merge->to, name, details);
}

/* Of the root, when only a part of it is in `values`. */
static Error list_both(const Overlay *o, Resource *resource, Names *names)
{
    Merge merge = { .names.add = add_here, .to = names, .o = o };
    Error e = db_memory_list(o->values, "", &merge.names);

    merge.names.add = add_from_module;
    if (e == OK)
        e = module_list(resource, "", &merge.names);
    for (size_t i = 0; merge.here && i < merge.here->count && e == OK; i++)
        if (!merge.here->items[i]->boolean)
            e = names_add(names, merge.here->items[i]->name, NULL);
    node_free(merge.here);
    return e;
}

Error overlay_list(const Overlay *o, Resource *resource, const char *inside, Names *names)
{
    Where where;
    Error e = find_key(o, inside, &where);

    if (e != OK)
        return e;
    if (where == REMOVED)
        return ERROR_NOT_FOUND;
    if (where == IN_VALUES)
        return db_memory_list(o->values, inside, names);
    return *inside || !o->values ? module_list(resource, inside, names)
                                 : list_both(o, resource, names);
}

/* ---- Copying a value ---- */

/* `values` as a resource, so that it is copied as a module's. */
typedef struct {
    Resource resource; /* first */
    MemoryDatabase *values;
} ValuesResource;

static Error list_values(Resource *r, const char *inside, Names *names)
{
    return db_memory_list(((ValuesResource *)r)->values, inside, names);
}

static Error get_in_values(Resource *r, const char *key, DbValue *value)
{
    return db_memory_get(((ValuesResource *)r)->values, key, value);
}

static Error get_comment_in_values(Resource *r, const char *key, char *text, size_t size,
                                   size_t *needed)
{
    return db_memory_get_comment(((ValuesResource *)r)->values, key, text, size, needed);
}

Error overlay_copy(const Overlay *o, Resource *resource, const char *key, ChangeList *copy)
{
    ValuesResource values = {
        .resource = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_in_values,
                      .get_comment = get_comment_in_values },
        .values = o->values,
    };
    size_t before = copy->count;
    Where where;
    Error e = find_key(o, key, &where);

    if (e == OK && where != REMOVED)
        e = load(copy, where == IN_VALUES ? &values.resource : resource, key, true);
    return e == OK && copy->count == before ? ERROR_NOT_FOUND : e;
}

Error overlay_copy_tree(const Overlay *o, Resource *resource, Node **root)
{
    ChangeList values = { 0 };
    MemoryDatabase *empty = db_memory_create(NULL);

    *root = NULL;
    if (!empty)
        return ERROR_NO_MEMORY;
    Error e = overlay_copy(o, resource, "", &values);
    if (e == OK)
        e = db_memory_prepare(empty, values.items, root); /* shares nothing with the empty one */
    db_memory_free(empty);
    changes_free(&values);
    return e;
}

/* ---- Changing ---- */

void overlay_empty(Overlay *o)
{
    changes_free(&o->changes);
    if (o->values)
        db_memory_free(o->values);
    node_free(o->removed);
    *o = (Overlay){ 0 };
}

Error overlay_start_empty(Overlay *o)
{
    DbChange empty = { .action = DB_SET, .key = "", .value.type = DB_OBJECT };
    Error e;

    o->values = db_memory_create(NULL);
    o->whole = true;
    e = o->values ? changes_add(&o->changes, &empty) : ERROR_NO_MEMORY;
    if (e == OK) /* setting a value keeps its comment */
        e = changes_add(&o->changes, &(DbChange){ .action = DB_COMMENT, .key = "" });
    if (e != OK)
        overlay_empty(o);
    return e;
}

/* Does this key, which is in a change already, add an item to a list? Each time it is another one. */
static bool is_append(const Overlay *o, char *key)
{
    char *slash = strrchr(key, '/');
    DbValue parent = { 0 };

    if (strcmp(slash ? slash + 1 : key, "-") != 0)
        return false;
    if (slash)
        *slash = '\0';
    Error e = db_memory_get(o->values, slash ? key : "", &parent);
    if (slash)
        *slash = '/';
    return e != OK || parent.type == DB_LIST;
}

/* An earlier change that a new simple value of this key can replace, or NULL. After a removal, or an
 * empty list or object, the same key may be another thing. */
static DbChange *find_replaceable(const Overlay *o, const char *key)
{
    for (size_t i = o->changes.count; i-- > 0;) {
        DbChange *c = &o->changes.items[i];

        if (c->action == DB_REMOVE || c->action == DB_MOVE ||
            (c->action == DB_SET && has_items(c->value.type)))
            return NULL;
        if (c->action == DB_SET && strcmp(c->key, key) == 0)
            return is_append(o, (char *)c->key) ? NULL : c;
    }
    return NULL;
}

static Error record(Overlay *o, const DbChange *change)
{
    DbChange *before = NULL;
    DbValue value;

    if (change->action == DB_SET && !has_items(change->value.type))
        before = find_replaceable(o, change->key);
    if (!before)
        return changes_add(&o->changes, change);
    Error e = copy_value(change, &value);
    if (e == OK) {
        mem_free(before->value.text);
        before->value = value;
    }
    return e;
}

/* Remembers the change, all or nothing. */
static Error remember(Overlay *o, const DbChange *change, const First *first, bool whole)
{
    bool hides = (change->action == DB_REMOVE || change->action == DB_MOVE) && first->alone &&
                 !whole && !was_removed(o, first->name);
    Error e = hides ? add_to_set(&o->removed, first->name) : OK;

    if (e != OK)
        return e;
    e = record(o, change);
    if (e != OK && hides)
        node_free(node_take(o->removed, o->removed->count - 1));
    return e;
}

/* All of the database, with the changes made so far. */
static Error load_whole(const Overlay *o, ChangeList *loads, Resource *resource)
{
    Error e = load(loads, resource, "", true);

    for (size_t i = 0; i < o->changes.count && e == OK; i++)
        e = changes_add(loads, &o->changes.items[i]);
    return e;
}

/* What is at the new key of a move, or around it. In a folder it isn't asked for: on a card it may be the
 * same file with other capitals, and only the module knows. */
static Error load_new_key(const Overlay *o, ChangeList *loads, Resource *resource,
                          const DbChange *change, const First *old)
{
    First first;
    Where where;

    if (resource->type == RESOURCE_FOLDER)
        return OK;
    Error e = read_first(change->new_key, &first);
    if (e == OK && strcmp(first.key, old->key) != 0)
        e = find_where(o, &first, &where);
    else
        where = IN_VALUES; /* loaded with the old one */
    if (e == OK && where == IN_MODULE)
        e = load(loads, resource, first.key, !first.alone);
    mem_free(first.key);
    return e;
}

/* What `values` needs before this change can be made there. *whole: it then has all. */
static Error load_for(const Overlay *o, ChangeList *loads, Resource *resource,
                      const DbChange *change, const First *first, bool *whole)
{
    bool with_items = !first->alone || change->action == DB_COMMENT || change->action == DB_MOVE;
    DbValue root = { 0 };
    Where where;

    *whole = o->whole;
    if (o->whole)
        return OK;
    if (!*change->key) {
        *whole = true;
        return with_items ? load_whole(o, loads, resource) : load(loads, resource, "", false);
    }
    if (overlay_is_empty(o)) { /* or else it is known to be an object */
        Error e = module_get(resource, "", &root);

        if (e != OK && !db_text_is_cut(e, &root, 0))
            return e;
        *whole = root.type != DB_OBJECT;
        if (*whole)
            return load_whole(o, loads, resource);
    }
    Error e = find_where(o, first, &where);
    if (e == OK && where == IN_MODULE)
        e = load(loads, resource, first->key, with_items);
    return e == OK && change->action == DB_MOVE ? load_new_key(o, loads, resource, change, first) : e;
}

/* The values that are needed and the change itself, in one update. recorded: what the module will get. */
static Error make_change(Overlay *o, Resource *resource, const DbChange *change,
                         const DbChange *recorded, const First *first)
{
    ChangeList loads = { 0 };
    Node *next;
    bool whole;

    if (!o->values)
        o->values = db_memory_create(NULL);
    if (!o->values)
        return ERROR_NO_MEMORY;
    Error e = load_for(o, &loads, resource, change, first, &whole);
    if (e == OK)
        e = changes_add(&loads, change);
    if (e == OK)
        e = db_memory_prepare(o->values, loads.items, &next);
    changes_free(&loads);
    if (e != OK)
        return e;
    e = remember(o, recorded, first, whole);
    if (e != OK) {
        db_memory_drop(o->values, next);
        return e;
    }
    db_memory_accept(o->values, next);
    o->whole = whole;
    return OK;
}

Error overlay_check_move(const DbChange *change)
{
    First first;
    Error e = read_first(change->new_key, &first);

    mem_free(first.key);
    return e == OK && (!*change->new_key || !change->key || !*change->key) ? ERROR_BAD_REQUEST : e;
}

static Error change_as(Overlay *o, Resource *resource, const DbChange *change,
                       const DbChange *recorded)
{
    First first;
    Error e = read_first(change->key, &first);

    if (e == OK && !*change->key && resource->type == RESOURCE_FOLDER)
        e = ERROR_BAD_REQUEST; /* a folder is changed in the one that it is in */
    if (e == OK)
        e = make_change(o, resource, change, recorded, &first);
    mem_free(first.key);
    return e;
}

Error overlay_change(Overlay *o, Resource *resource, const DbChange *change)
{
    return change_as(o, resource, change, change);
}

Error overlay_move_out(Overlay *o, Resource *resource, const DbChange *change)
{
    DbChange here = { .action = DB_REMOVE, .key = change->key };

    return change_as(o, resource, &here, change);
}
