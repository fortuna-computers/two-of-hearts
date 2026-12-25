# The drivers' common part (5.2a)

**Goal:** `kernel/driver.h` and `driver.c`: the kernel starts the platform's drivers from a list, knows their devices, restarts what stops answering and stops everything before the end. Tested on the PC with fake drivers; there is no real one yet (6.3 brings the first). The headers of the device types are 5.2b and 5.2c.

## Decisions

DECISIONS "Drivers: device types, layers and restarts (5.2)". Behavior: `design.md` "Drivers".

## The interface, `kernel/driver.h`

```c
typedef enum { OK, ERROR_BAD_REQUEST, ERROR_NOT_SUPPORTED, ERROR_NO_MEMORY, ERROR_GONE,
       ERROR_NO_ANSWER } Error;       /* the only list: 5.2b and 5.2c add theirs here, as ERROR_DISK_DAMAGED */
const char *error_text(Error e);      /* "not answering"; every error has its text */

typedef enum { DEVICE_NONE /* only used by other drivers */, DEVICE_SCREEN, DEVICE_KEYBOARD,
    DEVICE_MOUSE, DEVICE_SOUND, DEVICE_DISK, DEVICE_SERIAL, DEVICE_NETWORK, DEVICE_WIFI,
    DEVICE_BLUETOOTH, DEVICE_RTC, DEVICE_NVRAM, DEVICE_I2C, DEVICE_TYPES } DeviceType;

struct Driver {
    const char *name;
    DeviceType type;
    Driver *uses;            /* the driver below that it can't work without, or NULL */
    Error (*start)(void);
    void (*stop)(void);
    DriverState state;       /* the common part's own; starts as zeros */
};

struct Device {
    Driver *driver;
    char name[48];           /* cut if longer */
    void *driver_data;
    void *module_data;       /* the module sets it in its added_event() */
    /* then the common part's own: users, gone, next */
};
```

For the platform and the kernel's start:

| Call | What it does |
|---|---|
| `void drivers_init(void)` | The platform calls it once, after `log_init` |
| `void drivers_start(Driver *const list[])` | NULL ends the list; a driver comes after the one it uses. The events are registered before. Creates the thread "drivers", which starts them in order; returns when all were tried |
| `void drivers_stop(void)` | Stops the running ones backwards; returns when done. Harmless before `drivers_start` (which then starts nothing) or twice |

For drivers:

| Call | What it does |
|---|---|
| `Device *device_add(Driver *, const char *name, void *driver_data)` | From threads only. NULL without memory (logged). The driver sends events only after it returns |
| `void device_remove(Device *)` | From threads only; the pointer is then invalid for the driver, which sends nothing more for it |
| `void driver_ask_restart(Driver *)` | "My hardware stopped by itself." From threads and interrupts; returns at once |

For kernel modules:

| Call | What it does |
|---|---|
| `void events_register(DeviceEvents *)` | Before `drivers_start`. One per type; a second one is a kernel crash |
| `Driver *driver_next(Driver *previous)` | Goes through the list; NULL gives the first |
| `void driver_status(Driver *, DriverStatus *)` | `phase` (a `DriverPhase`: stopped, starting, working, restarting, failed), the error, and the driver below that caused it |
| `Error driver_begin(Driver *)`, `void driver_end(Driver *)` | Around every call that has no device. `ERROR_GONE` if it isn't working; never waits |
| `Error device_begin(Device *)`, `void device_end(Device *)` | The same, around every call to a device. Works from the moment the device is announced, even while its driver's `start` still runs, so that `added_event` can use it |
| `Recovery recovery_begin(Driver *)` | Before the first try of a request |
| `bool driver_retry(Recovery *, Error)` | After each try; true: try again. `ERROR_NO_ANSWER`: takes the next step and waits for it; false if the driver is now marked as failed. `ERROR_GONE`: if a restart was the reason, waits for it, and true if the driver works again; false at once if not. Anything else, `OK` too: false at once. False also when `drivers_stop` comes during a wait |
| `Error driver_restart(Driver *)` | By hand, also for a failed one. If one below has failed, starts from the lowest failed |

`DeviceEvents` has `type`, `added_event(Device *)` and `removed_event(Device *, bool restarting)`. `device_events(const Device *)` (inline) returns the registered one, or NULL; it takes no lock, so events can use it from interrupts.

Each device type (5.2b, 5.2c) wraps these two structs, with the common one as first member, so the compiler checks every function without `void *`:

```c
typedef struct { Driver common; Error (*set_lights)(Device *, unsigned); } KeyboardDriver;
typedef struct { DeviceEvents common; void (*key_event)(Device *, uint16_t key, bool pressed); } KeyboardEvents;
```

Each type's header also has a `static inline` function per call, which finds the driver from the device, so that no module casts: `keyboard_set_lights(d, lights)` calls `((KeyboardDriver *)d->driver)->set_lights(d, lights)`, or returns `ERROR_NOT_SUPPORTED` if that is NULL. It doesn't call `device_begin`: the module does, under its own lock.

`platform_drivers` (`extern Driver *const platform_drivers[]`) is declared here too and defined in `platform/pc/drivers.c`, empty for now.

A function called in response to an event has `_event` at the end of its name: the inline ones that drivers call (`keyboard_key_event`), the module's fields behind them (`key_event`, `added_event`), and those between drivers of one platform.

### How a module makes a request

It goes in `doc/`, because every module copies it:

```c
Recovery r = recovery_begin(&disk->common);
do {
    lock(&module_lock);                 /* removed_event() takes it to forget the device */
    Device *d = current;
    e = d ? device_begin(d) : ERROR_GONE;
    unlock(&module_lock);               /* never held during a call to a driver */
    if (e == OK) {
        e = disk_read(d, sector, count, buf);
        device_end(d);
    }
} while (driver_retry(&r, e));
```

A request that can't be repeated (serial, sound) calls `driver_retry` once, only after `ERROR_NO_ANSWER`, ignores its answer and returns the error. Its module keeps the `Recovery` between requests and begins a new one after a call that works; that is how a success resets the count.

## How it works

- **One lock** (`Lock`) for the list, phases, devices and requests. Never held while calling a driver or a module.
- **The thread "drivers"** does all starts, stops and restarts, one request at a time. A request (`Driver *`, the start number seen, the waiting thread, done, `next`) is on the waiting thread's stack. Set `done` and call `thread_wake` both under the lock, so the request and the thread are still there.
- **Start number:** each driver counts its starts, and `Recovery` holds the driver, the number seen and the step. A request whose number is old is already done: that makes one restart out of two callers' same fault. It still uses up a step of each caller.
- **Steps:** step 0 restarts the driver alone (with those that use it), step 1 the one it uses, and so on down. If a start fails, go on to the next step at once. After the last: failed.
- **A restart's group** is the driver and everything whose `uses` chain reaches it. For the whole group: phase "restarting" (so `begin` gives `ERROR_GONE`), wait until no call is in progress, `stop` backwards in list order, remove the devices left (`removed_event(d, true)`), `start` in list order. A wait over 10 s is logged once, with the driver's name, and goes on.
- **A start whose `uses` isn't working** isn't tried: failed, because of the one below.
- **Failed** drivers are stopped (if they had started) and have no devices (`removed_event(d, false)`). Those that use them fail too.
- **`driver_ask_restart`** sets an atomic flag in the driver and wakes the thread. It goes through the same steps; asking again within 60 s of the last restart it asked for means failed, so a chip that keeps resetting doesn't loop for ever.
- **`device_remove`** never waits: it takes the device out of the list, calls `removed_event`, and frees the memory when no call uses it any more (perhaps in `device_end`). This matters because the disk's `check` calls it from inside a call.
- `device_add` on a driver that is stopped or failed logs an error and returns NULL.
- `driver_retry` and `driver_restart` in the thread "drivers" would wait for itself: kernel crash. From `added_event` and `removed_event` they are forbidden in any thread (a driver's thread would wait for its own stop); only the first case is detected. A call in `added_event` that gets `ERROR_NO_ANSWER`: the module logs it and calls `driver_ask_restart`.
- **Log**, part `drivers`: `sd: started (12 ms)`, `sd: added SanDisk SC32G`, `sd: removed SanDisk SC32G`, `sd: ERROR: not answering, restarting`, `wifi: ERROR: failed: c6 failed`. No line for each request.

### What a driver must do (goes in `doc/`)

- `device_add` only when the device is ready for calls: the module may use it at once, inside `added_event`.
- `start` announces what is already connected before it returns. If it fails, it leaves everything as before.
- `stop` always works, and after it returns nothing more comes from the driver.
- Every call ends within a known time.
- A call may still run on a device just removed: keep what `driver_data` points to valid until `stop`.
- Drivers of one platform call each other by name; such a function must bear being called while its driver is stopped or restarting, and then returns an error.
- `uses` names only a driver it can't work without. The screen asks the monitor over I2C but leaves `uses` NULL: a stuck bus must not cost the picture (it reports `MONITOR_UNKNOWN`).

## Steps

1. `kernel/driver.h`, `kernel/driver.c`. If `driver.c` passes about 400 lines, put the devices in `kernel/device.c`.
2. `kernel/main.c`: `drivers_start(platform_drivers)` before "started".
3. `kernel/stop.c`: `drivers_stop()` first, in `kernel_stop` and `kernel_restart`.
4. `platform/pc/main.c`: `drivers_init()` after `log_init()`. `kernel_stop` now waits, and `thread_sleep` outside the kernel's threads is a kernel crash (`platform/pc/thread.c`, `thread_sleep`), so after `sigwait` create a kernel thread that runs `kernel_stop(); exit(0);` and let the first thread `pause()` in a loop. A second Ctrl-C must still end the program at once.
5. `platform/pc/drivers.c`, and the tests below. `Makefile`: `kernel/*.c` and `platform/pc/*.c` are found by themselves; `test/kernel/*.c` is all in `SCRIPTED`, run by `log.sh`, so take `log.c` alone there and add the other `test/kernel/*.c` to `TESTS`.
6. Documents: new page `doc/internals/drivers.md`, linked in both READMEs. It documents all of 5.2's interfaces on a single page (Andre; an exception to "one page per header"), and 5.2b and 5.2c add to it:
   - First the theory: drivers, devices and modules, who fills in which struct, a key press followed from the interrupt to the module, how a call and an event travel, restarts, the errors and what a module does with each, what a driver must do, how to write a driver. ASCII diagrams.
   - Then the reference: a list of the headers, linked to their sections; `## driver.h`, and in it a `###` section for every function and struct: synopsis, description, errors, notes, without the template's smaller headings. The request pattern is the example of `driver_retry`.

   Also `platform.md` (the platform also calls `drivers_init`, gives `platform_drivers`, and calls `kernel_stop` in a kernel thread); `emulator.md` if Ctrl-C's description changes. `.claude/modules/kernel/drivers.md` with a Code map, and its row in `design.md` "Modules".

## Tests

`test/kernel/drivers.c` (split it if it grows), with fake drivers whose `start`, `stop` and calls write to a list of events and fail on command:

- Every error has its own text in `error_text`, and a number outside the list doesn't break it.
- Start in order, stop backwards; stop twice; stop before start; an empty list.
- One fails at start: the rest work; those that use it fail with the reason below; `driver_status` says both.
- Fixed device: `added_event` comes before `drivers_start` returns. No module for a type: nothing breaks.
- `added_event` calls the driver while `start` still runs: it works. The same call with no answer, then `driver_ask_restart`: the driver restarts after `start` ends.
- Two devices of one type, one removed: the other goes on. A name that is too long.
- Removal while a call runs in another thread: `removed_event` comes at once and the memory is still valid until `device_end`.
- `device_remove` from inside a call to the same driver.
- No answer once: step 0 only; the events are stop, `removed_event(restarting)`, start, `added_event`; the request works.
- No answer until the one below restarts: a neighbour using the same one restarts too, in the right order; a driver outside the group doesn't.
- No answer for ever: failed, `driver_retry` returns false, later `begin` gives `ERROR_GONE`; then `driver_restart` brings it back.
- A restart where `start` fails: goes straight to the next step.
- Two threads with the same fault: one restart. A third thread gets `ERROR_GONE` meanwhile, and `driver_retry` returns true. After an ordinary removal it returns false at once, as after `OK` and `ERROR_BAD_REQUEST`. `drivers_stop` during the wait: false.
- The restart waits for a slow call to end.
- `driver_ask_restart` from a thread: restarts the group; again at once: failed.
- `test/pc/misuse.c`: `driver_retry` in the thread "drivers", and two modules of one type, are kernel crashes.
- `test/pc/emulator.sh` still passes unchanged ("stopped" is the last line).

`make test` and `make test-threads` must pass.

## Checked for the Nano

Read from the design, nothing tried: `lock` is a FreeRTOS mutex and can't be used from interrupts, hence "threads only" for announcing. The Nano's drivers have to announce from their own tasks, not from an interrupt.
