# Nano: `bt` pairs, and paired peers come back (5.8d)

Goal: `bluetooth_pair`, `bluetooth_stop_pairing` and `bluetooth_set_paired` on the Nano. A connected peer is only counted: its keys are 5.8e. After 5.8c. **Andre is there at the end**, with the RK302.

Decisions: `modules/kernel/drivers.md` "Bluetooth keyboard and mouse (5.8)". The bring-up's `link_pair`, `follow_pairing`, `read_pairing`, `link_await` and `encrypt` (`bringup/ble-keyboard/main/link.c`) do each step for one keyboard.

## Files

`platform/nano/bt-pairing.c` (one pairing, from connecting to the end) and `bt-paired.c` (the list, the keys, coming back). `bt.c` keeps the calls.

## One activity of the radio at a time

NimBLE refuses to search while it waits for a connection, and the other way round (`ble_gap_disc_ext_validate`, `ble_gap_connect`). So the thread `bt` has one function that looks at what is wanted and starts the first that applies, after ending the other:

1. a pairing;
2. a search;
3. waiting for the paired peers that aren't connected: `ble_gap_wl_set` with their addresses, then `ble_gap_connect` with no address, for ever, listening 30 ms of every 300 as in `link_await()` (DECISIONS "Bluetooth listens a tenth of the time").

- During a search, an advertisement from a paired peer pauses it: connect to that one (5 s at most), then search on. The search's time goes on meanwhile.
- The end of an activity is only known by its event: wait for it before starting the next.
- With 4 connected, nobody is waited for.

## Pairing

- `ERROR_BAD_REQUEST`: radio off, one is running, an address that no search has found since the radio is on, a connected peer. `ERROR_NO_MEMORY`: 4 are connected.
- A peer in the list that pairs again: its old keys are deleted first, or NimBLE reports a repeated pairing.
- `ble_hs_cfg.sm_mitm = 1` always, so that a keyboard that can type the number does. The number: `random_bytes`, below 1,000,000. The rest of the configuration as in the bring-up.
- When the encryption is ready, `ble_gap_conn_find` says `authenticated`. With `number_required` and without it: `ble_store_util_delete_peer`, disconnect, then `ERROR_BLUETOOTH_NO_NUMBER`.
- Any other failure or lost connection is `ERROR_BLUETOOTH_NOT_PAIRED`, with the reason in the log (`link_status_words`).
- 50 s in all, ours: NimBLE's own limits (10 s to connect, 30 s for each step) can add up to more than the 60 s promised.
- `stop_pairing`: no event after it returns; the thread disconnects and deletes in the background.
- Before the good event the peer counts as listed until the next `set_paired`.

## The keys

`BluetoothPairing.keys`: one byte 1 (this format), then NimBLE's `ble_store_value_sec` of the peer, then ours. About 180 of the 256 bytes; a `_Static_assert` checks that they fit. IDF's version is fixed, so its struct doesn't change by itself; if it does, the size tells, and the byte goes up. Keys of another size or format: a line in the log, never connects. The peer's address is `peer_id_addr`, the permanent one.

`set_paired`: more than 8 is `ERROR_NO_MEMORY`. It copies the list; the thread deletes from NimBLE those that are gone and disconnects them, and writes the new ones (`ble_store_write_peer_sec`, which also gives the C6 what it needs to know a peer whose address changes, and `ble_store_write_our_sec`). With the radio off it is only kept, and written at the next on. A restart forgets it, as in the emulator.

## Coming back

- After connecting: `ble_gap_security_initiate`, and only once encrypted does it count as connected. "The peer has lost its key" (`BLE_ERR_PINKEY_MISSING`): a line in the log, and it isn't waited for again until the next `set_paired`; the user must pair it again.
- A connection that fails is tried again at once, after the third time in a row after 1 s.
- A lost connection: wait for it again.
- If `bluetooth_connected_event` exists (7.16a adds it to `bluetooth.h`), send it when a peer counts as connected and when it is lost. If not, 7.16a adds it here.

## Values

A list `peers`: name, connected, signal (`ble_gap_conn_rssi`, when read). `do bt disconnect`: disconnects all, for tests; they come back by themselves.

## Tests

`test/nano/bt-pair.c`:
- In the list, `fresh`: without a keyboard. Wrong requests; 9 in the list; keys of a wrong format; a list with an invented address, a search during that wait, and both off and `driver_restart` in the middle.
- `bt-pair:keyboard`, by hand with Andre, the fake module keeping the pairing in RAM. The test says each step:
  1. RK302 in pairing mode: `number_required` true gives `ERROR_BLUETOOTH_NO_NUMBER`. Then `false`, in pairing mode again: `OK`. Note whether it was needed to enter pairing mode again.
  2. Off and on: back without pairing. The same after radio off and on, and after `driver_restart` of `bt` and of `c6`.
  3. A search while it is off; switched on in the middle, it comes back and the search ends in time.
  4. Forgotten with an empty list: disconnected, and a key doesn't bring it back.
  5. `stop_pairing` in the middle.
- If Andre has a keyboard that types the number: once with `true`, once with a wrong number.

Then all of the board's tests, `make test`.

## Documents

- `doc/internals/nano.md` "Bluetooth": pairing, what comes first, the limits (8 and 4).
- `modules/kernel/drivers.md`, Code map. `design.md` "Radio", if something new is measured.

## Open

- Peers whose address changes with time: the source says it works; no such device here to try it.
