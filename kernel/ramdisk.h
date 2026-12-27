/* The files of /tmp, in memory: they last until the computer restarts.
 * Full description: doc/internals/ramdisk.md */
#ifndef RAMDISK_H
#define RAMDISK_H

#include "volume.h"

/* Makes the volume "tmp", empty, and registers the part "ramdisk". Before drivers_start. */
void ramdisk_init(void);

/* Always the same one, and always there: /tmp is never unmounted. */
Volume *ramdisk_volume(void);

#endif
