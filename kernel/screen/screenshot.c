#include "screen/screenshot.h"

#include <string.h>

#include "resolver/mapping.h"
#include "screen/pixels.h"

/* At full speed the processor would leave the Nano's video too little of the PSRAM, and the picture would shift: so a
 * piece of this size, and then a rest, as in platform/nano/graphics.c. */
#define PIECE_BYTES 8192
#define REST_MS 1

/* One for each open. The copy is made at its first use and not in the open, which would hold back every other open and
 * close in /dev/screen for as long (Place.turn in resolver/places.c). */
typedef struct {
    Resource resource; /* first */
    unsigned generation; /* of the pictures, at the open */
    size_t picture_size, size;
    uint8_t *bytes; /* the picture, and then the palette */
    Lock taking;    /* before screen_lock. Covers the next two, and is held during the copy, for which others wait */
    bool taken;
    Error result;
} Screenshot;

/* A wake-up that comes meanwhile isn't for this: whoever reads may be about to wait for something. */
static void rest(bool *woken)
{
    while (thread_sleep(REST_MS))
        *woken = true;
}

static void copy_slowly(uint8_t *to, const uint8_t *from, size_t size)
{
    bool woken = false;

    for (size_t done = 0; done < size; done += PIECE_BYTES) {
        memcpy(to + done, from + done, size - done < PIECE_BYTES ? size - done : PIECE_BYTES);
        rest(&woken);
    }
    if (woken)
        thread_wake(thread_self());
}

/* The pictures don't swap meanwhile, so a program that waits for its frames doesn't draw in this one. ERROR_GONE: there are
 * other pictures than at the open. */
static Error take(Screenshot *s)
{
    lock(&screen_lock);
    if (s->generation != pixels_generation()) {
        unlock(&screen_lock);
        return ERROR_GONE;
    }
    const uint8_t *picture = pixels_hold();
    unlock(&screen_lock);

    copy_slowly(s->bytes, picture, s->picture_size); /* the memory is there for ever (graphics.h) */

    lock(&screen_lock);
    if (s->size > s->picture_size)
        memcpy(s->bytes + s->picture_size, palette_bytes(), s->size - s->picture_size);
    Error e = s->generation == pixels_generation() ? OK : ERROR_GONE;
    if (e == OK)
        screen_state.screenshots++;
    pixels_release();
    screen_show_wanted(); /* a fault is in the log, and not of this call */
    unlock(&screen_lock);
    return e;
}

static Error take_once(Screenshot *s)
{
    lock(&s->taking);
    if (!s->taken) {
        s->result = take(s);
        s->taken = true;
    }
    Error e = s->result;
    unlock(&s->taking);
    return e;
}

static Error read_at(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    Screenshot *s = (Screenshot *)resource;
    Error e = take_once(s);

    *got = 0;
    if (e == OK && position < s->size) {
        size_t left = s->size - (size_t)position;

        *got = size < left ? size : left;
        memcpy(to, s->bytes + position, *got);
    }
    return e;
}

static Error map(Resource *resource, void **memory)
{
    Screenshot *s = (Screenshot *)resource;
    Error e = take_once(s);

    if (e == OK)
        *memory = s->bytes;
    return e;
}

static Error get_size(Resource *resource, uint64_t *size)
{
    *size = ((Screenshot *)resource)->size; /* it never changes */
    return OK;
}

static void close_screenshot(Resource *resource)
{
    Screenshot *s = (Screenshot *)resource;

    mem_free(s->bytes);
    mem_free(s);
}

Error screenshot_open(Resource **resource)
{
    const size_t picture_size = (size_t)pixels_size();

    if (!picture_size)
        return ERROR_GONE;
    Screenshot *s = mem_alloc(sizeof *s);
    uint8_t *bytes = mapping_memory((size_t)screenshot_size());
    if (!s || !bytes) {
        mem_free(bytes);
        mem_free(s);
        return ERROR_NO_MEMORY;
    }
    *s = (Screenshot){
        .resource = { .type = RESOURCE_BLOCK, .read_at = read_at, .size = get_size, .map = map,
                      .close = close_screenshot },
        .generation = pixels_generation(),
        .picture_size = picture_size,
        .size = (size_t)screenshot_size(),
        .bytes = bytes,
    };
    lock_init(&s->taking);
    *resource = &s->resource;
    return OK;
}

uint64_t screenshot_size(void)
{
    return pixels_size() + (palette_exists() ? palette_size() : 0);
}
