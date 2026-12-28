/* The driver sd: the microSD card in the Nano's slot.
 * Full description: doc/internals/nano.md "The microSD card" */
#ifndef SD_H
#define SD_H

#include <stdbool.h>

#include "devices/disk.h"

extern DiskDriver sd_driver;

/* Once, before drivers_start. */
void sd_init(void);

/* For sd.c only: the slot is open, so the controller and the pins are set up. */
extern bool sd_slot_open;

/* The driver's crash calls (devices/disk.h), in sd-crash.c. */
Error sd_crash_read(uint64_t sector, uint32_t count, void *to);
Error sd_crash_write(uint64_t sector, uint32_t count, const void *from);

#endif
