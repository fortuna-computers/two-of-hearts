/* The mode of a screen that has none. For the module screen, and for kshell, which may find such a screen first.
 * Full description: doc/internals/screen.md */
#ifndef SCREEN_FIRST_MODE_H
#define SCREEN_FIRST_MODE_H

#include "devices/graphics.h"

/* 960x540 if the monitor accepts it; otherwise, or if that fails, 800x600. Its picture is black. */
Error screen_set_first_mode(Device *d);

/* Whether it is 960x540 on a screen with these modes. */
bool screen_accepts_wide(const GraphicsMode *modes, unsigned count);

#endif
