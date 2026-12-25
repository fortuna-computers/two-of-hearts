# Device types: screen, keyboard, mouse, disk, serial (5.2b)

**Goal:** the headers in `kernel/devices/` that drivers fill in and kernel modules call. After 5.2a. No module and no real driver here: 6.3 and 6.4 bring the drivers.

## Decisions

What each call does and why: `design.md` "Screen", "Keyboard and mouse", "Disk", "Serial", and the decisions named there. The pattern (`XDriver`, `XEvents`): `kernel/driver.h`. DECISIONS "Drivers: device types, layers and restarts (5.2)".

## For every header

- `XDriver` (filled in by the driver) starts with `Driver common`, `XEvents` (filled in by the module) with `DeviceEvents common`. Each header has, in this order and under these titles: types, the two structs, calls, events. All functions return `Error` unless shown otherwise.
- Each event has a `static inline` function that the driver calls, which does nothing without a module: `keyboard_key_event(d, key, pressed)` calls the module's `key_event`.
- Each call with a `Device` has one too, for the modules: `keyboard_set_lights(d, lights)` finds the driver by `d->driver` and returns `ERROR_NOT_SUPPORTED` if the function is NULL (`drivers-common.md` or, once developed, `kernel/driver.h`). Calls without a `Device` (the disk's `check`, the crash calls) are made through the driver's struct.
- Event functions in a module return at once and never call a driver, also when the event comes from a thread: they note what happened and wake a thread.
- "Optional" functions may be NULL. The others may not.
- Crash calls are optional except serial's, take no `Device`, and use no interrupts, locks or memory allocation. The first one starts the hardware again from zero.

## `screen.h`

Approved by Andre call by call; the comments go in the header as they are. These are the inline functions; in `ScreenDriver` the fields have the same names without `screen_` (`set_mode`), except the crash call.

```c
typedef enum { MONITOR_UNKNOWN, MONITOR_ACCEPTS, MONITOR_REFUSES } MonitorAnswer;
typedef struct {
    uint16_t width, height;
    uint16_t colors;          /* size of the palette, at most 256 */
    MonitorAnswer monitor;
} ScreenMode;
/* One byte per pixel, a palette number: (x, y) is at pixels + y * bytes_per_line + x. */
typedef struct { uint8_t *pixels; uint8_t *second; /* NULL with one picture */ uint32_t bytes_per_line; } Framebuffer;
typedef struct { uint8_t red, green, blue; } Color;
typedef struct { uint16_t x, y, width, height; } Rectangle;

/* ---- Calls: from the module to the driver ---- */

/* Lists the modes the hardware can produce, and for each whether the monitor accepts it.
   Fills at most `size` entries; `count` gets how many exist, even if they didn't all fit. */
Error screen_modes(Device *, ScreenMode *list, unsigned size, unsigned *count);

/* Changes the mode, with 1 picture or 2 (to draw on one while the other is shown).
   `out` gets the framebuffer's new address: the old one is no longer valid.
   Ends a running copy or fill first. On an error, the old mode stays. */
Error screen_set_mode(Device *, uint16_t width, uint16_t height, uint16_t colors,
                      unsigned pictures, Framebuffer *out);

/* With 2 pictures: shows picture 0 or 1 from the next frame on. */
Error screen_show_picture(Device *, unsigned picture);

/* Changes `count` colors of the palette, starting at `first`, at the next frame.
   The driver rounds them to what the hardware has. ERROR_BAD_REQUEST beyond the mode's colors. */
Error screen_set_palette(Device *, unsigned first, unsigned count, const Color *colors);

/* Optional. Gives one rectangle of the screen its own palette, for a game in a window:
   as many colors as the mode has. Only one rectangle at a time; NULL ends it. */
Error screen_set_rectangle_palette(Device *, const Rectangle *, const Color *colors);

/* Optional. Starts copying pixels from any memory to a rectangle of a picture, and returns
   at once. `from` must stay untouched until screen_drawn_event. Pixels beside the rectangle are
   never disturbed, even if the CPU is drawing there. ERROR_BAD_REQUEST if a copy or fill is
   running, or if the rectangle goes outside the picture. */
Error screen_copy(Device *, const uint8_t *from, uint32_t from_bytes_per_line,
                  unsigned picture, const Rectangle *to);

/* Optional. The same, but fills the rectangle with one color. */
Error screen_fill(Device *, unsigned picture, const Rectangle *, uint8_t color);

/* ---- Events: from the driver to the module, possibly in an interrupt ---- */

/* A new frame is starting. It already uses every screen_show_picture and screen_set_palette
   that returned before this, so the picture no longer shown can be drawn on. */
void screen_frame_event(Device *);

/* The copy or fill has ended. Comes exactly once for each one accepted, unless the device
   goes away. */
void screen_drawn_event(Device *);

/* ---- Crash call: a field of ScreenDriver, for kshell ---- */

/* Optional. After a kernel crash: starts the video again from zero in this mode, without
   interrupts, locks or memory allocation. The framebuffer goes in `memory`, or stays where
   it is if `memory` is NULL (ERROR_NO_MEMORY if it is too small for the mode). */
Error (*crash_screen_set_mode)(uint16_t width, uint16_t height, uint16_t colors,
                               void *memory, size_t size, Framebuffer *out);
```

On the Nano (for 5.x, not tested): the copying hardware bypasses the cache, whose lines have 64 bytes, so the driver has to do a rectangle's edges another way, such as with the CPU.

## `keyboard.h`, `mouse.h`

Approved by Andre; the comments go in the headers as they are.

```c
/* ==== keyboard.h ==== */

enum { LIGHT_NUM_LOCK = 1, LIGHT_CAPS_LOCK = 2, LIGHT_SCROLL_LOCK = 4 };

/* Turns the keyboard's lights on or off: the sum of the LIGHT_ values that should be on.
   A keyboard without lights returns ERROR_NOT_SUPPORTED. */
Error keyboard_set_lights(Device *, unsigned lights);

/* Event, possibly in an interrupt. A key went down or up. `key` is its number in the USB
   standard (HID), which depends on its position and not on what is printed on it: 4 is the
   key next to Caps Lock. Sent only when the key really changes, never repeated while held. */
void keyboard_key_event(Device *, uint16_t key, bool pressed);

/* ==== mouse.h ==== */

/* The mouse has no calls, only events, all possibly in an interrupt. If the mouse reports a
   movement and a click together, the movement is sent first. */

/* The mouse moved this much since the last event. Right and down are positive. */
void mouse_move_event(Device *, int x, int y);

/* A button went down or up. 1 is left, 2 right, 3 middle; others follow from 4. */
void mouse_button_event(Device *, unsigned button, bool pressed);

/* The wheel turned this many steps. Up (away from the hand) is positive. */
void mouse_wheel_event(Device *, int steps);
```

The driver does nothing about keys held when a device goes away: the module releases them.

## `disk.h`

Approved by Andre; the comments go in the header as they are.

```c
typedef struct {
    uint32_t sector_size;                 /* bytes, normally 512 */
    uint64_t sectors;
    bool read_only;
    char maker[16], name[32], serial_number[32]; /* tell one card from another */
} DiskInfo;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*describe)(Device *, DiskInfo *);
    Error (*read)(Device *, uint64_t sector, uint32_t count, void *to);
    Error (*write)(Device *, uint64_t sector, uint32_t count, const void *from);
    Error (*flush)(Device *);

    /* Optional. Asks now whether there is a card. If that changed, the driver calls device_add
       or device_remove before returning. OK with an empty slot too. NULL: the hardware tells
       by itself, as USB does. It has no Device, since an empty slot has none. */
    Error (*check)(void);

    /* Optional. After a kernel crash: as read and write, without interrupts, locks or memory
       allocation. The first call starts the disk again from zero. */
    Error (*crash_disk_read)(uint64_t sector, uint32_t count, void *to);
    Error (*crash_disk_write)(uint64_t sector, uint32_t count, const void *from);
} DiskDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;                  /* a card was added or removed; no events of its own */
} DiskEvents;

/* ---- Calls: from the module to the driver, one at a time per disk ----
   ERROR_DISK_DAMAGED: the disk answers, but can't read or write that sector. */

/* Gets the disk's size and identity. */
Error disk_describe(Device *, DiskInfo *);

/* Reads `count` sectors, starting at `sector`. Returns when they are in `to`, which can be
   any memory. ERROR_BAD_REQUEST beyond the end. After an error, `to` may be half filled. */
Error disk_read(Device *, uint64_t sector, uint32_t count, void *to);

/* Writes `count` sectors, starting at `sector`. The disk may still be saving them when this
   returns: see disk_flush. ERROR_NOT_SUPPORTED if it is read-only. After an error, any of
   these sectors may have the old or the new data. */
Error disk_write(Device *, uint64_t sector, uint32_t count, const void *from);

/* Returns when everything written so far would survive a power cut. */
Error disk_flush(Device *);
```

`check` is called between `driver_begin` and `driver_end`. A driver whose hardware needs aligned memory copies. Data spoiled on the wires: the driver tries again a few times before any error. `ERROR_DISK_DAMAGED` goes in the list in `kernel/driver.h`, with its text.

## `serial.h`

Approved by Andre; the comments go in the header as they are.

```c
typedef enum { PARITY_NONE, PARITY_EVEN, PARITY_ODD } Parity;
typedef struct {
    uint32_t speed;                       /* bits per second */
    uint8_t data_bits;                    /* 5 to 8 */
    Parity parity;
    uint8_t stop_bits;                    /* 1 or 2 */
} SerialSettings;
typedef struct {
    uint32_t min_speed, max_speed;
    bool fixed;                           /* the settings can't be changed, as in the emulator */
} SerialInfo;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*describe)(Device *, SerialInfo *, SerialSettings *now);
    Error (*set)(Device *, const SerialSettings *);
    Error (*send)(Device *, const void *from, size_t size);

    /* Not optional. After a kernel crash: without interrupts, locks or memory allocation. The
       first call starts the port again from zero, with the settings it had. */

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
Error serial_describe(Device *, SerialInfo *, SerialSettings *now);

/* Changes the settings. ERROR_NOT_SUPPORTED if they are fixed or the hardware can't do them.
   ERROR_BAD_REQUEST while a piece is being sent. On an error, the old settings stay. */
Error serial_set(Device *, const SerialSettings *);

/* Starts sending a piece, and returns at once. `from` must stay untouched until
   serial_sent_event. ERROR_BAD_REQUEST while another piece is being sent. */
Error serial_send(Device *, const void *from, size_t size);

/* ---- Events: from the driver to the module, possibly in an interrupt ---- */

/* Bytes arrived. They are only valid during this call: the module copies them. */
void serial_received_event(Device *, const void *bytes, size_t size);

/* The whole piece has left through the port. Comes exactly once for each piece accepted,
   unless the device goes away. */
void serial_sent_event(Device *);

/* The hardware lost this many bytes, because they weren't fetched in time. Bytes lost for
   lack of room in the module's queue aren't included: the module counts those. */
void serial_lost_event(Device *, unsigned bytes);
```

## Steps

1. The five headers. Each compiles alone.
2. `test/kernel/devices.c`: for each type a fake driver and a fake module; every event arrives with its arguments, every call reaches the driver through its inline function, a missing optional one gives `ERROR_NOT_SUPPORTED`, and events without a module do nothing. Keep it plain: this checks that the shapes fit together, not behavior.
3. Documents: in `doc/internals/drivers/`, one page per header: `driver-screen.md`, `driver-keyboard.md`, `driver-mouse.md`, `driver-disk.md`, `driver-serial.md` (the prefix keeps file names unique). By the header template of `.claude/DOCUMENTATION.md`: the types and the two structs, then a section for every call, event and crash call. Start from the header's comments and add what they can't hold: who calls it and from where, each error with its cause, and a short example where the use isn't obvious (two pictures, copying a rectangle, sending pieces). Links in the folder's README and in `doc/README.md`; Code map in `.claude/modules/kernel/drivers.md`.

`make test` and `make test-threads` must pass.

## Open

In OPEN_QUESTIONS: "Media keys", "The screen's crash call".
