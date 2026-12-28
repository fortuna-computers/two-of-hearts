/* The files of /tmp, in memory: they last until the computer restarts.
 * Full description: doc/internals/ramdisk.md */
#ifndef RAMDISK_H
#define RAMDISK_H

#include <stdint.h>

/* Registers /tmp, empty, and the part "ramdisk". Before drivers_start. */
void ramdisk_init(void);

/* How many bytes still fit. */
uint64_t ramdisk_free(void);

#endif
