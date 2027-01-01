/* The pictures and their colors as programs see them: /dev/screen/pixels0, pixels1 and palette, which are the memory of
 * the driver itself. And which of the two pictures shows. All with screen_lock.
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

/* ---- pixels0 and pixels1 ---- */
/* The pictures of this mode, as graphics_current_mode gives all three. Those before stay if they are the same memory and
 * size, and not `lost`; otherwise they are replaced, and the driver shows picture 0. *changed: they were. */
Error pixels_set(const GraphicsMode *mode, unsigned pictures, const Framebuffer *framebuffer, bool lost, bool *changed);

/* What was drawn is gone, but the mode is the same: as other pictures, and number 0 is asked for. */
Error pixels_renew(void);

/* There is no mode now, so no picture. */
void pixels_lose(void);

/* For the folder. Before the first screen pixels0 exists, and the open is ERROR_GONE. */
bool pixels_exist(void); /* false: this mode has no framebuffer */
Error pixels_open(Resource **resource);
bool pixels_second_exists(void);
Error pixels_open_second(Resource **resource);
uint64_t pixels_size(void); /* of each */

/* ---- Which one shows: the one that was last flushed ---- */

/* Tells the driver, unless it knows or there is a hold. After an error the old one goes on; only after ERROR_GONE the
 * other is still asked for. */
Error pixels_swap(Device *d);

/* The driver doesn't show yet what was asked for. */
bool pixels_swap_waits(void);

/* From here to pixels_release the driver isn't told to show another one. Several may hold at once. Afterwards,
 * screen_show_wanted. The picture that shows, or NULL. */
const uint8_t *pixels_hold(void);
void pixels_release(void);

/* Another number each time that the pictures are replaced or lost. */
unsigned pixels_generation(void);

/* ---- palette ---- */

/* When a screen with a mode comes. The first time, it gets the system colors. */
Error palette_prepare(Device *d);

bool palette_exists(void); /* false: the driver can't give it */
Error palette_open(Resource **resource);
uint64_t palette_size(void);
const void *palette_bytes(void); /* NULL: there is none */

#endif
