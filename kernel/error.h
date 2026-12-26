/* The errors of drivers and modules.
 * Full description: doc/internals/drivers.md */
#ifndef ERROR_H
#define ERROR_H

/* The only list of errors: each device type adds its own here. */
typedef enum {
    OK,
    ERROR_BAD_REQUEST,   /* the caller's mistake, such as a value out of range */
    ERROR_NOT_SUPPORTED, /* this driver or device can't do it */
    ERROR_NO_MEMORY,
    ERROR_GONE,              /* the device or its driver isn't there now */
    ERROR_NO_ANSWER,         /* the hardware doesn't answer: the driver should be restarted */
    ERROR_DISK_DAMAGED,      /* the disk answers, but can't read or write that sector */
    ERROR_NETWORK_TRY_LATER, /* nothing can be sent or received now; an event tells when */
    ERROR_NETWORK_PORT_IN_USE,
    ERROR_NETWORK_REFUSED,
    ERROR_NETWORK_NOT_FOUND, /* no such name */
    ERROR_NETWORK_UNREACHABLE,
    ERROR_NETWORK_CONNECTION_LOST,
    ERROR_WIFI_WRONG_PASSWORD,
    ERROR_WIFI_NOT_IN_RANGE,
    ERROR_BLUETOOTH_NOT_PAIRED,
    ERROR_NVRAM_NO_VALUE,
    ERROR_NVRAM_FULL,
    ERROR_I2C_NOBODY, /* no chip at that address; the bus itself works */
} Error;

/* Such as "not answering". */
const char *error_text(Error e);

#endif
