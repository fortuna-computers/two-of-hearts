/* What a monitor says about the two modes of the Nano's graphics, from the first block of its
 * EDID. It knows nothing of the bus: the driver reads the block. */
#ifndef SHARED_EDID_H
#define SHARED_EDID_H

#include "devices/graphics.h"

#define EDID_SIZE 128 /* the first block; the others aren't needed */

typedef struct {
    MonitorAnswer wide;     /* 960x540 */
    MonitorAnswer normal;   /* 800x600 */
    uint16_t width, height; /* the preferred size, or 0: not given */
} MonitorSays;

/* block NULL: the monitor didn't answer. False, with both answers unknown, if there is no block or
 * it is damaged. */
bool edid_read(const uint8_t *block, MonitorSays *out);

#endif
