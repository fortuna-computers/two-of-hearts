/* Shared by driver.c and device.c only. */
#ifndef DRIVER_INTERNAL_H
#define DRIVER_INTERNAL_H

#include "driver.h"
#include "platform.h"

/* Covers the list, the drivers' states and the devices. Never held while calling a driver or a
 * module. */
extern Lock drivers_lock;

bool drivers_started(void);

/* With drivers_lock held. */
void driver_call_ended(Driver *driver);

void devices_remove_all(Driver *driver, bool restarting);

#endif
