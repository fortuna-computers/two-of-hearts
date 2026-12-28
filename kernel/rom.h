/* The files of /rom, which can only be read: they come in an image, made by scripts/make-rom.py.
 * Full description: doc/internals/rom.md */
#ifndef ROM_H
#define ROM_H

/* Reads the image's table, and registers /rom and the part "rom". Before drivers_start. Without a
 * good image the part has failed, and opening anything gives ERROR_GONE. */
void rom_init(void);

#endif
