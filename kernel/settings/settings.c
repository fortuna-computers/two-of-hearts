#include "settings/settings.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "database.h"
#include "kernel.h"
#include "module.h"
#include "part.h"
#include "platform.h"
#include "resolver.h"
#include "resolver/db-compare.h"
#include "resolver/db-memory.h"
#include "resolver/folder.h"
#include "settings/layers.h"
#include "settings/user-file.h"

#define SYSTEM "system" /* always listed, as SECRETS */

/* One database, while somebody has it open. */
typedef struct Item Item;
struct Item {
    Resource resource; /* first */
    const char *name;  /* in small letters */
    Item *next;        /* covered by settings_lock */

    /* The file may be another one: the next that uses the values looks. Apart from the lock, since `open` can't
     * wait for a slow card. */
    atomic_bool look_again;

    Lock lock; /* held while the files are read or saved, so it comes before those of the resolver and fs */
    Node *defaults;          /* NULL: not read yet */
    bool loaded;             /* `values` are those of the files */
    UserFileState seen;      /* the user's file that they came from */
    MemoryDatabase *values;  /* both layers together. Can be read without the lock */
};

static Lock settings_lock; /* covers the list. Under it only the lock of the resolver's subscriptions is taken */
static Item *first;

static Error list_folder(Resource *resource, const char *inside, Names *names);
static Error get_in_folder(Resource *resource, const char *key, DbValue *value);
static Error update_folder(Resource *resource, const DbChange *changes);
static Resource folder = {
    .type = RESOURCE_FOLDER, .list = list_folder, .get = get_in_folder, .update = update_folder
};

static const Value item_values[] = {
    { "name", VALUE_TEXT_POINTER, .offset = offsetof(Item, name) },
    { 0 },
};

static const Value values[] = {
    { "open", VALUE_LIST, .where = &first, .next = offsetof(Item, next), .item = item_values,
      .help = "the databases that somebody has open" },
    { 0 },
};

static Part part = { .name = "settings", .lock = &settings_lock, .values = values };

/* ---- Loading. With the item's lock ---- */

static Error read_defaults(const char *name, Node **defaults)
{
    char path[sizeof DEFAULTS_FOLDER + SETTINGS_NAME_SIZE];
    Database *db;
    int line;

    *defaults = NULL;
    snprintf(path, sizeof path, DEFAULTS_FOLDER "/%s", name);
    Error e = db_open(path, OPEN_READ, &db, &line, 0);
    if (e == OK) {
        e = db_copy(db, defaults);
        db_abandon(db);
    }
    if (e == OK && (*defaults)->type != DB_OBJECT) {
        node_free(*defaults);
        *defaults = NULL;
        e = ERROR_BAD_TEXT;
        line = 0;
    }
    if (e == ERROR_BAD_TEXT) {
        settings_log_bad(path, line);
        part_count_error(&part, e);
    }
    return e;
}

/* Once. Without the file, or with a mistake in it, there are none, and never of the secrets. */
static Error load_defaults(Item *item)
{
    if (item->defaults)
        return OK;
    Error e = strcmp(item->name, SECRETS) == 0 ? ERROR_FILE_NOT_FOUND : read_defaults(item->name, &item->defaults);
    if (e == ERROR_BAD_TEXT || e == ERROR_FILE_NOT_FOUND || e == ERROR_FILE_NOT_FOLDER || e == ERROR_GONE) {
        item->defaults = node_create(NULL, DB_OBJECT);
        e = item->defaults ? OK : ERROR_NO_MEMORY;
    }
    return e;
}

/* Without memory: yes, since telling too many does no harm. */
static bool are_different(const Node *before, const Node *after)
{
    DbChange *changes;
    Error e = db_compare(before, after, true, &changes);
    bool different = e != OK || changes;

    db_changes_free(changes);
    return different;
}

/* The values become these. tell: they changed by themselves. */
static Error take_user_values(Item *item, const Node *user, const UserFileState *state, bool tell)
{
    Node *both = layers_combine(item->defaults, user);

    if (!both)
        return ERROR_NO_MEMORY;
    tell = tell && are_different(db_memory_root(item->values), both);
    db_memory_accept(item->values, both);
    item->seen = *state;
    item->loaded = true;
    if (tell)
        resolver_changed(&item->resource, "");
    return OK;
}

static Error load_again(Item *item)
{
    bool was_loaded = item->loaded;
    UserFileState state;
    Node *user = NULL;
    Error e = load_defaults(item);

    if (e == OK)
        e = user_file_look(item->name, &state);
    if (e != OK || (was_loaded && user_file_is_same(&state, &item->seen)))
        return e;
    e = user_file_read(item->name, &state, &user);
    if (e == ERROR_BAD_TEXT) { /* only the defaults, until it is corrected, or saved if it is the secrets */
        part_count_error(&part, e);
        user = node_create(NULL, DB_OBJECT);
        e = user ? OK : ERROR_NO_MEMORY;
    }
    if (e == OK)
        e = take_user_values(item, user, &state, was_loaded);
    node_free(user);
    return e;
}

/* Before the values are used. Takes the lock, so it waits for a save. */
static Error load(Item *item)
{
    Error e = OK;

    lock(&item->lock);
    if (atomic_exchange(&item->look_again, false)) {
        e = load_again(item);
        if (e != OK)
            atomic_store(&item->look_again, true);
    }
    unlock(&item->lock);
    return e;
}

/* ---- Saving. With the item's lock ---- */

/* What was saved is in the file, so nothing here is an error of the save: the next reader tries again. */
static void read_saved(Item *item, UserFile *file)
{
    UserFileState state;
    Node *user = NULL;
    bool is_new = !item->seen.there;

    Error e = user_file_look(item->name, &state); /* first: a later change by others is then seen as one */
    if (e == OK)
        e = user_file_values(file, &user);
    if (e == OK)
        e = take_user_values(item, user, &state, false);
    node_free(user);
    if (e != OK) {
        item->loaded = false;
        atomic_store(&item->look_again, true);
    }
    if (is_new)
        resolver_changed(&folder, item->name);
}

static Error save(Item *item, const DbChange *changes)
{
    ChangeList translated = { 0 };
    UserFile *file;
    Node *user;
    Error e = load_defaults(item);

    if (e == OK)
        e = user_file_open(item->name, &file, &user);
    if (e != OK)
        return e;
    e = layers_translate(item->defaults, user, changes, &translated);
    if (e == OK && translated.count > 0) {
        e = user_file_save(file, translated.items);
        if (e == OK)
            read_saved(item, file);
    }
    changes_free(&translated);
    node_free(user);
    user_file_close(file);
    return e;
}

/* ---- The functions of a database ---- */

static Error list(Resource *resource, const char *inside, Names *names)
{
    Item *item = (Item *)resource;
    Error e = load(item);

    return e == OK ? db_memory_list(item->values, inside, names) : e;
}

static Error get(Resource *resource, const char *key, DbValue *value)
{
    Item *item = (Item *)resource;
    Error e = load(item);

    return e == OK ? db_memory_get(item->values, key, value) : e;
}

static Error get_comment(Resource *resource, const char *key, char *text, size_t size, size_t *needed)
{
    Item *item = (Item *)resource;
    Error e = load(item);

    return e == OK ? db_memory_get_comment(item->values, key, text, size, needed) : e;
}

static Error update(Resource *resource, const DbChange *changes)
{
    Item *item = (Item *)resource;

    lock(&item->lock);
    Error e = save(item, changes);
    unlock(&item->lock);
    return e;
}

/* ---- Opening and closing. They take turns ---- */

/* In small letters. False: it can't be a name here. A card doesn't tell capitals from small letters, and drops a dot
 * at the end, so one file would be two databases. */
static bool read_name(const char *from, size_t length, char name[SETTINGS_NAME_SIZE])
{
    if (length == 0 || length >= SETTINGS_NAME_SIZE || from[0] == '.' || from[length - 1] == '.')
        return false;
    for (size_t i = 0; i < length; i++) {
        char c = from[i];

        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-' && c != '_' && c != '.')
            return false;
        name[i] = c;
    }
    name[length] = '\0';
    return true;
}

static void free_item(Item *item)
{
    if (item->values)
        db_memory_free(item->values);
    node_free(item->defaults);
    mem_free((char *)item->name);
    mem_free(item);
}

static Item *create_item(const char *name)
{
    Item *item = mem_alloc(sizeof *item);

    if (!item)
        return NULL;
    *item = (Item){
        .resource = { .type = RESOURCE_DATABASE },
        .name = node_text(NULL, name, strlen(name)),
        .values = db_memory_create(NULL),
    };
    lock_init(&item->lock);
    atomic_init(&item->look_again, true);
    if (!item->name || !item->values) {
        free_item(item);
        return NULL;
    }
    return item;
}

static void close_item(Resource *resource)
{
    Item **link = &first, *item = (Item *)resource;

    lock(&settings_lock);
    while (*link != item)
        link = &(*link)->next;
    *link = item->next;
    unlock(&settings_lock);
    free_item(item);
}

/* With settings_lock. NULL if nobody has it open. */
static Item *find_item(const char *name)
{
    Item *item = first;

    while (item && strcmp(item->name, name) != 0)
        item = item->next;
    return item;
}

static void set_functions(Resource *resource)
{
    resource->list = list;
    resource->get = get;
    resource->get_comment = get_comment;
    resource->update = update;
    resource->close = close_item;
}

/* Reads no file: a mistake in one must not stop who opens, and a path that led back here would wait for this very
 * call for ever. */
static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    char name[SETTINGS_NAME_SIZE];
    size_t length = strcspn(inside, "/");

    (void)instance;
    if (!*inside) {
        *resource = &folder;
        return OK;
    }
    if (!read_name(inside, length, name) || strcmp(name, OLD_SECRETS) == 0)
        return ERROR_FILE_BAD_NAME;
    if (inside[length])
        return ERROR_FILE_NOT_FOLDER;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;

    lock(&settings_lock);
    Item *item = find_item(name);
    if (item)
        atomic_store(&item->look_again, true);
    unlock(&settings_lock);
    if (!item) {
        item = create_item(name);
        if (!item)
            return ERROR_NO_MEMORY;
        set_functions(&item->resource);
        lock(&settings_lock);
        item->next = first;
        first = item;
        unlock(&settings_lock);
    }
    *resource = &item->resource;
    return OK;
}

/* ---- The folder ---- */

/* The names of the databases, as an object: true if the user has a file. */
typedef struct {
    Names names; /* first */
    Node *all;
    bool of_user;
} Found;

static Error add_name(Found *found, const char *name)
{
    size_t position = node_find(found->all, name);

    if (position == found->all->count) {
        Node *item = node_create(NULL, DB_BOOL);

        if (item)
            item->name = node_text(NULL, name, strlen(name));
        if (!item || !item->name || !node_add(NULL, found->all, item)) {
            node_free(item);
            return ERROR_NO_MEMORY;
        }
    }
    found->all->items[position]->boolean |= found->of_user;
    return OK;
}

static Error add_file(Names *names, const char *file, const Details *details)
{
    char name[SETTINGS_NAME_SIZE];

    (void)details;
    if (!read_name(file, strlen(file), name) || strcmp(name, OLD_SECRETS) == 0)
        return OK;
    return add_name((Found *)names, name);
}

/* To be freed, if there was no error. */
static Error find_all(Node **all)
{
    Found found = { .names.add = add_file, .all = node_create(NULL, DB_OBJECT) };

    if (!found.all)
        return ERROR_NO_MEMORY;
    Error e = add_name(&found, SYSTEM);
    if (e == OK)
        e = add_name(&found, SECRETS);
    if (e == OK)
        e = settings_list_defaults(&found.names);
    found.of_user = true;
    if (e == OK)
        e = user_files_list(&found.names);
    if (e != OK)
        node_free(found.all);
    *all = found.all;
    return e;
}

/* The one of a key, among all of them. field: what comes after its name. */
static Error look(const Node *all, const char *key, const Node **item, const char **field)
{
    char name[SETTINGS_NAME_SIZE];
    size_t length = strcspn(key, "/");

    *field = key[length] ? key + length + 1 : "";
    size_t position = read_name(key, length, name) ? node_find(all, name) : all->count;
    if (position == all->count)
        return ERROR_NOT_FOUND;
    *item = all->items[position];
    return OK;
}

static const Details item_details = { .type = RESOURCE_DATABASE };

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    const Node *item;
    const char *field;
    Node *all;
    Error e = find_all(&all);

    (void)resource;
    if (e != OK)
        return e;
    if (*inside) {
        e = look(all, inside, &item, &field);
        if (e == OK)
            e = *field ? ERROR_NOT_FOUND : folder_list_fields(&item_details, names);
    } else {
        for (size_t i = 0; i < all->count && e == OK; i++)
            e = names_add(names, all->items[i]->name, &item_details);
    }
    node_free(all);
    return e;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    const Node *item;
    const char *field;
    Node *all;
    Error e = find_all(&all);

    (void)resource;
    if (e != OK)
        return e;
    e = look(all, key, &item, &field);
    if (e == OK)
        e = folder_get(&item_details, NULL, field, value);
    node_free(all);
    return e;
}

/* Which files go away. */
static Error check_removals(const Node *all, const DbChange *changes, Found *removed)
{
    const Node *item;
    const char *field;
    Error e = OK;

    for (; changes->action && e == OK; changes++) {
        if (changes->action != DB_REMOVE)
            return ERROR_NOT_SUPPORTED;
        e = look(all, changes->key, &item, &field);
        if (e == OK && *field)
            e = ERROR_NOT_SUPPORTED;
        if (e == OK && item->boolean)
            e = add_name(removed, item->name);
    }
    return e;
}

/* Only removing: the user's file goes, and the defaults are back. */
static Error update_folder(Resource *resource, const DbChange *changes)
{
    Found removed = { .all = node_create(NULL, DB_OBJECT) };
    Node *all;
    Error e = removed.all ? find_all(&all) : ERROR_NO_MEMORY;

    (void)resource;
    if (e == OK) {
        e = check_removals(all, changes, &removed);
        node_free(all);
    }
    if (e == OK && removed.all->count > 0)
        e = user_files_remove(removed.all);
    for (size_t i = 0; e == OK && i < removed.all->count; i++) {
        lock(&settings_lock);
        Item *item = find_item(removed.all->items[i]->name);
        if (item) {
            atomic_store(&item->look_again, true);
            resolver_changed(&item->resource, "");
        }
        unlock(&settings_lock);
    }
    node_free(removed.all);
    return e;
}

void settings_init(void)
{
    lock_init(&settings_lock);
    part_register(&part);
    if (!resolver_add("settings", open_inside, NULL))
        kernel_crash("no memory for /settings");
}

MODULE(settings_init);
