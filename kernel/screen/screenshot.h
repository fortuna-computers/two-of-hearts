/* /dev/screen/screenshot: a copy of the picture that shows, and of its colors, for each open.
 * Full description: doc/internals/screen.md */
#ifndef SCREEN_SCREENSHOT_H
#define SCREEN_SCREENSHOT_H

#include "screen/screen.h"

/* For the folder. With screen_lock. */
Error screenshot_open(Resource **resource);
uint64_t screenshot_size(void);

#endif
