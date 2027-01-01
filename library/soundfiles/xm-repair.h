/* Makes the bytes of an XM safe for libxm, which trusts the lengths in them. Hidden: only inside the library. */
#ifndef XM_REPAIR_H
#define XM_REPAIR_H

#include <stdbool.h>
#include <stdint.h>

/* How many zeros must come after the bytes: libxm reads past the end of a pattern (up to 64 KB) or an instrument that is
 * cut short. */
#define XM_REPAIR_ROOM (65536 + 512)

/* `data` is the whole file of *size bytes, up to XM_REPAIR_MOST, and then the zeros. Changes what libxm would stumble on
 * but can be played; *size can get smaller. False: not an XM, or nothing that can be played. */
#define XM_REPAIR_MOST (8u << 20)
bool xm_repair(uint8_t *data, uint32_t *size);

#endif
