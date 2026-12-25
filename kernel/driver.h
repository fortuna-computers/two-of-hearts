/* The part that all drivers share: errors, the drivers' states, their devices, and restarts.
 * kernel/devices/ has the interface of each device type.
 * Full description: doc/internals/drivers.md */
#ifndef DRIVER_H
#define DRIVER_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

typedef enum {
    DEVICE_NONE, /* only used by other drivers; modules never see it */
    DEVICE_SCREEN,
    DEVICE_KEYBOARD,
    DEVICE_MOUSE,
    DEVICE_SOUND,
    DEVICE_DISK,
    DEVICE_SERIAL,
    DEVICE_NETWORK,
    DEVICE_WIFI,
    DEVICE_BLUETOOTH,
    DEVICE_RTC,
    DEVICE_NVRAM,
    DEVICE_I2C,
    DEVICE_TYPES /* how many there are */
} DeviceType;

typedef struct Driver Driver;
typedef struct Device Device;

typedef enum {
    DRIVER_STOPPED,
    DRIVER_STARTING, /* for the first time */
    DRIVER_WORKING,
    DRIVER_RESTARTING,
    DRIVER_FAILED, /* until driver_restart */
} DriverPhase;

typedef struct {
    DriverPhase phase;
    Error error;   /* why it failed */
    Driver *cause; /* the driver below that failed first, or NULL if it was this one */
} DriverStatus;

/* For the common part only (kernel/driver.c). */
typedef struct {
    DriverStatus status;
    bool running;    /* from before start() until stop() returns */
    bool open;       /* its devices accept calls */
    unsigned starts; /* how many times start() was called */
    unsigned calls;  /* in progress */
    Device *devices;
    atomic_bool asked; /* driver_ask_restart was called */
    int asked_step;    /* the next step if it asks again soon; 0 if it never asked */
    uint64_t asked_us; /* when the last restart it asked for ended */
} DriverState;

/* The driver fills in all but state. */
struct Driver {
    const char *name;
    DeviceType type;
    Driver *uses; /* the driver below that it can't work without, or NULL */
    Error (*start)(void);
    void (*stop)(void);
    DriverState state; /* starts as zeros */
};

struct Device {
    Driver *driver;
    char name[48]; /* cut if longer */
    void *driver_data;
    void *module_data; /* the module sets it in its added_event() */
    /* For the common part only: */
    unsigned users; /* the calls in progress, plus one until it is removed */
    bool gone;      /* accepts no more calls */
    Device *next;
};

/* What a kernel module gives to hear about the devices of one type. */
typedef struct {
    DeviceType type;
    void (*added_event)(Device *);
    /* restarting: its driver is being restarted, and will probably announce it again. */
    void (*removed_event)(Device *, bool restarting);
} DeviceEvents;

/* ---- For the platform and the kernel's start ---- */

/* The platform calls it once, after log_init. */
void drivers_init(void);

/* NULL ends the list; a driver comes after the one it uses. Returns when all were tried. */
void drivers_start(Driver *const list[]);

/* Stops them backwards and returns when done. Before drivers_start, that will start nothing. */
void drivers_stop(void);

/* The platform's list, for drivers_start. */
extern Driver *const platform_drivers[];

/* ---- For drivers ---- */

/* The device is ready for calls: the module may use it before this returns. The driver sends
 * its events only afterwards. NULL without memory. From threads only. */
Device *device_add(Driver *driver, const char *name, void *driver_data);

/* The pointer is then invalid for the driver, but a call may still be running on the device:
 * driver_data stays valid until stop(). From threads only. */
void device_remove(Device *d);

/* "My hardware stopped by itself." Returns at once. Also from interrupts. */
void driver_ask_restart(Driver *driver);

/* ---- For kernel modules ---- */

/* Before drivers_start, and only one for each type. */
void events_register(DeviceEvents *events);

/* Goes through the list: NULL gives the first driver, and the last one gives NULL. */
Driver *driver_next(Driver *previous);

void driver_status(Driver *driver, DriverStatus *status);

/* Around every call to a driver that has no device. ERROR_GONE if it isn't working. */
Error driver_begin(Driver *driver);
void driver_end(Driver *driver);

/* The same, around every call to a device. */
Error device_begin(Device *d);
void device_end(Device *d);

/* How far a request has gone in recovering its driver. */
typedef struct {
    Driver *driver;
    unsigned seen; /* the driver's starts, when the request was last tried */
    int step;      /* the next restart: 0 for the driver itself, 1 for the one it uses... */
} Recovery;

/* Before the first try of a request. */
Recovery recovery_begin(Driver *driver);

/* After each try, with its error; true: try again. May restart the driver, and waits for that.
 * Never from added_event() or removed_event(). */
bool driver_retry(Recovery *r, Error e);

/* By hand, also for a failed one. Never from added_event() or removed_event(). */
Error driver_restart(Driver *driver);

/* ---- For the headers of the device types ---- */

/* Set by events_register. */
extern DeviceEvents *registered_events[DEVICE_TYPES];

/* The module's functions for this device, or NULL. Also from interrupts. */
static inline DeviceEvents *device_events(const Device *d)
{
    return registered_events[d->driver->type];
}

/* Calls a function of the driver's struct: DEVICE_CALL(DiskDriver, d, flush, (d)). */
#define DEVICE_CALL(driver_type, d, function, arguments)     \
    (((const driver_type *)(d)->driver)->function            \
         ? ((const driver_type *)(d)->driver)->function arguments \
         : ERROR_NOT_SUPPORTED)

/* Calls a function of the module's struct, if there is a module. */
#define DEVICE_EVENT(events_type, d, function, arguments)              \
    do {                                                               \
        if (device_events(d))                                          \
            ((const events_type *)device_events(d))->function arguments; \
    } while (0)

#endif
