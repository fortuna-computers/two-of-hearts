#include "resolver/bytes.h"

#include "kernel.h"
#include "resolver/mapping.h"
#include "resolver/places.h"
#include "resolver/waits.h"

#define CLOSE_MS 1 /* between two looks at the turn, for who can't give up */

/* ---- Opening and closing ---- */

Error bytes_find(const char *path, unsigned how, OpenResource **open)
{
    if ((how & OPEN_EMPTY) && !(how & OPEN_WRITE))
        return ERROR_BAD_REQUEST;
    return resolver_open(path, how & ~(unsigned)OPEN_EMPTY, open);
}

static Error get_type(OpenResource *open, ResourceType *type)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    *type = resource->type;
    resolver_end(open);
    return OK;
}

/* Under one lock, or a db_open could come between the look and the count. */
static void join_to_write(OpenResource *open, bool *has_database)
{
    lock(places_updating(open));
    *has_database = *places_database(open);
    if (*has_database)
        file_database_hold(open);
    else
        ++*places_writers(open);
    unlock(places_updating(open));
}

Error bytes_open(OpenResource *open, unsigned how, Draft **draft)
{
    bool has_database;
    ResourceType type;
    Error e = get_type(open, &type);

    *draft = NULL;
    if (e != OK)
        return e;
    if (type == RESOURCE_DATABASE)
        return draft_open(open, how, draft);
    if (!(how & OPEN_WRITE))
        return OK;
    join_to_write(open, &has_database);
    if (has_database) {
        e = draft_open(open, how, draft);
        if (e != OK)
            file_database_leave(open);
        return e;
    }
    if (type == RESOURCE_FILE && (how & OPEN_EMPTY) && !(how & OPEN_NEW))
        e = bytes_resize(open, NULL, 0);
    if (e != OK)
        bytes_close(open, how, NULL);
    return e;
}

void bytes_close(OpenResource *open, unsigned how, Draft *draft)
{
    if (draft) {
        draft_free(draft);
        file_database_leave(open);
    } else if (how & OPEN_WRITE) {
        lock(places_updating(open));
        --*places_writers(open);
        unlock(places_updating(open));
    }
}

/* ---- Reading ---- */

Error bytes_read(OpenResource *open, Draft *draft, uint64_t position, void *to, size_t size,
                 size_t *got)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    *got = 0;
    if (e != OK)
        return e;
    if (draft)
        draft_read(draft, position, to, size, got);
    else if (!mapping_read(places_mapping(open), position, to, size, got))
        e = resource->read_at ? resource->read_at(resource, position, to, size, got)
                              : ERROR_NOT_SUPPORTED;
    if (*got > size)
        kernel_crash("bytes_read: the module gave %zu bytes of %zu", *got, size);
    resolver_end(open);
    return e;
}

/* ---- Changing ---- */

/* resolver_begin, with the turn. There is no limit: who has the turn never waits for an event. */
static Error begin_change(OpenResource *open, Resource **resource)
{
    bool *turn = &places_turns(open)->writing;
    WaitItem item = { 0 }; /* without the resource: the end of the turn always comes */
    Waiter waiter;
    Error e;

    waits_begin(&waiter, &item, 1, FOREVER);
    waiter.steady = true; /* a change of a file is never left half done */
    do {
        e = resolver_begin(open, resource);
        if (e == OK && !turn_take(turn, &waiter, 0)) {
            resolver_end(open);
            e = ERROR_NOTHING_NOW;
        }
    } while (e == ERROR_NOTHING_NOW && (e = waits_sleep(&waiter)) == OK);
    waits_end(&waiter);
    return e;
}

static void end_change(OpenResource *open)
{
    turn_end(&places_turns(open)->writing);
    resolver_end(open);
}

static Error write_with_turn(Mapping *mapping, Resource *resource, uint64_t *position,
                             const void *from, size_t size, size_t *written)
{
    uint64_t at = *position;
    Error e = OK;

    if (!resource->write_at || (at == AT_END && !resource->size))
        return ERROR_NOT_SUPPORTED;
    if (at == AT_END)
        e = resource->size(resource, &at);
    if (e != OK)
        return e;
    if (size >= AT_END - at) /* no place may be AT_END itself */
        return ERROR_FILE_TOO_BIG;
    if (size > 0 && at + size > mapping->size && mapping_forbids_size(mapping, at + size))
        return ERROR_BLOCK_MAPPED;
    if (mapping_write(mapping, at, from, size))
        *written = size;
    else
        e = resource->write_at(resource, at, from, size, written);
    if (*written > size || (e == OK && *written < size))
        kernel_crash("bytes_write: the module said %s, and took %zu bytes of %zu", error_text(e),
                     *written, size);
    *position = at + *written;
    return e;
}

Error bytes_write(OpenResource *open, Draft *draft, uint64_t *position, const void *from, size_t size,
                  size_t *written)
{
    Resource *resource;
    Error e = draft ? resolver_begin(open, &resource) : begin_change(open, &resource);

    *written = 0;
    if (e != OK)
        return e;
    if (draft) {
        e = draft_write(draft, position, from, size, written);
        resolver_end(open);
        return e;
    }
    e = write_with_turn(places_mapping(open), resource, position, from, size, written);
    end_change(open);
    return e;
}

Error bytes_resize(OpenResource *open, Draft *draft, uint64_t size)
{
    Resource *resource;
    Error e = draft ? resolver_begin(open, &resource) : begin_change(open, &resource);

    if (e != OK)
        return e;
    if (draft) {
        e = draft_resize(draft, size);
        resolver_end(open);
        return e;
    }
    if (!resource->resize)
        e = ERROR_NOT_SUPPORTED;
    else if (mapping_forbids_size(places_mapping(open), size))
        e = ERROR_BLOCK_MAPPED;
    else
        e = resource->resize(resource, size);
    end_change(open);
    return e;
}

/* ---- The rest ---- */

Error bytes_size(OpenResource *open, Draft *draft, uint64_t *size)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    if (draft)
        *size = draft_size(draft);
    else
        e = resource->size ? resource->size(resource, size) : ERROR_NOT_SUPPORTED;
    resolver_end(open);
    return e;
}

Error resource_info(OpenResource *open, Draft *draft, Details *details)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    *details = (Details){ 0 };
    if (e != OK)
        return e;
    if (resource->details) {
        e = resource->details(resource, details);
    } else {
        details->type = resource->type;
        if (resource->size && !draft)
            e = resource->size(resource, &details->size);
    }
    if (draft)
        details->size = draft_size(draft);
    if (e != OK)
        *details = (Details){ 0 };
    resolver_end(open);
    return e;
}

Error bytes_flush(OpenResource *open, Draft *draft, bool may_write, int *bad_line)
{
    Mapping *mapping = places_mapping(open);
    Resource *resource;
    int line = 0;
    Error e = draft ? draft_save(open, draft, &line) : OK;

    if (bad_line)
        *bad_line = line;
    if (e != OK)
        return e;
    /* Only then with the turn, which a write to a stream can have for long. */
    if (may_write && mapping_has_file(mapping)) {
        e = begin_change(open, &resource);
        if (e != OK)
            return e;
        if (mapping_has_file(mapping)) { /* still */
            e = mapping_save(mapping, resource);
            end_change(open);
            return e;
        }
        end_change(open); /* who closed it saved it */
    }
    e = resolver_begin(open, &resource);
    if (e != OK)
        return e;
    e = resource->flush ? resource->flush(resource) : OK;
    resolver_end(open);
    return e;
}

/* ---- Mapping ---- */

Error bytes_map(OpenResource *open, bool may_write, bool *mapped, void **memory)
{
    Mapping *mapping = places_mapping(open);
    Resource *resource;

    /* Always before the turn, whose owner never takes this lock. */
    lock(places_updating(open));
    Error e = begin_change(open, &resource);
    if (e != OK) {
        unlock(places_updating(open));
        return e;
    }
    if (!*mapped)
        e = *places_database(open) ? ERROR_FILE_OPEN : mapping_join(mapping, resource, may_write);
    if (e == OK) {
        *mapped = true;
        *memory = mapping->memory;
    }
    end_change(open);
    unlock(places_updating(open));
    return e;
}

/* Not as begin_change: also without the device, and if the program is being stopped. */
static void take_turn_to_close(bool *turn)
{
    WaitItem item = { 0 };
    Waiter waiter;

    waits_begin(&waiter, &item, 1, FOREVER);
    while (!turn_take(turn, &waiter, 0))
        thread_sleep(CLOSE_MS);
    waits_end(&waiter);
}

Error bytes_unmap(OpenResource *open)
{
    Mapping *mapping = places_mapping(open);
    bool *turn = &places_turns(open)->writing;
    Resource *resource;
    Error e = OK;

    take_turn_to_close(turn);
    if (mapping_must_save(mapping)) {
        e = resolver_begin(open, &resource);
        if (e == OK) {
            e = mapping_save(mapping, resource);
            resolver_end(open);
        }
    }
    mapping_leave(mapping);
    turn_end(turn);
    return e;
}
