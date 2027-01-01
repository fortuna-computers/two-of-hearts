#include "ipc.h"

#include <string.h>

#include "clock.h"
#include "kernel.h"
#include "memory-block.h"
#include "memory-stream.h"
#include "module.h"
#include "part.h"
#include "platform.h"
#include "platform_limits.h"
#include "pty.h"
#include "resolver.h"
#include "resolver/db-key.h"
#include "resolver/db-memory.h"
#include "resolver/folder.h"
#include "resolver/named.h"
#include "resolver/toml.h"

/* Something that was created, of any type. */
typedef struct {
    Named named; /* first. The functions of its resource are only for what has no `contents` */
    CreatedFolder *owner;
    int64_t created;
    bool removed; /* freed when nobody has it open */
    bool open;    /* not of a stream or block, which know it themselves */

    Resource *contents; /* a stream, a block, or of a pty: what `open` gives. Its life isn't that of the Thing */
    MemoryStreamOptions stream;
    MemoryDatabase *database;
    char *target; /* a link */
    Pty *pty;     /* its folder, or what is in it, which is `contents` */
    GivenThing *given; /* NULL once it was taken */
} Thing;

/* Freed when it ended and nothing of it is open. */
struct CreatedFolder {
    Thing main;
    unsigned open; /* Things, main too */
    bool ended;
};

/* Covers all that follows, and all Things. The locks of streams, of blocks and of the resolver's notes are
 * taken inside it. */
static Lock ipc_lock;
static CreatedFolder *shared; /* /shared */
static GivenThing *untaken;   /* of names that were removed: for end_untaken, before who removed them returns */
static uint64_t last_id;
static uint64_t device_number; /* the `device` of the folders and links */
static unsigned things;        /* that have a name */
static unsigned folders;       /* CreatedFolders that haven't ended */

static Thing *thing_of(Resource *resource)
{
    return (Thing *)resource;
}

/* NULL if there is none. */
static Thing *thing_at(const NamedPlace *place)
{
    return (Thing *)place->there;
}

static ResourceType type_of(const Thing *t)
{
    return t->named.resource.type;
}

/* ---- Making and removing. With the lock ---- */

static void set_functions(Resource *resource, ResourceType type);

static void free_thing(Thing *t)
{
    if (t->database)
        db_memory_free(t->database);
    mem_free(t->target);
    mem_free(t->named.name);
    mem_free(t);
}

/* What only this type has. */
static Error make_contents(Thing *t, const FolderChange *c)
{
    if (c->type == RESOURCE_STREAM) {
        t->stream = c->stream;
        if (t->stream.queue == 0)
            t->stream.queue = STREAM_QUEUE_SIZE;
        return memory_stream_create(&t->stream, &t->contents);
    }
    if (c->type == RESOURCE_BLOCK)
        return c->size > SIZE_MAX ? ERROR_NO_MEMORY
                                  : memory_block_create((size_t)c->size, &t->contents);
    if (c->type == RESOURCE_DATABASE) {
        t->database = db_memory_create(NULL);
        return t->database ? OK : ERROR_NO_MEMORY;
    }
    if (c->type == RESOURCE_LINK) {
        t->target = node_text(&(NodeLimit){ .keep_free = MEMORY_KEPT_FREE }, c->target, strlen(c->target));
        return t->target ? OK : ERROR_NO_MEMORY;
    }
    return OK;
}

static void remove_thing(Thing *t, bool ends);

/* With a name, and not in its folder yet. NULL without memory. */
static Thing *new_thing(CreatedFolder *owner, const char *name, size_t length, ResourceType type)
{
    NodeLimit limit = { .keep_free = MEMORY_KEPT_FREE };
    Thing *t = node_memory(&limit, sizeof *t);

    if (!t)
        return NULL;
    *t = (Thing){ .owner = owner, .created = clock_now() };
    t->named.name = node_text(&limit, name, length);
    if (!t->named.name) {
        free_thing(t);
        return NULL;
    }
    set_functions(&t->named.resource, type);
    return t;
}

static void put_thing(Thing *t, Named *folder)
{
    t->named.id = ++last_id;
    named_put(&t->named, folder);
    things++;
}

static Error make_pty(Thing *folder, int columns, int rows)
{
    static const char names[][9] = {
        [PTY_INPUT] = "input", [PTY_OUTPUT] = "output", [PTY_SETTINGS] = "settings",
    };
    Error e = pty_create(columns, rows, &folder->pty);

    for (int i = 0; i < PTY_PIECES && e == OK; i++) {
        Resource *piece = pty_piece(folder->pty, (PtyPiece)i);
        Thing *t = new_thing(folder->owner, names[i], strlen(names[i]), piece->type);

        if (!t)
            return ERROR_NO_MEMORY;
        t->pty = folder->pty;
        t->contents = piece;
        t->stream.queue = PTY_QUEUE;
        put_thing(t, &folder->named);
    }
    return e;
}

static Error make_thing(CreatedFolder *owner, const NamedPlace *place, const FolderChange *c)
{
    Thing *t = new_thing(owner, place->name, place->length, c->type);

    if (!t)
        return ERROR_NO_MEMORY;
    Error e = make_contents(t, c);
    if (e != OK) {
        free_thing(t);
        return e;
    }
    put_thing(t, place->folder);
    if (c->pty)
        e = make_pty(t, c->columns, c->rows);
    if (e != OK)
        remove_thing(t, false);
    return e;
}

/* A stream or block of its own: who has it open keeps it. Those of a pty go with its folder. */
static void remove_contents(Thing *t, bool ends)
{
    if (t->pty)
        return;
    if (type_of(t) == RESOURCE_BLOCK)
        memory_block_remove(t->contents);
    else if (ends)
        memory_stream_end(t->contents);
    else
        memory_stream_remove(t->contents);
}

/* What was given and nobody took is closed without the lock: that may save a file, and closes things of this
 * module. */
static GivenThing *take_untaken(void)
{
    GivenThing *list = untaken;

    untaken = NULL;
    return list;
}

/* Without the lock. */
static void end_untaken(GivenThing *list, bool save)
{
    while (list) {
        GivenThing *next = list->next;

        list->end(list, save);
        list = next;
    }
}

/* Its name goes now, and the rest when nobody has it open. Who calls it ends the `untaken`. ends: with its owner. */
static void remove_thing(Thing *t, bool ends)
{
    ResourceType type = type_of(t);

    while (t->named.first) /* only a pty has something in it here */
        remove_thing(thing_of((Resource *)t->named.first), ends);
    if (t->pty && type == RESOURCE_FOLDER) {
        pty_remove(t->pty, ends);
        t->pty = NULL;
    }
    named_take(&t->named);
    things--;
    t->removed = true;
    if (t->contents)
        remove_contents(t, ends);
    if (t->given) {
        t->given->next = untaken;
        untaken = t->given;
        t->given = NULL;
    }
    if (!t->open)
        free_thing(t);
    else if (ends && type == RESOURCE_FOLDER)
        resolver_changed(&t->named.resource, ""); /* who subscribed learns that it is gone */
}

/* ---- What each thing tells ---- */

/* With the lock. */
static void fill_details(const Thing *t, Details *details)
{
    *details = (Details){ .type = type_of(t), .changed = t->created };
    if (type_of(t) == RESOURCE_BLOCK)
        t->contents->size(t->contents, &details->size); /* it can't fail */
    if (folder_is_of_files(type_of(t))) {
        details->id = t->named.id;
        details->device = device_number;
    }
}

static Error give_bool(DbValue *value, bool boolean)
{
    value->type = DB_BOOL;
    value->boolean = boolean;
    return OK;
}

static Error give_size(DbValue *value, size_t size)
{
    value->type = DB_INT;
    value->integer = (int64_t)size;
    return OK;
}

static Error get_stream_option(const MemoryStreamOptions *options, const char *field,
                               DbValue *value)
{
    if (strcmp(field, "readers") == 0)
        return db_value_set_text(value, options->everyone ? "everyone" : "one");
    if (strcmp(field, "pipe") == 0)
        return give_bool(value, options->pipe);
    if (strcmp(field, "keep") == 0)
        return give_bool(value, options->keep);
    if (strcmp(field, "message") == 0)
        return give_size(value, options->message);
    if (strcmp(field, "queue") == 0)
        return give_size(value, options->queue);
    return ERROR_NOT_FOUND;
}

/* Without `read_only`, which means nothing for these. */
static Error list_fields(const Details *details, Names *names)
{
    static const char fields[][8][8] = { /* not pointers, which would take memory */
        [RESOURCE_STREAM] = { "type", "date", "readers", "pipe", "keep", "message", "queue" },
        [RESOURCE_BLOCK] = { "type", "size", "date" },
        [RESOURCE_DATABASE] = { "type", "date" },
        [RESOURCE_GIVEN] = { "type", "date", "open_as" },
    };
    Error e = OK;

    if (folder_is_of_files(details->type))
        return folder_list_fields(details, names);
    for (int i = 0; fields[details->type][i][0] && e == OK; i++)
        e = names_add(names, fields[details->type][i], NULL);
    return e;
}

static Error get_field(const Thing *t, const char *field, DbValue *value)
{
    Details details;

    fill_details(t, &details);
    if (!folder_is_of_files(type_of(t)) && strcmp(field, "read_only") == 0)
        return ERROR_NOT_FOUND;
    if (t->given && strcmp(field, "open_as") == 0)
        return db_value_set_text(value, folder_type_name(t->given->opens_as));
    Error e = folder_get(&details, t->target, field, value);
    return e == ERROR_NOT_FOUND && type_of(t) == RESOURCE_STREAM
               ? get_stream_option(&t->stream, field, value) : e;
}

/* ---- Folders ---- */

/* The next one after *last. ERROR_KEYS_END: there are no more. */
static Error next_in_folder(const Thing *folder, uint64_t *last, char *name, Details *details)
{
    Error e = ERROR_KEYS_END;

    lock(&ipc_lock);
    const Thing *t = (const Thing *)named_after(&folder->named, *last);
    if (folder->owner->ended) {
        e = ERROR_GONE;
    } else if (t) {
        *last = t->named.id;
        strcpy(name, t->named.name);
        fill_details(t, details);
        details->id = 0; /* as in every list */
        e = OK;
    }
    unlock(&ipc_lock);
    return e;
}

static Error list_all(const Thing *folder, char *name, Names *names)
{
    uint64_t last = 0;
    Details details;
    Error e;

    while ((e = next_in_folder(folder, &last, name, &details)) == OK) {
        e = names_add(names, name, &details);
        if (e != OK)
            return e;
    }
    return e == ERROR_KEYS_END ? OK : e;
}

/* With the lock. The one with the name of this key; name is for NAME_SIZE bytes. */
static Error look(Thing *folder, const char *key, char *name, const char **field, Thing **thing)
{
    Error e = folder_split(key, name, field);

    if (folder->owner->ended)
        return ERROR_GONE;
    if (e != OK)
        return e;
    NamedPlace place = named_in(&folder->named, name);
    *thing = thing_at(&place);
    return *thing ? OK : ERROR_NOT_FOUND;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    char *name = mem_alloc(NAME_SIZE);
    const char *field;
    Details details;
    Thing *thing;
    Error e;

    if (!name)
        return ERROR_NO_MEMORY;
    if (!*inside) {
        e = list_all(thing_of(resource), name, names);
    } else {
        lock(&ipc_lock);
        e = look(thing_of(resource), inside, name, &field, &thing);
        if (e == OK)
            fill_details(thing, &details);
        unlock(&ipc_lock);
        if (e == OK)
            e = *field ? ERROR_NOT_FOUND : list_fields(&details, names);
    }
    mem_free(name);
    return e;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    char *name = mem_alloc(NAME_SIZE);
    const char *field;
    Thing *thing;

    if (!name)
        return ERROR_NO_MEMORY;
    lock(&ipc_lock);
    Error e = look(thing_of(resource), key, name, &field, &thing);
    if (e == OK)
        e = get_field(thing, field, value);
    unlock(&ipc_lock);
    mem_free(name);
    return e;
}

static Error folder_details(Resource *resource, Details *details)
{
    const Thing *folder = thing_of(resource);

    lock(&ipc_lock);
    fill_details(folder, details);
    if (folder->removed || folder->owner->ended)
        *details = (Details){ .type = RESOURCE_FOLDER, .device = device_number };
    unlock(&ipc_lock);
    return OK;
}

/* ---- Changing a folder. With the lock ---- */

static Error update_folder(Resource *resource, const DbChange *changes);

static Error check_remove(const Thing *t)
{
    return t->named.first && !t->pty ? ERROR_FILE_NOT_EMPTY : OK;
}

/* May it go there, in the place of what is there? */
static Error check_place(const Thing *t, const NamedPlace *to, bool replace)
{
    const Thing *there = thing_at(to);
    Error e = OK;

    if (there && there != t && !replace)
        return ERROR_FILE_EXISTS;
    e = named_check_move(&t->named, to);
    if (e != OK || !there || there == t)
        return e;
    if (type_of(there) != type_of(t) && type_of(there) != RESOURCE_LINK &&
        type_of(t) != RESOURCE_LINK)
        return ERROR_FILE_EXISTS;
    if (!there->pty != !t->pty) /* both look like folders */
        return ERROR_FILE_EXISTS;
    return check_remove(there);
}

/* What is wrong whatever is in the folders. */
static Error check_request(const Thing *folder, const FolderChange *c)
{
    if (!named_is_name(c->name, strlen(c->name)) ||
        (c->action == FOLDER_MOVE && !named_is_name(c->new_name, strlen(c->new_name))))
        return ERROR_FILE_BAD_NAME;
    if (c->set_date || c->set_executable || c->set_read_only)
        return ERROR_NOT_SUPPORTED;
    /* In /proc, a folder of another program, or one that isn't of this module, has the same Place. */
    if (c->action == FOLDER_MOVE && (c->to->update != update_folder ||
                                     thing_of(c->to)->owner != folder->owner))
        return ERROR_NOT_SUPPORTED;
    if (folder->pty || (c->action == FOLDER_MOVE && thing_of(c->to)->pty))
        return ERROR_NOT_SUPPORTED;
    if (folder->removed || (c->action == FOLDER_MOVE && thing_of(c->to)->removed))
        return ERROR_FILE_NOT_FOUND;
    return c->action == FOLDER_CREATE && c->type == RESOURCE_STREAM
               ? memory_stream_check(&c->stream) : OK;
}

/* As it would be done now. A name that an earlier change of the list is about isn't looked at. */
static Error check_change(Thing *folder, const FolderChange *c, const DbChange *first,
                          const DbChange *now)
{
    Error e = check_request(folder, c);

    if (e != OK || folder_changes_name(first, now, c->name))
        return e;
    NamedPlace at = named_in(&folder->named, c->name);
    if (c->action == FOLDER_CREATE)
        return at.there ? ERROR_FILE_EXISTS : OK;
    if (!at.there)
        return ERROR_FILE_NOT_FOUND;
    if (c->action == FOLDER_REMOVE)
        return check_remove(thing_at(&at));
    if (folder_changes_name(first, now, c->new_name))
        return OK;
    NamedPlace to = named_in(&thing_of(c->to)->named, c->new_name);
    return check_place(thing_at(&at), &to, c->replace);
}

static Error move_thing(Thing *t, const NamedPlace *to, bool replace)
{
    Error e = check_place(t, to, replace);

    if (e != OK || thing_at(to) == t)
        return e;
    if (!named_move(&t->named, to, &last_id))
        return ERROR_NO_MEMORY;
    if (to->there)
        remove_thing(thing_at(to), false);
    return OK;
}

static Error make_change(Thing *folder, const FolderChange *c)
{
    Error e = check_request(folder, c); /* an earlier change may have removed the folder it goes to */
    NamedPlace at = named_in(&folder->named, c->name);

    if (e != OK)
        return e;
    if (c->action == FOLDER_CREATE)
        return at.there ? ERROR_FILE_EXISTS : make_thing(folder->owner, &at, c);
    if (!at.there)
        return ERROR_FILE_NOT_FOUND;
    if (c->action == FOLDER_REMOVE) {
        e = check_remove(thing_at(&at));
        if (e == OK)
            remove_thing(thing_at(&at), false);
        return e;
    }
    NamedPlace to = named_in(&thing_of(c->to)->named, c->new_name);
    return move_thing(thing_at(&at), &to, c->replace);
}

/* Is it a value of what exists already? Those can't be changed. */
static bool is_edit(const DbChange *change)
{
    return change->action == DB_SET && strchr(change->key, '/');
}

static Error update_folder(Resource *resource, const DbChange *changes)
{
    FolderChange *c = mem_alloc(sizeof *c);
    Thing *folder = thing_of(resource);

    if (!c)
        return ERROR_NO_MEMORY;
    lock(&ipc_lock);
    Error e = folder->owner->ended ? ERROR_GONE : OK;
    for (int making = 0; making < 2 && e == OK; making++) {
        const DbChange *next = changes, *now;

        do {
            now = next;
            e = is_edit(now) ? ERROR_NOT_SUPPORTED : folder_next_change(&next, c);
            if (e == OK && c->action != FOLDER_END)
                e = making ? make_change(folder, c) : check_change(folder, c, changes, now);
        } while (e == OK && c->action != FOLDER_END);
    }
    GivenThing *list = take_untaken();
    unlock(&ipc_lock);
    /* Not saved: this folder is being updated, and a database that is the folder itself would wait for that. */
    end_untaken(list, false);
    mem_free(c);
    return e;
}

/* ---- Links and databases. While one is open, what is used here stays, so no lock is needed ---- */

static Error read_target(Resource *resource, char *path, size_t size)
{
    const char *target = thing_of(resource)->target;

    if (strlen(target) >= size)
        return ERROR_BAD_REQUEST;
    strcpy(path, target);
    return OK;
}

static Error list_database(Resource *resource, const char *inside, Names *names)
{
    return db_memory_list(thing_of(resource)->database, inside, names);
}

static Error get_in_database(Resource *resource, const char *key, DbValue *value)
{
    return db_memory_get(thing_of(resource)->database, key, value);
}

static Error get_comment(Resource *resource, const char *key, char *text, size_t size,
                         size_t *needed)
{
    return db_memory_get_comment(thing_of(resource)->database, key, text, size, needed);
}

/* The text is written only to learn whether it can be, and isn't too long: a database here is one that
 * could be saved in a TOML file. */
static Error update_database(Resource *resource, const DbChange *changes)
{
    MemoryDatabase *db = thing_of(resource)->database;
    char *text = NULL;
    size_t size;
    Node *next;
    Error e = db_memory_prepare(db, changes, &next);

    if (e != OK)
        return e;
    e = toml_write(next, &text, &size);
    if (e == OK) {
        mem_free(text);
        db_memory_accept(db, next);
    } else {
        db_memory_drop(db, next);
    }
    return e;
}

/* ---- Opening ---- */

/* The resolver has nobody with it open any more. */
static void close_thing(Resource *resource)
{
    Thing *t = thing_of(resource);
    CreatedFolder *owner = t->owner;

    lock(&ipc_lock);
    t->open = false;
    owner->open--;
    if (t->removed)
        free_thing(t);
    bool over = owner->ended && owner->open == 0;
    unlock(&ipc_lock);
    if (over)
        mem_free(owner);
}

static void set_functions(Resource *resource, ResourceType type)
{
    *resource = (Resource){ .type = type };
    if (type == RESOURCE_STREAM || type == RESOURCE_BLOCK)
        return; /* `contents` has them */
    /* Not from a table, which would take memory where constants can stay in the flash. */
    resource->close = close_thing;
    if (type == RESOURCE_DATABASE) {
        resource->list = list_database;
        resource->get = get_in_database;
        resource->get_comment = get_comment;
        resource->update = update_database;
    } else if (type == RESOURCE_FOLDER) {
        resource->list = list_folder;
        resource->get = get_in_folder;
        resource->update = update_folder;
        resource->details = folder_details;
    } else if (type == RESOURCE_LINK) {
        resource->target = read_target;
    }
}

/* With the lock. What `open` gives for it. */
static Resource *use(Thing *t)
{
    if (t->contents && t->pty) {
        pty_use(t->contents);
        return t->contents;
    }
    if (type_of(t) == RESOURCE_STREAM) {
        memory_stream_use(t->contents);
        return t->contents;
    }
    if (type_of(t) == RESOURCE_BLOCK) {
        memory_block_use(t->contents);
        return t->contents;
    }
    if (!t->open)
        t->owner->open++;
    t->open = true;
    return &t->named.resource;
}

/* With the lock. */
static Error find_to_open(CreatedFolder *folder, const char *path, unsigned how, Thing **thing)
{
    NamedPlace place;

    if (folder->ended)
        return ERROR_GONE;
    Error e = named_find(&folder->main.named, path, &place);
    if (e != OK)
        return e;
    *thing = thing_at(&place);
    if (!*thing) /* a file is what an open creates, and those are for /tmp */
        return how & (OPEN_CREATE | OPEN_NEW) ? ERROR_NOT_SUPPORTED : ERROR_FILE_NOT_FOUND;
    return how & OPEN_NEW ? ERROR_FILE_EXISTS : OK;
}

Error created_folder_open(CreatedFolder *folder, const char *inside, unsigned how,
                          Resource **resource)
{
    Thing *thing;

    lock(&ipc_lock);
    Error e = find_to_open(folder, inside, how, &thing);
    if (e == OK)
        *resource = use(thing);
    unlock(&ipc_lock);
    return e;
}

/* ---- Giving ---- */

/* With the lock. Who subscribed to the folder hears of this name. */
static void tell_folder(Named *folder, const char *name)
{
    char *key = db_key_inside("", name);

    resolver_changed(&folder->resource, key ? key : "");
    mem_free(key);
}

/* With the lock. May something new have this name there? */
static Error check_new_name(Thing *folder, const char *name)
{
    if (folder->owner->ended)
        return ERROR_GONE;
    if (!named_is_name(name, strlen(name)) || strchr(name, '/'))
        return ERROR_FILE_BAD_NAME;
    if (folder->pty)
        return ERROR_NOT_SUPPORTED;
    if (folder->removed)
        return ERROR_FILE_NOT_FOUND;
    return named_in(&folder->named, name).there ? ERROR_FILE_EXISTS : OK;
}

Error created_folder_give(Resource *resource, const char *name, GivenThing *given)
{
    Thing *folder = thing_of(resource);

    if (resource->update != update_folder)
        return ERROR_NOT_SUPPORTED;
    lock(&ipc_lock);
    Error e = check_new_name(folder, name);
    Thing *t = e == OK ? new_thing(folder->owner, name, strlen(name), RESOURCE_GIVEN) : NULL;
    if (t) {
        t->given = given;
        put_thing(t, &folder->named);
        tell_folder(&folder->named, name);
    } else if (e == OK) {
        e = ERROR_NO_MEMORY;
    }
    unlock(&ipc_lock);
    return e;
}

Error created_given_take(Resource *resource, Error (*accept)(GivenThing *given, void *arg), void *arg)
{
    Thing *t = thing_of(resource);

    lock(&ipc_lock);
    Error e = t->given ? accept(t->given, arg) : ERROR_FILE_NOT_FOUND;
    if (e == OK) {
        t->given = NULL;
        tell_folder(t->named.folder, t->named.name);
        remove_thing(t, false); /* it is open, so it stays until its close */
    }
    unlock(&ipc_lock);
    return e;
}

/* ---- The life of a CreatedFolder ---- */

CreatedFolder *created_folder_new(void)
{
    CreatedFolder *folder = mem_alloc(sizeof *folder);

    if (!folder)
        return NULL;
    *folder = (CreatedFolder){ .main = { .owner = folder, .created = clock_now() } };
    set_functions(&folder->main.named.resource, RESOURCE_FOLDER);
    lock(&ipc_lock);
    folder->main.named.id = ++last_id;
    folders++;
    unlock(&ipc_lock);
    return folder;
}

void created_folder_end(CreatedFolder *folder)
{
    lock(&ipc_lock);
    folder->ended = true;
    folders--;
    while (folder->main.named.first) {
        Named *last = folder->main.named.first;

        while (last->first) /* a folder goes after what is in it */
            last = last->first;
        remove_thing((Thing *)last, true);
    }
    if (folder->main.open)
        resolver_changed(&folder->main.named.resource, "");
    bool over = folder->open == 0; /* or else close_thing frees it */
    GivenThing *list = take_untaken();
    unlock(&ipc_lock);
    if (over)
        mem_free(folder);
    end_untaken(list, true);
}

/* ---- /shared, and the part ---- */

static Error open_shared(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    return created_folder_open(shared, inside, how, resource);
}

static const Value values[] = {
    { "things", VALUE_UNSIGNED, &things,
      .help = "streams, blocks, databases, folders and links that have a name" },
    { "folders", VALUE_UNSIGNED, &folders, .help = "/shared, and those of programs and threads" },
    { 0 },
};

static Part part = { .name = "ipc", .lock = &ipc_lock, .values = values };

void ipc_init(void)
{
    lock_init(&ipc_lock);
    device_number = resolver_new_device_number();
    shared = created_folder_new();
    part_register(&part);
    if (!shared || !resolver_add("shared", open_shared, NULL))
        kernel_crash("no memory for /shared");
}

MODULE(ipc_init);
