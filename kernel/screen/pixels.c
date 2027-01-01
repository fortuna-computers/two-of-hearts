#include "screen/pixels.h"

#include <string.h>

#include "screen/frames.h"

#define PICTURES 2

static DriverBlock *pictures[PICTURES]; /* NULL: no mode, no framebuffer, no memory, or only one picture */
static bool no_framebuffer; /* in the mode that the screen has */
static unsigned generation;

static unsigned shown;  /* the picture that the driver was last told to show */
static unsigned wanted; /* the one that was last asked for. Another than `shown` only while it can't be told */
static unsigned holds;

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

/* What was written shows by itself. Of a picture it says to show this one. */
static Error flush(Resource *resource)
{
    const DriverBlock *b = (const DriverBlock *)resource;
    Error e = OK;

    lock(&screen_lock);
    if (b->replaced)
        e = ERROR_GONE;
    for (unsigned i = 0; i < PICTURES && e == OK; i++)
        if (pictures[i] == b) {
            wanted = i;
            e = screen_show_wanted();
            break;
        }
    unlock(&screen_lock);
    return e;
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

/* ---- The pictures ---- */

void pixels_lose(void)
{
    generation++;
    wanted = 0;
    for (unsigned i = 0; i < PICTURES; i++) {
        DriverBlock *old = pictures[i];

        pictures[i] = NULL;
        if (!old)
            continue;
        old->replaced = true;
        if (!old->used)
            mem_free(old);
    }
}

/* second is NULL with one picture. */
static Error replace(uint8_t *first, uint8_t *second, size_t size)
{
    uint8_t *const bytes[PICTURES] = { first, second };

    pixels_lose();
    for (unsigned i = 0; i < PICTURES && bytes[i]; i++) {
        DriverBlock *new = mem_alloc(sizeof *new);

        if (!new) {
            pixels_lose();
            return ERROR_NO_MEMORY;
        }
        *new = (DriverBlock){ 0 };
        driver_block_set(new, bytes[i], size);
        pictures[i] = new;
    }
    return OK;
}

static bool is_same(const DriverBlock *picture, const uint8_t *bytes, size_t size)
{
    return bytes ? picture && picture->bytes == bytes && picture->size == size : !picture;
}

Error pixels_set(const GraphicsMode *mode, unsigned count, const Framebuffer *framebuffer, bool lost, bool *changed)
{
    const size_t size = (size_t)mode->width * mode->height;
    uint8_t *const first = framebuffer->pixels, *const second = count == 2 ? framebuffer->second : NULL;

    /* Programs are promised lines one right after the other, so a driver with gaps has nothing for them. */
    no_framebuffer = !first || framebuffer->bytes_per_line != mode->width;
    *changed = lost || (no_framebuffer ? pictures[0] != NULL
                                       : !is_same(pictures[0], first, size) || !is_same(pictures[1], second, size));
    if (!*changed)
        return OK;
    shown = 0; /* it is another mode, or the same one set again */
    if (!no_framebuffer)
        return replace(first, second, size);
    pixels_lose();
    return OK;
}

Error pixels_renew(void)
{
    return pictures[0] ? replace(pictures[0]->bytes, pictures[1] ? pictures[1]->bytes : NULL, pictures[0]->size) : OK;
}

bool pixels_exist(void)
{
    return !no_framebuffer;
}

bool pixels_second_exists(void)
{
    return pictures[1];
}

static Error open_picture(DriverBlock *picture, Resource **resource)
{
    if (!picture)
        return ERROR_GONE;
    picture->used = true;
    *resource = &picture->resource;
    return OK;
}

Error pixels_open(Resource **resource)
{
    return open_picture(pictures[0], resource);
}

Error pixels_open_second(Resource **resource)
{
    return open_picture(pictures[1], resource);
}

uint64_t pixels_size(void)
{
    return pictures[0] ? pictures[0]->size : 0;
}

unsigned pixels_generation(void)
{
    return generation;
}

/* ---- Which one shows ---- */

Error pixels_swap(Device *d)
{
    if (holds || wanted == shown)
        return OK;
    Error e = graphics_show_picture(d, wanted);
    if (e == OK) {
        shown = wanted;
        screen_state.swaps++;
        frames_forget();
    } else if (e != ERROR_GONE) {
        wanted = shown; /* or frames would be silent for ever */
    }
    return e;
}

bool pixels_swap_waits(void)
{
    return wanted != shown;
}

const uint8_t *pixels_hold(void)
{
    holds++;
    return pictures[shown] ? pictures[shown]->bytes : NULL;
}

void pixels_release(void)
{
    holds--;
}
