# Drivers

How the kernel reaches the hardware. This page has all the driver interfaces: first how
they work, then each header.

- [Drivers, devices and modules](#drivers-devices-and-modules)
- [Two structs](#two-structs)
- [A key press, from the interrupt to the module](#a-key-press-from-the-interrupt-to-the-module)
- [Calls](#calls)
- [Restarts](#restarts)
- [Borrowing](#borrowing)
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
   USB driver             C6 driver             no type
```

Hardware that several drivers share has its own driver below them, without a
type. Modules never see it. The drivers of one platform call each other by name,
up and down; to the common part, each only says which one it `uses`.

A type is a text, such as `"keyboard"`, and there is no list of them: a new one needs no change in the
common part.

The platform gives a list of its drivers, `platform_drivers`, in any order. The kernel starts each after
the one that it `uses`, and stops them backwards. One that fails doesn't stop the others.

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
      device_events(d)                     the struct the module registered,
                                           or that of a borrower
        ->key_event(d, 4, true)            the module: queues it, wakes a thread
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
still no answer           step 1: restart i2c_bus, with all that use it (codec, rtc)
still no answer           nothing below i2c_bus: codec has failed
```

- The thread "drivers" does all starts, stops and restarts, one at a time.
- A restart covers the driver and all that use it, directly or not. New calls get
  `ERROR_GONE`, those in progress end, the drivers stop backwards and start in order.
- To a module, a restart looks like unplugging: `removed_event`, with `restarting` true,
  then `added_event`. The driver has lost its settings (volume, lights), so the module
  sets them again in `added_event`.
- If a `start` fails, the next step comes at once.
- The same fault met by two threads makes one restart.
- Each fault adds to the driver's count of errors, and each restart to that of all drivers
  restarted ([Parts](parts.md#what-counts-as-an-error)).
- A driver that has failed is stopped and has no devices, as those that use it. It waits
  for [`driver_restart`](#driver_restart), or for a restart of the one below.
- A driver whose hardware stopped by itself asks for a restart, which begins at step 0. If
  it asks again within 60 seconds of the end of the last one, that one didn't help: it
  takes the next step, and fails when there is none.

An event may be running on another thread, or in an interrupt, when `removed_event` is
called, and since [borrowing](#borrowing) one may also come for a device that somebody else
had. So every module:

- Ignores an event of a device that it wasn't given, or no longer has. It knows its devices
  by its own list, not by `module_data`, which may still be somebody else's.
- Ignores the release of a key or button that it didn't see pressed, and the end of a copy
  that it didn't start.
- Takes a lock in `removed_event` that covers what its events use.

The [log](kernel-log.md) tells of a restart, with the part `drivers`:

```
0.310 drivers: sd: added SanDisk SC32G
0.310 drivers: sd: started (12 ms)
8.127 drivers: ERROR: sd: not answering, restarting
8.127 drivers: sd: removed SanDisk SC32G
8.139 drivers: ERROR: sd: failed: not answering
```

## Borrowing

Other kernel code can take all devices of a type from their module for a while, and give
them back:

```c fragment
static KeyboardEvents borrower = {
    .common = { "keyboard", added_event, removed_event },
    .key_event = key_event,
};

devices_borrow(&borrower.common);    /* added_event for each keyboard */
...
devices_return(&borrower.common);    /* removed_event for each */
```

- The borrower follows the same rules as a module.
- To the module it looks like a restart: `removed_event`, with `restarting` true, and
  `added_event` when the devices come back. Meanwhile it has none, and its requests get
  `ERROR_GONE`, for which `driver_retry` says false at once.
- One device at a time changes hands: the old one hears that it is gone, its calls in
  progress end, `module_data` becomes NULL, and the new one gets it.
- A device that comes, goes or restarts meanwhile is told to the borrower only.
- The driver isn't restarted. It keeps its settings, such as the mode or the lights, so each
  side sets its own in `added_event`. A copy that was running may still end, and its event
  goes to the new one. A borrower may also give a screen back with the
  [text mode](#the-text-mode) on: the module ends it.
- It also works for a type that has no module, no driver or no device.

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
| `ERROR_NETWORK_TRY_LATER` | Nothing to send or receive now | Waits for the [event](#no-call-waits) |

Three never come from a driver, only from [introspection](introspection.md): `ERROR_NOT_FOUND`
(nothing with this name or number), `ERROR_OTHER_VERSION` (the program was compiled for other
structs) and `ERROR_TEST_FAILED` ([one of the kernel's tests](emulator.md#how-a-test-runs)).

Two come only from the module [audio](audio.md#devaudiodata): `ERROR_TOO_MANY_OPEN` and `ERROR_SOUND_FORMAT`.
One comes only from [settings](settings.md#errors): `ERROR_SETTINGS_NO_CARD`.
One comes only from [net](net.md#errors): `ERROR_NETWORK_NONE`. `ERROR_IN_USE` comes from net and from
[input](input.md#reading): what opens only once is open already.
One comes only from starting programs: `ERROR_NO_LIBRARY` ([Libraries](process.md#libraries)).
One comes only from calls of programs that wait: `ERROR_INTERRUPTED`
([Being interrupted](process.md#being-interrupted)).

The others belong to one device type, and their header's section explains them; `ERROR_FILE_`
ones are of files ([Files and folders](folder.md#errors)) and of paths
([resolver](resolver.md#resolver_open)).

A module gives every error to `driver_retry`, which acts only on
`ERROR_GONE` and `ERROR_NO_ANSWER`, and counts `ERROR_DISK_DAMAGED`.

The list of errors and `error_text` are in `kernel/error.h`, which `driver.h` includes. A new
error goes at the end, since the numbers reach programs and the PC, and `INTROSPECTION_VERSION`
goes up if a number changes.

## Writing a driver

Fill in the struct of its type and put `&driver.common` in the platform's list, and
its `uses`, if it needs another driver. Its name must be no other part's.

- The common part keeps its status and counts its errors and restarts: the driver does
  nothing for that.
- To show its values, such as its volume or its connections, it adds a
  [table of values](parts.md#values) to its `part`, and to be commanded by name, one of
  [actions](parts.md#actions). It has `restart` without that.
- `start` announces with `device_add` what is already connected, before it returns. If it
  fails, it leaves everything as before. It doesn't wait for devices that take a second or more to be
  found, such as USB's: they come later, as if just plugged in.
- Call `device_add` only when the device is ready: the module may use it inside
  `added_event`, before `device_add` returns.
- `stop` always works. After it returns, nothing more comes from the driver: no events,
  no `device_add`. If the driver has a thread, `stop` waits until that has finished.
- Every call ends within a known time.
- A call may still be running on a device that was just removed: what `driver_data`
  points to stays valid until `stop`.
- It may hold its own lock while it sends an event, so that the device can't go away in the
  middle of one: an event function never calls a driver, and a module holds none of its
  locks during a call.
- A function that another driver calls may be called while its own is stopped or
  restarting. It then returns an error.
- `uses` names only a driver it can't work without, because the two restart and fail
  together. A graphics driver that only asks the monitor's modes over I2C leaves it NULL.
- `device_add` and `device_remove` work from threads only; data events and
  `driver_ask_restart` also from interrupts.

`platform/shared/` has code for the drivers of more than one platform or connection.
`hid-keyboard.h` and `hid-mouse.h` turn the reports of a USB or Bluetooth keyboard or mouse
into events. They find where each value is in the report from the device's description; a
keyboard can use the fixed layout of the boot protocol instead. The driver keeps one
`HidKeyboard` or `HidMouse` for each device and holds the lock that keeps the device there
during each report. A keyboard's report is given without its number, a mouse's with it, if
it has one.

## Headers

- [driver.h](#driverh): the part that all drivers share
- [Device types: what is common](#device-types-what-is-common)
- [graphics.h](#graphicsh): modes, palette, copying rectangles, a game in a window, a text mode
- [keyboard.h](#keyboardh): keys, lights
- [mouse.h](#mouseh): movement, buttons, wheel
- [disk.h](#diskh): sectors
- [sound.h](#soundh): one stream of samples, volume
- [network.h](#networkh): names, TCP, UDP, ping, interfaces
- [wifi.h](#wifih): searching, joining and leaving networks
- [bluetooth.h](#bluetoothh): searching and pairing
- [rtc.h](#rtch): the clock that goes on while the computer is off
- [nvram.h](#nvramh): small values that survive power-off
- [i2c.h](#i2ch): exchanges with the chips on a bus

## driver.h

`kernel/driver.h`.

For the platform and the kernel's start: [`drivers_init`](#drivers_init),
[`drivers_start`](#drivers_start), [`drivers_stop`](#drivers_stop).

For drivers: [`Driver`](#driver), [`device_add`](#device_add),
[`device_remove`](#device_remove), [`driver_ask_restart`](#driver_ask_restart).

For modules: [`Device`](#device), [`DeviceEvents`](#deviceevents),
[`events_register`](#events_register), [`devices_borrow`](#devices_borrow),
[`devices_return`](#devices_return), [`driver_next`](#driver_next),
[`device_exists`](#device_exists), [`driver_begin`](#driver_begin),
[`device_begin`](#device_begin), [`recovery_begin`](#recovery_begin),
[`driver_retry`](#driver_retry), [`driver_restart`](#driver_restart),
[`error_text`](#error_text).

For the headers of the device types: [`device_events`](#device_events),
[`DEVICE_CALL`](#device_call), `DEVICE_EVENT`.

### Driver

```c fragment
struct Driver {
    Part part;
    const char *type;
    Driver *uses;
    Error (*start)(void);
    void (*stop)(void);
    DriverState state;
};
```

What every driver has. It fills in all but `state`, which starts as zeros and belongs to
the common part. Of [`part`](parts.md#part), only the name, which the log shows:

```c fragment
.common = { .part = { .name = "sd" }, .type = "disk", ... }
```

`part` is the first member, so a `Part` with `is_driver` is also a `Driver`. `type` is the type of its devices, or NULL if only
other drivers use it. `uses` is the driver below, or NULL.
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
    const char *type;
    void (*added_event)(Device *);
    void (*removed_event)(Device *, bool restarting);
} DeviceEvents;
```

What a module gives to hear about the devices of a type. Both functions are needed.

- `added_event`: the device is there and accepts calls.
- `removed_event`: it is gone; the pointer is invalid for the module once this returns,
  except for calls in progress, until their `device_end`. `restarting` says that it will
  probably be announced again: its driver is being restarted, or somebody
  [borrows](#borrowing) it.

Both run in a thread of the driver, or in "drivers". Neither may call `driver_retry`,
`driver_restart`, `drivers_stop`, `devices_borrow` or `devices_return`, which would wait for
that thread. A call in `added_event` that gets `ERROR_NO_ANSWER` is followed by
[`driver_ask_restart`](#driver_ask_restart).

If a restart fails after `removed_event` said `restarting`, no other event comes. The
module learns it from `driver_retry`, or from
[`part_status`](parts.md#part_status).

### drivers_init

```c fragment
void drivers_init(void);
```

Prepares the common part. The platform calls it once, after `log_init`.

### drivers_start

```c fragment
void drivers_start(Driver *const list[]);
```

Creates the thread "drivers", which starts the drivers of `list`, each after the one it uses, and returns
when all were tried. NULL ends the list. Modules register before.

A driver that uses one that isn't in the list is a kernel crash, as are a second call and a
name that another part has.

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
progress, so a driver can use it inside a call. If the module is just being told of the
device by another thread, that thread calls `removed_event` right after. The pointer is then invalid for the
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

### devices_borrow

```c fragment
void devices_borrow(DeviceEvents *borrower);
```

Gives all devices of the type in `borrower->type`, now and later, to `borrower` instead of
their module ([Borrowing](#borrowing)). Returns when done: a restart in progress ends first.
Before `drivers_start` it also works, and the devices then come to the borrower.

A type that is already borrowed is a kernel crash, as is a call in the thread "drivers".

### devices_return

```c fragment
void devices_return(DeviceEvents *borrower);
```

Gives them back to the module, and returns when done. An event of the borrower may still be
running on another thread, so its struct must stay. Also works after `drivers_stop`.

Returning what this one didn't borrow is a kernel crash, as is a call in the thread
"drivers".

### driver_next

```c fragment
Driver *driver_next(Driver *previous);
```

Goes through the list: NULL gives the first driver, and the last gives NULL.

```c fragment
for (Driver *d = driver_next(NULL); d; d = driver_next(d))
    show(d);
```

### device_exists

```c fragment
bool device_exists(const char *type);
```

Whether a working driver has a device of this type, such as `"keyboard"`, whoever has borrowed it. While a driver starts
or restarts, its devices don't count. From threads only, but also with a lock that an event function takes.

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
- Anything else, `OK` too: false at once. `ERROR_DISK_DAMAGED` is counted.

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

Some requests can't be repeated, such as playing sound. Their module calls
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
DeviceEvents *type_events(const char *type);
static inline DeviceEvents *device_events(const Device *d);
```

The struct of who hears of a type, or of this device's: its module, or the borrower. NULL if there
is none. It takes no lock, so it also works in interrupts, and the next call may give another.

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
inline one without the type: `graphics_copy` calls the field `copy`.

- A module makes every call from a thread, between [`device_begin`](#device_begin) and
  `device_end`, and gives the error to [`driver_retry`](#driver_retry). Any call can
  answer `ERROR_NO_ANSWER`; below are only the errors that mean something more.
- Functions marked optional may be NULL in the driver's struct. All of the module's event
  functions are needed.
- **Crash calls** are for kshell after a kernel crash, when nothing else can be trusted.
  They use no interrupts, locks or memory allocation, and the first one starts the
  hardware again from zero. They have no `Device` and no inline function: they are called
  through the driver's struct, without `device_begin`.

## graphics.h

`kernel/devices/graphics.h`. A full-screen picture of one byte per pixel, with a palette, and
a [text mode](#the-text-mode). Windows, the fonts of the picture and the mouse pointer belong to
the layers above. The video may be a separate
chip whose framebuffer the CPU can't reach, so the address of the framebuffer, two pictures
and a palette that changes are each there only where the hardware has them: each
[mode](#graphicsmode) says so. What each platform has: [emulator](emulator.md#screen),
[Nano](nano.md#graphics).

Calls: [`graphics_modes`](#graphics_modes), [`graphics_set_mode`](#graphics_set_mode),
[`graphics_current_mode`](#graphics_current_mode),
[`graphics_show_picture`](#graphics_show_picture),
[`graphics_palette`](#graphics_palette),
[`graphics_set_palette`](#graphics_set_palette),
[`graphics_copy`](#graphics_copy),
[`graphics_set_game_rectangle`](#graphics_set_game_rectangle),
[`graphics_fill`](#graphics_fill).
Text mode: [`graphics_open_text`](#graphics_open_text),
[`graphics_write_text`](#graphics_write_text),
[`graphics_scroll_text`](#graphics_scroll_text),
[`graphics_place_cursor`](#graphics_place_cursor),
[`graphics_close_text`](#graphics_close_text).
Events: [`graphics_frame_event`](#graphics_frame_event),
[`graphics_drawn_event`](#graphics_drawn_event).
Crash calls: [those of the text mode](#crash-calls-of-the-text-mode).

### GraphicsMode

```c fragment
typedef struct {
    uint16_t width, height;
    uint16_t colors;       /* size of the palette, at most 256 */
    MonitorAnswer monitor;
    bool framebuffer;      /* graphics_set_mode gives its address */
    bool two_pictures;
    bool changes_palette;  /* false: its colors are fixed */
    bool game_rectangle;
} GraphicsMode;
```

`monitor` is what the monitor says about the mode: `MONITOR_ACCEPTS`, `MONITOR_REFUSES`,
or `MONITOR_UNKNOWN` if it didn't say. The other four say what the hardware has in this mode,
so that a module knows before it chooses one.

### Framebuffer

```c fragment
typedef struct {
    uint8_t *pixels;
    uint8_t *second;       /* NULL with one picture */
    uint32_t bytes_per_line;
} Framebuffer;
```

The memory that is shown. Each byte is a palette number, and (x, y) is at
`pixels + y * bytes_per_line + x`. It belongs to the driver; the module draws in it. Each of the two
pictures has one address, the same in every mode, and valid for ever, also after the driver
restarts or the device goes away. So a program can map it. In a mode
without a framebuffer all its fields are zero, and the module draws with
[`graphics_copy`](#graphics_copy).

### Color and Rectangle

```c fragment
typedef struct { uint8_t red, green, blue; } Color;
typedef struct { uint16_t x, y, width, height; } Rectangle;
```

### GameRectangle

```c fragment
#define GAME_WIDTH 320
#define GAME_HEIGHT 240

typedef struct {
    const uint8_t *pixels;   /* GAME_WIDTH x GAME_HEIGHT */
    uint32_t bytes_per_line;
    int16_t x, y;            /* of its corner on the screen; part of it may be outside */
    uint8_t key;             /* shown only where the picture has this number */
} GameRectangle;
```

### GraphicsDriver and GraphicsEvents

The fields are the functions below, without `graphics_`. `palette`, `set_palette`,
`set_game_rectangle`, `fill` and the crash calls are optional; the calls of the text mode are not.
Without `set_palette`, `set_game_rectangle` and `fill`, the module keeps the fixed colors, copies
a game in a window into the picture with the nearest colors of the palette, and fills through
`copy`.

### graphics_modes

```c fragment
Error graphics_modes(Device *d, GraphicsMode *list, unsigned size, unsigned *count);
```

Lists the modes that the hardware can produce, in no order of preference: the module
chooses. Fills at most `size` entries. `count` gets how many exist, also when they didn't
all fit.

### graphics_set_mode

```c fragment
Error graphics_set_mode(Device *d, uint16_t width, uint16_t height,
                        uint16_t colors, unsigned pictures, Framebuffer *out);
```

Changes the mode, with 1 picture, or 2 to draw on one while the other is shown. `out` gets
the [framebuffer](#framebuffer), whose addresses never change. In a mode without
a framebuffer, `out` is all zero. A copy or fill in progress ends first.

The pictures of the new mode are black, also when only their number changed, and picture 0 shows.
The palette keeps its colors. Who still draws for the old size draws on the new picture.

320x240 (`GAME_WIDTH` x `GAME_HEIGHT`) is the game mode, where the list has it. It is shown at 2x, in
a signal that the driver chooses by the one that is on, with black around it where the signal is
bigger ([in the emulator](emulator.md#the-game-mode)).

It ends the [game rectangle](#graphics_set_game_rectangle).

- `ERROR_BAD_REQUEST`: not a mode of the list, not 1 or 2 pictures, or 2 in a mode without
  `two_pictures`.
- `ERROR_NO_MEMORY`: no room for a picture, only when it is asked for the first time.

On an error, the old mode stays.

### graphics_current_mode

```c fragment
Error graphics_current_mode(Device *d, GraphicsMode *mode, unsigned *pictures,
                            Framebuffer *out);
```

Gives the mode that was set, with how many pictures, and the same framebuffer as
`graphics_set_mode`. The monitor isn't asked, so `mode->monitor` is `MONITOR_UNKNOWN`.
`ERROR_GONE`: no mode was set.

### graphics_show_picture

```c fragment
Error graphics_show_picture(Device *d, unsigned picture);
```

With 2 pictures, shows picture 0 or 1 (`pixels` or `second`, where there is a framebuffer) from
the next frame on, so
that it never changes halfway. `ERROR_BAD_REQUEST` if there is no such picture.

To draw without the drawing being seen:

```c fragment
graphics_show_picture(d, 1);
wait_for_frame();            /* until graphics_frame_event */
draw(framebuffer.pixels);    /* picture 0 is no longer shown */
graphics_show_picture(d, 0);
```

### graphics_palette

```c fragment
Error graphics_palette(Device *d, void **memory, size_t *size);
```

Optional: `ERROR_NOT_SUPPORTED` where the palette is fixed, or not in reach. Gives the palette
itself, from which each frame is made: what is written there shows from the next frame on. A
frame that starts in the middle of a change has some old colors and some new. It works before the
first mode, when all colors are black. The address never changes and is valid for ever.

The format is the hardware's. On the Nano and in the emulator: 256 `uint16_t`, `0x0RGB`, with 4 bits
for each of red, green and blue.

```c fragment
void *memory;
size_t size;

if (graphics_palette(d, &memory, &size) == OK)
    ((uint16_t *)memory)[5] = 0xf80; /* number 5 is orange */
```

### graphics_set_palette

```c fragment
Error graphics_set_palette(Device *d, unsigned first, unsigned count,
                           const Color *colors);
```

Optional: `ERROR_NOT_SUPPORTED` where the palette is fixed. Changes `count` colors, starting at
number `first`, at the next frame. The driver rounds them to what the hardware has, and writes them
in the memory that [`graphics_palette`](#graphics_palette) gives.
`ERROR_BAD_REQUEST` beyond the mode's colors.

### graphics_copy

```c fragment
Error graphics_copy(Device *d, const uint8_t *from, uint32_t from_bytes_per_line,
                    unsigned picture, const Rectangle *to, int transparent);
```

Starts copying pixels from any memory to a rectangle of a picture, and returns at once. `from`
stays untouched until `graphics_drawn_event`. The pixels of the palette number `transparent`
are skipped, so that what is below them stays; `NO_TRANSPARENT` (-1) copies all. The pixels
beside the rectangle are never disturbed, even if the CPU is drawing there.

`ERROR_BAD_REQUEST` if a copy or fill is running, if the rectangle goes outside the picture,
or if `transparent` is outside -1 to 255.

There are two ways to draw. A window of 200 pixels per line, at (40, 30), in the framebuffer
of a mode that has one:

```c fragment
for (unsigned y = 0; y < 100; y++)
    memcpy(framebuffer.pixels + (30 + y) * framebuffer.bytes_per_line + 40,
           window + y * 200, 200);
```

The same from the module's own buffer, which works in every mode, with palette number 0 as the
transparent color:

```c fragment
Rectangle to = { .x = 40, .y = 30, .width = 200, .height = 100 };

e = graphics_copy(d, window, 200, 0, &to, 0);
if (e == OK)
    wait_for_drawn();        /* until graphics_drawn_event */
```

### graphics_set_game_rectangle

```c fragment
Error graphics_set_game_rectangle(Device *d, const GameRectangle *game,
                                  const Color *palette);
```

Optional. From the next frame on, shows the game's buffer at 2x over the picture, only where
the picture has the number `key`, so that what is drawn there appears in front of the game.
`palette` is the game's 256 colors, or NULL to keep the ones it had, black before the first. They are
rounded as those of the picture. Only one at a time. The buffer is read until a later call takes
effect, at [`graphics_frame_event`](#graphics_frame_event).

The place may be anywhere, also partly or all outside the picture. A NULL `game` ends it, and so do
`graphics_set_mode` and a restart of the driver. The text mode hides it.

`ERROR_BAD_REQUEST`, with nothing changed: no mode was set, the mode has no `game_rectangle`, as
320x240, `pixels` is NULL, or `bytes_per_line` is under 320.

### graphics_fill

```c fragment
Error graphics_fill(Device *d, unsigned picture, const Rectangle *rectangle,
                    uint8_t color);
```

Optional. As `graphics_copy`, but fills the rectangle with one color.

### The text mode

The driver shows a grid of characters in the font [Fortuna](utilities.md#utilitiesfonth) in
place of the picture, which stays as it was. It has an empty border of one character around it,
so it has `width / 7 - 2` columns and `height / 14 - 2` rows (135x36 at 960x540), of the size of the
signal, which in the game mode isn't that of the picture. It is only a
grid with a cursor: a terminal, with its codes and keys, is for a module above.

While it shows, the picture's calls (`graphics_copy`, `graphics_fill`,
`graphics_set_palette`, `graphics_show_picture`) go on working on the picture that isn't seen,
and the frame events go on. `graphics_set_mode` ends it.

```c fragment
typedef struct {
    uint16_t character;    /* Unicode */
    uint8_t ink, paper;    /* 0 to 15 */
} TextCell;
```

The 16 colors are the ANSI ones, whatever the palette of the picture: 0 black, 1 dark red, ...
7 light gray, ... 10 green, ... 15 white. A character that the font doesn't have shows as `?`.

A line in yellow on dark blue, with the cursor after it:

```c fragment
static const char hello[] = "Hello";
TextCell cells[5];
unsigned columns, rows;
bool picture_kept;

for (unsigned i = 0; i < 5; i++)
    cells[i] = (TextCell){ .character = hello[i], .ink = 11, .paper = 4 };
e = graphics_open_text(d, &columns, &rows);
if (e == OK)
    e = graphics_write_text(d, 0, 0, cells, 5);
if (e == OK)
    e = graphics_place_cursor(d, 5, 0, true);
/* ... */
e = graphics_close_text(d, &picture_kept);
```

### graphics_open_text

```c fragment
Error graphics_open_text(Device *d, unsigned *columns, unsigned *rows);
```

Shows an empty grid (spaces, ink 7, paper 0) with the cursor hidden, at the resolution in use,
from the next frame on at the latest, also if the text mode was already open. `columns` and
`rows` get its size. `ERROR_GONE`: no mode was set.

### graphics_write_text

```c fragment
Error graphics_write_text(Device *d, unsigned column, unsigned row,
                          const TextCell *cells, unsigned count);
```

Writes `count` characters within one row; 0 is `OK`. `ERROR_BAD_REQUEST`, with nothing written,
if they don't fit there, a color is above 15 or the text mode isn't open.

### graphics_scroll_text

```c fragment
Error graphics_scroll_text(Device *d, unsigned rows);
```

Moves the text up by `rows`, and empty rows come in below; more rows than there are empties all.
The cursor stays where it is. `ERROR_BAD_REQUEST` if the text mode isn't open.

### graphics_place_cursor

```c fragment
Error graphics_place_cursor(Device *d, unsigned column, unsigned row, bool visible);
```

The cursor is a block of green that blinks, with the character in black. Placing it starts the
blinking again, with the block showing. `ERROR_BAD_REQUEST` outside the grid, also when
hidden, or if the text mode isn't open.

### graphics_close_text

```c fragment
Error graphics_close_text(Device *d, bool *picture_kept);
```

The picture comes back, with its mode, framebuffer address and palette. `picture_kept` false:
its pixels were lost, and all must be drawn again. `OK` too if the text mode wasn't open;
`ERROR_GONE` if no mode was set.

### graphics_frame_event

```c fragment
void graphics_frame_event(Device *d);
```

A new frame is starting. It already uses every `graphics_show_picture` and
`graphics_set_palette` that returned before this, and the last `graphics_set_game_rectangle`,
so the picture no longer shown and the game's previous buffer can be drawn on. Possibly in an
interrupt.

### graphics_drawn_event

```c fragment
void graphics_drawn_event(Device *d);
```

The copy or fill has ended. Comes exactly once for each one accepted, unless the device
goes away: a module that waits for it must also stop waiting in `removed_event`. Possibly
in an interrupt.

### Crash calls of the text mode

```c fragment
Error (*crash_open_text)(unsigned *columns, unsigned *rows);
Error (*crash_write_text)(unsigned column, unsigned row, const TextCell *cells,
                          unsigned count);
Error (*crash_scroll_text)(unsigned rows);
Error (*crash_place_cursor)(unsigned column, unsigned row, bool visible);
```

Optional crash calls, with no `Device`, locks, interrupts or memory allocation. They do as the
calls of the [text mode](#the-text-mode) with the same names. `crash_open_text` starts the video
again from zero, in the mode it had, or in the driver's first one if none was set; it needs no
framebuffer from the caller, but the pixels of the one there was may be lost. It answers `ERROR_GONE` if no mode was
set and this driver can't start without one, as on the [Nano](nano.md#graphics). It can be called again, and then
starts again. The other three answer `ERROR_BAD_REQUEST` if it wasn't called or didn't work.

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

The release of a key may come without its press, which somebody else got
([Restarts](#restarts)): ignore it.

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
[`check`](#check). Crash calls: [`crash_disk_describe`](#crash_disk_describe),
[`crash_disk_read`](#crash_disk_read).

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

### crash_disk_describe

```c fragment
Error (*crash_disk_describe)(DiskInfo *info);
```

Optional crash call. A driver has all three crash calls or none. None of them uses interrupts,
locks, memory allocation or the log.

Starts the disk again from zero and says what is in the slot now, which may be another card than
before. `ERROR_GONE`: no card, or the driver isn't running. `ERROR_NO_ANSWER`: the card doesn't
answer, or there is none and the driver can't tell. `ERROR_NOT_SUPPORTED`: a card of an unknown kind.

### crash_disk_read

```c fragment
Error (*crash_disk_read)(uint64_t sector, uint32_t count, void *to);
Error (*crash_disk_write)(uint64_t sector, uint32_t count, const void *from);
```

Optional crash calls: as `disk_read` and `disk_write`, and they start the disk if nothing did
yet. `crash_disk_write` returns when the disk has saved the data, so there is no crash flush.

## sound.h

`kernel/devices/sound.h`. Plays one finished stream of 16-bit samples, handed over in
pieces of a fixed size. Mixing, notes and other formats belong to the module.

Calls: [`sound_describe`](#sound_describe), [`sound_set_playing`](#sound_set_playing),
[`sound_play`](#sound_play), [`sound_set_volume`](#sound_set_volume).
Events: [`sound_finished_event`](#sound_finished_event),
[`sound_gap_event`](#sound_gap_event),
[`sound_volume_changed_event`](#sound_volume_changed_event).

### SoundInfo

```c fragment
typedef struct {
    unsigned rate;          /* samples per second: 48,000 on the Nano */
    unsigned channels;      /* 1 or 2; 1 on the Nano */
    unsigned piece_samples; /* per channel: 240 on the Nano (5 ms) */
    unsigned pieces;        /* that the driver holds: 6 on the Nano (30 ms) */
} SoundInfo;
```

### sound_describe

```c fragment
Error sound_describe(Device *d, SoundInfo *info);
```

Gets the format the device wants. It never changes while the device exists.

### sound_set_playing

```c fragment
Error sound_set_playing(Device *d, bool playing);
```

Starts or stops playing, and switches the speaker's amplifier on or off. Stopping is
immediate: the pieces not played yet are dropped, each with its `sound_finished_event`.

### sound_play

```c fragment
Error sound_play(Device *d, const int16_t *piece);
```

Hands over the next piece, and returns at once. A piece has `piece_samples` samples per
channel; with 2 channels, left and right alternate. It stays untouched until its
`sound_finished_event`.

`ERROR_BAD_REQUEST` if not playing, or if the driver already holds all the pieces it can.

The module fills the driver at the start, then hands over one piece for each that ends:

```c fragment
e = sound_set_playing(d, true);
for (unsigned i = 0; e == OK && i < info.pieces; i++)
    e = sound_play(d, mix_next_piece());
while (e == OK && playing) {
    wait_for_finished();     /* until sound_finished_event, or removed_event */
    e = sound_play(d, mix_next_piece());
}
```

### sound_set_volume

```c fragment
Error sound_set_volume(Device *d, unsigned volume);
```

Sets the volume, from 0 (silent) to 100. Works also while not playing.
`ERROR_BAD_REQUEST` above 100.

### sound_finished_event

```c fragment
void sound_finished_event(Device *d);
```

The oldest piece has ended, and its memory is free again. Comes exactly once for each
piece accepted, in order, unless the device goes away. Possibly in an interrupt.

### sound_gap_event

```c fragment
void sound_gap_event(Device *d, unsigned samples);
```

No piece was ready in time, so this many samples of silence were played instead. Possibly
in an interrupt.

### sound_volume_changed_event

```c fragment
void sound_volume_changed_event(Device *d, unsigned volume);
```

A button or knob on the device changed the volume. Not sent for `sound_set_volume`. From a
thread.

## network.h

`kernel/devices/network.h`. Names, TCP, UDP and ping. TCP/IP itself is in the driver.
Waiting, time limits and what programs see belong to the module.

Names and ping: [`network_find_address`](#network_find_address),
[`network_find_name`](#network_find_name), [`network_ping`](#network_ping),
[`network_cancel`](#network_cancel).

TCP: [`network_connect`](#network_connect), [`network_serve`](#network_serve),
[`network_accept`](#network_accept), [`network_send`](#network_send) and
`network_receive`, [`network_end_sending`](#network_end_sending).

UDP: [`network_open_udp`](#network_open_udp), [`network_send_to`](#network_send_to) and
`network_receive_from`.

Both: [`network_close`](#network_close),
[`network_local_address`](#network_local_address),
[`network_set_option`](#network_set_option) and `network_get_option`.

Interfaces: [`network_interfaces`](#network_interfaces),
[`network_set_interface`](#network_set_interface),
[`network_set_name`](#network_set_name).

Events: [`network_address_found_event`](#network_address_found_event) and
`network_name_found_event`, [`network_ping_event`](#network_ping_event),
[`network_connected_event`](#network_connected_event),
[`network_visitor_event`](#network_visitor_event), `network_data_event` and
`network_room_event`, [`network_failed_event`](#network_failed_event),
[`network_interfaces_changed_event`](#network_interfaces_changed_event).

### No call waits

Every call returns at once. What takes time ends with an event, always from a thread.

- `owner` is the module's own pointer, given back in each event, so that it knows which
  connection, search or ping the event is about.
- `out` is filled in before any event for that connection.
- An event function never makes a call. It notes what happened and wakes a thread.
- Too many connections: `ERROR_NO_MEMORY`.
- If the device goes away, its connections go with it: the module doesn't close them, and
  the programs that used them get an error.

Sending and receiving follow one rule: call until the answer is
`ERROR_NETWORK_TRY_LATER`, then wait for the event.

### A TCP connection, from beginning to end

```
module                                 driver
network_connect             ------>
                            <------    network_connected_event
network_send   OK, sent 512 ------>
network_send   TRY_LATER    ------>    its memory is full
                            <------    network_room_event
network_send   OK, sent 88  ------>
network_end_sending         ------>
                            <------    network_data_event
network_receive OK, got 900 ------>
network_receive TRY_LATER   ------>    nothing more for now
                            <------    network_data_event
network_receive OK, got 0   ------>    the other side has ended
network_close               ------>
```

In the module's thread, with `wait_for_event` standing for its own waiting, with a time
limit, until one of this connection's events has come:

```c fragment
NetworkConnection *c;
size_t sent, got;

e = network_connect(d, NULL, &address, request, &c);
if (e != OK)
    return e;

/* Until it is connected, sending answers ERROR_NETWORK_TRY_LATER. */
for (size_t done = 0; e == OK && done < size; ) {
    e = network_send(d, c, data + done, size - done, &sent);
    if (e == OK)
        done += sent;
    else if (e == ERROR_NETWORK_TRY_LATER)
        e = wait_for_event(request); /* OK, or network_failed_event's error */
}
if (e == OK)
    e = network_end_sending(d, c);

while (e == OK) {
    e = network_receive(d, c, buf, sizeof buf, &got);
    if (e == OK && got == 0)
        break;                       /* the other side has ended */
    if (e == OK)
        use(buf, got);
    else if (e == ERROR_NETWORK_TRY_LATER)
        e = wait_for_event(request);
}
network_close(d, c);                 /* also after an error */
```

### NetworkAddress

```c fragment
typedef struct {
    bool v6;
    uint8_t bytes[16];   /* the first 4 are used in IPv4 */
    uint16_t port;       /* 0 where a port makes no sense */
} NetworkAddress;
```

### This side's address

`network_connect` (`from`), `network_serve` and `network_open_udp` (`at`) are told which of this
computer's addresses and ports to use:

- All bytes 0 is any address of this computer, and port 0 any free one, each by itself.
- A server or UDP port at one address is reached only there; at 127.0.0.1, only from this
  computer.

| Error | When |
|---|---|
| `ERROR_BAD_REQUEST` | this computer doesn't have the address now |
| `ERROR_NETWORK_PORT_IN_USE` | the port is taken |
| `ERROR_NOT_SUPPORTED` | an IPv6 address |

### NetworkConnection

```c fragment
typedef struct NetworkConnection NetworkConnection;
```

The driver's own: a TCP connection, a TCP server or a UDP port. The module only keeps the
pointer.

### NetworkInterface

```c fragment
typedef struct {
    char name[16];       /* "wifi", "ethernet" */
    bool connected;
    bool automatic;      /* gets its addresses from the network (DHCP) */
    NetworkAddress address, gateway, name_server;
    uint8_t prefix;      /* size of the local network: 24 is 255.255.255.0 */
} NetworkInterface;
```

### NetworkDriver and NetworkEvents

The fields are the functions of this header. Only `find_name` is optional.

### network_find_address

```c fragment
Error network_find_address(Device *d, const char *name, void *owner);
```

Looks up the addresses of a name. The answer is a `network_address_found_event`. Each
search needs its own `owner`.

### network_find_name

```c fragment
Error network_find_name(Device *d, const NetworkAddress *address, void *owner);
```

Optional. The same for the name of an address; the answer is a `network_name_found_event`.

### network_ping

```c fragment
Error network_ping(Device *d, const NetworkAddress *to, unsigned size,
                   void *owner);
```

Sends one ping with `size` bytes of data. The answer, if any, is a `network_ping_event`.
Repeating it, counting, and giving up after a while belong to the module or the program.
Each ping needs its own `owner`.

### network_cancel

```c fragment
Error network_cancel(Device *d, void *owner);
```

Gives up a search or a ping. No event comes for it after this returns.

### network_connect

```c fragment
Error network_connect(Device *d, const NetworkAddress *from,
                      const NetworkAddress *to, void *owner,
                      NetworkConnection **out);
```

Starts a TCP connection. Ends with a `network_connected_event` or a
`network_failed_event`. Until then, sending and receiving give `ERROR_NETWORK_TRY_LATER`.

`from` is [this side's address](#this-sides-address), or NULL for any address and port. One port
can have connections to several places at once, but only one to each:
`ERROR_NETWORK_PORT_IN_USE`. After it is closed, the next one to the same place can use the port
again at once.

The port of a server of this computer is refused in the emulator, and accepted on the Nano.

### network_serve

```c fragment
Error network_serve(Device *d, const NetworkAddress *at, void *owner,
                    NetworkConnection **out);
```

Waits for visitors on a TCP port, at [this side's address](#this-sides-address) `at`. Each one
gives a `network_visitor_event`.

`ERROR_NETWORK_PORT_IN_USE` if another server has the port, but not because of an old
connection of a server that ended a moment ago. On the Nano, a server at one address and a server
at any address can have the same port.

### network_accept

```c fragment
Error network_accept(Device *d, NetworkConnection *server, void *owner,
                     NetworkConnection **out, NetworkAddress *from);
```

Accepts the next visitor of a server. `out` is its connection, whose events will have this
`owner`, and `from` says who it is. `ERROR_NETWORK_TRY_LATER` if there is none.

### network_open_udp

```c fragment
Error network_open_udp(Device *d, const NetworkAddress *at, void *owner,
                       NetworkConnection **out);
```

Opens a UDP port at [this side's address](#this-sides-address) `at`, for sending, also to the
whole local network, and receiving. `ERROR_NETWORK_PORT_IN_USE` if another has it.

### network_send

```c fragment
Error network_send(Device *d, NetworkConnection *connection, const void *from,
                   size_t size, size_t *sent);
Error network_receive(Device *d, NetworkConnection *connection, void *to,
                      size_t size, size_t *got);
```

TCP. Sends or receives as much as is possible now; `sent` and `got` say how much.

- `ERROR_NETWORK_TRY_LATER`: nothing is possible now. A `network_room_event` or
  `network_data_event` tells when to try again.
- `ERROR_NETWORK_CONNECTION_LOST`: the connection broke.

Receiving gives `OK` with `got` 0 when the other side has ended.

### network_send_to

```c fragment
Error network_send_to(Device *d, NetworkConnection *connection,
                      const NetworkAddress *to, const void *from, size_t size);
Error network_receive_from(Device *d, NetworkConnection *connection,
                           NetworkAddress *from, void *to, size_t size,
                           size_t *got);
```

UDP. Sends or receives one whole message. If a message doesn't fit in `size`, the rest is
lost and `got` has its real size. `ERROR_NETWORK_TRY_LATER` as in `network_send`.

### network_end_sending

```c fragment
Error network_end_sending(Device *d, NetworkConnection *connection);
```

TCP: "I have nothing more to send". Receiving goes on.

### network_close

```c fragment
Error network_close(Device *d, NetworkConnection *connection);
```

Ends any connection or server, and returns at once. What was already accepted for sending
is still sent; what wasn't read yet is lost. No event comes for it after this returns, and
`connection` is no longer valid.

### network_local_address

```c fragment
Error network_local_address(Device *d, NetworkConnection *connection,
                            NetworkAddress *out);
```

Gets this side's address and port, such as the port that `network_open_udp` chose.

### network_set_option

```c fragment
Error network_set_option(Device *d, NetworkConnection *connection,
                         NetworkOption option, int value);
Error network_get_option(Device *d, NetworkConnection *connection,
                         NetworkOption option, int *value);
```

The options, both 0 or 1:

- `NETWORK_KEEPALIVE`: checks now and then whether the other side is still there.
- `NETWORK_NO_DELAY`: sends small pieces at once, without waiting to join them.

### network_interfaces

```c fragment
Error network_interfaces(Device *d, NetworkInterface *list, unsigned size,
                         unsigned *count);
```

Lists the interfaces. Fills at most `size` entries; `count` gets how many exist.

### network_set_interface

```c fragment
Error network_set_interface(Device *d, const NetworkInterface *interface);
```

Changes the addresses of the interface with this name, or makes them automatic.
`ERROR_BAD_REQUEST` if there is none with this name.

### network_set_name

```c fragment
Error network_set_name(Device *d, const char *name);
bool network_name_is_right(const char *name);
```

Optional. The computer's name, told to the router the next time that an interface asks for an address. The driver
forgets it when it stops. `ERROR_BAD_REQUEST` unless it has 1 to 63 letters, digits and hyphens, without a hyphen
at either end: `network_name_is_right` says so, and the driver never sees a wrong one. The Nano's takes at most 32
letters, IDF's limit: a longer one is `ERROR_BAD_REQUEST` too, and changes nothing.

### network_address_found_event

```c fragment
void network_address_found_event(Device *d, void *owner, Error error,
                                 const NetworkAddress *list, unsigned count);
void network_name_found_event(Device *d, void *owner, Error error,
                              const char *name);
```

A search ended. With an error, such as `ERROR_NETWORK_NOT_FOUND`, the list is empty or the
name is NULL. Both are valid only during the event.

### network_ping_event

```c fragment
void network_ping_event(Device *d, void *owner, Error error,
                        uint32_t microseconds);
```

The answer to a ping arrived, after this many microseconds. With an error, such as
`ERROR_NETWORK_UNREACHABLE`, nobody could be reached. If no answer ever comes, neither
does this event.

### network_connected_event

```c fragment
void network_connected_event(Device *d, void *owner);
```

The TCP connection is open.

### network_visitor_event

```c fragment
void network_visitor_event(Device *d, void *owner); /* network_accept */
void network_data_event(Device *d, void *owner);    /* network_receive */
void network_room_event(Device *d, void *owner);    /* network_send */
```

Each says that the call beside it, or its UDP version, is worth making. They come for the
first visitor or data, and whenever there may be something new after a call answered
`ERROR_NETWORK_TRY_LATER`. They can be a false alarm: the call then gives the same answer
again. The other side's end counts as data.

### network_failed_event

```c fragment
void network_failed_event(Device *d, void *owner, Error error);
```

A TCP connection broke, or couldn't be opened; only `network_close` is left. Never comes
for UDP.

- `ERROR_NETWORK_REFUSED`: the computer is there, but nobody serves that port.
- `ERROR_NETWORK_UNREACHABLE`: no way to that address.
- `ERROR_NETWORK_CONNECTION_LOST`: it was open, and broke.

### network_interfaces_changed_event

```c fragment
void network_interfaces_changed_event(Device *d);
```

An interface was connected, disconnected or got another address: call
`network_interfaces`.

## wifi.h

`kernel/devices/wifi.h`. Searching, joining and leaving networks. Remembering networks,
choosing one and trying again belong to the module. What goes through the network is in
[network.h](#networkh).

Calls: [`wifi_set_on`](#wifi_set_on), [`wifi_set_country`](#wifi_set_country),
[`wifi_search`](#wifi_search), [`wifi_stop_search`](#wifi_stop_search),
[`wifi_join`](#wifi_join), [`wifi_leave`](#wifi_leave), [`wifi_signal`](#wifi_signal).
Events, always from a thread: [`wifi_nearby_event`](#wifi_nearby_event),
[`wifi_search_ended_event`](#wifi_search_ended_event),
[`wifi_joined_event`](#wifi_joined_event), [`wifi_dropped_event`](#wifi_dropped_event).

The radio starts off. While it is off, all calls but the first two give
`ERROR_BAD_REQUEST`.

Joining a network, from the start:

```c fragment
e = wifi_set_country(d, "BR");       /* only while the radio is off */
if (e == OK)
    e = wifi_set_on(d, true);
if (e == OK)
    e = wifi_join(d, "home", password);
if (e == OK)
    e = wait_for_joined();           /* the error of wifi_joined_event */
if (e == ERROR_WIFI_WRONG_PASSWORD)
    ask_again();
```

After the `wifi_joined_event`, the address comes with a
[`network_interfaces_changed_event`](#network_interfaces_changed_event).

### WifiNetwork

```c fragment
typedef struct {
    char name[33];
    int signal;          /* in dBm: -40 is strong, -90 almost nothing */
    bool needs_password;
} WifiNetwork;
```

### wifi_set_on

```c fragment
Error wifi_set_on(Device *d, bool on);
```

Turns the radio on or off. Off also ends the search and leaves the network.

### wifi_set_country

```c fragment
Error wifi_set_country(Device *d, const char *code);
```

Sets the country, which decides the channels allowed: two letters, such as "BR".
`ERROR_BAD_REQUEST` while the radio is on: the module turns it off and on again around the
change.

### wifi_search

```c fragment
Error wifi_search(Device *d, unsigned seconds);
```

Searches for this many seconds, and returns at once. Each network found gives a
`wifi_nearby_event`, and the end one `wifi_search_ended_event`. `ERROR_BAD_REQUEST` if a
search is running, or if `seconds` is 0.

### wifi_stop_search

```c fragment
Error wifi_stop_search(Device *d);
```

Ends the search now. No nearby or search ended event comes for it after this returns.
Harmless if there is none.

### wifi_join

```c fragment
Error wifi_join(Device *d, const char *name, const char *password);
```

Joins a network, leaving the present one, and returns at once. Ends with one
`wifi_joined_event`. `password` is NULL if there is none. The network doesn't need to have
been found by a search.

### wifi_leave

```c fragment
Error wifi_leave(Device *d);
```

Leaves the network, or gives up joining. No joined or dropped event comes for it after
this.

### wifi_signal

```c fragment
Error wifi_signal(Device *d, int *signal);
```

The present signal of the joined network, in dBm. `ERROR_BAD_REQUEST` if there is none.

### wifi_nearby_event

```c fragment
void wifi_nearby_event(Device *d, const WifiNetwork *network);
```

The search found a network, or found it again, perhaps with another signal. There is one
event for all the access points with the same name, with the strongest signal. `network`
is valid only during the event.

### wifi_search_ended_event

```c fragment
void wifi_search_ended_event(Device *d);
```

The time is over. Every network in range was reported at least once, if the time was
enough for all channels: about 3 seconds, an estimate not measured yet.

### wifi_joined_event

```c fragment
void wifi_joined_event(Device *d, Error error);
```

Joining ended: `OK`, `ERROR_WIFI_WRONG_PASSWORD` or `ERROR_WIFI_NOT_IN_RANGE`. Comes
within 30 seconds.

### wifi_dropped_event

```c fragment
void wifi_dropped_event(Device *d);
```

The connection was lost. The driver doesn't try again: the module decides when.

## bluetooth.h

`kernel/devices/bluetooth.h`. Searching and pairing. A paired keyboard or mouse that
connects is announced by its own driver, as an ordinary [keyboard](#keyboardh) or
[mouse](#mouseh). Remembering the pairings belongs to the module, [bluetooth](bluetooth.md).

Calls: [`bluetooth_set_on`](#bluetooth_set_on),
[`bluetooth_set_paired`](#bluetooth_set_paired), [`bluetooth_search`](#bluetooth_search),
[`bluetooth_stop_search`](#bluetooth_stop_search), [`bluetooth_pair`](#bluetooth_pair),
[`bluetooth_stop_pairing`](#bluetooth_stop_pairing).
Events, always from a thread: [`bluetooth_nearby_event`](#bluetooth_nearby_event),
[`bluetooth_search_ended_event`](#bluetooth_search_ended_event),
[`bluetooth_type_number_event`](#bluetooth_type_number_event),
[`bluetooth_paired_event`](#bluetooth_paired_event),
[`bluetooth_connected_event`](#bluetooth_connected_event).

The radio starts off. While it is off, all calls but the first two give
`ERROR_BAD_REQUEST`.

Pairing a keyboard:

```
module                                 driver
bluetooth_search(d, 30)     ------>
                            <------    bluetooth_nearby_event: "Rii RK302"
bluetooth_stop_search       ------>
bluetooth_pair(d, &a, true) ------>
                            <------    bluetooth_type_number_event: 42317
  shows "type 042317"                  the user types it on the new keyboard
                            <------    bluetooth_paired_event: OK, the keys
  saves the pairing
bluetooth_set_paired        ------>    the whole list, with the new one
                            <------    device_add, by the keyboard's driver
```

The `device_add` may also come before the `bluetooth_paired_event`.

### BluetoothPeer

```c fragment
typedef struct {
    uint8_t bytes[6];
    bool random;         /* made up by the peer */
} BluetoothAddress;

typedef struct {
    BluetoothAddress address;
    char name[48];       /* empty if it doesn't say */
    BluetoothKind kind;
    int8_t signal;       /* in dBm, such as -60; 0 if not known */
} BluetoothPeer;
```

Something with Bluetooth out there, not yet connected. `kind` is `BLUETOOTH_KEYBOARD`,
`BLUETOOTH_MOUSE` or `BLUETOOTH_OTHER`. `signal` is the average of the last second,
since single ones jump by up to 20 dB: the closer to 0, the stronger.

### BluetoothPairing

```c fragment
typedef struct {
    BluetoothPeer peer;
    uint16_t keys_size;
    uint8_t keys[256];   /* only the driver understands them */
} BluetoothPairing;
```

What must be kept so that a paired peer connects again. The `signal` of its `peer` means
nothing.

### bluetooth_set_on

```c fragment
Error bluetooth_set_on(Device *d, bool on);
```

Turns the radio on or off. Off also ends searching and pairing, and disconnects
everything. It may return before the radio is ready: what is asked for meanwhile, such as a
search, begins when it is.

### bluetooth_set_paired

```c fragment
Error bluetooth_set_paired(Device *d, const BluetoothPairing *list,
                           unsigned count);
```

Gives the paired peers, replacing the previous list. The driver connects to them by itself
whenever they appear, and disconnects those no longer in the list, which is how one is
forgotten.

### bluetooth_search

```c fragment
Error bluetooth_search(Device *d, unsigned seconds);
```

Searches for this many seconds, and returns at once. Ends with one
`bluetooth_search_ended_event`. `ERROR_BAD_REQUEST` if a search is running, or if
`seconds` is 0.

### bluetooth_stop_search

```c fragment
Error bluetooth_stop_search(Device *d);
```

Ends the search now. No nearby or search ended event comes for it after this returns.
Harmless if there is none.

### bluetooth_pair

```c fragment
Error bluetooth_pair(Device *d, const BluetoothAddress *address,
                     bool number_required);
```

Starts pairing with a peer found by a search. Ends with one `bluetooth_paired_event`,
within 60 seconds. One at a time: otherwise `ERROR_BAD_REQUEST`.

Typing a number proves that the peer is the one in the user's hands. With
`number_required`, a pairing that ends without the number confirmed is undone: nothing is
kept, the peer is disconnected, no keyboard or mouse appears, and the event brings
`ERROR_BLUETOOTH_NO_NUMBER`. Without it, the number is still shown if the peer can type it.

### bluetooth_stop_pairing

```c fragment
Error bluetooth_stop_pairing(Device *d);
```

Gives up pairing. No type number or paired event comes for it after this returns. Harmless
if there is none.

### bluetooth_nearby_event

```c fragment
void bluetooth_nearby_event(Device *d, const BluetoothPeer *peer);
```

The search found a peer, or learned more about it, such as its name. `peer` is valid only
during the event.

### bluetooth_search_ended_event

```c fragment
void bluetooth_search_ended_event(Device *d);
```

The search's time is over.

### bluetooth_type_number_event

```c fragment
void bluetooth_type_number_event(Device *d, uint32_t number);
```

Show this number, to be typed on the new keyboard: always 6 digits, with zeros in front.
Doesn't come for peers that can't type, such as a mouse.

### bluetooth_paired_event

```c fragment
void bluetooth_paired_event(Device *d, Error error,
                            const BluetoothPairing *pairing);
```

Pairing ended. With `OK`, `pairing` is what to keep, and the peer is already connected:
the module adds it to the list of `bluetooth_set_paired`. It is valid only during the
event. With an error, it is NULL.

The address in it is the peer's permanent one, which may differ from the one it was found
with. This is the one to keep.

- `ERROR_BLUETOOTH_NOT_PAIRED`: a wrong number, or a peer that refused or went away.
- `ERROR_BLUETOOTH_NO_NUMBER`: the number was required, and the peer paired only without it.

### bluetooth_connected_event

```c fragment
void bluetooth_connected_event(Device *d, const BluetoothAddress *address,
                               bool connected);
```

A peer of the list of `bluetooth_set_paired` connected or disconnected, also because the radio
was turned off or the list has it no longer. `address` is the permanent one, and valid only during
the event. It comes only for changes, and not while the driver stops: then all are disconnected.

For a peer that is being paired, it may come before the `bluetooth_paired_event`.

## rtc.h

`kernel/devices/rtc.h`. A clock that goes on while the computer is off. Time zones and the
time from the network belong to the module. `RtcEvents` has only `common`.

### rtc_read

```c fragment
Error rtc_read(Device *d, int64_t *utc_us, bool *trusted);
```

Reads the time, in UTC: microseconds since 1970. `trusted` is false if the clock may have
lost it, as after a power cut without a battery. Some clocks only count whole seconds.

### rtc_set

```c fragment
Error rtc_set(Device *d, int64_t utc_us);
```

Sets the time. From then on it is trusted. A time before 1970 is `ERROR_BAD_REQUEST` on the Nano;
the emulator takes it.

## nvram.h

`kernel/devices/nvram.h`. Small named values that survive power-off. `NvramEvents` has only
`common`. In the kernel only [stored.h](stored.md) hears of this device; the other modules call that.

A name has 1 to `NVRAM_NAME_MAX` (15) characters, and a value 1 to `NVRAM_VALUE_MAX`
(4096) bytes; others give `ERROR_BAD_REQUEST`. Write only what really changed: on the
Nano, writing may disturb the picture.

### nvram_get

```c fragment
Error nvram_get(Device *d, const char *name, void *to, size_t size,
                size_t *got);
```

Gets a value. `got` is its real size.

- `ERROR_NVRAM_NO_VALUE`: there is none with this name.
- `ERROR_BAD_REQUEST`: it is larger than `size`. Nothing is copied.

### nvram_set

```c fragment
Error nvram_set(Device *d, const char *name, const void *from, size_t size);
```

Saves a value, replacing the old one. After `OK` it survives a power cut; a power cut
before that leaves the old value or the new one, never a mix. `ERROR_NVRAM_FULL` if there
is no room. Replacing a value may need room for both, the old one and the new one.

### nvram_remove

```c fragment
Error nvram_remove(Device *d, const char *name);
```

Removes a value. `ERROR_NVRAM_NO_VALUE` if there is none.

## i2c.h

`kernel/devices/i2c.h`. An I2C bus, for programs that talk to chips on it, through the module
[i2c](i2c.md). Drivers of the same platform reach the bus's driver by name instead. `I2cEvents` has
only `common`.

Besides `exchange`, the driver may fill in `own_chips`: the addresses of the chips that other drivers
use, with a 0 after the last.

### i2c_exchange

```c fragment
Error i2c_exchange(Device *d, uint8_t address, const void *out, size_t out_size,
                   void *in, size_t in_size);
```

One exchange with the chip at `address` (7 bits, without the read/write bit): sends
`out_size` bytes, then receives `in_size`, without letting anyone in between. A size of 0
leaves that half out; with both 0, it only asks whether someone is there. Each is at most
`I2C_SIZE_MAX` (4096); more gives `ERROR_BAD_REQUEST`.

`ERROR_I2C_NOBODY` if no chip answers at this address, or if it refuses a byte. That
causes no restart, since the bus works; a stuck bus is `ERROR_NO_ANSWER`.

Most chips take the number of a register first. This reads 7 bytes from register 0:

```c fragment
uint8_t reg = 0, values[7];

e = i2c_exchange(d, 0x68, &reg, 1, values, sizeof values);
```

### i2c_is_own_chip

```c fragment
bool i2c_is_own_chip(const Device *d, uint8_t address);
```

Whether the address is in the driver's `own_chips`. Programs may only read these: a wrong write
could stop the sound, or damage the description that a monitor keeps.
