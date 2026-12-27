#include "rom.h"

#include <stdio.h>
#include <string.h>

#include "log.h"
#include "part.h"
#include "platform.h"
#include "version.h" /* the Makefile writes it */

#define FORMAT 1
#define TABLE_MAX (1024 * 1024) /* bytes of the entries and names, which stay in memory */
#define NAME_MAX_UNITS 255      /* in UTF-16, as in the other volumes */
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
    uint8_t type;   /* a FileType */
    uint8_t executable;
    uint8_t unused[2];
} Entry;
_Static_assert(sizeof(Entry) == 24, "the image's entries");
_Static_assert(FILE_ORDINARY == 0 && FILE_FOLDER == 1 && FILE_LINK == 2, "the image's types");

typedef struct {
    File file;
    const Entry *entry;
} OpenFile;

typedef struct {
    Folder folder;
    const Entry *next, *end;
} List;

/* All of this stays the same after rom_init, so there is no lock. */
static Header header;        /* zeros without a good image */
static const Entry *entries; /* number 0 is /rom itself. NULL: there is no good image */
static const char *names;
static unsigned files; /* with folders and links, without /rom itself */

static Part part;

/* As zlib's: 0 to start, and then what the last call gave. */
static uint32_t crc32(uint32_t crc, const void *data, size_t size)
{
    const uint8_t *bytes = data;

    crc = ~crc;
    for (size_t i = 0; i < size; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    }
    return ~crc;
}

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

        if (entry->type != FILE_FOLDER)
            return entry->type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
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

static void fill_info(const Entry *e, FileInfo *info)
{
    *info = (FileInfo){ .type = (FileType)e->type,
                        .size = e->type == FILE_FOLDER ? 0 : e->size,
                        .changed = e->changed,
                        .executable = e->executable,
                        .read_only = true,
                        .id = (uint64_t)(e - entries) + 1 };
}

/* ---- Reading ---- */

static Error read_image(size_t offset, void *to, size_t size)
{
    Error e = platform_rom_read(offset, to, size);

    if (e != OK)
        part_count_error(&part, e);
    return e;
}

static Error open_file(Volume *volume, const char *path, unsigned how, File **file)
{
    const Entry *entry;

    if (entries && (how & OPEN_WRITE))
        return ERROR_FILE_READ_ONLY;
    Error e = find(path, &entry);
    if (e != OK)
        return e;
    if (entry->type != FILE_ORDINARY)
        return entry->type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_IS_FOLDER;
    OpenFile *open = mem_alloc(sizeof *open);
    if (!open)
        return ERROR_NO_MEMORY;
    *open = (OpenFile){ .file.volume = volume, .entry = entry };
    *file = &open->file;
    return OK;
}

static Error read_file(File *file, uint64_t position, void *to, size_t size, size_t *got)
{
    const Entry *entry = ((OpenFile *)file)->entry;

    if (position >= entry->size || size == 0)
        return OK;
    if (size > entry->size - position)
        size = (size_t)(entry->size - position);
    Error e = read_image(entry->start + (size_t)position, to, size);
    if (e == OK)
        *got = size;
    return e;
}

static Error info_of_file(File *file, FileInfo *info)
{
    fill_info(((OpenFile *)file)->entry, info);
    return OK;
}

/* There is never anything to save. */
static Error flush_file(File *file)
{
    (void)file;
    return OK;
}

static Error close_file(File *file)
{
    mem_free(file);
    return OK;
}

static Error info_by_path(Volume *volume, const char *path, FileInfo *info)
{
    const Entry *entry;
    Error e = find(path, &entry);

    (void)volume;
    if (e == OK)
        fill_info(entry, info);
    return e;
}

static Error read_link(Volume *volume, const char *path, char *target, size_t size)
{
    const Entry *entry;
    Error e = find(path, &entry);

    (void)volume;
    if (e != OK)
        return e;
    if (entry->type != FILE_LINK || entry->size >= size)
        return ERROR_BAD_REQUEST;
    e = read_image(entry->start, target, entry->size);
    target[e == OK ? entry->size : 0] = '\0';
    return e;
}

static Error open_folder(Volume *volume, const char *path, Folder **folder)
{
    const Entry *entry;
    Error e = find(path, &entry);

    if (e != OK)
        return e;
    if (entry->type != FILE_FOLDER)
        return entry->type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
    List *list = mem_alloc(sizeof *list);
    if (!list)
        return ERROR_NO_MEMORY;
    *list = (List){ .folder.volume = volume, .next = entries + entry->start,
                    .end = entries + entry->start + entry->size };
    *folder = &list->folder;
    return OK;
}

static Error next_in_folder(Folder *folder, char name[FILE_NAME_SIZE], FileInfo *info)
{
    List *list = (List *)folder;

    if (list->next == list->end)
        return OK;
    snprintf(name, FILE_NAME_SIZE, "%s", name_of(list->next));
    fill_info(list->next, info);
    info->id = 0;
    list->next++;
    return OK;
}

static void close_folder(Folder *folder)
{
    mem_free(folder);
}

static Error get_info(Volume *volume, VolumeInfo *info)
{
    (void)volume;
    if (!entries)
        return ERROR_GONE;
    *info = (VolumeInfo){ .name = "rom", .format = "ROM", .size = header.image_size,
                          .read_only = true };
    return OK;
}

/* ---- What would change something ---- */

static Error refuse(void)
{
    return entries ? ERROR_FILE_READ_ONLY : ERROR_GONE;
}

static Error write_file(File *file, uint64_t position, const void *from, size_t size,
                        size_t *written)
{
    (void)file, (void)position, (void)from, (void)size, (void)written;
    return refuse();
}

static Error append_to_file(File *file, const void *from, size_t size, size_t *written)
{
    (void)file, (void)from, (void)size, (void)written;
    return refuse();
}

static Error set_file_size(File *file, uint64_t size)
{
    (void)file, (void)size;
    return refuse();
}

static Error change(Volume *volume, const char *path, const FileChanges *changes)
{
    (void)volume, (void)path, (void)changes;
    return refuse();
}

/* For the calls with one path, and with two. */
static Error refuse_path(Volume *volume, const char *path)
{
    (void)volume, (void)path;
    return refuse();
}

static Error refuse_two(Volume *volume, const char *one, const char *other)
{
    (void)volume, (void)one, (void)other;
    return refuse();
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
    .create_folder = refuse_path,
    .create_link = refuse_two,
    .read_link = read_link,
    .remove = refuse_path,
    .rename = refuse_two,
    .open_folder = open_folder,
    .folder_next = next_in_folder,
    .folder_close = close_folder,
    .info = get_info,
};

static Volume rom = { &functions };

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

Volume *rom_volume(void)
{
    return &rom;
}
