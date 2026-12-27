/* The files of /rom, which can only be read: they come in an image, made by scripts/make-rom.py.
 * Full description: doc/internals/rom.md */
#ifndef ROM_H
#define ROM_H

#include "volume.h"

/* Reads the image's table and registers the part "rom". Before drivers_start. Without a good
 * image the part has failed, and the calls of its volume give ERROR_GONE. */
void rom_init(void);

/* Always the same one: /rom is never unmounted. */
Volume *rom_volume(void);

#endif
