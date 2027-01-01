/* The picture and its colors as programs see them: /dev/screen/pixels0 and /dev/screen/palette, which are the memory of
 * the driver itself. All with screen_lock.
 * Full description: doc/internals/screen.md */
#ifndef SCREEN_PIXELS_H
#define SCREEN_PIXELS_H

#include "screen/screen.h"

/* A block whose bytes are the driver's. They are never freed (graphics.h), so its calls copy without the lock. */
typedef struct {
    Resource resource; /* first */
    bool used;
    bool replaced; /* its calls give ERROR_GONE, and its last user frees it */
    uint8_t *bytes;
    size_t size;
} DriverBlock;

/* Of a block that is all zeros, or that changes its memory before anybody uses it. */
void driver_block_set(DriverBlock *block, void *bytes, size_t size);

/* ---- pixels0 ---- */

/* The picture of this mode, as graphics_current_mode gives both. The one before stays if it is the same memory and size,
 * and not `lost`; otherwise it is replaced. *changed: it was. */
Error pixels_set(const GraphicsMode *mode, const Framebuffer *framebuffer, bool lost, bool *changed);

/* What was drawn is gone, but the mode is the same: as another picture. */
Error pixels_renew(void);

/* There is no mode now, so no picture. */
void pixels_lose(void);

/* For the folder. Before the first screen it exists, and the open is ERROR_GONE. */
bool pixels_exist(void); /* false: this mode has no framebuffer */
Error pixels_open(Resource **resource);
uint64_t pixels_size(void);

/* ---- palette ---- */

/* When a screen with a mode comes. The first time, it gets the system colors. */
Error palette_prepare(Device *d);

bool palette_exists(void); /* false: the driver can't give it */
Error palette_open(Resource **resource);
uint64_t palette_size(void);

#endif
