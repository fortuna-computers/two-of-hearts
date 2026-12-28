#include "ramdisk.h"

#include <string.h>

#include "kernel.h"
#include "module.h"
#include "part.h"
#include "platform.h"
#include "resolver.h"
#include "volume-open.h"

#define PIECE_SIZE 4096
#define FIRST_CAPACITY 4 /* pieces, in the first table of a file */
#define BLOCK_COST 16    /* what the heap itself uses for each block, about */
#define NAME_MAX_UNITS 255 /* in UTF-16, as on a card. In UTF-8 it always fits in FILE_NAME_SIZE */
#define TARGET_MAX 1023
#define KEEP_FREE (2u * 1024 * 1024)

/* A file, folder or link. */
typedef struct Entry Entry;
struct Entry {
    Entry *folder;          /* NULL: the main one, or it was removed */
    Entry *next, *previous; /* in its folder, in the order of id */
    char *name;
    uint64_t id; /* never used twice */
    int64_t changed;
    FileType type;
    bool executable, read_only;
    bool removed;   /* freed when nobody has it open */
    unsigned users; /* how many have it open */

    size_t size; /* of a file, or of a link's target */
    /* A file: always as many pieces as its size needs. What is in the last one after the end of the
     * file is garbage. */
    uint8_t **pieces;
    size_t count, capacity; /* of pieces */
    char *target;           /* a link */
    Entry *first, *last;    /* a folder */
};

/* One user of a file. */
typedef struct {
    File file;
    Entry *entry;
    bool may_write;
} User;

/* One list of a folder. */
typedef struct {
    Folder folder;
    Entry *entry;
    uint64_t last_id; /* the last one given: the next is the first with a larger id */
} List;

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
static unsigned files;      /* those that have a name, with folders and links */
static uint64_t used;       /* bytes in pieces */
static unsigned keep_free = KEEP_FREE;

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

/* target: of a link, or NULL. */
static Error make_entry(const Found *place, FileType type, const char *target, Entry **made)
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
    *e = (Entry){ .name = name, .id = ++last_id, .changed = volume_now(), .type = type,
                  .size = target_size, .target = target_copy };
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
    if (e->users == 0)
        free_entry(e);
}

/* One of its users closed it. */
static void leave_entry(Entry *e)
{
    if (--e->users == 0 && e->removed)
        free_entry(e);
}

static void fill_info(const Entry *e, FileInfo *info)
{
    *info = (FileInfo){ .type = e->type, .size = e->size, .changed = e->changed,
                        .executable = e->executable, .read_only = e->read_only, .id = e->id };
}

/* ---- Paths ---- */

/* The size in UTF-8 of the character that starts here, or 0 if it isn't one. The final zero stops
 * it, since it can't be in the middle of one. */
static size_t character_size(const char *text)
{
    const unsigned char *c = (const unsigned char *)text;
    size_t size = c[0] < 0x80 ? 1 : c[0] < 0xc2 ? 0 : c[0] < 0xe0 ? 2 : c[0] < 0xf0 ? 3
                : c[0] < 0xf5 ? 4 : 0;

    for (size_t i = 1; i < size; i++)
        if ((c[i] & 0xc0) != 0x80)
            return 0;
    if ((c[0] == 0xe0 && c[1] < 0xa0) || (c[0] == 0xf0 && c[1] < 0x90)) /* could be shorter */
        return 0;
    if ((c[0] == 0xed && c[1] >= 0xa0) || (c[0] == 0xf4 && c[1] >= 0x90)) /* not in Unicode */
        return 0;
    return size;
}

static bool is_name(const char *name, size_t length)
{
    size_t units = 0;

    if (length == 0 || (length == 1 && name[0] == '.') ||
        (length == 2 && name[0] == '.' && name[1] == '.'))
        return false;
    for (size_t at = 0; at < length;) {
        size_t size = character_size(name + at);

        if (size == 0)
            return false;
        units += size == 4 ? 2 : 1;
        at += size;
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
        if (place->entry->type != FILE_FOLDER)
            return place->entry->type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
        path += place->length + 1;
    }
}

static Error find(const char *path, Entry **entry)
{
    Found place;
    Error e = find_place(path, &place);

    *entry = place.entry;
    return e == OK && !place.entry ? ERROR_FILE_NOT_FOUND : e;
}

/* ---- Files ---- */

static Error find_to_open(const char *path, unsigned how, Entry **entry)
{
    Found place;
    Error e = find_place(path, &place);

    if (e != OK)
        return e;
    if (!place.entry)
        return how & (OPEN_CREATE | OPEN_NEW) ? make_entry(&place, FILE_ORDINARY, NULL, entry)
                                              : ERROR_FILE_NOT_FOUND;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (place.entry->type != FILE_ORDINARY)
        return place.entry->type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_IS_FOLDER;
    if ((how & OPEN_WRITE) && place.entry->read_only)
        return ERROR_FILE_READ_ONLY;
    *entry = place.entry;
    return OK;
}

static void cut(Entry *entry, size_t size)
{
    entry->size = size;
    drop_pieces(entry, pieces_for(size));
}

static Error open_file(Volume *volume, const char *path, unsigned how, File **file)
{
    User *user = mem_alloc(sizeof *user);
    Entry *entry;

    if (!user)
        return ERROR_NO_MEMORY;
    lock(&ramdisk_lock);
    Error e = find_to_open(path, how, &entry);
    if (e == OK) {
        entry->users++;
        if (how & OPEN_EMPTY) {
            cut(entry, 0);
            entry->changed = volume_now();
        }
    }
    unlock(&ramdisk_lock);
    if (e != OK) {
        mem_free(user);
        return e;
    }
    *user = (User){ .file.volume = volume, .entry = entry, .may_write = how & OPEN_WRITE };
    *file = &user->file;
    return OK;
}

static Error close_file(File *file)
{
    lock(&ramdisk_lock);
    leave_entry(((User *)file)->entry);
    unlock(&ramdisk_lock);
    mem_free(file);
    return OK;
}

static Error read_file(File *file, uint64_t position, void *to, size_t size, size_t *got)
{
    const Entry *entry = ((User *)file)->entry;
    uint8_t *next = to;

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
    entry->changed = volume_now();
    *written = end - start;
    return *written < size ? ERROR_FILE_NO_SPACE : OK;
}

static Error write_file(File *file, uint64_t position, const void *from, size_t size,
                        size_t *written)
{
    const User *user = (User *)file;

    if (!user->may_write)
        return ERROR_FILE_READ_ONLY;
    lock(&ramdisk_lock);
    Error e = write_bytes(user->entry, position, from, size, written);
    unlock(&ramdisk_lock);
    return e;
}

static Error append_to_file(File *file, const void *from, size_t size, size_t *written)
{
    const User *user = (User *)file;

    if (!user->may_write)
        return ERROR_FILE_READ_ONLY;
    lock(&ramdisk_lock);
    Error e = write_bytes(user->entry, user->entry->size, from, size, written);
    unlock(&ramdisk_lock);
    return e;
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
    entry->changed = volume_now();
    return OK;
}

static Error set_file_size(File *file, uint64_t size)
{
    const User *user = (User *)file;

    if (!user->may_write)
        return ERROR_FILE_READ_ONLY;
    lock(&ramdisk_lock);
    Error e = set_size(user->entry, size);
    unlock(&ramdisk_lock);
    return e;
}

/* Nothing survives a power cut here. */
static Error flush_file(File *file)
{
    (void)file;
    return OK;
}

static Error info_of_file(File *file, FileInfo *info)
{
    lock(&ramdisk_lock);
    fill_info(((User *)file)->entry, info);
    unlock(&ramdisk_lock);
    return OK;
}

/* ---- By path ---- */

static Error info_by_path(Volume *volume, const char *path, FileInfo *info)
{
    Entry *entry;

    (void)volume;
    lock(&ramdisk_lock);
    Error e = find(path, &entry);
    if (e == OK)
        fill_info(entry, info);
    unlock(&ramdisk_lock);
    return e;
}

static Error change(Volume *volume, const char *path, const FileChanges *changes)
{
    Entry *entry;

    (void)volume;
    if (!*path)
        return ERROR_BAD_REQUEST;
    lock(&ramdisk_lock);
    Error e = find(path, &entry);
    if (e == OK && entry->type == FILE_FOLDER && changes->set_executable)
        e = ERROR_NOT_SUPPORTED;
    if (e == OK) {
        if (changes->set_changed)
            entry->changed = changes->changed;
        if (changes->set_executable)
            entry->executable = changes->executable;
        if (changes->set_read_only)
            entry->read_only = changes->read_only;
    }
    unlock(&ramdisk_lock);
    return e;
}

static Error create(const char *path, FileType type, const char *target)
{
    Entry *made;
    Found place;

    lock(&ramdisk_lock);
    Error e = find_place(path, &place);
    if (e == OK)
        e = place.entry ? ERROR_FILE_EXISTS : make_entry(&place, type, target, &made);
    unlock(&ramdisk_lock);
    return e;
}

static Error create_folder(Volume *volume, const char *path)
{
    (void)volume;
    return create(path, FILE_FOLDER, NULL);
}

static bool is_target(const char *text)
{
    size_t size = 0;

    for (; text[size]; size++)
        if (size == TARGET_MAX || (unsigned char)text[size] < ' ' || text[size] == 0x7f)
            return false;
    return size > 0;
}

static Error create_link(Volume *volume, const char *path, const char *target)
{
    (void)volume;
    return is_target(target) ? create(path, FILE_LINK, target) : ERROR_BAD_REQUEST;
}

static Error read_link(Volume *volume, const char *path, char *target, size_t size)
{
    Entry *entry;

    (void)volume;
    lock(&ramdisk_lock);
    Error e = find(path, &entry);
    if (e == OK && (entry->type != FILE_LINK || entry->size >= size))
        e = ERROR_BAD_REQUEST;
    if (e == OK)
        memcpy(target, entry->target, entry->size + 1);
    unlock(&ramdisk_lock);
    return e;
}

static Error check_remove(const Entry *entry)
{
    if (entry->read_only)
        return ERROR_FILE_READ_ONLY;
    return entry->first ? ERROR_FILE_NOT_EMPTY : OK;
}

static Error remove_path(Volume *volume, const char *path)
{
    Entry *entry;

    (void)volume;
    if (!*path)
        return ERROR_BAD_REQUEST;
    lock(&ramdisk_lock);
    Error e = find(path, &entry);
    if (e == OK)
        e = check_remove(entry);
    if (e == OK)
        remove_entry(entry);
    unlock(&ramdisk_lock);
    return e;
}

/* May this entry go to that place? */
static Error check_rename(const Entry *entry, const Found *to)
{
    for (const Entry *above = to->folder; above; above = above->folder)
        if (above == entry) /* it would be inside itself */
            return ERROR_BAD_REQUEST;
    if (!to->entry || to->entry == entry)
        return OK;
    if (entry->type == FILE_FOLDER && to->entry->type != FILE_FOLDER)
        return ERROR_FILE_NOT_FOLDER;
    if (entry->type != FILE_FOLDER && to->entry->type == FILE_FOLDER)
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

static Error rename_path(Volume *volume, const char *from, const char *to)
{
    Entry *entry;
    Found place;

    (void)volume;
    if (!*from || !*to)
        return ERROR_BAD_REQUEST;
    lock(&ramdisk_lock);
    Error e = find(from, &entry);
    if (e == OK)
        e = find_place(to, &place);
    if (e == OK)
        e = rename_entry(entry, &place);
    unlock(&ramdisk_lock);
    return e;
}

/* ---- Folders ---- */

static Error open_folder(Volume *volume, const char *path, Folder **folder)
{
    List *list = mem_alloc(sizeof *list);
    Entry *entry;

    if (!list)
        return ERROR_NO_MEMORY;
    lock(&ramdisk_lock);
    Error e = find(path, &entry);
    if (e == OK && entry->type != FILE_FOLDER)
        e = entry->type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
    if (e == OK)
        entry->users++;
    unlock(&ramdisk_lock);
    if (e != OK) {
        mem_free(list);
        return e;
    }
    *list = (List){ .folder.volume = volume, .entry = entry };
    *folder = &list->folder;
    return OK;
}

static Error next_in_folder(Folder *folder, char name[FILE_NAME_SIZE], FileInfo *info)
{
    List *list = (List *)folder;

    lock(&ramdisk_lock);
    const Entry *e = list->entry->first; /* none in a folder that was removed */
    while (e && e->id <= list->last_id)
        e = e->next;
    if (e) {
        list->last_id = e->id;
        strcpy(name, e->name);
        fill_info(e, info);
        info->id = 0;
    }
    unlock(&ramdisk_lock);
    return OK;
}

static void close_folder(Folder *folder)
{
    lock(&ramdisk_lock);
    leave_entry(((List *)folder)->entry);
    unlock(&ramdisk_lock);
    mem_free(folder);
}

/* ---- The volume ---- */

static Error get_info(Volume *volume, VolumeInfo *info)
{
    (void)volume;
    *info = (VolumeInfo){ .name = "tmp", .format = "RAM" };
    lock(&ramdisk_lock);
    info->free = available();
    info->size = info->free + used;
    unlock(&ramdisk_lock);
    return OK;
}

static const VolumeFunctions functions = {
    .open = open_file,
    .file_read = read_file,
    .file_write = write_file,
    .file_append = append_to_file,
    .file_set_size = set_file_size,
    .file_flush = flush_file,
    .file_info = info_of_file,
    .file_close = close_file,
    .info_by_path = info_by_path,
    .change = change,
    .create_folder = create_folder,
    .create_link = create_link,
    .read_link = read_link,
    .remove = remove_path,
    .rename = rename_path,
    .open_folder = open_folder,
    .folder_next = next_in_folder,
    .folder_close = close_folder,
    .info = get_info,
};

static Volume tmp = { &functions };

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
    main_folder = (Entry){ .type = FILE_FOLDER, .id = ++last_id, .changed = volume_now() };
    part_register(&part);
    if (!resolver_add("tmp", volume_open_resource, &tmp))
        kernel_crash("no memory for /tmp");
}

MODULE(ramdisk_init);

Volume *ramdisk_volume(void)
{
    return &tmp;
}
