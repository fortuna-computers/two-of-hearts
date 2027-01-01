#include "screen/first-mode.h"

#define COLORS 256
#define MOST_MODES 16

bool screen_accepts_wide(const GraphicsMode *modes, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        if (modes[i].width == 960 && modes[i].height == 540 && modes[i].colors == COLORS)
            return modes[i].monitor == MONITOR_ACCEPTS;
    return false;
}

Error screen_set_first_mode(Device *d)
{
    GraphicsMode modes[MOST_MODES];
    unsigned count = 0;
    Framebuffer unused;

    if (graphics_modes(d, modes, MOST_MODES, &count) != OK)
        count = 0;
    if (screen_accepts_wide(modes, count < MOST_MODES ? count : MOST_MODES) &&
        graphics_set_mode(d, 960, 540, COLORS, 1, &unused) == OK)
        return OK;
    return graphics_set_mode(d, 800, 600, COLORS, 1, &unused);
}
