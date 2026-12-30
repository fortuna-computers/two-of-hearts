/* I2C buses.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_I2C_H
#define DEVICES_I2C_H

#include "driver.h"

enum { I2C_SIZE_MAX = 4096 };

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*exchange)(Device *, uint8_t address, const void *out, size_t out_size, void *in,
                      size_t in_size);
    const uint8_t *own_chips; /* the addresses that other drivers use, which programs only read; 0
                               * ends. Or NULL */
} I2cDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common; /* no events of its own */
} I2cEvents;

/* ---- Calls: from the module to the driver ---- */

/* One exchange with the chip at `address` (7 bits, without the read/write bit): sends
 * `out_size` bytes, then receives `in_size`, without letting anyone in between. A size of 0
 * leaves that half out; with both 0, it only asks whether someone is there.
 * ERROR_I2C_NOBODY if no chip answers at this address, or if it refuses a byte. */
static inline Error i2c_exchange(Device *d, uint8_t address, const void *out, size_t out_size,
                                 void *in, size_t in_size)
{
    return DEVICE_CALL(I2cDriver, d, exchange, (d, address, out, out_size, in, in_size));
}

/* Is the chip at `address` one of the kernel's? Then programs may only read it. */
static inline bool i2c_is_own_chip(const Device *d, uint8_t address)
{
    const uint8_t *own = ((const I2cDriver *)d->driver)->own_chips;

    while (own && *own && *own != address)
        own++;
    return own && *own;
}

#endif
