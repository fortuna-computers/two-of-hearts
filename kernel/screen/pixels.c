#include "screen/pixels.h"

#include <string.h>

static DriverBlock *picture;  /* NULL: no mode, no framebuffer, or no memory */
static bool no_framebuffer; /* in the mode that the screen has */

/* ---- The functions of the resource ---- */

/* What a call needs, taken with the lock. The copy comes after it: a long one holds nobody, and who still has a picture
 * that was replaced in the middle of it does no harm but to the new picture. */
static Error look(Resource *resource, uint8_t **bytes, size_t *size)
{
    const DriverBlock *b = (const DriverBlock *)resource;

    lock(&screen_lock);
    Error e = b->replaced ? ERROR_GONE : OK;
    *bytes = b->bytes;
    *size = b->size;
    unlock(&screen_lock);
    return e;
}

static Error read_at(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    uint8_t *bytes;
    size_t all;
    Error e = look(resource, &bytes, &all);

    *got = 0;
    if (e == OK && position < all) {
        size_t left = all - (size_t)position;

        *got = size < left ? size : left;
        memcpy(to, bytes + position, *got);
    }
    return e;
}

static Error write_at(Resource *resource, uint64_t position, const void *from, size_t size, size_t *written)
{
    uint8_t *bytes;
    size_t all;
    Error e = look(resource, &bytes, &all);

    *written = 0;
    if (e != OK)
        return e;
    if (position > all || size > all - position)
        return ERROR_BAD_REQUEST;
    memcpy(bytes + position, from, size);
    *written = size;
    return OK;
}

static Error get_size(Resource *resource, uint64_t *size)
{
    uint8_t *bytes;
    size_t all;
    Error e = look(resource, &bytes, &all);

    *size = all;
    return e;
}

static Error flush(Resource *resource) /* all shows by itself */
{
    uint8_t *bytes;
    size_t all;

    return look(resource, &bytes, &all);
}

static Error map(Resource *resource, void **memory)
{
    uint8_t *bytes;
    size_t all;
    Error e = look(resource, &bytes, &all);

    if (e == OK)
        *memory = bytes;
    return e;
}

static void close_block(Resource *resource)
{
    DriverBlock *b = (DriverBlock *)resource;

    lock(&screen_lock);
    b->used = false;
    if (b->replaced)
        mem_free(b);
    unlock(&screen_lock);
}

void driver_block_set(DriverBlock *block, void *bytes, size_t size)
{
    block->resource = (Resource){ .type = RESOURCE_BLOCK, .read_at = read_at, .write_at = write_at, .size = get_size,
                                  .flush = flush, .map = map, .close = close_block };
    block->bytes = bytes;
    block->size = size;
}

/* ---- The picture ---- */

void pixels_lose(void)
{
    DriverBlock *old = picture;

    picture = NULL;
    if (!old)
        return;
    old->replaced = true;
    if (!old->used)
        mem_free(old);
}

static Error replace(uint8_t *bytes, size_t size)
{
    DriverBlock *new = mem_alloc(sizeof *new);

    pixels_lose();
    if (!new)
        return ERROR_NO_MEMORY;
    *new = (DriverBlock){ 0 };
    driver_block_set(new, bytes, size);
    picture = new;
    return OK;
}

Error pixels_set(const GraphicsMode *mode, const Framebuffer *framebuffer, bool lost, bool *changed)
{
    const size_t size = (size_t)mode->width * mode->height;

    /* Programs are promised lines one right after the other, so a driver with gaps has nothing for them. */
    no_framebuffer = !framebuffer->pixels || framebuffer->bytes_per_line != mode->width;
    if (no_framebuffer) {
        *changed = lost || picture;
        pixels_lose();
        return OK;
    }
    *changed = lost || !picture || picture->bytes != framebuffer->pixels || picture->size != size;
    return *changed ? replace(framebuffer->pixels, size) : OK;
}

Error pixels_renew(void)
{
    return picture ? replace(picture->bytes, picture->size) : OK;
}

bool pixels_exist(void)
{
    return !no_framebuffer;
}

Error pixels_open(Resource **resource)
{
    if (!picture)
        return ERROR_GONE;
    picture->used = true;
    *resource = &picture->resource;
    return OK;
}

uint64_t pixels_size(void)
{
    return picture ? picture->size : 0;
}
