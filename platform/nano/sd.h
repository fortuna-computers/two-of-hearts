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

/* For describe and its crash call: both must say the same of the same card. Uses no lock and
 * allocates nothing. */
void sd_fill_info(DiskInfo *info, uint64_t sectors, unsigned maker, const char *name,
                  uint32_t serial_number);

/* The driver's crash calls (devices/disk.h), in sd-crash.c. */
Error sd_crash_describe(DiskInfo *info);
Error sd_crash_read(uint64_t sector, uint32_t count, void *to);
Error sd_crash_write(uint64_t sector, uint32_t count, const void *from);

#endif
