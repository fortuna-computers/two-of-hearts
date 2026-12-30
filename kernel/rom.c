#include "rom.h"

#include <stdio.h>
#include <string.h>

#include "crc32.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "platform.h"
#include "resolver.h"
#include "resolver/folder.h"
#include "version.h" /* the Makefile writes it */

#define FORMAT 1
#define TABLE_MAX (1024 * 1024) /* bytes of the entries and names, which stay in memory */
#define NAME_MAX_UNITS 255      /* in UTF-16, as on the cards */
#define PIECE_SIZE 4096         /* what verify reads at once */

/* These two are in the image as they are here. */
typedef struct {
    char magic[4];
    uint32_t format;
    uint32_t image_size;
    uint32_t count;      /* of entries */
    uint32_t names_size; /* bytes */
    uint32_t contents_crc;
    char version[36];
    uint32_t table_crc; /* of all above, the entries and the names */
} Header;
_Static_assert(sizeof(Header) == 64, "the image's header");

typedef struct {
    int64_t changed;
    uint32_t name;  /* where it starts in the names */
    uint32_t start; /* of the content, in the image. A folder: the number of its first child */
    uint32_t size;  /* bytes. A folder: how many children, which are together and sorted */
    uint8_t type;   /* below */
    uint8_t executable;
    uint8_t unused[2];
} Entry;
_Static_assert(sizeof(Entry) == 24, "the image's entries");
enum { TYPE_FILE, TYPE_FOLDER, TYPE_LINK }; /* in the image */

/* An entry that is open. */
typedef struct OpenEntry OpenEntry;
struct OpenEntry {
    Resource resource;
    const Entry *entry;
    OpenEntry *next;
};

/* All of this stays the same after rom_init, so there is no lock. */
static Header header;        /* zeros without a good image */
static const Entry *entries; /* number 0 is /rom itself. NULL: there is no good image */
static const char *names;
static unsigned files; /* with folders and links, without /rom itself */
static uint64_t device_number; /* the `device` of its files */

static OpenEntry *open_entries; /* only of open_inside and close_entry, which take turns */

static Part part;

/* ---- Finding ---- */

static const char *name_of(const Entry *e)
{
    return names + e->name;
}

/* One that isn't UTF-8 is simply not found. */
static bool is_name(const char *name, size_t length)
{
    size_t units = 0;

    if (length == 0 || (length == 1 && name[0] == '.') ||
        (length == 2 && name[0] == '.' && name[1] == '.'))
        return false;
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if ((c & 0xc0) != 0x80) /* a character starts */
            units += c >= 0xf0 ? 2 : 1;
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

static const Entry *find_in_folder(const Entry *folder, const char *name, size_t length)
{
    uint32_t low = folder->start, high = folder->start + folder->size;

    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        const char *other = name_of(&entries[middle]);
        int order = strncmp(name, other, length);

        if (order == 0 && !other[length])
            return &entries[middle];
        if (order > 0)
            low = middle + 1;
        else /* also when the other only starts with it */
            high = middle;
    }
    return NULL;
}

static Error find(const char *path, const Entry **found)
{
    if (!entries)
        return ERROR_GONE;
    Error e = check_path(path);
    if (e != OK)
        return e;

    const Entry *entry = &entries[0];
    while (*path) {
        size_t length = strcspn(path, "/");

        if (entry->type != TYPE_FOLDER)
            return entry->type == TYPE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
        entry = find_in_folder(entry, path, length);
        if (!entry)
            return ERROR_FILE_NOT_FOUND;
        path += length;
        if (*path)
            path++;
    }
    *found = entry;
    return OK;
}

static void fill_details(const Entry *e, Details *details)
{
    static const ResourceType types[] = { [TYPE_FILE] = RESOURCE_FILE,
                                          [TYPE_FOLDER] = RESOURCE_FOLDER,
                                          [TYPE_LINK] = RESOURCE_LINK };

    *details = (Details){ .type = types[e->type],
                          .size = e->type == TYPE_FOLDER ? 0 : e->size,
                          .changed = e->changed,
                          .executable = e->executable,
                          .read_only = true,
                          .id = (uint64_t)(e - entries) + 1,
                          .device = device_number };
}

/* ---- Reading ---- */

static Error read_image(size_t offset, void *to, size_t size)
{
    Error e = platform_rom_read(offset, to, size);

    if (e != OK)
        part_count_error(&part, e);
    return e;
}

static const Entry *entry_of(Resource *resource)
{
    return ((OpenEntry *)resource)->entry;
}

static Error read_file(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    const Entry *entry = entry_of(resource);

    *got = 0;
    if (position >= entry->size || size == 0)
        return OK;
    if (size > entry->size - position)
        size = (size_t)(entry->size - position);
    Error e = read_image(entry->start + (size_t)position, to, size);
    if (e == OK)
        *got = size;
    return e;
}

static Error size_of_file(Resource *resource, uint64_t *size)
{
    *size = entry_of(resource)->size;
    return OK;
}

static Error name_of_file(Resource *resource, char *name)
{
    strcpy(name, name_of(entry_of(resource)));
    return OK;
}

static Error get_details(Resource *resource, Details *details)
{
    fill_details(entry_of(resource), details);
    return OK;
}

static Error read_target_of(const Entry *entry, char *target, size_t size)
{
    if (entry->size >= size)
        return ERROR_BAD_REQUEST;
    Error e = read_image(entry->start, target, entry->size);
    target[e == OK ? entry->size : 0] = '\0';
    return e;
}

static Error read_target(Resource *resource, char *path, size_t size)
{
    return read_target_of(entry_of(resource), path, size);
}

/* The one with the name of this key. field: what comes after it. */
static Error look(const Entry *folder, const char *key, const Entry **entry, const char **field)
{
    char *name = mem_alloc(NAME_SIZE);

    if (!name)
        return ERROR_NO_MEMORY;
    Error e = folder_split(key, name, field);
    if (e == OK) {
        *entry = find_in_folder(folder, name, strlen(name));
        e = *entry ? OK : ERROR_NOT_FOUND;
    }
    mem_free(name);
    return e;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    const Entry *folder = entry_of(resource), *entry;
    const char *field;
    Details details;
    Error e = OK;

    if (*inside) {
        e = look(folder, inside, &entry, &field);
        if (e != OK || *field)
            return e == OK ? ERROR_NOT_FOUND : e;
        fill_details(entry, &details);
        return folder_list_fields(&details, names);
    }
    for (uint32_t i = 0; i < folder->size && e == OK; i++) {
        entry = &entries[folder->start + i];
        fill_details(entry, &details);
        details.id = 0; /* as in every list */
        e = names_add(names, name_of(entry), &details);
    }
    return e;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    const Entry *entry;
    const char *field;
    Details details;
    Error e = look(entry_of(resource), key, &entry, &field);

    if (e != OK)
        return e;
    fill_details(entry, &details);
    if (entry->type != TYPE_LINK || strcmp(field, "to") != 0)
        return folder_get(&details, NULL, field, value);
    char *target = mem_alloc(TARGET_SIZE);
    if (!target)
        return ERROR_NO_MEMORY;
    e = read_target_of(entry, target, TARGET_SIZE);
    if (e == OK)
        e = folder_get(&details, target, field, value);
    mem_free(target);
    return e;
}

/* ---- Opening ---- */

static void close_entry(Resource *resource)
{
    OpenEntry **link = &open_entries;

    while (&(*link)->resource != resource)
        link = &(*link)->next;
    *link = (*link)->next;
    mem_free(resource);
}

/* Nothing that changes anything, so all is read-only. Not from a table, which would take memory where constants
 * can stay in the flash. */
static void set_functions(Resource *resource, uint8_t type)
{
    *resource = (Resource){ .close = close_entry };
    if (type == TYPE_LINK) {
        resource->type = RESOURCE_LINK;
        resource->target = read_target;
        return;
    }
    resource->details = get_details;
    if (type == TYPE_FILE) {
        resource->type = RESOURCE_FILE;
        resource->read_at = read_file;
        resource->size = size_of_file;
        resource->name = name_of_file;
    } else {
        resource->type = RESOURCE_FOLDER;
        resource->list = list_folder;
        resource->get = get_in_folder;
    }
}

static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    const Entry *entry;
    Error e = find(inside, &entry);

    (void)instance;
    if (entries && (how & OPEN_WRITE) &&
        (e == ERROR_FILE_NOT_FOUND || (e == OK && entry->type == TYPE_FILE)))
        return ERROR_FILE_READ_ONLY;
    if (e != OK)
        return e;
    OpenEntry *o = open_entries;
    while (o && o->entry != entry)
        o = o->next;
    if (!o) {
        o = mem_alloc(sizeof *o);
        if (!o)
            return ERROR_NO_MEMORY;
        *o = (OpenEntry){ .entry = entry, .next = open_entries };
        set_functions(&o->resource, entry->type);
        open_entries = o;
    }
    *resource = &o->resource;
    return OK;
}

/* ---- The part ---- */

/* The table was checked at the start; this reads all the rest. */
static Error verify(Part *p, const ValueData *arguments, char *answer, size_t size)
{
    size_t at = sizeof header + header.count * sizeof(Entry) + header.names_size;
    uint32_t crc = 0;
    Error e = OK;

    (void)p, (void)arguments;
    if (!entries)
        return ERROR_GONE;
    uint8_t *piece = mem_alloc(PIECE_SIZE);
    if (!piece)
        return ERROR_NO_MEMORY;
    while (e == OK && at < header.image_size) {
        size_t wanted = header.image_size - at < PIECE_SIZE ? header.image_size - at : PIECE_SIZE;

        e = read_image(at, piece, wanted);
        if (e == OK)
            crc = crc32(crc, piece, wanted);
        at += wanted;
    }
    mem_free(piece);
    if (e != OK)
        return e;
    if (crc != header.contents_crc) {
        part_count_error(&part, ERROR_FILE_DAMAGED);
        snprintf(answer, size, "damaged");
        return ERROR_FILE_DAMAGED;
    }
    snprintf(answer, size, "%u file%s, all good", files, files == 1 ? "" : "s");
    return OK;
}

static const Value values[] = {
    { "files", VALUE_UNSIGNED, &files, .help = "with folders and links" },
    { "size", VALUE_UNSIGNED, &header.image_size, .help = "bytes of the image" },
    { "version", VALUE_TEXT, header.version, .help = "of the build that made the image" },
    { 0 },
};

static const Action actions[] = {
    { .name = "verify", .help = "reads all the files and says if any is damaged", .run = verify },
    { 0 },
};

static Part part = { .name = "rom", .values = values, .actions = actions };

static bool is_all(const char bytes[4], int value)
{
    for (int i = 0; i < 4; i++)
        if ((unsigned char)bytes[i] != value)
            return false;
    return true;
}

/* What is wrong with this header, or NULL. */
static const char *examine(const Header *h, Error *e)
{
    *e = ERROR_GONE;
    if (is_all(h->magic, 0x00) || is_all(h->magic, 0xff))
        return "the image is blank (on the Nano: run make nano-flash)";
    *e = ERROR_NOT_SUPPORTED;
    if (memcmp(h->magic, "2ROM", 4) != 0)
        return "that isn't an image of /rom";
    if (h->format != FORMAT)
        return "the image has another format";
    *e = ERROR_FILE_DAMAGED;
    if (h->count < 1 || h->count > TABLE_MAX / sizeof(Entry) || h->names_size > TABLE_MAX ||
        h->count * sizeof(Entry) + h->names_size > TABLE_MAX ||
        sizeof *h + h->count * sizeof(Entry) + h->names_size > h->image_size)
        return "the image is damaged: its sizes are wrong";
    *e = OK;
    return NULL;
}

/* Gets the image's table. What is wrong, or NULL. */
static const char *load(Error *e)
{
    Header h;
    char last;

    *e = platform_rom_read(0, &h, sizeof h);
    if (*e == ERROR_GONE)
        return "there is no image (on the Nano: run make nano-flash)";
    if (*e == ERROR_BAD_REQUEST) {
        *e = ERROR_NOT_SUPPORTED;
        return "that isn't an image of /rom: it is too short";
    }
    if (*e != OK)
        return "the image can't be read";
    const char *problem = examine(&h, e);
    if (problem)
        return problem;

    *e = platform_rom_read(h.image_size - 1, &last, 1);
    if (*e == ERROR_BAD_REQUEST) {
        *e = ERROR_FILE_DAMAGED;
        return "the image is damaged: its end is missing";
    }
    if (*e != OK)
        return "the image can't be read";

    size_t size = h.count * sizeof(Entry) + h.names_size;
    Entry *table = mem_alloc(size);
    if (!table) {
        *e = ERROR_NO_MEMORY;
        return "no memory for the image's table";
    }
    *e = platform_rom_read(sizeof h, table, size);
    if (*e != OK) {
        mem_free(table);
        return "the image can't be read";
    }
    if (crc32(crc32(0, &h, offsetof(Header, table_crc)), table, size) != h.table_crc) {
        mem_free(table);
        *e = ERROR_FILE_DAMAGED;
        return "the image is damaged: its table is wrong";
    }
    header = h;
    entries = table; /* and from here on all that it says is trusted */
    names = (const char *)(table + h.count);
    files = h.count - 1;
    return NULL;
}

void rom_init(void)
{
    Error e;
    const char *problem = load(&e);

    part_register(&part);
    device_number = resolver_new_device_number();
    if (!resolver_add("rom", open_inside, NULL))
        kernel_crash("no memory for /rom");
    if (problem) {
        log_error("rom", "%s", problem);
        part_set_failed(&part, e);
        return;
    }
    log_info("rom", "%u file%s, %u bytes, version %s", files, files == 1 ? "" : "s",
             (unsigned)header.image_size, header.version);
    /* The image has only what fits of the version. */
    if (strncmp(header.version, VERSION, sizeof header.version - 1) != 0)
        log_info("rom", "warning: the image is of version %s, and the kernel of %s",
                 header.version, VERSION);
}

MODULE(rom_init);
