# 4.2c Borrowing devices

**Goal:** the devices of one type can be taken from their module for a while and given back, and the module only sees a restart. After 4.1a.

**Decisions:** DECISIONS "Kshell: how it is built (4.2)". Nothing here may mention kshell in code.

## Interface (`kernel/driver.h`)

```c
/* Gives all devices of borrower->type, now and later, to borrower instead of their module, which
 * sees them go away "restarting". Works with no module too. Only one borrower for each type at a
 * time. Never from added_event() or removed_event(). */
void devices_borrow(DeviceEvents *borrower);

/* Gives them back: the borrower sees them go away, and the module sees them added. */
void devices_return(DeviceEvents *borrower);
```

Both return when it is done. Kernel crashes: a type already borrowed; returning what this one didn't borrow; a type out of range.

## How
- The thread "drivers" does it, as a new kind of request in `driver.c`, so that it never mixes with a start, stop or restart. Before `drivers_start`, or after `drivers_stop`, there are no devices: only the pointers change.
- `registered_events[type]` becomes atomic, since interrupts read it. The module's own pointer is kept aside.
- For each type: change the pointer; then for each device of its drivers: `removed_event(d, true)` of the old one, wait until no call is in progress on the device (as a stop waits: see `stop_group`), clear `module_data`, `added_event(d)` of the new one.
- A device that comes or goes while borrowed is told to the borrower only, by the code that exists.
- `device_begin` doesn't refuse the module's old pointer. The rule already says that it is invalid after `removed_event` (`doc/internals/drivers.md`).
- The driver isn't touched: it keeps its settings, and something it was doing, such as a copy, may still end. So, new rules for all modules and borrowers: ignore an event of a device you weren't given (or no longer have), and the release of a key you didn't see pressed. An event of the old one may still be running on another thread when `removed_event` is called: the lock that this one takes covers it.

## Tests (`test/kernel/borrow.c`, also on the board, `fresh`)
Fake drivers and modules, as in `drivers.c`:
- Borrow and return: the exact order of events of both, `module_data` NULL each time, events of the device go to the right one.
- No module; no device; two devices; a driver that failed.
- A device added, and one removed, while borrowed; after the return the module has the right ones.
- The driver restarts while borrowed: only the borrower hears of it. A borrow asked during a restart waits for it.
- A call in progress on the device delays the borrower's `added_event`.
- `drivers_stop` while borrowed, and a return after it.
- With the emulator's screen (`test/pc/screen.c`): a copy running at the moment of the borrow; its event doesn't confuse the borrower, and a `screen_set_mode` by the borrower works.
- `misuse.c`: each crash above.
- `make test`, `make test-threads`; `make nano-test TESTS="borrow drivers"`.

## Documentation
`drivers.md`: both functions, a short section "Borrowing", and the new rules in "Restarts" and in `keyboard.h`.

## Open
Nothing.
