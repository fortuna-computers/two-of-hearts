/* The part that all drivers share: their states, their devices, and restarts.
 * kernel/devices/ has the interface of each device type.
 * Full description: doc/internals/drivers.md */
#ifndef DRIVER_H
#define DRIVER_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "part.h"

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
typedef struct DeviceEvents DeviceEvents;

/* For the common part only (kernel/driver.c). */
typedef struct {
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
    Part part; /* only its name; first, so that a driver's Part is also its Driver */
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
    DeviceEvents *told; /* who was told that it is there, or NULL */
    bool telling;       /* an added_event() or removed_event() of it may be running */
    bool removed;       /* out of the driver's list */
    bool awaited;       /* the thread "drivers" waits for a call or a telling to end */
    Device *next;
};

/* What a kernel module gives to hear about the devices of one type. */
struct DeviceEvents {
    DeviceType type;
    void (*added_event)(Device *);
    /* restarting: its driver is being restarted, and will probably announce it again. */
    void (*removed_event)(Device *, bool restarting);
};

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

/* Gives all devices of borrower->type, now and later, to borrower instead of their module, which
 * sees them go away "restarting". Works with no module too. Only one borrower for each type at a
 * time. Never from added_event() or removed_event(). */
void devices_borrow(DeviceEvents *borrower);

/* Gives them back: the borrower sees them go away, and the module sees them added. */
void devices_return(DeviceEvents *borrower);

/* Goes through the list: NULL gives the first driver, and the last one gives NULL. */
Driver *driver_next(Driver *previous);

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

/* Who hears of each type: its module, or who borrowed the devices. */
extern _Atomic(DeviceEvents *) registered_events[DEVICE_TYPES];

/* The functions of who hears of this device, or NULL. Also from interrupts. */
static inline DeviceEvents *device_events(const Device *d)
{
    return atomic_load(&registered_events[d->driver->type]);
}

/* Calls a function of the driver's struct: DEVICE_CALL(DiskDriver, d, flush, (d)). */
#define DEVICE_CALL(driver_type, d, function, arguments)     \
    (((const driver_type *)(d)->driver)->function            \
         ? ((const driver_type *)(d)->driver)->function arguments \
         : ERROR_NOT_SUPPORTED)

/* Calls a function of the module's struct, if there is a module. Looks for it only once, since a
 * borrower may come or go at any moment. */
#define DEVICE_EVENT(events_type, d, function, arguments)              \
    do {                                                               \
        const events_type *events_ = (const events_type *)device_events(d); \
        if (events_)                                                   \
            events_->function arguments;                               \
    } while (0)

#endif
