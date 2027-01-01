#include "screen/frames.h"

#include "resolver.h"
#include "screen/pixels.h"

/* Changed by frame_event, which can't take a lock. */
static atomic_uint frame;
static _Atomic(Device *) source;
static atomic_bool is_open;

static unsigned told; /* the last frame that frames_tell saw. Only of the thread `screen` */

/* With screen_lock. */
static unsigned ignored_until;
static unsigned newest_open; /* the frame at the last open: where a reader that never read begins */

/* Also once the count has started again from 0, after 2 years. */
static bool is_after(unsigned one, unsigned other)
{
    return (int)(one - other) > 0;
}

void frames_come_from(Device *d)
{
    atomic_store(&source, d);
}

bool frames_count(Device *d)
{
    if (atomic_load(&source) != d)
        return false;
    atomic_fetch_add(&frame, 1);
    return atomic_load(&is_open);
}

void frames_forget(void)
{
    ignored_until = atomic_load(&frame);
}

/* position: the last frame that this reader got, or 0. */
static Error read_frame(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got, char *sender)
{
    (void)resource;
    (void)sender;
    lock(&screen_lock);
    const unsigned now = atomic_load(&frame), last = *position ? (unsigned)*position : newest_open;
    const bool ready = !pixels_swap_waits() && is_after(now, last) && is_after(now, ignored_until);
    unlock(&screen_lock);
    if (!ready)
        return ERROR_NOTHING_NOW;
    if (to) {
        *position = now;
        if (size > 0) {
            *(uint8_t *)to = 1;
            *got = 1;
        }
    }
    return OK;
}

static void close_frames(Resource *resource)
{
    (void)resource;
    atomic_store(&is_open, false);
}

static Resource frames = { .type = RESOURCE_STREAM, .read = read_frame, .close = close_frames };

bool frames_tell(void)
{
    const unsigned now = atomic_load(&frame);

    if (now == told)
        return false;
    told = now;
    resolver_ready(&frames);
    return true;
}

Error frames_open(Resource **resource)
{
    atomic_store(&is_open, true);
    newest_open = atomic_load(&frame);
    *resource = &frames;
    return OK;
}
