# Device types: screen, keyboard, mouse, disk, serial (5.2b)

**Goal:** the headers in `kernel/devices/` that drivers fill in and kernel modules call. After 5.2a. No module and no real driver here: 6.3 and 6.4 bring the drivers.

## Decisions

What each call does and why: `design.md` "Screen", "Keyboard and mouse", "Disk", "Serial", and the decisions named there. The pattern (`XDriver`, `XModule`): `kernel/driver.h`. DECISIONS "Drivers: device types, layers and restarts (5.2)".

## For every header

- `XDriver` starts with `Driver common`, `XModule` with `DeviceModule common`. All functions return `Error` unless shown otherwise.
- Each event has a `static inline` function that the driver calls, which does nothing without a module: `keyboard_key(d, key, pressed)` calls the module's `key`.
- Each call with a `Device` has one too, for the modules: `keyboard_set_lights(d, lights)` finds the driver by `d->driver` and returns `ERROR_NOT_SUPPORTED` if the function is NULL (`drivers-common.md` or, once developed, `kernel/driver.h`). Calls without a `Device` (the disk's `check`, the crash calls) are made through the driver's struct.
- Events marked (i) may come from an interrupt; the module's function returns at once and calls no driver.
- "Optional" functions may be NULL. The others may not.
- Crash calls are optional except serial's, take no `Device`, and use no interrupts, locks or memory allocation. The first one starts the hardware again from zero.

## `screen.h`

```c
typedef enum { MONITOR_UNKNOWN, MONITOR_ACCEPTS, MONITOR_REFUSES } MonitorAnswer;
typedef struct { uint16_t width, height; MonitorAnswer monitor; } ScreenMode;
typedef struct { uint8_t *pixels; uint8_t *second; /* NULL with one picture */ uint32_t bytes_per_line; } Framebuffer;
typedef struct { uint8_t red, green, blue; } Color;
typedef struct { uint16_t x, y, width, height; } Rectangle;
```

| Driver | |
|---|---|
| `modes(d, ScreenMode *list, unsigned size, unsigned *count)` | `count` is how many exist, also when they don't fit |
| `set_mode(d, width, height, unsigned pictures, Framebuffer *out)` | 1 or 2 pictures. On an error the old mode stays |
| `show(d, unsigned picture)` | 0 or 1 |
| `set_palette(d, unsigned first, unsigned count, const Color *)` | |
| `set_rectangle_palette(d, const Rectangle *, const Color *)` | Optional; 256 colors; a NULL rectangle ends it |
| `copy(d, const uint8_t *from, uint32_t from_bytes_per_line, unsigned picture, const Rectangle *to)` | Optional; one copy or fill at a time |
| `fill(d, unsigned picture, const Rectangle *, uint8_t color)` | Optional |
| `crash_take(width, height, void *memory, size_t size, Framebuffer *out)` | Optional. NULL memory: the present framebuffer, or `ERROR_NO_MEMORY` if it is too small |

Events: `frame(d)` (i), `drawn(d)` (i): the copy or fill ended.

## `keyboard.h`, `mouse.h`

- `KeyboardDriver`: `set_lights(d, unsigned lights)`, bits as in HID: `LIGHT_NUM_LOCK` 1, `LIGHT_CAPS_LOCK` 2, `LIGHT_SCROLL_LOCK` 4. Event `key(d, uint16_t key, bool pressed)` (i). Keys are those of HID's keyboard page.
- `MouseDriver`: only `common`. Events, all (i): `moved(d, int x, int y)` (right and down are positive), `button(d, unsigned button, bool pressed)` (1 left, 2 right, 3 middle), `wheel(d, int steps)` (up is positive).

## `disk.h`

```c
typedef struct { uint32_t sector_size; uint64_t sectors; bool read_only;
                 char maker[16], name[32], serial[32]; } DiskInfo;
```

| Driver | |
|---|---|
| `check(void)` | Optional: NULL means that the hardware tells by itself, so no regular check. OK with an empty slot; `device_add` and `device_remove` say what changed. Called between `driver_begin` and `driver_end` |
| `describe(d, DiskInfo *)` | |
| `read(d, uint64_t sector, uint32_t count, void *)`, `write(d, sector, count, const void *)` | Any memory address: a driver that needs alignment copies. Beyond the end: `ERROR_BAD_REQUEST` |
| `flush(d)` | |
| `crash_read(sector, count, void *)`, `crash_write(sector, count, const void *)` | Optional |

No events of its own.

## `serial.h`

```c
typedef enum { PARITY_NONE, PARITY_EVEN, PARITY_ODD } Parity;
typedef struct { uint32_t speed; uint8_t data_bits; Parity parity; uint8_t stop_bits; } SerialSettings;
typedef struct { uint32_t min_speed, max_speed; bool fixed; /* can't be changed */ } SerialInfo;
```

- Driver: `describe(d, SerialInfo *, SerialSettings *now)`, `set(d, const SerialSettings *)`, `send(d, const void *, size_t)` (one piece at a time; the memory stays untouched until `sent`), `crash_send(const void *, size_t)`, `crash_receive(void *, size_t size, size_t *got)` (never waits; 0 bytes is OK).
- Events, all (i): `received(d, const void *, size_t)`, `sent(d)`, `lost(d, unsigned bytes)` (lost in the hardware; the module counts its own).

## Steps

1. The five headers. Each compiles alone.
2. `test/kernel/devices.c`: for each type a fake driver and a fake module; every event arrives with its arguments, every call reaches the driver through its inline function, a missing optional one gives `ERROR_NOT_SUPPORTED`, and events without a module do nothing. Keep it plain: this checks that the shapes fit together, not behavior.
3. Documents: new `doc/internals/device-types.md`, a section for each type, with links in both READMEs; Code map in `.claude/modules/kernel/drivers.md`.

`make test` and `make test-threads` must pass.

## Open

In OPEN_QUESTIONS: "Media keys", "The screen's crash call".
