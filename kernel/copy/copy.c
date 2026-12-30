/* A copy is made beside its final place, as "song.mp3.copying", and gets its name when it is whole. A
 * move does the same, unless the resolver can just change the name, and then removes the original. What is inside a
 * folder is for folders.c. */
#include "copying.h"

#include <stdio.h>
#include <string.h>

#include "log.h"
#include "platform.h"
#include "platform_limits.h"
#include "resolver/db-key.h"

#define LONGEST_NAME 255 /* bytes. Some places allow more, and this fits in all */
#define SUFFIX_SIZE 32   /* ".copying" and a number */

/* ---- Paths ---- */

char *join(const char *before, const char *between, const char *after)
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

Error open_folder(const char *path, unsigned how, Database **folder)
{
    ResourceType type;
    Error e = type_at(path, &type);

    if (e == OK && type != RESOURCE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    return e == OK ? db_open(path, how, folder, NULL, FOREVER) : e;
}

static Error open_side(const char *path, Side *side)
{
    Error e = split_path(path, side);

    return e == OK ? open_folder(side->folder_path, OPEN_WRITE, &side->folder) : e;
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

Error set_text(Database *folder, const char *name_key, const char *field, const char *text)
{
    char *key = join(name_key, "/", field);
    Error e = key ? db_set_text(folder, key, text) : ERROR_NO_MEMORY;

    mem_free(key);
    return e;
}

Error set_mark(Database *folder, const char *name_key, const char *field, bool mark)
{
    char *key = join(name_key, "/", field);
    Error e = key ? db_set_bool(folder, key, mark) : ERROR_NO_MEMORY;

    mem_free(key);
    return e;
}

Error create_name(Database *folder, const char *name_key, const char *target)
{
    Error e = db_set_empty(folder, name_key, DB_OBJECT);

    if (e == OK)
        e = set_text(folder, name_key, "type", target ? "link" : "folder");
    if (e == OK && target)
        e = set_text(folder, name_key, "to", target);
    if (e == OK)
        e = db_flush(folder);
    db_undo(folder);
    return e;
}

Error remove_name(Database *folder, const char *name_key, bool read_only)
{
    Error e = read_only ? set_mark(folder, name_key, "read_only", false) : OK;

    if (e == OK)
        e = db_remove(folder, name_key);
    if (e == OK)
        e = db_flush(folder);
    if (e == OK)
        return OK;
    db_undo(folder);
    if (read_only && set_mark(folder, name_key, "read_only", true) == OK)
        db_flush(folder); /* it may be gone, or its card */
    db_undo(folder);
    return e;
}

/* ---- Progress ---- */

static bool change_state(Copy *c, CopyState from, CopyState to)
{
    return atomic_compare_exchange_strong(&c->progress->state, &from, to);
}

bool is_cancelled(const Copy *c)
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

/* Also through a link, and in other capitals. */
static Error is_same(const char *path, const OpenResource *original, bool *same)
{
    OpenResource *open;
    Error e = resolver_open(path, OPEN_READ, &open);

    *same = e == OK && open == original;
    if (e == OK)
        resolver_close(open);
    return e == ERROR_NO_MEMORY ? e : OK; /* a link that leads nowhere is fine */
}

static Error check_empty(const char *path)
{
    Database *folder;
    DbValue value = { 0 };
    Keys *keys;
    Error e = open_folder(path, OPEN_READ, &folder);

    if (e != OK)
        return e;
    e = db_keys_start(folder, "", &keys);
    if (e == OK) {
        e = db_keys_next(keys, NULL, 0, &value);
        db_keys_end(keys);
    }
    db_abandon(folder);
    return e == OK ? ERROR_FILE_NOT_EMPTY : e == ERROR_KEYS_END ? OK : e;
}

/* What can be known before anything is copied. */
static Error check_place(const Copy *c, const char *to)
{
    const OpenResource *original = c->source     ? block_resource(c->source)
                                   : c->original ? database_resource(c->original) : NULL;
    bool is_folder = c->type == RESOURCE_FOLDER, read_only, same = false;
    ResourceType type;
    Error e = get_type(&c->to, &type);

    if (e != OK)
        return e == ERROR_NOT_FOUND ? OK : e;
    if (!c->replace)
        return ERROR_FILE_EXISTS;
    if (original)
        e = is_same(to, original, &same);
    if (e != OK || same)
        return e != OK ? e : ERROR_BAD_REQUEST;
    if (is_folder != (type == RESOURCE_FOLDER))
        return is_folder ? ERROR_FILE_NOT_FOLDER : ERROR_FILE_IS_FOLDER;
    e = get_mark(&c->to, "read_only", &read_only);
    if (e != OK || read_only)
        return e != OK ? e : ERROR_FILE_READ_ONLY;
    return is_folder ? check_empty(to) : OK;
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
                          : create_name(c->to.folder, c->temporary_key, c->target);
    } while (e == ERROR_FILE_EXISTS);
    if (e != OK)
        forget_temporary(c);
    return e;
}

/* A folder may have the mark read_only already, and in some places nothing in it can then be removed. */
static Error empty_temporary(const Copy *c)
{
    Error e = c->read_only ? set_mark(c->to.folder, c->temporary_key, "read_only", false) : OK;

    if (e == OK)
        e = db_flush(c->to.folder);
    return e == OK ? folder_remove_copies(c) : e;
}

/* An error here is only in the log: who called gets the first one. */
static void remove_temporary(Copy *c)
{
    Database *folder = c->to.folder;

    db_undo(folder);
    Error e = c->type == RESOURCE_FOLDER ? empty_temporary(c) : OK;
    db_undo(folder);
    if (e == OK)
        e = remove_name(folder, c->temporary_key, c->read_only);
    if (e != OK && e != ERROR_NOT_FOUND)
        log_error("copy", "a part of a copy couldn't be removed: %s: %s", error_text(e),
                  c->temporary_path);
}

/* ---- Copying ---- */

Error copy_bytes(Copy *c, Block *source, Block *copy)
{
    CopyProgress *progress = c->progress;
    uint64_t position = 0;
    size_t got;

    for (;;) {
        if (is_cancelled(c))
            return ERROR_CANCELLED;
        Error e = block_read(source, position, c->buffer, COPY_BUFFER_SIZE, &got);
        if (e != OK)
            return e;
        if (got == 0)
            return block_flush(copy, NULL);
        e = block_write(copy, position, c->buffer, got, NULL);
        if (e != OK)
            return e;
        position += got;
        int64_t done = atomic_load(&progress->done) + (int64_t)got;
        if (done > atomic_load(&progress->total)) /* somebody writes in the original */
            atomic_store(&progress->total, done);
        atomic_store(&progress->done, done);
    }
}

static Error count_bytes(const Copy *c, int64_t *total)
{
    uint64_t size = 0;

    if (c->type == RESOURCE_FOLDER)
        return folder_count(c, total);
    Error e = c->source ? block_size(c->source, &size) : OK;
    *total = (int64_t)size;
    return e;
}

/* What is new has the temporary name. */
static Error make_temporary(Copy *c)
{
    int64_t total;
    Block *copy = NULL;
    Error e = count_bytes(c, &total);

    if (e != OK)
        return e;
    atomic_store(&c->progress->total, total);
    if (!change_state(c, COPY_PREPARING, COPY_RUNNING))
        return ERROR_CANCELLED;
    if (c->progress->running)
        c->progress->running(c->progress);
    if (c->type != RESOURCE_LINK) {
        c->buffer = mem_alloc(COPY_BUFFER_SIZE);
        if (!c->buffer)
            return ERROR_NO_MEMORY;
    }
    e = create_temporary(c, &copy);
    if (e == OK && c->type == RESOURCE_FOLDER)
        e = folder_copy(c);
    if (e == OK && c->source)
        e = copy_bytes(c, c->source, copy);
    if (copy) {
        Error close_error = block_close(copy);
        if (e == OK)
            e = close_error;
    }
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
    if (c->original)
        db_abandon(c->original);
    mem_free(c->buffer);
    mem_free(c->target);
    folder_forget(c);
    close_side(&c->from);
    close_side(&c->to);
}

/* What a link leads to, too. The resolver has followed it. */
static Error open_original(Copy *c, const char *from)
{
    Details details;
    Error e = type_at(from, &c->type);

    if (e == OK && c->type == RESOURCE_FOLDER) {
        e = db_open(from, OPEN_READ, &c->original, NULL, FOREVER);
        if (e == OK)
            e = db_info(c->original, &details);
    } else if (e == OK && c->type == RESOURCE_FILE) {
        e = block_open(from, OPEN_READ, &c->source);
        if (e == OK)
            e = block_info(c->source, &details);
    } else if (e == OK) {
        e = ERROR_WRONG_TYPE;
    }
    if (e == OK) {
        c->executable = details.executable;
        c->read_only = details.read_only;
    }
    return e;
}

Error files_copy(const char *from, const char *to, bool replace, CopyProgress *progress)
{
    CopyProgress unseen = COPY_PROGRESS_START;
    Copy c = { .from_path = from, .replace = replace, .progress = progress ? progress : &unseen };
    Error e = open_original(&c, from);

    if (e == OK)
        e = open_side(to, &c.to);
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

static Error read_original(Copy *c)
{
    Error e = get_type(&c->from, &c->type);

    if (e == ERROR_NOT_FOUND)
        return ERROR_FILE_NOT_FOUND;
    if (e == OK && c->type == RESOURCE_DATABASE)
        return ERROR_WRONG_TYPE;
    if (e == OK)
        e = get_mark(&c->from, "executable", &c->executable);
    if (e == OK)
        e = get_mark(&c->from, "read_only", &c->read_only);
    char *key = e == OK ? join(c->from.key, "/", "date") : NULL;
    if (e == OK)
        e = key ? db_get_text(c->from.folder, key, c->date, sizeof c->date, NULL) : ERROR_NO_MEMORY;
    mem_free(key);
    return e == OK && c->type == RESOURCE_LINK ? read_target(c) : e;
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
    e = is_same(to, block_resource(file), &same);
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
    Database *folder = c->from.folder;
    Error e = save_folder(c->to.folder), inside = OK;

    if (e == OK && c->type == RESOURCE_FOLDER) {
        if (c->read_only)
            e = set_mark(folder, c->from.key, "read_only", false);
        if (e == OK)
            e = db_flush(folder);
        if (e == OK)
            inside = folder_remove_originals(c);
    }
    if (e == OK)
        e = remove_name(folder, c->from.key, c->read_only); /* after an error inside, for the mark */
    if (inside != OK)
        e = inside;
    return e == OK ? save_folder(folder) : e;
}

static Error move_to_device(Copy *c, const char *to)
{
    Error e = c->type == RESOURCE_FILE ? block_open(c->from_path, OPEN_READ, &c->source) : OK;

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
    Copy c = { .from_path = from, .moves = true, .replace = replace,
               .progress = progress ? progress : &unseen };
    bool renamed = false;
    Error e = open_side(from, &c.from);

    if (e == OK)
        e = open_side(to, &c.to);
    if (e == OK)
        e = read_original(&c);
    if (e == OK && database_resource(c.from.folder) == database_resource(c.to.folder) &&
        strcmp(c.from.key, c.to.key) == 0)
        e = ERROR_BAD_REQUEST;
    if (e == OK && replace && c.type == RESOURCE_LINK)
        e = check_link(&c, from, to);
    if (e == OK)
        e = rename_original(&c, &renamed);
    if (e == ERROR_NOT_SUPPORTED && !renamed)
        e = move_to_device(&c, to);
    close_copy(&c);
    return e;
}
