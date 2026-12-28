# Nano: the drivers `usb_keyboard` and `usb_mouse` (5.7c)

Goal: a USB keyboard and mouse are ordinary devices of the kernel, and kshell takes keys from the keyboard. After 5.7a and 5.7b. Andre is there at the end.

Decisions: `modules/kernel/drivers.md` "USB keyboard and mouse (5.7)". Read `doc/internals/drivers.md` "Restarts" and "Writing a driver" first, and `platform/pc/input.c`, which has the same shape.

## Files

`platform/nano/usb-keyboard.c`, `usb-mouse.c`; both `uses = &usb_driver`; in `drivers.c` right after it. The kernel names are `usb_keyboard` and `usb_mouse`.

## Left by 5.7b

- `platform/nano/usb.c` starts the reports in `open_interface`, and only counts them in `interface_event`. A stop of `usb` waits until no device is being added, so it takes up to 1.3 s (`modules/kernel/drivers.md`).
- `usb_reports_start` and `_stop` have only been called from the thread `usb`: called from the thread "drivers", they may meet `usb-hid` closing the same interface.
- Record one real report of each device for `test/pc/hid.c` (OPEN_QUESTIONS).

## Between `usb` and the two

Calls by name (`usb.h`), as DECISIONS "Drivers: device types, layers and restarts (5.2)" says. For each of the two:

- Up, from the thread `usb`: an interface came, or is gone. From the thread `usb-hid`: a report; it goes straight to `hid_keyboard_report` or `hid_mouse_report` (5.7a). An interface is only offered once it is open and named.
- Down: go through the interfaces that are there, `usb_reports_start`, `usb_reports_stop`, and `usb_set_lights`.

`usb` no longer starts the reports by itself.

## The drivers

- `start`: for each interface already there, state at zero, `device_add`, then the reports. It doesn't wait for others: after the computer starts, a keyboard comes about a second later.
- `stop`: the reports stop, and nothing comes after it returns. The interfaces stay open in `usb`.
- An interface that goes away: `device_remove`. Releasing what was held is the module's.
- Two locks, as in `input.c`: one for who adds and removes, one held during the events. Neither during a request to `usb`.
- **Lights**: `usb_set_lights` gives the work to the thread `usb` and waits for the answer. The library's limit is 5 s for each request; ours is 6 s in all. No answer is `ERROR_NO_ANSWER`, gone is `ERROR_GONE`. The bits are the same as `LIGHT_`.
- `driver_data` stays valid until `stop`, also for a device already removed.

## Faults

- After `HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR` the interface sends nothing more. It is also what an unplugging looks like at first, so `usb` waits 1 s; if the interface is still there, `driver_ask_restart` of the driver above.
- The common part does the rest: a second time within 60 s it restarts `usb`, and all USB devices go and come back.

## Tests

`test/nano/usb-input.c`, in `tests.txt`, `fresh`; it passes with nothing plugged in:
- With a fake module for both types: start, then `driver_restart` of each of the three drivers. The same devices come back, `restarting` true each time; the lights can be set on each keyboard, also right after it was added.
- Caps Lock's light on and off 200 times, with a restart of `usb` in the middle: each call ends, with `OK` or `ERROR_GONE`.
- With the argument `usb-input:fault`, by hand: a transfer error made up by a function of `usb.h` that only the test calls. The first restarts `usb_keyboard`, the second `usb`.

By hand, with Andre, in the daily build, `make nano-kshell` open to see:
1. BOOT opens kshell; he types on the USB keyboard: letters, Shift, Caps Lock and its light, arrows, a held key that repeats.
2. The keyboard unplugged with a key held, then plugged in: nothing repeats for ever, and it types again. The same with the hub.
3. Fast plugging and unplugging, ten times, of the mouse and of the keyboard.
4. `test usb-input:watch`: prints the mouse's events for 30 s. All directions, buttons, wheel.
5. If he has them: another keyboard, and a wireless one with a USB receiver.

Then all of the board's tests, `make test`, `make test-memory`.

## Documents

- `doc/internals/nano.md` "USB": the two drivers, and the faults.
- `doc/internals/drivers.md` "Writing a driver": `start` doesn't wait for devices that take a second to be found, such as USB's.
- `doc/user/`: a short page or section on USB keyboards and mice: the hub, what is ignored, six keys at once. `doc/user/kshell.md`: the keyboard on the Nano.
- `modules/kernel/drivers.md`, Code map. STATUS.

## Open

- If the screen driver (5.5) is already built: plug the mouse in and out during the video, and look at the picture and its count of late buffers (OPEN_QUESTIONS "Does a low-speed USB device disturb the video?"). Otherwise 5.5 does it.
- A mouse with extra keys also declares a keyboard, so "there is no keyboard" isn't always seen (OPEN_QUESTIONS).
