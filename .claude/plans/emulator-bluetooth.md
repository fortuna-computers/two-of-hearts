# The emulator's invented Bluetooth (6.6d2)

**Goal:** the driver `bluetooth`, with three invented peers. A paired keyboard or mouse appears as a second device of the drivers `keyboard` and `mouse`.

**Decisions:** `modules/kernel/drivers.md` "The emulator's other devices (6.6)". `bluetooth.h` doesn't change.

Read first: `doc/internals/drivers.md` "Writing a driver" and "bluetooth.h"; `platform/pc/input.c`; `platform/pc/screen.c` for a driver with a thread.

## The second keyboard and mouse: `platform/pc/input.c`

- What is static there for one keyboard and one mouse becomes a struct for each, two of each: the PC's, always there, and the paired one. The present functions of `pc.h` keep moving the PC's.
- New in `pc.h`:

```c
/* The Bluetooth keyboard and mouse. Also while their drivers are stopped: they appear when
 * those start again. */
void input_connect_paired_keyboard(bool connected);
void input_connect_paired_mouse(bool connected);
/* Lost while it isn't connected. */
void input_paired_key(unsigned key, bool pressed);
void input_paired_mouse_move(int x, int y);
```

- Devices `Test keyboard` and `Test mouse`. The paired keyboard keeps its own lights; `input_lights` stays the PC's.
- **Who removes the device**: `device_remove` crashes the kernel if the common part has already removed it (`kernel/device.c`), which it does after `stop`. So a second lock, `connection_lock`, is held during the whole of `start`, `stop` and the two `connect` functions; `stop` forgets the pointers. It is taken before `input_lock`, and `input_lock` is never held during `device_add` or `device_remove`. No call to a driver takes `connection_lock`, since `added_event` may make one (`keyboard_set_lights`).
- `set_lights` finds its keyboard by `driver_data`.

## The driver: `platform/pc/bluetooth.c`

In `pc.h`: `extern BluetoothDriver bluetooth_driver;` (device `PC Bluetooth`), `void bluetooth_init(void);` and, as a fault, `void bluetooth_fail_next_pairing(void);` (as a wrong number).

The peers, in a table: `Test keyboard` (`02:00:00:00:00:01`), `Test mouse` (`...:02`), `Test speaker` (`...:03`, `BLUETOOTH_OTHER`). `random` is false.

- One thread, which sleeps until the next thing is due. One lock, also held during the events and the two `input_connect_` functions; `input.c` never calls back.
- **Search**: every 100 ms one peer that isn't connected, first without its name, 100 ms later again with it. All again every second. The end after `seconds`.
- **Pair**, only with an address that a search has found since the radio was turned on, not connected, and with no other pairing in progress; otherwise `ERROR_BAD_REQUEST`.
  - Keyboard: after 500 ms `type_number_event` with a random number from 0 to 999,999; 2 s later it has "typed" it. Mouse: 500 ms, no number. Speaker: `ERROR_BLUETOOTH_NOT_PAIRED` after 500 ms.
  - With OK: the device connects, then `paired_event` with the pairing.
- **Keys**: a fixed text and the peer's number, so that a pairing kept from an earlier run still works.
- **`set_paired`**: copies the list; at most 16, more is `ERROR_NO_MEMORY`. With the radio on, a peer in the list, with the right keys, connects after 500 ms; one connected and not in the list disconnects before the call returns. An unknown address, or wrong keys, is a log line and never connects. The list stays while the radio is off, and is lost at a driver restart.
- **Off** and `stop`: no more events, both disconnect, the peers found are forgotten.
- `set_on` with the present state is OK and changes nothing.
- The driver doesn't name `keyboard` in `uses`: it works without it.

## Steps

1. `input.c`, with its tests still passing, then the paired devices.
2. `bluetooth.c`, `pc.h`, `drivers.c` (at the end), `main.c`, `Makefile`.
3. Tests; `make test`, `make test-threads`.
4. Documents, same commit: `doc/internals/emulator.md`, a section "Bluetooth"; Code map.

## Tests

`test/pc/input.c`, added: the paired keyboard comes and goes; the same key held on both keyboards is told apart; `driver_restart` of `keyboard` while it is connected brings both back; connect and disconnect 200 times against restarts of the driver.

`test/pc/bluetooth.c`:
- Off: each call's error. A search of 1 s: the three peers, without and then with a name; the end; `stop_search`; 0 seconds; two at once.
- Pair the keyboard: the number, below 1,000,000; the pairing; the device in the keyboard module; a key of it arrives. The mouse, without a number. The speaker.
- Pair: never found, already connected, two at once. `stop_pairing` before and after the number: no more events, and pairing again works. `bluetooth_fail_next_pairing`: once only.
- The pairing given back after `driver_restart` and after off and on: it connects by itself. Changed keys: never. Another list without it: disconnected when the call returns.
- Connected peers don't show in a search.
- Off while searching and pairing: no event.

## Open

Nothing.
