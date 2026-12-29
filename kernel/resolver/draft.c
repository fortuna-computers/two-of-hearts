#include "resolver/draft.h"

#include <string.h>

#include "block.h" /* AT_END */
#include "platform.h"
#include "platform_limits.h"
#include "resolver/db-compare.h"
#include "resolver/db-open.h"
#include "resolver/places.h"
#include "resolver/subscriptions.h"
#include "resolver/toml.h"

struct Draft {
    Lock lock; /* held during each call, a save too */
    char *text;
    size_t size, capacity;
    bool comments; /* the database keeps them */
    bool written;  /* since it was opened or saved */

    /* The text that a save compares with. NULL if it was opened only to read. */
    char *original;
    size_t original_size;
};

/* ---- Making the text ---- */

static Error write_values(const DbChange *values, char **text, size_t *size)
{
    MemoryDatabase *empty = db_memory_create(NULL);
    Node *root;

    if (!empty)
        return ERROR_NO_MEMORY;
    Error e = db_memory_prepare(empty, values, &root);
    if (e == OK) {
        e = toml_write(root, text, size);
        db_memory_drop(empty, root);
    }
    db_memory_free(empty);
    return e;
}

/* No update comes in the middle, so the values are those of one moment, but for what changes by itself. */
static Error make_text(OpenResource *open, char **text, size_t *size)
{
    static const Overlay unchanged;
    ChangeList values = { 0 };
    Resource *resource;

    lock(places_updating(open));
    Error e = resolver_begin(open, &resource);
    if (e == OK) {
        e = overlay_copy(&unchanged, resource, "", &values);
        resolver_end(open);
    }
    unlock(places_updating(open));
    if (e == OK)
        e = write_values(values.items, text, size);
    changes_free(&values);
    return e;
}

static char *copy_text(const char *text, size_t size)
{
    NodeLimit limit = { .keep_free = MEMORY_KEPT_FREE };

    return node_text(&limit, text, size);
}

/* ---- Opening and closing ---- */

static Error check_open(OpenResource *open, unsigned how, bool *is_database, bool *comments)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    *is_database = resource->type == RESOURCE_DATABASE;
    *comments = resource->get_comment;
    if (*is_database && (how & OPEN_WRITE) && !resource->update)
        e = ERROR_FILE_READ_ONLY;
    resolver_end(open);
    return e;
}

/* The text was just made. */
static Error keep_original(Draft *d, bool begins_empty)
{
    d->original_size = d->size;
    if (begins_empty) {
        d->original = d->text;
        d->text = NULL;
        d->size = d->capacity = 0;
        d->written = true;
        return OK;
    }
    d->original = copy_text(d->text, d->size);
    return d->original ? OK : ERROR_NO_MEMORY;
}

Error draft_open(OpenResource *open, unsigned how, Draft **draft)
{
    bool is_database, comments;
    Error e = check_open(open, how, &is_database, &comments);

    *draft = NULL;
    if (e != OK || !is_database)
        return e;
    Draft *d = mem_alloc(sizeof *d);
    if (!d)
        return ERROR_NO_MEMORY;
    *d = (Draft){ .comments = comments };
    lock_init(&d->lock);
    e = make_text(open, &d->text, &d->size);
    d->capacity = d->size;
    if (e == OK && (how & OPEN_WRITE))
        e = keep_original(d, how & OPEN_EMPTY);
    if (e != OK) {
        draft_free(d);
        return e;
    }
    *draft = d;
    return OK;
}

void draft_free(Draft *d)
{
    if (!d)
        return;
    mem_free(d->text);
    mem_free(d->original);
    mem_free(d);
}

/* ---- The text ---- */

void draft_read(Draft *d, uint64_t position, void *to, size_t size, size_t *got)
{
    lock(&d->lock);
    size_t left = position < d->size ? d->size - (size_t)position : 0;

    *got = size < left ? size : left;
    if (*got > 0)
        memcpy(to, d->text + position, *got);
    unlock(&d->lock);
}

/* With the lock. What is new is zeros. */
static Error set_size(Draft *d, uint64_t size)
{
    NodeLimit limit = { .keep_free = MEMORY_KEPT_FREE };

    if (size > DB_TEXT_MAX)
        return ERROR_FILE_TOO_BIG;
    if (size > d->capacity) {
        size_t capacity = d->capacity * 2 > DB_TEXT_MAX ? DB_TEXT_MAX : d->capacity * 2;
        if (capacity < size)
            capacity = (size_t)size;
        char *larger = node_memory(&limit, capacity);

        if (!larger)
            return ERROR_NO_MEMORY;
        if (d->size > 0)
            memcpy(larger, d->text, d->size);
        mem_free(d->text);
        d->text = larger;
        d->capacity = capacity;
    }
    if (size > d->size)
        memset(d->text + d->size, 0, (size_t)size - d->size);
    d->size = (size_t)size;
    d->written = true;
    return OK;
}

Error draft_write(Draft *d, uint64_t *position, const void *from, size_t size, size_t *written)
{
    Error e = OK;

    lock(&d->lock);
    uint64_t at = *position == AT_END ? d->size : *position;
    if (size > 0 && (at > DB_TEXT_MAX || size > DB_TEXT_MAX - at))
        e = ERROR_FILE_TOO_BIG;
    else if (size > 0)
        e = set_size(d, at + size > d->size ? at + size : d->size);
    if (e == OK) {
        if (size > 0)
            memcpy(d->text + at, from, size);
        *written = size;
        *position = at + size;
    }
    unlock(&d->lock);
    return e;
}

Error draft_resize(Draft *d, uint64_t size)
{
    lock(&d->lock);
    Error e = set_size(d, size);
    unlock(&d->lock);
    return e;
}

uint64_t draft_size(Draft *d)
{
    lock(&d->lock);
    uint64_t size = d->size;
    unlock(&d->lock);
    return size;
}

/* ---- Saving ---- */

/* With the lock. What the text changes; NULL if nothing. */
static Error find_changes(const Draft *d, DbChange **changes, int *bad_line)
{
    Node *before = NULL, *after = NULL;
    int line;
    Error e = toml_read(d->text ? d->text : "", d->size, MEMORY_KEPT_FREE, &after, bad_line);

    *changes = NULL;
    if (e == OK)
        e = toml_read(d->original, d->original_size, MEMORY_KEPT_FREE, &before, &line);
    if (e == OK)
        e = db_compare(before, after, d->comments, changes);
    node_free(before);
    node_free(after);
    return e;
}

static Error update(OpenResource *open, const DbChange *changes)
{
    Resource *resource;

    lock(places_updating(open));
    Error e = resolver_begin(open, &resource);
    if (e == OK) {
        for (const DbChange *c = changes; c->action && e == OK; c++)
            e = database_check_module_change(resource, c);
        if (e == OK)
            e = resource->update(resource, changes);
        if (e == OK)
            subscriptions_tell(resource, changes);
        resolver_end(open);
    }
    unlock(places_updating(open));
    return e;
}

/* With the lock. All that needs memory comes before the update, which can't be taken back. */
static Error save(OpenResource *open, Draft *d, int *bad_line)
{
    DbChange *changes;
    Error e = find_changes(d, &changes, bad_line);
    char *saved = e == OK ? copy_text(d->text ? d->text : "", d->size) : NULL;

    if (e == OK && !saved)
        e = ERROR_NO_MEMORY;
    if (e == OK && changes)
        e = update(open, changes);
    db_changes_free(changes);
    if (e != OK) {
        mem_free(saved);
        return e;
    }
    mem_free(d->original);
    d->original = saved;
    d->original_size = d->size;
    d->written = false;
    return OK;
}

/* Before the text is looked at, since that would be another error. */
static Error check_device(OpenResource *open)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e == OK)
        resolver_end(open);
    return e;
}

Error draft_save(OpenResource *open, Draft *d, int *bad_line)
{
    Error e = OK;

    *bad_line = 0;
    lock(&d->lock);
    if (d->written) {
        e = check_device(open);
        if (e == OK)
            e = save(open, d, bad_line);
    }
    unlock(&d->lock);
    return e;
}
