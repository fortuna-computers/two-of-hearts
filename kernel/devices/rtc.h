/* Clocks that go on while the computer is off.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_RTC_H
#define DEVICES_RTC_H

#include "driver.h"

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*read)(Device *, int64_t *utc_us, bool *trusted);
    Error (*set)(Device *, int64_t utc_us);
} RtcDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common; /* no events of its own */
} RtcEvents;

/* ---- Calls: from the module to the driver ---- */

/* Reads the time, in UTC: microseconds since 1970. `trusted` is false if the clock may have
 * lost it, as after a power cut without a battery. Some clocks only count whole seconds. */
static inline Error rtc_read(Device *d, int64_t *utc_us, bool *trusted)
{
    return DEVICE_CALL(RtcDriver, d, read, (d, utc_us, trusted));
}

/* Sets the time. From then on it is trusted. */
static inline Error rtc_set(Device *d, int64_t utc_us)
{
    return DEVICE_CALL(RtcDriver, d, set, (d, utc_us));
}

#endif
