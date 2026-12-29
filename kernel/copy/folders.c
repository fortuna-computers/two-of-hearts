/* What is inside a folder that is copied or moved. One walk goes through it, with no recursion, since the stack
 * is small: to count it, to copy it, and to remove a copy that failed. A move removes only what was copied, so
 * that goes by a list, and not by what is there now. */
#include <string.h>

#include "copying.h"
#include "platform.h"
#include "resolver/db-key.h"

#define LEVELS 64 /* folders inside each other, with the first */

/* ---- The walk ---- */

typedef enum {
    FOUND,   /* anything but a folder */
    ENTERED, /* a folder, before what is in it */
    LEFT,    /* the same folder, after that; it isn't open any more */
} Moment;

/* What the walk is at. */
typedef struct {
    Moment moment;
    const char *path;   /* the whole one */
    const char *inside; /* after the walk's own folder: "a/b", or "" for that one */
    Database *folder;   /* where it is; NULL for the walk's own folder, and so is key */
    char *key;          /* its name as a key there */
    Database *opened;   /* ENTERED */

    /* As the folder listed it, but for the walk's own: */
    ResourceType type;
    int64_t size;
    bool executable, read_only;
    char date[DATE_SIZE];
    const char *target; /* of a link; "" if it is gone */
} Item;

/* After an error the walk ends. */
typedef Error Visit(void *context, const Item *item);

typedef struct {
    Item item;
    Keys *keys;
    size_t length; /* of its path */
} Level;

typedef struct {
    Visit *visit;
    void *context;
    unsigned how; /* the folders are opened */
    size_t top;   /* length of the path of the walk's own folder */
    char path[LONGEST_PATH + 1];
    char name[NAME_SIZE], text[TARGET_SIZE], target[TARGET_SIZE];
    Level levels[LEVELS];
    unsigned depth;
} Walk;

static Error visit(Walk *w, Item *item, Moment moment)
{
    item->moment = moment;
    item->path = w->path;
    item->inside = w->path + w->top + (w->path[w->top] == '/');
    return w->visit(w->context, item);
}

static void close_level(Level *level)
{
    if (level->keys)
        db_keys_end(level->keys);
    if (level->item.opened)
        db_abandon(level->item.opened);
    level->keys = NULL;
    level->item.opened = NULL;
}

/* The key of the item is of the level from now on. One that is gone since it was listed is no error. */
static Error enter(Walk *w, Item *item)
{
    bool is_top = !item->key;
    Error e = w->depth < LEVELS ? open_folder(w->path[0] ? w->path : "/", w->how, &item->opened)
                                : ERROR_BAD_REQUEST;

    if (e != OK) {
        mem_free(item->key);
        if (!is_top && e == ERROR_FILE_NOT_FOUND)
            return OK;
        return !is_top && e == ERROR_FILE_NOT_FOLDER ? ERROR_WRONG_TYPE : e; /* "/" lists all as folders */
    }
    Level *level = &w->levels[w->depth++];
    *level = (Level){ .item = *item, .length = strlen(w->path) };
    e = visit(w, &level->item, ENTERED);
    return e == OK ? db_keys_start(level->item.opened, "", &level->keys) : e;
}

static Error leave(Walk *w)
{
    Level *level = &w->levels[--w->depth];

    close_level(level);
    Error e = visit(w, &level->item, LEFT);
    mem_free(level->item.key);
    return e;
}

static bool can_be_copied(ResourceType type)
{
    return type == RESOURCE_FILE || type == RESOURCE_FOLDER || type == RESOURCE_LINK;
}

static ResourceType type_from_text(const char *text)
{
    return strcmp(text, "file") == 0     ? RESOURCE_FILE
           : strcmp(text, "folder") == 0 ? RESOURCE_FOLDER
           : strcmp(text, "link") == 0   ? RESOURCE_LINK
                                         : RESOURCE_DATABASE; /* or another that isn't copied */
}

/* The values of what `keys` gave last. The type comes first, and of what can't be copied it is enough. */
static Error read_item(Walk *w, Keys *keys, Item *item)
{
    char field[32];
    Keys *fields;
    Error e = db_keys_enter(keys, &fields);

    if (e != OK)
        return e;
    item->type = RESOURCE_DATABASE;
    w->target[0] = '\0';
    item->target = w->target;
    do {
        DbValue value = { .text = w->text, .text_size = sizeof w->text };

        e = db_keys_next(fields, field, sizeof field, &value);
        if (e != OK)
            break;
        if (strcmp(field, "type") == 0)
            item->type = type_from_text(w->text);
        else if (strcmp(field, "size") == 0)
            item->size = value.integer;
        else if (strcmp(field, "date") == 0)
            strncpy(item->date, w->text, sizeof item->date - 1);
        else if (strcmp(field, "executable") == 0)
            item->executable = value.boolean;
        else if (strcmp(field, "read_only") == 0)
            item->read_only = value.boolean;
        else if (strcmp(field, "to") == 0)
            strcpy(w->target, w->text);
    } while (can_be_copied(item->type));
    db_keys_end(fields);
    return e == ERROR_KEYS_END ? OK : e;
}

static bool add_name(Walk *w, size_t length)
{
    size_t size = strlen(w->name) + 1;

    if (length + 1 + size > sizeof w->path)
        return false;
    w->path[length] = '/';
    memcpy(w->path + length + 1, w->name, size);
    return true;
}

/* The next one of the folder that it is in, or out of it. */
static Error step(Walk *w)
{
    Level *level = &w->levels[w->depth - 1];
    DbValue value = { 0 };
    Error e = db_keys_next(level->keys, w->name, sizeof w->name, &value);

    w->path[level->length] = '\0';
    if (e == ERROR_KEYS_END)
        return leave(w);
    if (e != OK)
        return e;
    Item item = { .folder = level->item.opened };
    e = read_item(w, level->keys, &item);
    if (e != OK)
        return e == ERROR_NOT_FOUND ? OK : e; /* gone since it was listed */
    if (!add_name(w, level->length))
        return ERROR_FILE_BAD_NAME;
    item.key = db_key_inside("", w->name);
    if (!item.key)
        return ERROR_NO_MEMORY;
    if (item.type == RESOURCE_FOLDER)
        return enter(w, &item);
    e = visit(w, &item, FOUND);
    mem_free(item.key);
    return e;
}

static Error folder_walk(const char *path, unsigned how, Visit *call, void *context)
{
    size_t length = strlen(path);
    Walk *w = mem_alloc(sizeof *w); /* large: not for the stack */

    if (!w)
        return ERROR_NO_MEMORY;
    while (length > 0 && path[length - 1] == '/')
        length--;
    if (length > LONGEST_PATH) {
        mem_free(w);
        return ERROR_FILE_BAD_NAME;
    }
    w->visit = call;
    w->context = context;
    w->how = how;
    w->top = length;
    w->depth = 0;
    memcpy(w->path, path, length);
    w->path[length] = '\0';
    Error e = enter(w, &(Item){ .type = RESOURCE_FOLDER, .target = "" });
    while (e == OK && w->depth > 0)
        e = step(w);
    while (w->depth > 0) {
        Level *level = &w->levels[--w->depth];

        close_level(level);
        mem_free(level->item.key);
    }
    mem_free(w);
    return e;
}

/* ---- Counting ---- */

typedef struct {
    const Copy *c;
    int64_t total;
} Count;

static Error count(void *context, const Item *item)
{
    Count *all = context;

    if (is_cancelled(all->c))
        return ERROR_CANCELLED;
    /* By what is open, since links and capitals give one folder many paths. */
    if (item->moment == ENTERED &&
        database_resource(item->opened) == database_resource(all->c->to.folder))
        return ERROR_BAD_REQUEST;
    if (!can_be_copied(item->type))
        return ERROR_WRONG_TYPE;
    if (item->type == RESOURCE_FILE)
        all->total += item->size;
    return OK;
}

Error folder_count(const Copy *c, int64_t *total)
{
    Count all = { .c = c };
    Error e = folder_walk(c->from_path, OPEN_READ, count, &all);

    *total = all.total;
    return e;
}

/* ---- The list of what was copied ---- */

struct Copied {
    Copied *previous, *next;
    bool is_folder, read_only;
    char inside[]; /* its path after that of the original */
};

static Error remember(Copy *c, const Item *item)
{
    size_t size = strlen(item->inside) + 1;

    if (!c->moves || !item->key) /* copy.c removes the folder itself */
        return OK;
    Copied *new = mem_alloc(sizeof *new + size);
    if (!new)
        return ERROR_NO_MEMORY;
    *new = (Copied){ .previous = c->last, .is_folder = item->type == RESOURCE_FOLDER,
                     .read_only = item->read_only };
    memcpy(new->inside, item->inside, size);
    if (c->last)
        c->last->next = new;
    else
        c->first = new;
    c->last = new;
    return OK;
}

void folder_forget(Copy *c)
{
    while (c->first) {
        Copied *next = c->first->next;

        mem_free(c->first);
        c->first = next;
    }
    c->last = NULL;
}

/* ---- Copying ---- */

typedef struct {
    Copy *c;
    Database *folders[LEVELS]; /* of the copy, that are being filled */
    unsigned depth;
} Filling;

/* For a folder, only after all that is in it: each new thing changes its date. */
static Error set_values(const Copy *c, Database *folder, const Item *item)
{
    Error e = item->executable ? set_mark(folder, item->key, "executable", true) : OK;

    if (e == OK && item->read_only)
        e = set_mark(folder, item->key, "read_only", true);
    if (e == OK && c->moves)
        e = set_text(folder, item->key, "date", item->date);
    return e == OK ? db_flush(folder) : e;
}

static Error enter_copy(Filling *f, const Item *item, const char *path)
{
    Error e = item->key ? create_name(f->folders[f->depth - 1], item->key, NULL) : OK;

    if (e == OK)
        e = open_folder(path, OPEN_WRITE, &f->folders[f->depth]);
    if (e == OK)
        f->depth++;
    return e == OK ? remember(f->c, item) : e;
}

static Error leave_copy(Filling *f, const Item *item)
{
    db_abandon(f->folders[--f->depth]);
    return item->key ? set_values(f->c, f->folders[f->depth - 1], item) : OK;
}

static Error copy_link(const Filling *f, const Item *item)
{
    Database *folder = f->folders[f->depth - 1];

    if (!item->target[0])
        return OK; /* gone since it was listed */
    Error e = create_name(folder, item->key, item->target);
    if (e == OK)
        e = set_values(f->c, folder, item);
    return e == OK ? remember(f->c, item) : e;
}

static Error copy_file(const Filling *f, const Item *item, const char *path)
{
    Block *source, *copy;
    Error e = block_open(item->path, OPEN_READ, &source);

    if (e != OK)
        return e == ERROR_FILE_NOT_FOUND ? OK : e; /* the same */
    e = block_open(path, OPEN_WRITE | OPEN_NEW, &copy);
    if (e == OK) {
        e = copy_bytes(f->c, source, copy);
        Error close_error = block_close(copy);
        if (e == OK)
            e = close_error;
    }
    block_close(source);
    if (e == OK)
        e = set_values(f->c, f->folders[f->depth - 1], item);
    return e == OK ? remember(f->c, item) : e;
}

static Error copy_item(void *context, const Item *item)
{
    Filling *f = context;

    if (is_cancelled(f->c)) /* here too, for thousands of small files */
        return ERROR_CANCELLED;
    if (item->moment == LEFT)
        return leave_copy(f, item);
    if (!can_be_copied(item->type))
        return ERROR_WRONG_TYPE; /* new since the count */
    char *path = join(f->c->temporary_path, "/", item->inside);
    Error e = !path                              ? ERROR_NO_MEMORY
              : strlen(path) > LONGEST_PATH     ? ERROR_FILE_BAD_NAME /* or it couldn't be removed */
              : item->moment == ENTERED         ? enter_copy(f, item, path)
              : item->type == RESOURCE_LINK     ? copy_link(f, item)
                                                 : copy_file(f, item, path);
    mem_free(path);
    return e;
}

Error folder_copy(Copy *c)
{
    Filling *f = mem_alloc(sizeof *f);

    if (!f)
        return ERROR_NO_MEMORY;
    f->c = c;
    f->depth = 0;
    Error e = folder_walk(c->from_path, OPEN_READ, copy_item, f);
    while (f->depth > 0)
        db_abandon(f->folders[--f->depth]);
    mem_free(f);
    return e;
}

/* ---- Removing the originals ---- */

typedef struct {
    const Copy *c;
    char *folder_path; /* of the folder that is open, or NULL: many files in a row are in the same one */
    Database *folder;
    Error first_error;
} Removal;

static void close_folder(Removal *r)
{
    if (r->folder)
        db_abandon(r->folder);
    mem_free(r->folder_path);
    r->folder = NULL;
    r->folder_path = NULL;
}

/* Opens the folder that has it. *key is to be freed. */
static Error find_original(Removal *r, const Copied *what, char **key)
{
    char *path = join(r->c->from_path, "/", what->inside);

    if (!path)
        return ERROR_NO_MEMORY;
    char *slash = strrchr(path, '/');
    *slash = '\0';
    *key = db_key_inside("", slash + 1);
    Error e = *key ? OK : ERROR_NO_MEMORY;
    if (e == OK && (!r->folder || strcmp(r->folder_path, path) != 0)) {
        close_folder(r);
        e = open_folder(path, OPEN_WRITE, &r->folder);
        if (e == OK) {
            r->folder_path = path;
            return OK;
        }
    }
    mem_free(path);
    return e;
}

/* prepare: only takes the mark read_only off a folder, or in some places nothing in it could be removed. */
static void remove_original_of(Removal *r, const Copied *what, bool prepare)
{
    char *key = NULL;
    Error e = find_original(r, what, &key);

    if (e == OK && prepare) {
        e = set_mark(r->folder, key, "read_only", false);
        if (e == OK)
            e = db_flush(r->folder);
        db_undo(r->folder);
    } else if (e == OK) {
        e = remove_name(r->folder, key, what->read_only);
    }
    mem_free(key);
    if (e == ERROR_NOT_FOUND || e == ERROR_FILE_NOT_FOUND)
        return; /* somebody else removed it */
    if (r->first_error == OK)
        r->first_error = e;
}

/* The files in the order of the list; then the folders from its end, so that each comes after those in it. */
Error folder_remove_originals(const Copy *c)
{
    Removal r = { .c = c };

    for (const Copied *what = c->first; what; what = what->next)
        if (!what->is_folder || what->read_only)
            remove_original_of(&r, what, what->is_folder);
    for (const Copied *what = c->last; what; what = what->previous)
        if (what->is_folder)
            remove_original_of(&r, what, false);
    close_folder(&r);
    return r.first_error;
}

/* ---- Removing a copy that failed ---- */

/* The context is the first error. */
static Error remove_copy(void *context, const Item *item)
{
    Error *first_error = context, e = OK;

    if (!item->key)
        return OK; /* copy.c removes the folder itself */
    if (item->moment != ENTERED) {
        e = remove_name(item->folder, item->key, item->read_only);
    } else if (item->read_only) {
        e = set_mark(item->folder, item->key, "read_only", false);
        if (e == OK)
            e = db_flush(item->folder);
        db_undo(item->folder);
    }
    if (*first_error == OK)
        *first_error = e;
    return OK;
}

Error folder_remove_copies(const Copy *c)
{
    Error first_error = OK;
    Error e = folder_walk(c->temporary_path, OPEN_WRITE, remove_copy, &first_error);

    return first_error != OK ? first_error : e;
}
