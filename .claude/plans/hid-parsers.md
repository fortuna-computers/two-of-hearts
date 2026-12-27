# From HID reports to keys and movement (5.7a)

Goal: `platform/shared/` gets the code that turns the reports of a keyboard or mouse into events, for USB (5.7c) and Bluetooth (5.8), tested on the PC. No board.

Decisions: `modules/kernel/drivers.md` "USB keyboard and mouse (5.7)".

## What there is

`bringup/ble-keyboard/main/keys.c` and `bringup/usb-host/main/mouse.c` work, as pure functions. Copy them into the new files, in the kernel's style; the bring-up keeps its own.

## `platform/shared/hid-keyboard.h`, `.c`

- `HidKeyboard`: the layout and the state (modifiers, keys held). All zeros is no key held.
- `hid_keyboard_boot(HidKeyboard *)`: the layout of the boot protocol (8 bytes: modifiers, reserved, 6 keys).
- `bool hid_keyboard_find_layout(HidKeyboard *, const uint8_t *map, size_t length)`: from a report description; Bluetooth needs it.
- `void hid_keyboard_report(HidKeyboard *, Device *, const uint8_t *report, size_t length)`: compares with the state and calls `keyboard_key_event` for each change, releases first. A report that is empty, too short or says "too many keys" (codes 1-3) changes nothing.

## `platform/shared/hid-mouse.h`, `.c`

- `HidMouse`: the layout and the buttons held.
- `bool hid_mouse_find_layout(HidMouse *, const uint8_t *map, size_t length)`.
- `void hid_mouse_report(HidMouse *, Device *, const uint8_t *report, size_t length)`: `mouse_move_event` first, only if it moved; then a `mouse_button_event` for each button that changed (bit 0 is button 1); then `mouse_wheel_event`, only if not 0.
- Two things the bring-up's version lacks: X and Y must be relative (bit 0x04 of the input item), or it isn't a mouse we understand, such as a touch screen; and a field that starts or ends beyond 64 bytes is refused, so that `uint16_t bit` can't be cut to a wrong position.

The caller has the lock that keeps the device there during the events. The files know nothing of USB, IDF or locks.

## Build

- `Makefile`: `platform/shared/*.c` only for the new test; the emulator doesn't use them. Also with `make test-memory`.
- `platform/nano/kernel.cmake`: the folder in the glob and in the include path.

## Tests: `test/pc/hid.c`, in `PC_TESTS`

With a fake driver and module, as `test/kernel/devices.c`, that write down the events.

The bytes of 2.5b weren't kept: use the examples of the HID 1.11 standard, appendices B and E (boot keyboard, boot mouse), and descriptions written by hand. 5.7b adds the real ones.

- Keyboard: one key; three at once, released in another order; the eight modifiers; one key replaced by another in the same report (release first); a repeated report gives nothing; 0, 1 and 7 bytes; "too many keys" in the middle of held ones, then a good report.
- Layout of a keyboard: with and without a report number, media keys in another report before it, a map with no keyboard.
- Mouse: movement of 8, 12 and 16 bits, negative and the extremes; movement and click together, in that order; buttons 1 to 5; wheel both ways; a mouse without a wheel; another report's number; a short report.
- Layout of a mouse: a keyboard's report first, absolute X and Y refused, `Push` refused, an item cut at the end, counts and sizes that overflow.
- 100,000 random descriptions and reports, with a fixed seed: nothing read or written outside (`make test-memory` checks it).

Then `make test`, `make test-memory`, `make nano` (it compiles).

## Documents

- `doc/internals/drivers.md` "Writing a driver": one paragraph, that `platform/shared/` has this and what the caller must hold.
- `modules/kernel/drivers.md`, Code map: the new files.

## Open

Media keys (OPEN_QUESTIONS).
