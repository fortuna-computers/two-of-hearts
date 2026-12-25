/* Small named values that survive power-off.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_NVRAM_H
#define DEVICES_NVRAM_H

#include "driver.h"

enum { NVRAM_NAME_MAX = 15, NVRAM_VALUE_MAX = 4096 }; /* characters; bytes */

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*get)(Device *, const char *name, void *to, size_t size, size_t *got);
    Error (*set)(Device *, const char *name, const void *from, size_t size);
    Error (*remove)(Device *, const char *name);
} NvramDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common; /* no events of its own */
} NvramEvents;

/* ---- Calls: from the module to the driver ---- */

/* Gets a value. `got` is its real size; if that is more than `size`, nothing is copied and it
 * returns ERROR_BAD_REQUEST. ERROR_NVRAM_NO_VALUE if there is none with this name. */
static inline Error nvram_get(Device *d, const char *name, void *to, size_t size, size_t *got)
{
    return DEVICE_CALL(NvramDriver, d, get, (d, name, to, size, got));
}

/* Saves a value of 1 to NVRAM_VALUE_MAX bytes, replacing the old one. After OK it survives
 * a power cut; a power cut before that leaves the old value or the new one, never a mix.
 * ERROR_NVRAM_FULL. */
static inline Error nvram_set(Device *d, const char *name, const void *from, size_t size)
{
    return DEVICE_CALL(NvramDriver, d, set, (d, name, from, size));
}

/* Removes a value. ERROR_NVRAM_NO_VALUE if there is none. */
static inline Error nvram_remove(Device *d, const char *name)
{
    return DEVICE_CALL(NvramDriver, d, remove, (d, name));
}

#endif
