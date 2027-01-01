/* The mode of a screen that has none. For the module screen, and for kshell, which may find such a screen first.
 * Full description: doc/internals/screen.md */
#ifndef SCREEN_FIRST_MODE_H
#define SCREEN_FIRST_MODE_H

#include "devices/graphics.h"

/* The size that somebody chose since the computer started, with as many pictures, unless the monitor refuses it.
 * Otherwise, or if that fails, 960x540 if the monitor accepts it, and else, or if that fails, 800x600, with one picture.
 * All is black. */
Error screen_set_first_mode(Device *d);

/* From now on that is the size chosen, with 1 picture or 2. */
void screen_keep_mode(uint16_t width, uint16_t height, unsigned pictures);

/* Whether it is 960x540 on a screen with these modes, if nobody chose another. */
bool screen_accepts_wide(const GraphicsMode *modes, unsigned count);

#endif
