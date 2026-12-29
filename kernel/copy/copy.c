/* A copy is made beside its final place, as "song.mp3.copying", and gets its name when it is whole. A
 * move does the same, unless the resolver can just change the name, and then removes the original. */
#include "copy.h"

#include <stdio.h>
#include <string.h>

#include "block.h"
#include "database.h"
#include "log.h"
#include "platform.h"
#include "platform_limits.h"
#include "resolver/db-key.h"
#include "resolver/folder.h"

#define LONGEST_PATH 1023 /* bytes, as in the resolver */
#define LONGEST_NAME 255  /* bytes. Some places allow more, and this fits in all */
#define SUFFIX_SIZE 32    /* ".copying" and a number */

/* One of the two paths, divided. */
typedef struct {
    char *folder_path;
    char *name;
    char *key; /* the name as a key of the folder */
    Database *folder;
} Side;

typedef struct {
    Side from, to;     /* a copy doesn't use `from` */
    bool replace;
    CopyProgress *progress;

    /* The original: */
    Block *source; /* or NULL: a link */
    char *target;  /* of a link, or NULL */
    bool executable, read_only;
    char date[DATE_SIZE]; /* "": the copy gets the current one */

    /* The copy, until it has its final name: */
    char *temporary_path; /* NULL: there is none */
    char *temporary_key;
} Copy;

/* ---- Paths ---- */

static char *join(const char *before, const char *between, const char *after)
{
    size_t size = strlen(before) + strlen(between) + strlen(after) + 1;
    char *text = mem_alloc(size);

    if (text)
        snprintf(text, size, "%s%s%s", before, between, after);
    return text;
}

static char *copy_part(const char *text, size_t length)
{
    char *copy = mem_alloc(length + 1);

    if (copy) {
        memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

static Error split_path(const char *path, Side *side)
{
    size_t end = strlen(path);

    if (path[0] != '/' || end > LONGEST_PATH)
        return ERROR_FILE_BAD_NAME;
    while (end > 0 && path[end - 1] == '/')
        end--;
    size_t start = end;
    while (start > 0 && path[start - 1] != '/')
        start--;
    size_t length = end - start;
    if (length == 0 || (length <= 2 && strncmp(path + start, "..", length) == 0))
        return ERROR_BAD_REQUEST;
    side->folder_path = copy_part(path, start); /* with its final "/" */
    side->name = copy_part(path + start, length);
    side->key = side->name ? db_key_inside("", side->name) : NULL;
    return side->folder_path && side->key ? OK : ERROR_NO_MEMORY;
}

/* Of what is at a path, after its links. */
static Error type_at(const char *path, ResourceType *type)
{
    OpenResource *open;
    Resource *resource;
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e != OK)
        return e;
    e = resolver_begin(open, &resource);
    if (e == OK) {
        *type = resource->type;
        resolver_end(open);
    }
    resolver_close(open);
    return e;
}

/* The type first: db_open would read a file as a database. */
static Error open_side(const char *path, Side *side)
{
    ResourceType type;
    Error e = split_path(path, side);

    if (e == OK)
        e = type_at(side->folder_path, &type);
    if (e == OK && type != RESOURCE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    return e == OK ? db_open(side->folder_path, OPEN_WRITE, &side->folder, NULL, FOREVER) : e;
}

static void close_side(Side *side)
{
    if (side->folder)
        db_abandon(side->folder);
    mem_free(side->folder_path);
    mem_free(side->name);
    mem_free(side->key);
}

/* ---- The values of a name in its folder ---- */

static Error get_type(const Side *side, ResourceType *type)
{
    char text[16];
    char *key = join(side->key, "/", "type");
    Error e = key ? db_get_text(side->folder, key, text, sizeof text, NULL) : ERROR_NO_MEMORY;

    mem_free(key);
    if (e == OK)
        *type = strcmp(text, "file") == 0     ? RESOURCE_FILE
                : strcmp(text, "link") == 0   ? RESOURCE_LINK
                : strcmp(text, "folder") == 0 ? RESOURCE_FOLDER
                                              : RESOURCE_DATABASE; /* or another that isn't copied */
    return e;
}

/* False if it has no such value. */
static Error get_mark(const Side *side, const char *field, bool *mark)
{
    char *key = join(side->key, "/", field);
    Error e = key ? db_get_bool(side->folder, key, mark) : ERROR_NO_MEMORY;

    mem_free(key);
    if (e != ERROR_NOT_FOUND)
        return e;
    *mark = false;
    return OK;
}

static Error set_text(Database *folder, const char *name_key, const char *field, const char *text)
{
    char *key = join(name_key, "/", field);
    Error e = key ? db_set_text(folder, key, text) : ERROR_NO_MEMORY;

    mem_free(key);
    return e;
}

static Error set_mark(Database *folder, const char *name_key, const char *field, bool mark)
{
    char *key = join(name_key, "/", field);
    Error e = key ? db_set_bool(folder, key, mark) : ERROR_NO_MEMORY;

    mem_free(key);
    return e;
}

/* ---- Progress ---- */

static bool change_state(Copy *c, CopyState from, CopyState to)
{
    return atomic_compare_exchange_strong(&c->progress->state, &from, to);
}

static bool is_cancelled(const Copy *c)
{
    return atomic_load(&c->progress->state) == COPY_CANCELLED;
}

bool copy_cancel(CopyProgress *progress)
{
    CopyState state = atomic_load(&progress->state);

    while (state == COPY_PREPARING || state == COPY_RUNNING)
        if (atomic_compare_exchange_weak(&progress->state, &state, COPY_CANCELLED))
            return true;
    return state == COPY_CANCELLED;
}

/* ---- Checks ---- */

static Error is_same_file(const char *path, const Block *file, bool *same)
{
    OpenResource *open;
    Error e = resolver_open(path, OPEN_READ, &open);

    *same = e == OK && open == block_resource(file);
    if (e == OK)
        resolver_close(open);
    return e == ERROR_NO_MEMORY ? e : OK; /* a link that leads nowhere is fine */
}

/* What can be known before anything is copied. */
static Error check_place(const Copy *c, const char *to)
{
    ResourceType type;
    bool read_only, same = false;
    Error e = get_type(&c->to, &type);

    if (e != OK)
        return e == ERROR_NOT_FOUND ? OK : e;
    if (!c->replace)
        return ERROR_FILE_EXISTS;
    if (type == RESOURCE_FOLDER)
        return ERROR_FILE_IS_FOLDER;
    e = get_mark(&c->to, "read_only", &read_only);
    if (e != OK || read_only)
        return e != OK ? e : ERROR_FILE_READ_ONLY;
    if (c->source)
        e = is_same_file(to, c->source, &same);
    return same ? ERROR_BAD_REQUEST : e;
}

/* ---- The temporary name ---- */

/* The name, cut if needed so that all fits, and what is added to it. */
static Error name_temporary(Copy *c, unsigned number)
{
    char suffix[SUFFIX_SIZE];
    size_t length = strlen(c->to.name), folder = strlen(c->to.folder_path);

    if (number == 1)
        strcpy(suffix, ".copying");
    else
        snprintf(suffix, sizeof suffix, ".copying%u", number);
    size_t limit = LONGEST_PATH - folder < LONGEST_NAME ? LONGEST_PATH - folder : LONGEST_NAME;
    if (limit <= strlen(suffix))
        return ERROR_FILE_BAD_NAME;
    limit -= strlen(suffix);
    if (length > limit)
        for (length = limit; length > 0 && ((unsigned char)c->to.name[length] & 0xc0) == 0x80;)
            length--; /* not in the middle of a character */
    char *start = copy_part(c->to.name, length);
    char *name = start ? join(start, "", suffix) : NULL;
    c->temporary_path = name ? join(c->to.folder_path, "", name) : NULL;
    c->temporary_key = name ? db_key_inside("", name) : NULL;
    mem_free(name);
    mem_free(start);
    return c->temporary_path && c->temporary_key ? OK : ERROR_NO_MEMORY;
}

static void forget_temporary(Copy *c)
{
    mem_free(c->temporary_path);
    mem_free(c->temporary_key);
    c->temporary_path = c->temporary_key = NULL;
}

static Error create_link(const Copy *c)
{
    Database *folder = c->to.folder;
    Error e = db_set_empty(folder, c->temporary_key, DB_OBJECT);

    if (e == OK)
        e = set_text(folder, c->temporary_key, "type", "link");
    if (e == OK)
        e = set_text(folder, c->temporary_key, "to", c->target);
    if (e == OK)
        e = db_flush(folder);
    db_undo(folder);
    return e;
}

/* With the first name that is free. *copy: of a file. */
static Error create_temporary(Copy *c, Block **copy)
{
    Error e;
    unsigned number = 0;

    do {
        forget_temporary(c);
        e = name_temporary(c, ++number);
        if (e == OK)
            e = c->source ? block_open(c->temporary_path, OPEN_WRITE | OPEN_NEW, copy)
                          : create_link(c);
    } while (e == ERROR_FILE_EXISTS);
    if (e != OK)
        forget_temporary(c);
    return e;
}

/* An error here is only in the log: who called gets the first one. */
static void remove_temporary(Copy *c)
{
    Database *folder = c->to.folder;
    Error e = OK;

    db_undo(folder);
    if (c->read_only) /* it may have the mark already */
        e = set_mark(folder, c->temporary_key, "read_only", false);
    if (e == OK)
        e = db_remove(folder, c->temporary_key);
    if (e == OK)
        e = db_flush(folder);
    if (e != OK && e != ERROR_NOT_FOUND)
        log_error("copy", "a part of a copy couldn't be removed: %s: %s", error_text(e),
                  c->temporary_path);
}

/* ---- Copying ---- */

static Error copy_bytes(Copy *c, Block *copy, char *buffer)
{
    CopyProgress *progress = c->progress;
    uint64_t position = 0;
    size_t got;

    for (;;) {
        if (is_cancelled(c))
            return ERROR_CANCELLED;
        Error e = block_read(c->source, position, buffer, COPY_BUFFER_SIZE, &got);
        if (e != OK)
            return e;
        if (got == 0)
            return block_flush(copy, NULL);
        e = block_write(copy, position, buffer, got, NULL);
        if (e != OK)
            return e;
        position += got;
        if ((int64_t)position > atomic_load(&progress->total)) /* somebody writes in the original */
            atomic_store(&progress->total, (int64_t)position);
        atomic_store(&progress->done, (int64_t)position);
    }
}

/* What is new has the temporary name. */
static Error make_temporary(Copy *c)
{
    uint64_t size = 0;
    Block *copy = NULL;
    Error e = c->source ? block_size(c->source, &size) : OK;

    if (e != OK)
        return e;
    atomic_store(&c->progress->total, (int64_t)size);
    if (!change_state(c, COPY_PREPARING, COPY_RUNNING))
        return ERROR_CANCELLED;
    if (!c->source)
        return create_temporary(c, NULL);
    char *buffer = mem_alloc(COPY_BUFFER_SIZE);
    if (!buffer)
        return ERROR_NO_MEMORY;
    e = create_temporary(c, &copy);
    if (e == OK) {
        e = copy_bytes(c, copy, buffer);
        Error close_error = block_close(copy);
        if (e == OK)
            e = close_error;
    }
    mem_free(buffer);
    return e;
}

/* The marks and the final name, in one flush. */
static Error finish(Copy *c)
{
    Database *folder = c->to.folder;
    const char *key = c->temporary_key;
    Error e = OK;

    if (!change_state(c, COPY_RUNNING, COPY_FINISHING))
        return ERROR_CANCELLED;
    if (c->executable)
        e = set_mark(folder, key, "executable", true);
    if (e == OK && c->read_only)
        e = set_mark(folder, key, "read_only", true);
    if (e == OK && c->date[0])
        e = set_text(folder, key, "date", c->date);
    if (e == OK)
        e = db_move(folder, key, folder, c->to.key, c->replace);
    return e == OK ? db_flush(folder) : e;
}

static Error copy_to_place(Copy *c, const char *to)
{
    Error e = check_place(c, to);

    if (e == OK)
        e = make_temporary(c);
    if (e == OK)
        e = finish(c);
    if (e != OK && c->temporary_path)
        remove_temporary(c);
    forget_temporary(c);
    return e;
}

static void close_copy(Copy *c)
{
    if (c->source)
        block_close(c->source);
    mem_free(c->target);
    close_side(&c->from);
    close_side(&c->to);
}

Error files_copy(const char *from, const char *to, bool replace, CopyProgress *progress)
{
    CopyProgress unseen = COPY_PROGRESS_START;
    Copy c = { .replace = replace, .progress = progress ? progress : &unseen };
    ResourceType type;
    Details details;
    Error e = type_at(from, &type);

    if (e == OK && type != RESOURCE_FILE)
        e = type == RESOURCE_FOLDER ? ERROR_FILE_IS_FOLDER : ERROR_WRONG_TYPE;
    if (e == OK)
        e = block_open(from, OPEN_READ, &c.source);
    if (e == OK)
        e = block_info(c.source, &details);
    if (e == OK) {
        c.executable = details.executable;
        c.read_only = details.read_only;
        e = open_side(to, &c.to);
    }
    if (e == OK)
        e = copy_to_place(&c, to);
    close_copy(&c);
    return e;
}

/* ---- Moving ---- */

static Error read_target(Copy *c)
{
    char *key = join(c->from.key, "/", "to");

    c->target = mem_alloc(TARGET_SIZE);
    Error e = key && c->target
                  ? db_get_text(c->from.folder, key, c->target, TARGET_SIZE, NULL) : ERROR_NO_MEMORY;
    mem_free(key);
    return e;
}

static Error read_original(Copy *c, ResourceType *type)
{
    Error e = get_type(&c->from, type);

    if (e == ERROR_NOT_FOUND)
        return ERROR_FILE_NOT_FOUND;
    if (e == OK && *type == RESOURCE_FOLDER)
        return ERROR_FILE_IS_FOLDER;
    if (e == OK && *type != RESOURCE_FILE && *type != RESOURCE_LINK)
        return ERROR_WRONG_TYPE;
    if (e == OK)
        e = get_mark(&c->from, "executable", &c->executable);
    if (e == OK)
        e = get_mark(&c->from, "read_only", &c->read_only);
    char *key = e == OK ? join(c->from.key, "/", "date") : NULL;
    if (e == OK)
        e = key ? db_get_text(c->from.folder, key, c->date, sizeof c->date, NULL) : ERROR_NO_MEMORY;
    mem_free(key);
    return e == OK && *type == RESOURCE_LINK ? read_target(c) : e;
}

/* A link in the place of the file it leads to: the file would be gone, and the link lead to itself. */
static Error check_link(const Copy *c, const char *from, const char *to)
{
    ResourceType type;
    Block *file;
    bool same;
    Error e = get_type(&c->to, &type);

    if (e != OK || type != RESOURCE_FILE)
        return e == ERROR_NOT_FOUND ? OK : e;
    if (block_open(from, OPEN_READ, &file) != OK)
        return OK; /* it leads somewhere else */
    e = is_same_file(to, file, &same);
    block_close(file);
    return same ? ERROR_BAD_REQUEST : e;
}

/* Only a change of name. ERROR_NOT_SUPPORTED: they are on two devices, and nothing was done. */
static Error rename_original(Copy *c, bool *renamed)
{
    Error e = db_move(c->from.folder, c->from.key, c->to.folder, c->to.key, c->replace);

    *renamed = e != ERROR_NOT_SUPPORTED;
    if (e == OK && is_cancelled(c))
        e = ERROR_CANCELLED;
    return e == OK ? db_flush(c->from.folder) : e;
}

/* So that the new name survives a power cut, before the original goes. */
static Error save_folder(Database *folder)
{
    OpenResource *open = database_resource(folder);
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    if (resource->flush)
        e = resource->flush(resource);
    resolver_end(open);
    return e;
}

static Error remove_original(Copy *c)
{
    Error e = save_folder(c->to.folder);

    if (e == OK && c->read_only)
        e = set_mark(c->from.folder, c->from.key, "read_only", false);
    if (e == OK)
        e = db_remove(c->from.folder, c->from.key);
    if (e == OK)
        e = db_flush(c->from.folder);
    return e == OK ? save_folder(c->from.folder) : e;
}

static Error move_to_device(Copy *c, const char *from, const char *to, ResourceType type)
{
    Error e = type == RESOURCE_FILE ? block_open(from, OPEN_READ, &c->source) : OK;

    if (e == OK)
        e = copy_to_place(c, to);
    if (c->source)
        block_close(c->source);
    c->source = NULL;
    return e == OK ? remove_original(c) : e;
}

Error files_move(const char *from, const char *to, bool replace, CopyProgress *progress)
{
    CopyProgress unseen = COPY_PROGRESS_START;
    Copy c = { .replace = replace, .progress = progress ? progress : &unseen };
    ResourceType type;
    bool renamed = false;
    Error e = open_side(from, &c.from);

    if (e == OK)
        e = open_side(to, &c.to);
    if (e == OK)
        e = read_original(&c, &type);
    if (e == OK && database_resource(c.from.folder) == database_resource(c.to.folder) &&
        strcmp(c.from.key, c.to.key) == 0)
        e = ERROR_BAD_REQUEST;
    if (e == OK && replace && type == RESOURCE_LINK)
        e = check_link(&c, from, to);
    if (e == OK)
        e = rename_original(&c, &renamed);
    if (e == ERROR_NOT_SUPPORTED && !renamed)
        e = move_to_device(&c, from, to, type);
    close_copy(&c);
    return e;
}
