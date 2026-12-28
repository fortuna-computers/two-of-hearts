/* Shared by driver.c and device.c only. */
#ifndef DRIVER_INTERNAL_H
#define DRIVER_INTERNAL_H

#include "driver.h"
#include "part_internal.h"
#include "platform.h"

bool drivers_started(void);

/* A kernel crash in the thread "drivers", which would wait for itself. */
void check_other_thread(const char *call);

/* Wakes the thread "drivers", which must have started. */
void drivers_wake(void);

/* Makes `events` (or NULL) hear of all devices of a type, and returns when done. */
void drivers_give(const char *type, DeviceEvents *events);

/* Only who hears of the type. With parts_lock held. */
void type_set_events(const char *type, DeviceEvents *events);

/* With parts_lock held. */
void driver_call_ended(Driver *driver);

/* In the thread "drivers": moves the driver's devices to `events`. */
void devices_give(Driver *driver, DeviceEvents *events);

void devices_remove_all(Driver *driver, bool restarting);

#endif
