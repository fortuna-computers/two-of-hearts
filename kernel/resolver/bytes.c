#include "resolver/bytes.h"

#include "kernel.h"
#include "resolver/places.h"
#include "resolver/waits.h"

Error bytes_read(OpenResource *open, uint64_t position, void *to, size_t size, size_t *got)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    *got = 0;
    if (e != OK)
        return e;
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

static Error write_with_turn(Resource *resource, uint64_t *position, const void *from, size_t size,
                             size_t *written)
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
    e = resource->write_at(resource, at, from, size, written);
    if (*written > size || (e == OK && *written < size))
        kernel_crash("bytes_write: the module said %s, and took %zu bytes of %zu", error_text(e),
                     *written, size);
    *position = at + *written;
    return e;
}

Error bytes_write(OpenResource *open, uint64_t *position, const void *from, size_t size,
                  size_t *written)
{
    Resource *resource;
    Error e = begin_change(open, &resource);

    *written = 0;
    if (e != OK)
        return e;
    e = write_with_turn(resource, position, from, size, written);
    end_change(open);
    return e;
}

Error bytes_resize(OpenResource *open, uint64_t size)
{
    Resource *resource;
    Error e = begin_change(open, &resource);

    if (e != OK)
        return e;
    e = resource->resize ? resource->resize(resource, size) : ERROR_NOT_SUPPORTED;
    end_change(open);
    return e;
}

/* ---- The rest ---- */

Error bytes_size(OpenResource *open, uint64_t *size)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    e = resource->size ? resource->size(resource, size) : ERROR_NOT_SUPPORTED;
    resolver_end(open);
    return e;
}

Error bytes_flush(OpenResource *open)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    e = resource->flush ? resource->flush(resource) : OK;
    resolver_end(open);
    return e;
}
