#include "screen/first-mode.h"

#define COLORS 256
#define MOST_MODES 16

/* width << 16 | height, or 0: nobody chose. Atomic, and not under screen_lock, as kshell reads it too. */
static atomic_uint chosen;

void screen_keep_mode(uint16_t width, uint16_t height)
{
    atomic_store(&chosen, (unsigned)width << 16 | height);
}

/* What the monitor says of a size; one that isn't in the list is refused. */
static MonitorAnswer answer_to(const GraphicsMode *modes, unsigned count, unsigned width, unsigned height)
{
    for (unsigned i = 0; i < count; i++)
        if (modes[i].width == width && modes[i].height == height && modes[i].colors == COLORS)
            return modes[i].monitor;
    return MONITOR_REFUSES;
}

bool screen_accepts_wide(const GraphicsMode *modes, unsigned count)
{
    return answer_to(modes, count, 960, 540) == MONITOR_ACCEPTS;
}

static Error set_size(Device *d, unsigned width, unsigned height)
{
    Framebuffer unused;

    return graphics_set_mode(d, (uint16_t)width, (uint16_t)height, COLORS, 1, &unused);
}

Error screen_set_first_mode(Device *d)
{
    const unsigned size = atomic_load(&chosen), width = size >> 16, height = size & 0xffff;
    GraphicsMode modes[MOST_MODES];
    unsigned count = 0;

    if (graphics_modes(d, modes, MOST_MODES, &count) != OK)
        count = 0;
    if (count > MOST_MODES)
        count = MOST_MODES;
    if (size && answer_to(modes, count, width, height) != MONITOR_REFUSES && set_size(d, width, height) == OK)
        return OK;
    if (screen_accepts_wide(modes, count) && set_size(d, 960, 540) == OK)
        return OK;
    return set_size(d, 800, 600);
}
