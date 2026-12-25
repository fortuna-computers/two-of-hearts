/* Serial ports: bytes in and out. Full description: doc/internals/drivers.md */
#ifndef DEVICES_SERIAL_H
#define DEVICES_SERIAL_H

#include "driver.h"

typedef enum { PARITY_NONE, PARITY_EVEN, PARITY_ODD } Parity;

typedef struct {
    uint32_t speed;    /* bits per second */
    uint8_t data_bits; /* 5 to 8 */
    Parity parity;
    uint8_t stop_bits; /* 1 or 2 */
} SerialSettings;

typedef struct {
    uint32_t min_speed, max_speed;
    bool fixed; /* the settings can't be changed, as in the emulator */
} SerialInfo;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*describe)(Device *, SerialInfo *, SerialSettings *now);
    Error (*set)(Device *, const SerialSettings *);
    Error (*send)(Device *, const void *from, size_t size);

    /* Not optional. After a kernel crash: without interrupts, locks or memory allocation. The
     * first call starts the port again from zero, with the settings it had. */

    /* Returns when all the bytes were sent. */
    Error (*crash_serial_send)(const void *from, size_t size);
    /* Gets the bytes that have arrived, at most `size`. Never waits: OK with `got` 0 if none. */
    Error (*crash_serial_receive)(void *to, size_t size, size_t *got);
} SerialDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*received_event)(Device *, const void *bytes, size_t size);
    void (*sent_event)(Device *);
    void (*lost_event)(Device *, unsigned bytes);
} SerialEvents;

/* ---- Calls: from the module to the driver ---- */

/* Gets what the port can do, and its present settings. */
static inline Error serial_describe(Device *d, SerialInfo *info, SerialSettings *now)
{
    return DEVICE_CALL(SerialDriver, d, describe, (d, info, now));
}

/* Changes the settings. ERROR_NOT_SUPPORTED if they are fixed or the hardware can't do them.
 * ERROR_BAD_REQUEST while a piece is being sent. On an error, the old settings stay. */
static inline Error serial_set(Device *d, const SerialSettings *settings)
{
    return DEVICE_CALL(SerialDriver, d, set, (d, settings));
}

/* Starts sending a piece, and returns at once. `from` must stay untouched until
 * serial_sent_event. ERROR_BAD_REQUEST while another piece is being sent. */
static inline Error serial_send(Device *d, const void *from, size_t size)
{
    return DEVICE_CALL(SerialDriver, d, send, (d, from, size));
}

/* ---- Events: from the driver to the module, possibly in an interrupt ---- */

/* Bytes arrived. They are only valid during this call: the module copies them. */
static inline void serial_received_event(Device *d, const void *bytes, size_t size)
{
    DEVICE_EVENT(SerialEvents, d, received_event, (d, bytes, size));
}

/* The whole piece has left through the port. Comes exactly once for each piece accepted,
 * unless the device goes away. */
static inline void serial_sent_event(Device *d)
{
    DEVICE_EVENT(SerialEvents, d, sent_event, (d));
}

/* The hardware lost this many bytes, because they weren't fetched in time. Bytes lost for
 * lack of room in the module's queue aren't included: the module counts those. */
static inline void serial_lost_event(Device *d, unsigned bytes)
{
    DEVICE_EVENT(SerialEvents, d, lost_event, (d, bytes));
}

#endif
