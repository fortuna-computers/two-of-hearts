# Drivers

How the kernel reaches the hardware. This page has all the driver interfaces: first how
they work, then each header.

- [Drivers, devices and modules](#drivers-devices-and-modules)
- [Two structs](#two-structs)
- [A key press, from the interrupt to the module](#a-key-press-from-the-interrupt-to-the-module)
- [Calls](#calls)
- [Restarts](#restarts)
- [Errors](#errors)
- [Writing a driver](#writing-a-driver)
- [Headers](#headers)

## Drivers, devices and modules

- A **driver** is the code for one piece of hardware on one platform. It serves one
  device type, such as "keyboard", behind the same interface on every platform.
- A **device** is one thing that the driver found: a keyboard, a card. A driver has none,
  one or several, and they may come and go.
- A **module** is common code above the drivers. There is one for each device type; it
  turns the devices into something programs can use.

```
     module                 module              common code, kernel/
       |  ^                   |  ^
 calls |  | events      calls |  | events       kernel/devices/*.h
       v  |                   v  |
 keyboard driver         Wi-Fi driver           platform/<name>/
       |                      |
   USB driver             C6 driver             DEVICE_NONE
```

Hardware that several drivers share has its own driver below them, with the type
`DEVICE_NONE`. Modules never see it. The drivers of one platform call each other by name,
up and down; to the common part, each only says which one it `uses`.

The platform gives a list of its drivers, `platform_drivers`. The kernel starts them in
that order and stops them backwards. One that fails doesn't stop the others.

## Two structs

A driver and a module never call each other by name. Each fills in a struct with its
functions:

| Struct | Filled in by | Has |
|---|---|---|
| `KeyboardDriver` | the driver | what the module can ask |
| `KeyboardEvents` | the module | what the driver can tell |

Every device type has such a pair. The first member of each is the part that all types
share, `Driver common` and `DeviceEvents common`, so the common part handles them all
without knowing the types.

Both sides call through small inline functions in the type's header, which find the right
struct: `keyboard_set_lights(d, lights)` for the module, `keyboard_key_event(d, ...)` for
the driver. A function called in response to an event has `_event` at the end of its name:
calls go down, events come up.

## A key press, from the interrupt to the module

```
interrupt: the USB hardware has data
  usb driver           reads it, sees that it came from the keyboard
  usb_keyboard driver  finds which key changed
    keyboard_key_event(d, 4, true)         inline, kernel/devices/keyboard.h
      device_events(d)                     the struct the module registered
        ->key_event(d, 4, true)            the module: puts it in a queue, wakes a thread
interrupt ends
  the module's thread  turns key 4 into the letter "a"
```

An event function of a module returns at once and never calls a driver, because it may run
in an interrupt. Without a module for the type, the event is lost and nothing breaks.

## Calls

A module puts `device_begin` and `device_end` around each call to a device, so that the
driver isn't stopped in the middle of one. A device accepts calls from the moment it is
announced, even while its driver's `start` still runs: a module can set the volume or the
lights in its `added_event`.

No call waits for ever: each ends with success or an error within a known time. The
module then gives the error to `driver_retry`, which says whether to try again. This is
the pattern for every request; [`driver_retry`](#driver_retry) has the code.

## Restarts

When a driver answers `ERROR_NO_ANSWER`, the kernel restarts it and the request is tried
again. If that didn't help, it restarts the driver below, and then the one below that:

```
codec doesn't answer      step 0: restart codec
still no answer           step 1: restart i2c, with all that use it (codec, rtc)
still no answer           nothing below i2c: codec has failed
```

- The thread "drivers" does all starts, stops and restarts, one at a time.
- A restart covers the driver and all that use it, directly or not. New calls get
  `ERROR_GONE`, those in progress end, the drivers stop backwards and start in order.
- To a module, a restart looks like unplugging: `removed_event`, with `restarting` true,
  then `added_event`. The driver has lost its settings (volume, lights), so the module
  sets them again in `added_event`.
- If a `start` fails, the next step comes at once.
- The same fault met by two threads makes one restart.
- A driver that has failed is stopped and has no devices, as those that use it. It waits
  for [`driver_restart`](#driver_restart), or for a restart of the one below.
- A driver whose hardware stopped by itself asks for a restart. If it asks again within 60
  seconds of the last one, it has failed.

The [log](kernel-log.md) tells it, with the part `drivers`:

```
0.310 drivers: sd: added SanDisk SC32G
0.310 drivers: sd: started (12 ms)
8.127 drivers: ERROR: sd: not answering, restarting
8.127 drivers: sd: removed SanDisk SC32G
8.139 drivers: ERROR: sd: failed: not answering
```

## Errors

Calls to drivers return an `Error`.

| Error | Meaning | What the module does |
|---|---|---|
| `OK` | It worked | |
| `ERROR_BAD_REQUEST` | A mistake of the caller, such as a sector beyond the end | Gives it to the program |
| `ERROR_NOT_SUPPORTED` | This driver or device can't do it | Does without, or gives it to the program |
| `ERROR_NO_MEMORY` | Not enough memory | Gives it to the program |
| `ERROR_GONE` | The device or driver isn't there now | `driver_retry`: tries again if it was a restart |
| `ERROR_NO_ANSWER` | The hardware doesn't answer | `driver_retry`: restarts the driver |

A module gives every error to `driver_retry`, which does nothing for the first four.

## Writing a driver

Fill in the struct of its type and put `&driver.common` in the platform's list, after the
driver it uses.

- `start` announces with `device_add` what is already connected, before it returns. If it
  fails, it leaves everything as before.
- Call `device_add` only when the device is ready: the module may use it inside
  `added_event`, before `device_add` returns.
- `stop` always works. After it returns, nothing more comes from the driver: no events,
  no `device_add`. If the driver has a thread, `stop` waits until that has finished.
- Every call ends within a known time.
- A call may still be running on a device that was just removed: what `driver_data`
  points to stays valid until `stop`.
- A function that another driver calls may be called while its own is stopped or
  restarting. It then returns an error.
- `uses` names only a driver it can't work without, because the two restart and fail
  together. A screen that only asks the monitor's modes over I2C leaves it NULL.
- `device_add` and `device_remove` work from threads only; data events and
  `driver_ask_restart` also from interrupts.

## Headers

- [driver.h](#driverh): the part that all drivers share

## driver.h

`kernel/driver.h`.

For the platform and the kernel's start: [`drivers_init`](#drivers_init),
[`drivers_start`](#drivers_start), [`drivers_stop`](#drivers_stop).

For drivers: [`Driver`](#driver), [`device_add`](#device_add),
[`device_remove`](#device_remove), [`driver_ask_restart`](#driver_ask_restart).

For modules: [`Device`](#device), [`DeviceEvents`](#deviceevents),
[`events_register`](#events_register), [`driver_next`](#driver_next),
[`driver_status`](#driver_status), [`driver_begin`](#driver_begin),
[`device_begin`](#device_begin), [`recovery_begin`](#recovery_begin),
[`driver_retry`](#driver_retry), [`driver_restart`](#driver_restart),
[`error_text`](#error_text).

For the headers of the device types: [`device_events`](#device_events).

### Driver

```c fragment
struct Driver {
    const char *name;
    DeviceType type;
    Driver *uses;
    Error (*start)(void);
    void (*stop)(void);
    DriverState state;
};
```

What every driver has. It fills in all but `state`, which starts as zeros and belongs to
the common part. `name` is what the log shows. `uses` is the driver below, or NULL.
`start` and `stop` run in the thread "drivers".

### Device

```c fragment
struct Device {
    Driver *driver;
    char name[48];
    void *driver_data;
    void *module_data;
    /* and the common part's own */
};
```

One device, made by `device_add`. `driver_data` is the driver's; `module_data` is the
module's, which sets it in its `added_event`. A longer name is cut.

### DeviceEvents

```c fragment
typedef struct {
    DeviceType type;
    void (*added_event)(Device *);
    void (*removed_event)(Device *, bool restarting);
} DeviceEvents;
```

What a module gives to hear about the devices of a type. Both functions are needed.

- `added_event`: the device is there and accepts calls.
- `removed_event`: it is gone; the pointer is invalid for the module once this returns,
  except for calls in progress, until their `device_end`. `restarting` says that its
  driver is being restarted and will probably announce it again.

Both run in the thread that announced the device: a driver's own, or "drivers". Neither
may call `driver_retry`, `driver_restart` or `drivers_stop`, which would wait for that
thread. A call in `added_event` that gets `ERROR_NO_ANSWER` is followed by
[`driver_ask_restart`](#driver_ask_restart).

If a restart fails after `removed_event` said `restarting`, no other event comes. The
module learns it from `driver_retry`, or from [`driver_status`](#driver_status).

### drivers_init

```c fragment
void drivers_init(void);
```

Prepares the common part. The platform calls it once, after `log_init`.

### drivers_start

```c fragment
void drivers_start(Driver *const list[]);
```

Creates the thread "drivers", which starts the drivers of `list` in order, and returns
when all were tried. NULL ends the list. Modules register before.

A driver that comes before the one it uses is a kernel crash, as is a second call.

### drivers_stop

```c fragment
void drivers_stop(void);
```

Stops the running drivers backwards, and returns when done. A restart in progress ends
first; threads waiting in `driver_retry` get false. Harmless twice, or before
`drivers_start`, which then starts nothing.

### device_add

```c fragment
Device *device_add(Driver *driver, const char *name, void *driver_data);
```

Announces a device: calls the module's `added_event`, then returns it. The driver sends
events for it only afterwards.

NULL without memory, or if the driver is stopped; the log says so. From threads only.

### device_remove

```c fragment
void device_remove(Device *d);
```

Says that the device is gone. It calls `removed_event` and doesn't wait for calls in
progress, so a driver can use it inside a call. The pointer is then invalid for the
driver. From threads only.

The devices left after a `stop` are removed by the common part.

### driver_ask_restart

```c fragment
void driver_ask_restart(Driver *driver);
```

"My hardware stopped by itself." Returns at once; the thread "drivers" does the rest, as
in [Restarts](#restarts). From threads and interrupts.

### events_register

```c fragment
void events_register(DeviceEvents *events);
```

Registers a module for the type in `events->type`. The struct must stay. Only before
`drivers_start` and once for each type; anything else is a kernel crash.

### driver_next

```c fragment
Driver *driver_next(Driver *previous);
```

Goes through the list: NULL gives the first driver, and the last gives NULL.

```c fragment
for (Driver *d = driver_next(NULL); d; d = driver_next(d))
    show(d);
```

### driver_status

```c fragment
void driver_status(Driver *driver, DriverStatus *status);
```

Fills in:

- `phase`: `DRIVER_STOPPED`, `DRIVER_STARTING`, `DRIVER_WORKING`, `DRIVER_RESTARTING` or
  `DRIVER_FAILED`. A driver with nothing connected is working.
- `error`: why it failed.
- `cause`: the driver below that failed first, or NULL if it was this one.

### driver_begin

```c fragment
Error driver_begin(Driver *driver);
void driver_end(Driver *driver);
```

Go around every call to a driver that has no device, such as the disk's `check`.
`driver_begin` never waits. If it returns `ERROR_GONE`, the driver isn't working: don't
make the call, nor call `driver_end`.

### device_begin

```c fragment
Error device_begin(Device *d);
void device_end(Device *d);
```

The same, around every call to a device. `d` must still be valid when `device_begin` is
called, so call it with the lock that `removed_event` takes to forget the device.

### recovery_begin

```c fragment
Recovery recovery_begin(Driver *driver);
```

Before the first try of a request. The `Recovery` holds how far its restarts have gone.

### driver_retry

```c fragment
bool driver_retry(Recovery *r, Error e);
```

After each try, with its error. True means: try again.

- `ERROR_NO_ANSWER`: takes the next step of [Restarts](#restarts) and waits for it. False
  if the driver has now failed.
- `ERROR_GONE`: if a restart was the reason, waits for its end, and true if the driver
  works again. False at once if not.
- Anything else, `OK` too: false at once.

Also false when `drivers_stop` comes during the wait. In the thread "drivers" it is a
kernel crash.

Every module copies this pattern:

```c fragment
Recovery r = recovery_begin(&disk->common);
do {
    lock(&module_lock);     /* removed_event takes it to forget the device */
    Device *d = current;
    e = d ? device_begin(d) : ERROR_GONE;
    unlock(&module_lock);   /* never held during a call to a driver */
    if (e == OK) {
        e = disk_read(d, sector, count, buf);
        device_end(d);
    }
} while (driver_retry(&r, e));
```

Some requests can't be repeated, such as sending serial bytes or sound. Their module calls
`driver_retry` once, only after `ERROR_NO_ANSWER`, ignores the answer and returns the
error. It keeps the `Recovery` from one request to the next, and begins a new one after a
call that works.

### driver_restart

```c fragment
Error driver_restart(Driver *driver);
```

Restarts it by hand, with all that use it, also when it has failed. If one below has
failed, starts from the lowest. Returns when done.

`OK` if it works, or why it failed; `ERROR_GONE` if the drivers were stopped. In the
thread "drivers" it is a kernel crash.

### error_text

```c fragment
const char *error_text(Error e);
```

The error in words, such as "not answering", for the log.

### device_events

```c fragment
static inline DeviceEvents *device_events(const Device *d);
```

The struct that the module of this device's type registered, or NULL. It takes no lock, so
it also works in interrupts.
