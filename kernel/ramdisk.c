#include "ramdisk.h"

#include <string.h>

#include "clock.h"
#include "kernel.h"
#include "module.h"
#include "part.h"
#include "platform.h"
#include "platform_limits.h"
#include "resolver.h"
#include "resolver/db-key.h"
#include "resolver/folder.h"
#include "resolver/named.h"

#define PIECE_SIZE 4096
#define FIRST_CAPACITY 4 /* pieces, in the first table of a file */
#define BLOCK_COST 16    /* what the heap itself uses for each block, about */

/* A file, folder or link. */
typedef struct Entry Entry;
struct Entry {
    Named named; /* first */
    int64_t changed;
    bool executable, read_only;
    bool removed; /* freed when nobody has it open */
    bool open;
    bool written; /* a file, since nobody had it open */

    size_t size; /* of a file, or of a link's target */
    /* A file: always as many pieces as its size needs. What is in the last one after the end of the
     * file is garbage. */
    uint8_t **pieces;
    size_t count, capacity; /* of pieces */
    char *target;           /* a link */
};

static Lock ramdisk_lock; /* covers all that follows, and all entries */
static Entry main_folder;
static uint64_t last_id;
static uint64_t device_number; /* the `device` of its files; the same after ramdisk_init */
static unsigned files;      /* those that have a name, with folders and links */
static uint64_t used;       /* bytes in pieces */
static unsigned keep_free = MEMORY_KEPT_FREE;

/* ---- Memory ---- */

/* How much /tmp may still take. Asked only once for each call that needs memory, since
 * count_that_fits needs a single answer. */
static uint64_t available(void)
{
    size_t free = mem_free_size();

    return free > keep_free ? free - keep_free : 0;
}

static size_t pieces_for(size_t size)
{
    return size / PIECE_SIZE + (size % PIECE_SIZE != 0);
}

static size_t capacity_for(const Entry *e, size_t count)
{
    size_t capacity = e->capacity ? e->capacity : FIRST_CAPACITY;

    while (capacity < count)
        capacity *= 2;
    return capacity;
}

/* How many pieces the file can have, at most `wanted`, which is more than it has. */
static size_t count_that_fits(const Entry *e, size_t wanted)
{
    const size_t piece_cost = PIECE_SIZE + BLOCK_COST;
    uint64_t room = available();
    uint64_t most = e->count + room / piece_cost;

    if (wanted > most)
        wanted = (size_t)most;
    if (wanted <= e->capacity)
        return wanted;

    /* The new table lives together with the old one for a moment. */
    uint64_t table = capacity_for(e, wanted) * sizeof *e->pieces + BLOCK_COST;
    most = e->count + (room > table ? room - table : 0) / piece_cost;
    if (most < e->capacity)
        most = e->capacity; /* with the table that it has */
    return wanted < most ? wanted : (size_t)most;
}

static bool grow_table(Entry *e, size_t count)
{
    size_t capacity = capacity_for(e, count);
    uint8_t **pieces = mem_alloc(capacity * sizeof *pieces);

    if (!pieces)
        return false;
    if (e->count)
        memcpy(pieces, e->pieces, e->count * sizeof *pieces);
    mem_free(e->pieces);
    e->pieces = pieces;
    e->capacity = capacity;
    return true;
}

/* Frees those after the first `count`. */
static void drop_pieces(Entry *e, size_t count)
{
    while (e->count > count) {
        mem_free(e->pieces[--e->count]);
        used -= PIECE_SIZE;
    }
    if (count == 0) {
        mem_free(e->pieces);
        e->pieces = NULL;
        e->capacity = 0;
    }
}

/* Gets pieces for a file of `wanted` bytes, or for as many as fit, which *got says. If not even
 * `least` bytes fit, nothing changes. The size of the file stays as it was. */
static Error get_pieces(Entry *e, size_t least, size_t wanted, size_t *got)
{
    size_t count = pieces_for(wanted);

    if (count > e->count) {
        count = count_that_fits(e, count);
        if (count < pieces_for(least))
            return ERROR_FILE_NO_SPACE;
        if (count > e->capacity && !grow_table(e, count))
            count = e->capacity;
        while (e->count < count) {
            uint8_t *piece = mem_alloc(PIECE_SIZE);

            if (!piece)
                break;
            e->pieces[e->count++] = piece;
            used += PIECE_SIZE;
        }
        if (e->count < pieces_for(least)) {
            drop_pieces(e, pieces_for(e->size));
            return ERROR_FILE_NO_SPACE;
        }
    }
    *got = pieces_for(wanted) > e->count ? e->count * PIECE_SIZE : wanted;
    return OK;
}

/* The bytes of the file from `position`: *size gets how many are together, not past `end`. */
static uint8_t *bytes_at(const Entry *e, size_t position, size_t end, size_t *size)
{
    size_t in_piece = position % PIECE_SIZE;

    *size = PIECE_SIZE - in_piece;
    if (*size > end - position)
        *size = end - position;
    return e->pieces[position / PIECE_SIZE] + in_piece;
}

static void fill_with_zeros(Entry *e, size_t position, size_t end)
{
    size_t size;

    for (; position < end; position += size) {
        uint8_t *bytes = bytes_at(e, position, end, &size);
        memset(bytes, 0, size);
    }
}

/* ---- Entries ---- */

static Entry *entry_of(Resource *resource)
{
    return (Entry *)resource;
}

/* NULL if there is none. */
static Entry *entry_at(const NamedPlace *place)
{
    return (Entry *)place->there;
}

static void free_entry(Entry *e)
{
    drop_pieces(e, 0);
    mem_free(e->target);
    mem_free(e->named.name);
    mem_free(e);
}

static void set_functions(Resource *resource, ResourceType type);

/* target: of a link, or NULL. */
static Error make_entry(const NamedPlace *place, ResourceType type, const char *target, Entry **made)
{
    size_t target_size = target ? strlen(target) : 0;

    if (sizeof(Entry) + place->length + 1 + target_size + 1 + 3 * BLOCK_COST > available())
        return ERROR_FILE_NO_SPACE;
    Entry *e = mem_alloc(sizeof *e);
    char *name = named_copy_text(place->name, place->length);
    char *target_copy = target ? named_copy_text(target, target_size) : NULL;
    if (!e || !name || (target && !target_copy)) {
        mem_free(target_copy);
        mem_free(name);
        mem_free(e);
        return ERROR_FILE_NO_SPACE;
    }
    *e = (Entry){ .named = { .name = name, .id = ++last_id }, .changed = clock_now(),
                  .size = target_size, .target = target_copy };
    set_functions(&e->named.resource, type);
    named_put(&e->named, place->folder);
    files++;
    *made = e;
    return OK;
}

/* Its name goes now; the rest when nobody has it open. */
static void remove_entry(Entry *e)
{
    named_take(&e->named);
    files--;
    e->removed = true;
    if (!e->open)
        free_entry(e);
}

static void fill_details(const Entry *e, Details *details)
{
    *details = (Details){ .type = e->named.resource.type, .size = e->size, .changed = e->changed,
                          .executable = e->executable, .read_only = e->read_only,
                          .id = e->named.id, .device = device_number };
}

/* A file was created, or closed after a change: those who subscribed to its folder hear of it. */
static void tell_folder(const Entry *entry)
{
    Entry *folder = (Entry *)entry->named.folder;

    if (entry->removed || !folder->open)
        return;
    char *key = db_key_inside("", entry->named.name);
    resolver_changed(&folder->named.resource, key ? key : ""); /* without memory, all hear of it */
    mem_free(key);
}

/* ---- The functions of each resource ---- */

/* What was removed is as on a card: without an id, and of a folder nothing more is known. */
static Error get_details(Resource *resource, Details *details)
{
    const Entry *entry = entry_of(resource);

    lock(&ramdisk_lock);
    fill_details(entry, details);
    if (entry->removed)
        details->id = 0;
    if (entry->removed && resource->type == RESOURCE_FOLDER)
        *details = (Details){ .type = RESOURCE_FOLDER, .device = device_number };
    unlock(&ramdisk_lock);
    return OK;
}

/* ---- Files ---- */

static void cut(Entry *entry, size_t size)
{
    entry->size = size;
    drop_pieces(entry, pieces_for(size));
}

static Error read_file(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    const Entry *entry = entry_of(resource);
    uint8_t *next = to;

    *got = 0;
    lock(&ramdisk_lock);
    if (position < entry->size) {
        size_t at = (size_t)position, together;
        size_t end = size < entry->size - at ? at + size : entry->size;

        *got = end - at;
        for (; at < end; at += together, next += together) {
            const uint8_t *bytes = bytes_at(entry, at, end, &together);
            memcpy(next, bytes, together);
        }
    }
    unlock(&ramdisk_lock);
    return OK;
}

/* With the lock. */
static Error write_bytes(Entry *entry, uint64_t position, const uint8_t *from, size_t size,
                         size_t *written)
{
    if (size == 0)
        return OK;
    if (position > SIZE_MAX || size > SIZE_MAX - position)
        return ERROR_FILE_TOO_BIG;

    size_t start = (size_t)position, end = start + size, together;
    if (end > entry->size) {
        Error e = get_pieces(entry, start + 1, end, &end);
        if (e != OK)
            return e;
        fill_with_zeros(entry, entry->size, start);
        entry->size = end;
    }
    for (size_t at = start; at < end; at += together, from += together) {
        uint8_t *bytes = bytes_at(entry, at, end, &together);
        memcpy(bytes, from, together);
    }
    entry->changed = clock_now();
    *written = end - start;
    return *written < size ? ERROR_FILE_NO_SPACE : OK;
}

static Error write_file(Resource *resource, uint64_t position, const void *from, size_t size,
                        size_t *written)
{
    *written = 0;
    lock(&ramdisk_lock);
    entry_of(resource)->written = true;
    Error e = write_bytes(entry_of(resource), position, from, size, written);
    unlock(&ramdisk_lock);
    return e;
}

static Error size_of_file(Resource *resource, uint64_t *size)
{
    lock(&ramdisk_lock);
    *size = entry_of(resource)->size;
    unlock(&ramdisk_lock);
    return OK;
}

/* With the lock. */
static Error set_size(Entry *entry, uint64_t size)
{
    size_t got;

    if (size > SIZE_MAX)
        return ERROR_FILE_TOO_BIG;
    if (size == entry->size)
        return OK;
    if (size < entry->size) {
        cut(entry, (size_t)size);
    } else {
        Error e = get_pieces(entry, (size_t)size, (size_t)size, &got);
        if (e != OK)
            return e;
        fill_with_zeros(entry, entry->size, got);
        entry->size = got;
    }
    entry->changed = clock_now();
    return OK;
}

static Error resize_file(Resource *resource, uint64_t size)
{
    lock(&ramdisk_lock);
    entry_of(resource)->written = true;
    Error e = set_size(entry_of(resource), size);
    unlock(&ramdisk_lock);
    return e;
}

/* The new pieces come first, so without memory for them the file is as it was. */
static Error replace_file(Resource *resource, const void *from, size_t size)
{
    Entry *entry = entry_of(resource), new = { 0 };
    const uint8_t *next = from;
    size_t got, together;

    lock(&ramdisk_lock);
    entry->written = true;
    Error e = get_pieces(&new, size, size, &got);
    if (e == OK) {
        for (size_t at = 0; at < size; at += together, next += together) {
            uint8_t *bytes = bytes_at(&new, at, size, &together);
            memcpy(bytes, next, together);
        }
        drop_pieces(entry, 0);
        entry->pieces = new.pieces;
        entry->count = new.count;
        entry->capacity = new.capacity;
        entry->size = size;
        entry->changed = clock_now();
    }
    unlock(&ramdisk_lock);
    return e;
}

static Error name_of_file(Resource *resource, char *name)
{
    const Entry *entry = entry_of(resource);

    lock(&ramdisk_lock);
    bool removed = entry->removed;
    if (!removed)
        strcpy(name, entry->named.name);
    unlock(&ramdisk_lock);
    return removed ? ERROR_NOT_FOUND : OK;
}

/* Nothing survives a power cut here. */
static Error flush_file(Resource *resource)
{
    (void)resource;
    return OK;
}

/* A link's target never changes, so this needs no lock. */
static Error read_target(Resource *resource, char *path, size_t size)
{
    const Entry *entry = entry_of(resource);

    if (entry->size >= size)
        return ERROR_BAD_REQUEST;
    memcpy(path, entry->target, entry->size + 1);
    return OK;
}

/* ---- Folders ---- */

/* The one with the next id. In the order of id, so that what is added or removed meanwhile doesn't
 * make a name come twice. False: there are no more. */
static bool next_in_folder(const Entry *folder, uint64_t *last, char *name, Details *details)
{
    lock(&ramdisk_lock);
    const Entry *e = (const Entry *)named_after(&folder->named, *last); /* none in a removed folder */
    if (e) {
        *last = e->named.id;
        strcpy(name, e->named.name);
        fill_details(e, details);
        details->id = 0; /* as in every list */
    }
    unlock(&ramdisk_lock);
    return e != NULL;
}

static Error list_all(const Entry *folder, char *name, Names *names)
{
    uint64_t last = 0;
    Details details;
    Error e = OK;

    while (e == OK && next_in_folder(folder, &last, name, &details))
        e = names_add(names, name, &details);
    return e;
}

/* The one with the name of this key. target: for TARGET_SIZE bytes, empty if it isn't a link. */
static Error look(Entry *folder, const char *key, char *name, const char **field,
                  Details *details, char *target)
{
    Error e = folder_split(key, name, field);

    if (e != OK)
        return e;
    lock(&ramdisk_lock);
    NamedPlace place = named_in(&folder->named, name);
    const Entry *entry = entry_at(&place);
    if (entry) {
        fill_details(entry, details);
        strcpy(target, entry->target ? entry->target : "");
    }
    unlock(&ramdisk_lock);
    return entry ? OK : ERROR_NOT_FOUND;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    char *memory = mem_alloc(NAME_SIZE + TARGET_SIZE);
    const char *field;
    Details details;
    Error e;

    if (!memory)
        return ERROR_NO_MEMORY;
    if (!*inside) {
        e = list_all(entry_of(resource), memory, names);
    } else {
        e = look(entry_of(resource), inside, memory, &field, &details, memory + NAME_SIZE);
        if (e == OK)
            e = *field ? ERROR_NOT_FOUND : folder_list_fields(&details, names);
    }
    mem_free(memory);
    return e;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    char *memory = mem_alloc(NAME_SIZE + TARGET_SIZE), *target = memory + NAME_SIZE;
    const char *field;
    Details details;

    if (!memory)
        return ERROR_NO_MEMORY;
    Error e = look(entry_of(resource), key, memory, &field, &details, target);
    if (e == OK)
        e = folder_get(&details, *target ? target : NULL, field, value);
    mem_free(memory);
    return e;
}

/* ---- Changing a folder. With the lock ---- */

static Error check_remove(const Entry *entry)
{
    if (entry->read_only)
        return ERROR_FILE_READ_ONLY;
    return entry->named.first ? ERROR_FILE_NOT_EMPTY : OK;
}

/* May this entry go to that place? */
static Error check_rename(const Entry *entry, const NamedPlace *to)
{
    const Entry *there = entry_at(to);
    Error e = named_check_move(&entry->named, to);

    return e != OK || !there || there == entry ? e : check_remove(there);
}

/* With the lock. */
static Error rename_entry(Entry *entry, const NamedPlace *to)
{
    Error e = check_rename(entry, to);

    if (e != OK || entry_at(to) == entry)
        return e;
    if (!named_move(&entry->named, to, &last_id))
        return ERROR_FILE_NO_SPACE;
    if (to->there)
        remove_entry(entry_at(to));
    return OK;
}

static void edit(Entry *entry, const FolderChange *c)
{
    if (c->set_date)
        entry->changed = c->date;
    if (c->set_executable)
        entry->executable = c->executable;
    if (c->set_read_only)
        entry->read_only = c->read_only;
}

/* As it would be done now. A name that an earlier change of the list is about isn't looked at. */
static Error check_change(Entry *folder, const FolderChange *c, const DbChange *first,
                          const DbChange *now)
{
    if (!named_is_name(c->name, strlen(c->name)))
        return ERROR_FILE_BAD_NAME;
    if (c->action == FOLDER_CREATE && !folder_is_of_files(c->type))
        return ERROR_NOT_SUPPORTED;
    if (folder->removed)
        return ERROR_FILE_NOT_FOUND;
    if (folder_changes_name(first, now, c->name))
        return OK;

    NamedPlace at = named_in(&folder->named, c->name);
    Entry *entry = entry_at(&at);
    if (c->action == FOLDER_CREATE) {
        if (entry)
            return ERROR_FILE_EXISTS;
        return c->type == RESOURCE_FOLDER && c->set_executable ? ERROR_NOT_SUPPORTED : OK;
    }
    if (!entry)
        return ERROR_FILE_NOT_FOUND;
    if (c->action == FOLDER_REMOVE)
        return check_remove(entry);
    if (c->action == FOLDER_EDIT)
        return entry->named.resource.type == RESOURCE_FOLDER && c->set_executable
                   ? ERROR_NOT_SUPPORTED : OK;

    if (!named_is_name(c->new_name, strlen(c->new_name)))
        return ERROR_FILE_BAD_NAME;
    if (entry_of(c->to)->removed)
        return ERROR_FILE_NOT_FOUND;
    if (folder_changes_name(first, now, c->new_name))
        return OK;
    NamedPlace to = named_in(&entry_of(c->to)->named, c->new_name);
    if (to.there && to.there != at.there && !c->replace)
        return ERROR_FILE_EXISTS;
    return check_rename(entry, &to);
}

static Error make_change(Entry *folder, const FolderChange *c)
{
    NamedPlace at = named_in(&folder->named, c->name);
    Entry *entry = entry_at(&at);

    if (c->action == FOLDER_CREATE) {
        Error e = entry ? ERROR_FILE_EXISTS : make_entry(&at, c->type, c->target, &entry);
        if (e == OK)
            edit(entry, c);
        return e;
    }
    if (!entry)
        return ERROR_FILE_NOT_FOUND;
    if (c->action == FOLDER_EDIT) {
        edit(entry, c);
        return OK;
    }
    if (c->action == FOLDER_REMOVE) {
        Error e = check_remove(entry);
        if (e == OK)
            remove_entry(entry);
        return e;
    }
    NamedPlace to = named_in(&entry_of(c->to)->named, c->new_name);
    if (to.there && to.there != at.there && !c->replace)
        return ERROR_FILE_EXISTS;
    return rename_entry(entry, &to);
}

static Error update_folder(Resource *resource, const DbChange *changes)
{
    FolderChange *c = mem_alloc(sizeof *c);
    Entry *folder = entry_of(resource);
    Error e = OK;

    if (!c)
        return ERROR_NO_MEMORY;
    lock(&ramdisk_lock);
    for (int making = 0; making < 2 && e == OK; making++) {
        const DbChange *next = changes, *now;

        do {
            now = next;
            e = folder_next_change(&next, c);
            if (e == OK && c->action != FOLDER_END)
                e = making ? make_change(folder, c) : check_change(folder, c, changes, now);
        } while (e == OK && c->action != FOLDER_END);
    }
    unlock(&ramdisk_lock);
    mem_free(c);
    return e;
}

/* ---- Opening ---- */

/* The resolver has nobody with it open any more. */
static void close_entry(Resource *resource)
{
    Entry *entry = entry_of(resource);

    lock(&ramdisk_lock);
    entry->open = false;
    if (entry->written)
        tell_folder(entry);
    entry->written = false;
    if (entry->removed)
        free_entry(entry);
    unlock(&ramdisk_lock);
}

static void set_functions(Resource *resource, ResourceType type)
{
    static const Resource file = { .type = RESOURCE_FILE, .read_at = read_file,
                                   .write_at = write_file, .size = size_of_file,
                                   .resize = resize_file, .flush = flush_file,
                                   .replace = replace_file, .name = name_of_file,
                                   .details = get_details, .close = close_entry };
    static const Resource folder = { .type = RESOURCE_FOLDER, .list = list_folder,
                                     .get = get_in_folder, .update = update_folder,
                                     .details = get_details, .close = close_entry };
    static const Resource link = { .type = RESOURCE_LINK, .target = read_target,
                                   .close = close_entry };

    *resource = type == RESOURCE_FILE ? file : type == RESOURCE_FOLDER ? folder : link;
}

/* With the lock. */
static Error find_to_open(const char *path, unsigned how, Entry **entry)
{
    NamedPlace place;
    Error e = named_find(&main_folder.named, path, &place);
    Entry *there = entry_at(&place);

    *entry = there;
    if (e != OK)
        return e;
    if (!there) {
        if (!(how & (OPEN_CREATE | OPEN_NEW)))
            return ERROR_FILE_NOT_FOUND;
        e = make_entry(&place, RESOURCE_FILE, NULL, entry);
        if (e == OK)
            tell_folder(*entry);
        return e;
    }
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (there->named.resource.type != RESOURCE_FILE)
        return OK;
    if ((how & OPEN_WRITE) && there->read_only)
        return ERROR_FILE_READ_ONLY;
    if (how & OPEN_EMPTY) {
        cut(there, 0);
        there->written = true;
        there->changed = clock_now();
    }
    return OK;
}

static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    Entry *entry;

    (void)instance;
    lock(&ramdisk_lock);
    Error e = find_to_open(inside, how, &entry);
    if (e == OK) {
        entry->open = true;
        *resource = &entry->named.resource;
    }
    unlock(&ramdisk_lock);
    return e;
}

/* ---- The part ---- */

uint64_t ramdisk_free(void)
{
    lock(&ramdisk_lock);
    uint64_t bytes = available();
    unlock(&ramdisk_lock);
    return bytes;
}

static const Value values[] = {
    { "files", VALUE_UNSIGNED, &files, .help = "with folders and links" },
    { "used", VALUE_UNSIGNED64, &used, .help = "bytes of memory in files" },
    { "keep_free", VALUE_UNSIGNED, &keep_free, .writable = true,
      .help = "bytes of memory that a write must leave free" },
    { 0 },
};

static Part part = { .name = "ramdisk", .lock = &ramdisk_lock, .values = values };

void ramdisk_init(void)
{
    lock_init(&ramdisk_lock);
    device_number = resolver_new_device_number();
    main_folder = (Entry){ .named.id = ++last_id, .changed = clock_now() };
    set_functions(&main_folder.named.resource, RESOURCE_FOLDER);
    part_register(&part);
    if (!resolver_add("tmp", open_inside, NULL))
        kernel_crash("no memory for /tmp");
}

MODULE(ramdisk_init);
