# Bluetooth interface: signal, and pairing without a number (5.8a)

Goal: the module can require the number, and knows how strong a peer's signal is. PC only: the header, the emulator's `bt`, tests. No other driver exists yet.

Decisions: `modules/kernel/drivers.md` "Bluetooth keyboard and mouse (5.8)".

## `kernel/devices/bluetooth.h`

- `BluetoothPeer` gets, at its end, `int8_t signal; /* in dBm, such as -60; 0 if not known */`. The last one heard in this search. In a `BluetoothPairing` it means nothing.
- `Error bluetooth_pair(Device *d, const BluetoothAddress *address, bool number_required);` and the same in `BluetoothDriver.pair`.
- With `number_required`, a pairing that ends without the number confirmed is undone: nothing is kept, the peer is disconnected, no keyboard or mouse appears, and the paired event brings the new error. With `false` the driver still shows a number if the peer can type it.
- The new error `ERROR_BLUETOOTH_NO_NUMBER`, "paired only without a number", at the end of `error.h`, in `error.c` and `scripts/pc_link/library.c`. No existing number changes, so `INTROSPECTION_VERSION` stays.
- Say in the comment that the address in the pairing is the peer's permanent one, which may differ from the one it was found with. That is the one to keep.

## The emulator (`platform/pc/bt.c`)

- A fourth peer at the end, `Test simple keyboard`, `02:00:00:00:00:04`, a keyboard that can't type the number: paired after 0.5 s without a number event, or `ERROR_BLUETOOTH_NO_NUMBER` when required. The mouse behaves the same.
- Connected, it is a third keyboard of `input.c`, beside `input_connect_paired_keyboard`. Tests needn't type on it.
- Signals, fixed: keyboard -50, mouse -60, speaker -70, simple keyboard -30.
- `REPORTS` grows by itself with the table: one round of four peers is 0.8 s, still inside `ROUND_US`.

## Tests

- `test/pc/bt.c`: its arrays of three peers become four; each signal; the simple keyboard and the mouse, required and not; after a refused one nothing is connected, and the same peer pairs with `false`; the ordinary keyboard with `true`. `test/pc/input.c` if it counts keyboards.
- `test/kernel/devices-network.c`: the fake driver takes the new argument, and its peer the new field.
- `make test`, `make test-memory`. `devices-network` runs on the board too: `make nano-test TESTS=devices-network` if the board is free.

## Documents

- `doc/internals/drivers.md`: `bluetooth.h` (both structs' text, `bluetooth_pair`, `bluetooth_paired_event`, the example). `doc/internals/emulator.md` "Bluetooth": the peers' table.
