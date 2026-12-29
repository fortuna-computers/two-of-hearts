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
#include "utilities/utf8.h"

#define PIECE_SIZE 4096
#define FIRST_CAPACITY 4 /* pieces, in the first table of a file */
#define BLOCK_COST 16    /* what the heap itself uses for each block, about */
#define NAME_MAX_UNITS 255 /* in UTF-16, as on a card. In UTF-8 it always fits in NAME_SIZE */

/* A file, folder or link. */
typedef struct Entry Entry;
struct Entry {
    Resource resource;      /* first: who gets one gets its Entry */
    Entry *folder;          /* NULL: the main one, or it was removed */
    Entry *next, *previous; /* in its folder, in the order of id */
    char *name;
    uint64_t id; /* never used twice */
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
    Entry *first, *last;    /* a folder */
};

/* What a path leads to. */
typedef struct {
    Entry *folder; /* where it is or would be; NULL for the main folder itself */
    const char *name;
    size_t length;
    Entry *entry; /* NULL: nothing there */
} Found;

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

static void free_entry(Entry *e)
{
    drop_pieces(e, 0);
    mem_free(e->target);
    mem_free(e->name);
    mem_free(e);
}

static char *copy_text(const char *text, size_t length)
{
    char *copy = mem_alloc(length + 1);

    if (copy) {
        memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

static void put_in_folder(Entry *e, Entry *folder)
{
    e->folder = folder;
    e->next = NULL;
    e->previous = folder->last;
    if (folder->last)
        folder->last->next = e;
    else
        folder->first = e;
    folder->last = e;
}

static void take_from_folder(Entry *e)
{
    if (e->previous)
        e->previous->next = e->next;
    else
        e->folder->first = e->next;
    if (e->next)
        e->next->previous = e->previous;
    else
        e->folder->last = e->previous;
    e->folder = e->next = e->previous = NULL;
}

static void set_functions(Resource *resource, ResourceType type);

/* target: of a link, or NULL. */
static Error make_entry(const Found *place, ResourceType type, const char *target, Entry **made)
{
    size_t target_size = target ? strlen(target) : 0;

    if (sizeof(Entry) + place->length + 1 + target_size + 1 + 3 * BLOCK_COST > available())
        return ERROR_FILE_NO_SPACE;
    Entry *e = mem_alloc(sizeof *e);
    char *name = copy_text(place->name, place->length);
    char *target_copy = target ? copy_text(target, target_size) : NULL;
    if (!e || !name || (target && !target_copy)) {
        mem_free(target_copy);
        mem_free(name);
        mem_free(e);
        return ERROR_FILE_NO_SPACE;
    }
    *e = (Entry){ .name = name, .id = ++last_id, .changed = clock_now(),
                  .size = target_size, .target = target_copy };
    set_functions(&e->resource, type);
    put_in_folder(e, place->folder);
    files++;
    *made = e;
    return OK;
}

/* Its name goes now; the rest when nobody has it open. */
static void remove_entry(Entry *e)
{
    take_from_folder(e);
    files--;
    e->removed = true;
    if (!e->open)
        free_entry(e);
}

static void fill_details(const Entry *e, Details *details)
{
    *details = (Details){ .type = e->resource.type, .size = e->size, .changed = e->changed,
                          .executable = e->executable, .read_only = e->read_only,
                          .id = e->id, .device = device_number };
}

/* ---- Paths ---- */

static bool is_name(const char *name, size_t length)
{
    size_t units = 0;

    if (length == 0 || (length == 1 && name[0] == '.') ||
        (length == 2 && name[0] == '.' && name[1] == '.'))
        return false;
    for (size_t at = 0; at < length;) {
        uint32_t character;

        at += utf8_decode(name + at, length - at, &character);
        if (character == UTF8_INVALID)
            return false;
        units += character > 0xffff ? 2 : 1;
    }
    return units <= NAME_MAX_UNITS;
}

static Error check_path(const char *path)
{
    if (!*path)
        return OK;
    for (;;) {
        size_t length = strcspn(path, "/");

        if (!is_name(path, length))
            return ERROR_FILE_BAD_NAME;
        if (!path[length])
            return OK;
        path += length + 1;
    }
}

static Entry *find_in_folder(const Entry *folder, const char *name, size_t length)
{
    for (Entry *e = folder->first; e; e = e->next)
        if (strncmp(e->name, name, length) == 0 && !e->name[length])
            return e;
    return NULL;
}

/* OK also if there is nothing there, but its folder must exist. */
static Error find_place(const char *path, Found *place)
{
    Error e = check_path(path);

    *place = (Found){ .entry = &main_folder };
    if (e != OK || !*path)
        return e;
    for (;;) {
        place->folder = place->entry;
        place->name = path;
        place->length = strcspn(path, "/");
        place->entry = find_in_folder(place->folder, path, place->length);
        if (!path[place->length])
            return OK;
        if (!place->entry)
            return ERROR_FILE_NOT_FOUND;
        if (place->entry->resource.type != RESOURCE_FOLDER)
            return place->entry->resource.type == RESOURCE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
        path += place->length + 1;
    }
}

static Entry *entry_of(Resource *resource)
{
    return (Entry *)resource;
}

/* A file was created, or closed after a change: those who subscribed to its folder hear of it. */
static void tell_folder(const Entry *entry)
{
    if (entry->removed || !entry->folder->open)
        return;
    char *key = db_key_inside("", entry->name);
    resolver_changed(&entry->folder->resource, key ? key : ""); /* without memory, all hear of it */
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
        strcpy(name, entry->name);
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
    const Entry *e = folder->first; /* none in a folder that was removed */
    while (e && e->id <= *last)
        e = e->next;
    if (e) {
        *last = e->id;
        strcpy(name, e->name);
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
static Error look(const Entry *folder, const char *key, char *name, const char **field,
                  Details *details, char *target)
{
    Error e = folder_split(key, name, field);

    if (e != OK)
        return e;
    lock(&ramdisk_lock);
    const Entry *entry = find_in_folder(folder, name, strlen(name));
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
    return entry->first ? ERROR_FILE_NOT_EMPTY : OK;
}

/* May this entry go to that place? */
static Error check_rename(const Entry *entry, const Found *to)
{
    for (const Entry *above = to->folder; above; above = above->folder)
        if (above == entry) /* it would be inside itself */
            return ERROR_BAD_REQUEST;
    if (!to->entry || to->entry == entry)
        return OK;
    if (entry->resource.type == RESOURCE_FOLDER && to->entry->resource.type != RESOURCE_FOLDER)
        return ERROR_FILE_NOT_FOLDER;
    if (entry->resource.type != RESOURCE_FOLDER && to->entry->resource.type == RESOURCE_FOLDER)
        return ERROR_FILE_IS_FOLDER;
    return check_remove(to->entry);
}

/* With the lock. */
static Error rename_entry(Entry *entry, const Found *to)
{
    Error e = check_rename(entry, to);

    if (e != OK || to->entry == entry)
        return e;
    char *name = copy_text(to->name, to->length);
    if (!name)
        return ERROR_FILE_NO_SPACE;
    if (to->entry)
        remove_entry(to->entry);
    mem_free(entry->name);
    entry->name = name;
    if (entry->folder != to->folder) {
        take_from_folder(entry);
        entry->id = ++last_id; /* it goes last in a list in the order of id */
        put_in_folder(entry, to->folder);
    }
    return OK;
}

/* What has this name in a folder, or would. */
static Found place_in(Entry *folder, const char *name)
{
    size_t length = strlen(name);

    return (Found){ .folder = folder, .name = name, .length = length,
                    .entry = find_in_folder(folder, name, length) };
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
    if (!is_name(c->name, strlen(c->name)))
        return ERROR_FILE_BAD_NAME;
    if (folder->removed)
        return ERROR_FILE_NOT_FOUND;
    if (folder_changes_name(first, now, c->name))
        return OK;

    Found at = place_in(folder, c->name);
    if (c->action == FOLDER_CREATE) {
        if (at.entry)
            return ERROR_FILE_EXISTS;
        return c->type == RESOURCE_FOLDER && c->set_executable ? ERROR_NOT_SUPPORTED : OK;
    }
    if (!at.entry)
        return ERROR_FILE_NOT_FOUND;
    if (c->action == FOLDER_REMOVE)
        return check_remove(at.entry);
    if (c->action == FOLDER_EDIT)
        return at.entry->resource.type == RESOURCE_FOLDER && c->set_executable
                   ? ERROR_NOT_SUPPORTED : OK;

    if (!is_name(c->new_name, strlen(c->new_name)))
        return ERROR_FILE_BAD_NAME;
    if (entry_of(c->to)->removed)
        return ERROR_FILE_NOT_FOUND;
    if (folder_changes_name(first, now, c->new_name))
        return OK;
    Found to = place_in(entry_of(c->to), c->new_name);
    if (to.entry && to.entry != at.entry && !c->replace)
        return ERROR_FILE_EXISTS;
    return check_rename(at.entry, &to);
}

static Error make_change(Entry *folder, const FolderChange *c)
{
    Found at = place_in(folder, c->name);

    if (c->action == FOLDER_CREATE) {
        Error e = at.entry ? ERROR_FILE_EXISTS : make_entry(&at, c->type, c->target, &at.entry);
        if (e == OK)
            edit(at.entry, c);
        return e;
    }
    if (!at.entry)
        return ERROR_FILE_NOT_FOUND;
    if (c->action == FOLDER_EDIT) {
        edit(at.entry, c);
        return OK;
    }
    if (c->action == FOLDER_REMOVE) {
        Error e = check_remove(at.entry);
        if (e == OK)
            remove_entry(at.entry);
        return e;
    }
    Found to = place_in(entry_of(c->to), c->new_name);
    if (to.entry && to.entry != at.entry && !c->replace)
        return ERROR_FILE_EXISTS;
    return rename_entry(at.entry, &to);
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
    Found place;
    Error e = find_place(path, &place);

    *entry = place.entry;
    if (e != OK)
        return e;
    if (!place.entry) {
        if (!(how & (OPEN_CREATE | OPEN_NEW)))
            return ERROR_FILE_NOT_FOUND;
        e = make_entry(&place, RESOURCE_FILE, NULL, entry);
        if (e == OK)
            tell_folder(*entry);
        return e;
    }
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (place.entry->resource.type != RESOURCE_FILE)
        return OK;
    if ((how & OPEN_WRITE) && place.entry->read_only)
        return ERROR_FILE_READ_ONLY;
    if (how & OPEN_EMPTY) {
        cut(place.entry, 0);
        place.entry->written = true;
        place.entry->changed = clock_now();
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
        *resource = &entry->resource;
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
    main_folder = (Entry){ .id = ++last_id, .changed = clock_now() };
    set_functions(&main_folder.resource, RESOURCE_FOLDER);
    part_register(&part);
    if (!resolver_add("tmp", open_inside, NULL))
        kernel_crash("no memory for /tmp");
}

MODULE(ramdisk_init);
