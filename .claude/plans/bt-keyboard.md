# Nano: the driver `bt_keyboard` (5.8e)

Goal: a paired Bluetooth keyboard is an ordinary keyboard of the kernel. After 5.7a and 5.8d. **Andre is there at the end.**

Decisions: `modules/kernel/drivers.md` "Bluetooth keyboard and mouse (5.8)". Read `doc/internals/drivers.md` "Restarts" and "Writing a driver", and `platform/pc/input.c`. If 5.7c is done, `usb-keyboard.c` has the same shape: copy its structure.

## Files

- `platform/nano/bt-hid.c`: part of `bt`. Reads a connected peer's HID service.
- `platform/nano/bt-keyboard.c`: `KeyboardDriver`, kernel name `bt_keyboard`, `uses = &bt_driver`, after it in `drivers.c`.

## Reading a peer (`bt-hid.c`)

As `bringup/ble-keyboard/main/hid.c`, but for up to 4 peers and with no `abort`:
- A thread, `bt-hid`, makes the requests and waits for each answer. Never NimBLE's thread, which brings the answers. A lost connection ends a running request with `BLE_HS_ENOTCONN`; NimBLE's own limit is 30 s.
- After the encryption: the bigger MTU, the HID service, its reports with their number and type, the description (1024 bytes at most). Then the kind is decided from the description, not from the appearance: a keyboard if `hid_keyboard_find_layout` finds one, a mouse if `hid_mouse_find_layout` does; both is both. Neither: `bt: NAME is no keyboard or mouse`, once, and it stays connected.
- Only then are the reports turned on, those that the kinds need. Reports that come before are lost.
- The battery isn't read.
- A reading that fails with the peer still connected: disconnect, and it comes back by itself; after the third time in a row, a line in the log and no more until the next `set_paired`.

Read again at each connection: about how long it takes goes in `nano.md` (the RK302 came back in 0.4 s without it). If it is over 1 s, say so in the commit's message; keeping what was read would be a later task.

## Between `bt` and the drivers above

By name, in `bt.h`, as DECISIONS "Drivers: device types, layers and restarts (5.2)" says:
- Up: a HID peer came (its name, description), it went, a report (its number and data). Down: go through those that are there, and `bt_set_lights`.
- Reports go from NimBLE's thread straight to the driver above, not through the queue of `bt`: a search with many peers mustn't delay a key.

## The driver

- `start`: for each keyboard there, state at zero, `device_add`, then its reports. `stop`: no more events after it returns; the peers stay connected in `bt`.
- A report with the layout's `report_id` goes to `hid_keyboard_report`, without its number, as it comes. Others are ignored: there are no media keys for now (`modules/kernel/input.md`).
- A lost peer: `device_remove`. Releasing what was held is the module's.
- Two locks, as in `input.c`. Neither during a request.
- Lights: the work goes to `bt-hid`, with or without an answer as the report's properties say; 6 s at most. Gone is `ERROR_GONE`, no answer `ERROR_NO_ANSWER`, no light report `ERROR_NOT_SUPPORTED`.

## Tests

`test/nano/bt-keyboard.c`, `fresh`; passes without a keyboard: `driver_restart` of the three drivers.

`bt-keyboard:type`, by hand with Andre. The fake Bluetooth module pairs the RK302, and kshell's keyboard module is there:
1. He types in kshell: letters, Shift, Caps Lock and its light, arrows, a held key that repeats.
2. Switched off with a key held: nothing repeats for ever. On again: it types.
3. `driver_restart` of `bt_keyboard`, `bt` and `c6`: it types again each time.
4. 5 minutes of typing with a search running for half of it: no key lost, none late that he notices.
5. If a USB keyboard is there: both at once.
6. Free internal RAM with it connected, for the report in the commit.

Then all of the board's tests, `make test`.

## Documents

- `doc/internals/nano.md` "Bluetooth". `modules/kernel/drivers.md`, Code map. STATUS.
- No page in `doc/user/` yet: nobody can pair outside the tests until `bluetooth` (7.16).
