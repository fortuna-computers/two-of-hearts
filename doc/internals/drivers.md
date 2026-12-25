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
| `ERROR_DISK_DAMAGED` | The disk can't read or write that sector | Gives it to the program |

A module gives every error to `driver_retry`, which does nothing for the others.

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
- [Device types: what is common](#device-types-what-is-common)
- [screen.h](#screenh): modes, palette, copying rectangles
- [keyboard.h](#keyboardh): keys, lights
- [mouse.h](#mouseh): movement, buttons, wheel
- [disk.h](#diskh): sectors
- [serial.h](#serialh): bytes in and out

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

For the headers of the device types: [`device_events`](#device_events),
[`DEVICE_CALL`](#device_call), `DEVICE_EVENT`.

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

### DEVICE_CALL

```c fragment
DEVICE_CALL(DiskDriver, d, flush, (d))
DEVICE_EVENT(KeyboardEvents, d, key_event, (d, key, pressed));
```

Only for the headers in `kernel/devices/`, whose inline functions are made of them.
`DEVICE_CALL` calls a function of the driver's struct, or gives `ERROR_NOT_SUPPORTED` if
the driver left it NULL. `DEVICE_EVENT` calls one of the module's struct, or does nothing
without a module.

## Device types: what is common

Each header in `kernel/devices/` has its types, the driver's struct, the module's struct,
the calls and the events, in this order. In the structs, a function has the name of its
inline one without the type: `screen_copy` calls the field `copy`.

- A module makes every call from a thread, between [`device_begin`](#device_begin) and
  `device_end`, and gives the error to [`driver_retry`](#driver_retry). Any call can
  answer `ERROR_NO_ANSWER`; below are only the errors that mean something more.
- Functions marked optional may be NULL in the driver's struct. All of the module's event
  functions are needed.
- **Crash calls** are for kshell after a kernel crash, when nothing else can be trusted.
  They use no interrupts, locks or memory allocation, and the first one starts the
  hardware again from zero. They have no `Device` and no inline function: they are called
  through the driver's struct, without `device_begin`.

## screen.h

`kernel/devices/screen.h`. A full-screen picture of one byte per pixel, with a palette.
Windows, fonts and the mouse pointer belong to the layers above.

Calls: [`screen_modes`](#screen_modes), [`screen_set_mode`](#screen_set_mode),
[`screen_show_picture`](#screen_show_picture),
[`screen_set_palette`](#screen_set_palette),
[`screen_set_rectangle_palette`](#screen_set_rectangle_palette),
[`screen_copy`](#screen_copy), [`screen_fill`](#screen_fill).
Events: [`screen_frame_event`](#screen_frame_event),
[`screen_drawn_event`](#screen_drawn_event).
Crash call: [`crash_screen_set_mode`](#crash_screen_set_mode).

### ScreenMode

```c fragment
typedef struct {
    uint16_t width, height;
    uint16_t colors;       /* size of the palette, at most 256 */
    MonitorAnswer monitor;
} ScreenMode;
```

`monitor` is what the monitor says about the mode: `MONITOR_ACCEPTS`, `MONITOR_REFUSES`,
or `MONITOR_UNKNOWN` if it didn't say.

### Framebuffer

```c fragment
typedef struct {
    uint8_t *pixels;
    uint8_t *second;       /* NULL with one picture */
    uint32_t bytes_per_line;
} Framebuffer;
```

The memory that is shown. Each byte is a palette number, and (x, y) is at
`pixels + y * bytes_per_line + x`. It belongs to the driver; the module draws in it.

### Color and Rectangle

```c fragment
typedef struct { uint8_t red, green, blue; } Color;
typedef struct { uint16_t x, y, width, height; } Rectangle;
```

### ScreenDriver and ScreenEvents

The fields are the functions below. `set_rectangle_palette`, `copy`, `fill` and
`crash_screen_set_mode` are optional. Without them the module copies and fills with the
CPU, and gives a game in a window the nearest colors of the palette.

### screen_modes

```c fragment
Error screen_modes(Device *d, ScreenMode *list, unsigned size, unsigned *count);
```

Lists the modes that the hardware can produce, in no order of preference: the module
chooses. Fills at most `size` entries. `count` gets how many exist, also when they didn't
all fit.

### screen_set_mode

```c fragment
Error screen_set_mode(Device *d, uint16_t width, uint16_t height,
                      uint16_t colors, unsigned pictures, Framebuffer *out);
```

Changes the mode, with 1 picture, or 2 to draw on one while the other is shown. `out` gets
the framebuffer, which may have moved: the old address is no longer valid. A copy or fill
in progress ends first.

- `ERROR_BAD_REQUEST`: not a mode of the list, or not 1 or 2 pictures.
- `ERROR_NO_MEMORY`: no room for the framebuffer.

On an error, the old mode stays.

### screen_show_picture

```c fragment
Error screen_show_picture(Device *d, unsigned picture);
```

With 2 pictures, shows picture 0 (`pixels`) or 1 (`second`) from the next frame on, so
that it never changes halfway. `ERROR_BAD_REQUEST` if there is no such picture.

To draw without the drawing being seen:

```c fragment
screen_show_picture(d, 1);
wait_for_frame();            /* until screen_frame_event */
draw(framebuffer.pixels);    /* picture 0 is no longer shown */
screen_show_picture(d, 0);
```

### screen_set_palette

```c fragment
Error screen_set_palette(Device *d, unsigned first, unsigned count,
                         const Color *colors);
```

Changes `count` colors, starting at number `first`, at the next frame. The driver rounds
them to what the hardware has. `ERROR_BAD_REQUEST` beyond the mode's colors.

### screen_set_rectangle_palette

```c fragment
Error screen_set_rectangle_palette(Device *d, const Rectangle *rectangle,
                                   const Color *colors);
```

Optional. Gives one rectangle its own palette, with as many colors as the mode has, for a
game in a window. Only one at a time; a NULL `rectangle` ends it. `ERROR_BAD_REQUEST` if
it goes outside the screen.

### screen_copy

```c fragment
Error screen_copy(Device *d, const uint8_t *from, uint32_t from_bytes_per_line,
                  unsigned picture, const Rectangle *to);
```

Optional. Starts copying pixels from any memory to a rectangle of a picture, and returns
at once. `from` stays untouched until `screen_drawn_event`. The pixels beside the
rectangle are never disturbed, even if the CPU is drawing there.

`ERROR_BAD_REQUEST` if a copy or fill is running, or if the rectangle goes outside the
picture.

A window of 200 pixels per line, at (40, 30):

```c fragment
Rectangle to = { .x = 40, .y = 30, .width = 200, .height = 100 };

e = screen_copy(d, window, 200, 0, &to);
if (e == OK)
    wait_for_drawn();        /* until screen_drawn_event */
```

### screen_fill

```c fragment
Error screen_fill(Device *d, unsigned picture, const Rectangle *rectangle,
                  uint8_t color);
```

Optional. As `screen_copy`, but fills the rectangle with one color.

### screen_frame_event

```c fragment
void screen_frame_event(Device *d);
```

A new frame is starting. It already uses every `screen_show_picture` and
`screen_set_palette` that returned before this, so the picture no longer shown can be
drawn on. Possibly in an interrupt.

### screen_drawn_event

```c fragment
void screen_drawn_event(Device *d);
```

The copy or fill has ended. Comes exactly once for each one accepted, unless the device
goes away: a module that waits for it must also stop waiting in `removed_event`. Possibly
in an interrupt.

### crash_screen_set_mode

```c fragment
Error (*crash_screen_set_mode)(uint16_t width, uint16_t height, uint16_t colors,
                               void *memory, size_t size, Framebuffer *out);
```

Optional crash call. Starts the video again from zero in this mode. The framebuffer goes
in `memory`, of `size` bytes, or stays where it is if `memory` is NULL.
`ERROR_NO_MEMORY` if it is too small for the mode.

## keyboard.h

`kernel/devices/keyboard.h`. The driver knows only which key moved. Characters, repeating a
key that is held, and releasing the keys of a keyboard that goes away belong to the module.

`KeyboardDriver` has `set_lights`, which may be NULL; `KeyboardEvents` has `key_event`.

### keyboard_set_lights

```c fragment
Error keyboard_set_lights(Device *d, unsigned lights);
```

Turns the lights on or off. `lights` is the sum of those that should be on:
`LIGHT_NUM_LOCK`, `LIGHT_CAPS_LOCK` and `LIGHT_SCROLL_LOCK`. `ERROR_NOT_SUPPORTED` if the
keyboard has none.

### keyboard_key_event

```c fragment
void keyboard_key_event(Device *d, uint16_t key, bool pressed);
```

A key went down or up. `key` is its number in the USB standard (HID), which depends on its
position and not on what is printed on it: 4 is the key next to Caps Lock. Sent only when
the key really changes, never repeated while it is held. Possibly in an interrupt.

## mouse.h

`kernel/devices/mouse.h`. A mouse has no calls, only events, all possibly in an interrupt.
If it reports a movement and a click together, the movement is sent first. Releasing the
buttons of a mouse that goes away belongs to the module.

`MouseDriver` has only `common`; `MouseEvents` has `move_event`, `button_event` and
`wheel_event`.

### mouse_move_event

```c fragment
void mouse_move_event(Device *d, int x, int y);
```

The mouse moved this much since the last event. Right and down are positive.

### mouse_button_event

```c fragment
void mouse_button_event(Device *d, unsigned button, bool pressed);
```

A button went down or up: 1 is left, 2 right, 3 middle, and others follow from 4.

### mouse_wheel_event

```c fragment
void mouse_wheel_event(Device *d, int steps);
```

The wheel turned this many steps. Up, away from the hand, is positive.

## disk.h

`kernel/devices/disk.h`. Numbered sectors, with no idea of files. A device is a card that is
in; an empty slot has none.

Calls, one at a time for each disk: [`disk_describe`](#disk_describe),
[`disk_read`](#disk_read), [`disk_write`](#disk_write), [`disk_flush`](#disk_flush),
[`check`](#check). Crash calls: [`crash_disk_read`](#crash_disk_read).

`DiskEvents` has only `common`: a card came or went.

A driver whose hardware needs aligned memory copies the data itself. When data is spoiled
on the wires, it tries again a few times before giving an error.

### DiskInfo

```c fragment
typedef struct {
    uint32_t sector_size;  /* bytes, normally 512 */
    uint64_t sectors;
    bool read_only;
    char maker[16], name[32], serial_number[32];
} DiskInfo;
```

The last three tell one card from another: after a restart, the module compares them to
know if its open files are still good.

### disk_describe

```c fragment
Error disk_describe(Device *d, DiskInfo *info);
```

Gets the disk's size and identity.

### disk_read

```c fragment
Error disk_read(Device *d, uint64_t sector, uint32_t count, void *to);
```

Reads `count` sectors, starting at `sector`. Returns when they are in `to`, which can be
any memory.

- `ERROR_BAD_REQUEST`: beyond the end of the disk.
- `ERROR_DISK_DAMAGED`: the disk answers, but can't read one of them. The others still
  work, so it causes no restart.

After an error, `to` may be half filled.

### disk_write

```c fragment
Error disk_write(Device *d, uint64_t sector, uint32_t count, const void *from);
```

Writes `count` sectors, starting at `sector`. The disk may still be saving them when this
returns: see [`disk_flush`](#disk_flush).

- `ERROR_NOT_SUPPORTED`: the disk is read-only.
- `ERROR_BAD_REQUEST`, `ERROR_DISK_DAMAGED`: as in `disk_read`.

After an error, any of these sectors may have the old or the new data.

### disk_flush

```c fragment
Error disk_flush(Device *d);
```

Returns when everything written so far would survive a power cut.

### check

```c fragment
Error (*check)(void);
```

Optional field of `DiskDriver`. Asks now whether there is a card. If that changed, the
driver calls `device_add` or `device_remove` before returning. An empty slot is `OK` too.
NULL if the hardware tells by itself, as USB does.

It has no `Device`, since an empty slot has none, so it goes between
[`driver_begin`](#driver_begin) and `driver_end`:

```c fragment
if (disk->check && driver_begin(&disk->common) == OK) {
    e = disk->check();
    driver_end(&disk->common);
}
```

The module calls it about once a second while the disk is idle, and after an error, to
tell a card that was taken out from one that doesn't answer.

### crash_disk_read

```c fragment
Error (*crash_disk_read)(uint64_t sector, uint32_t count, void *to);
Error (*crash_disk_write)(uint64_t sector, uint32_t count, const void *from);
```

Optional crash calls: as `disk_read` and `disk_write`.

## serial.h

`kernel/devices/serial.h`. Bytes in and out. The queues, and telling the log from other
data, belong to the module.

Calls: [`serial_describe`](#serial_describe), [`serial_set`](#serial_set),
[`serial_send`](#serial_send). Events: [`serial_received_event`](#serial_received_event),
[`serial_sent_event`](#serial_sent_event), [`serial_lost_event`](#serial_lost_event).
Crash calls: [`crash_serial_send`](#crash_serial_send).

### SerialSettings and SerialInfo

```c fragment
typedef struct {
    uint32_t speed;        /* bits per second */
    uint8_t data_bits;     /* 5 to 8 */
    Parity parity;         /* PARITY_NONE, PARITY_EVEN or PARITY_ODD */
    uint8_t stop_bits;     /* 1 or 2 */
} SerialSettings;

typedef struct {
    uint32_t min_speed, max_speed;
    bool fixed;            /* the settings can't be changed, as in the emulator */
} SerialInfo;
```

### serial_describe

```c fragment
Error serial_describe(Device *d, SerialInfo *info, SerialSettings *now);
```

Gets what the port can do, and its present settings.

### serial_set

```c fragment
Error serial_set(Device *d, const SerialSettings *settings);
```

Changes the settings.

- `ERROR_NOT_SUPPORTED`: they are fixed, or the hardware can't do them.
- `ERROR_BAD_REQUEST`: a piece is being sent.

On an error, the old settings stay.

### serial_send

```c fragment
Error serial_send(Device *d, const void *from, size_t size);
```

Starts sending a piece, and returns at once. `from` stays untouched until
`serial_sent_event`. `ERROR_BAD_REQUEST` while another piece is being sent.

To send more, wait for one piece before the next:

```c fragment
while (e == OK && (size = next_piece(&from)) > 0) {
    e = serial_send(d, from, size);
    if (e == OK)
        wait_for_sent();     /* until serial_sent_event, or removed_event */
}
```

Sending isn't repeated after an error, because part of the piece may have left:
[`driver_retry`](#driver_retry) says what the module does then.

### serial_received_event

```c fragment
void serial_received_event(Device *d, const void *bytes, size_t size);
```

Bytes arrived. They are valid only during this call: the module copies them. Possibly in
an interrupt.

### serial_sent_event

```c fragment
void serial_sent_event(Device *d);
```

The whole piece has left through the port. Comes exactly once for each piece accepted,
unless the device goes away. Possibly in an interrupt.

### serial_lost_event

```c fragment
void serial_lost_event(Device *d, unsigned bytes);
```

The hardware lost this many bytes, because they weren't fetched in time. Bytes lost for
lack of room in the module's queue aren't included: the module counts those. Possibly in
an interrupt.

### crash_serial_send

```c fragment
Error (*crash_serial_send)(const void *from, size_t size);
Error (*crash_serial_receive)(void *to, size_t size, size_t *got);
```

Crash calls, the only ones that aren't optional. The first starts the port again from
zero, with the settings it had. `crash_serial_send` returns when all the bytes were sent.
`crash_serial_receive` gets those that have arrived, at most `size`, and never waits: `OK`
with `got` 0 if there are none.
