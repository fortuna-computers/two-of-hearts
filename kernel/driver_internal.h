/* Shared by driver.c and device.c only. */
#ifndef DRIVER_INTERNAL_H
#define DRIVER_INTERNAL_H

#include "driver.h"
#include "part_internal.h"
#include "platform.h"

bool drivers_started(void);

/* With parts_lock held. */
void driver_call_ended(Driver *driver);

void devices_remove_all(Driver *driver, bool restarting);

#endif
