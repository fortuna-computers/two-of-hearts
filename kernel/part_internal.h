/* Shared by part.c, driver.c and device.c only. */
#ifndef PART_INTERNAL_H
#define PART_INTERNAL_H

#include "part.h"
#include "platform.h"

/* Covers the list of parts, their statuses and counts, and the drivers' list, states and devices.
 * Never held while calling a driver or a module. */
extern Lock parts_lock;

void parts_init(void);

/* The rest with parts_lock held. */
void part_count_error_locked(Part *part, Error e);
void part_add_driver_locked(Part *part);

/* From now on the list never changes. */
void parts_close_locked(void);

#endif
