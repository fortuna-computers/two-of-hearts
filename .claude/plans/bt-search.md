# Nano: the driver `bt`, radio and search (5.8c)

Goal: `bluetooth.h` on the Nano with the radio on and off and searching. Pairing is 5.8d; until then `pair` is NULL (`ERROR_NOT_SUPPORTED`) and `set_paired` only takes an empty list. After 5.8a and 5.8b. No hands needed: any Bluetooth device around shows that it works.

## Go on from the first try (2026-12-28)

The first session wrote the driver and its tests, but Bluetooth didn't come up on the board. Don't start over: `git merge --squash skipped/5.8c` (a local branch on the Raspberry Pi, older than `master`: keep both sides of a conflict, and this version of the plan). Its report is in `.claude/QUEUE_REPORT.md`, "5.8c": read it first, with what was already ruled out and the debug code to remove before the commit.

The problem: once NimBLE's own thread has started (`esp_nimble_enable`), no HCI answer arrives. `bringup/ble-keyboard` works on the same board. In this order:

1. Internal memory: look at how much is free when NimBLE starts, and for failed allocations of `esp_hosted` in the log, at its debug level too. The test build left too little for the C6's link until 5.12 freed 128 KB there, after this branch was made: merge `master` first and see whether it still fails.
2. Log in `esp_hosted`'s receive path over SDIO whether the answer reaches the P4 after that thread starts, then look at what the thread does first.
3. If neither shows it: bring the bring-up's settings and start code towards ours one at a time, until it breaks.

If the cause isn't found within the time limit, skip again, with what was ruled out in the report. Nobody needs to be at the board.

Decisions: `modules/kernel/drivers.md` "Bluetooth keyboard and mouse (5.8)"; DECISIONS "Bluetooth keyboard software: NimBLE and our own HID part (2.4c)". Start from `bringup/ble-keyboard/main/link.c`, and read `platform/pc/bt.c`: the same shape, with NimBLE in place of the invented peers.

## Options

From `bringup/ble-keyboard/sdkconfig.defaults`, the Bluetooth block, but `CONFIG_BT_NIMBLE_NVS_PERSIST=n`: only the module keeps keys. `CONFIG_BT_NIMBLE_MAX_BONDS=8`, `CONFIG_BT_NIMBLE_MAX_CONNECTIONS=4`. `NANO_REQUIRES` gets `bt`.

## Files

- `platform/nano/bt.c`: the driver, `BluetoothDriver bt_driver`, `uses = &c6_driver`, its thread, the calls.
- `platform/nano/bt-nimble.c`: starting and stopping NimBLE, and its callbacks, which only queue.
- `platform/nano/bt-found.c`: what a search heard, put together by address. No NimBLE calls, only its types if needed.
- `platform/nano/bt.h`: for these and for the drivers of 5.8e and 5.8f.

## The thread and the lock

- NimBLE has its own thread (`nimble_port_freertos_init`). Its callbacks copy what they got into a queue of ours and return. A full queue loses advertisements, counted in the value `lost`; anything else that doesn't fit is a restart (`driver_ask_restart`).
- The thread `bt` takes from the queue, keeps the state and sends the module's events, under `bt_lock`. The calls change the state under the same lock and wake it. So "no event comes after `stop_search` returns" is simply true: the thread looks at `search.running` with the lock held, as in the emulator.
- `bt_lock` is never held during a NimBLE call: some wait up to 2 s for the C6 (`BLE_HCI_CMD_TIMEOUT_MS`). The thread makes the NimBLE calls; the module's calls only say what is wanted.

## Radio on and off

- The device is announced when `c6` is ready: `bt_c6_ready()`, called by `c6`, or in `start` if `c6_ready()`. It doesn't hold up the computer's start.
- **On**: `esp_hosted_bt_host_stack_setup`, `nimble_port_init`, the configuration, the thread, and `on_sync` (as `link_start()`; without `ble_store_config_init`'s flash). It takes about 1.6 s, so `set_on` returns at once and a search asked for meanwhile begins when it is ready.
- **Off**: `nimble_port_stop`, `nimble_port_deinit`, `esp_hosted_bt_host_stack_teardown`. In the background too, but the state is off at once and no event comes. On again during it waits for its end.
- `nimble_port_stop` has waits without a limit (`nimble_port.c`). As in `c6`: in a thread of its own, 5 s, and then the driver is stuck and says so.
- `on_reset` (NimBLE lost the C6): `driver_ask_restart(&bt_driver)`.
- `stop` is off, plus the end of the thread and `device_remove`.

## Searching

- `ble_gap_disc` as in `link_search()`: listening 30 ms of every 300, or the Wi-Fi falls (DECISIONS "Bluetooth listens a tenth of the time"), active, without NimBLE's filter of duplicates, for ever; our thread ends it when the time is over.
- A peer is reported when first heard, when its name or kind becomes known, and then at most once a second, with the average `signal` of what was heard since the last report, for a second at most (7.16: single ones jump by up to 20 dB). RSSI 127 is "not measured" and doesn't count; 0 if there is no other.
- `kind`: keyboard is appearance 0x03C1, mouse 0x03C2; the HID service (0x1812) without an appearance counts as a keyboard, as in the bring-up; the rest is other.
- Peers that aren't in pairing mode (no discoverable flag) aren't reported. Connected ones neither.
- The name in UTF-8, cut to 47 bytes at a character's border.
- At most 64 peers; a new one takes the place of the one silent for longest. Pairing (5.8d) refuses one silent for more than 10 s: the RK302 leaves its old address when it enters pairing mode.

## Values

`state` (`waiting for the C6`, `off`, `starting`, `on`, `stopping`, `stuck`), `searching`, `heard`, `lost`. Never a key.

## Tests

- `test/pc/bt-found.c` on the PC: pieces in any order, name after address, broken data, 65 peers, a cut name, the average with and without 127. Add the file to what the PC's tests build, as `platform/shared` is; if NimBLE's types get in the way, move it to `platform/shared/`.
- `test/nano/bt.c`, `fresh`: with a fake module, on and off 5 times (internal RAM as in the first round, within 1 KB), a search of 2 s that ends with exactly one event, `stop_search` with nothing after it, a search before it is ready, `driver_restart` of `bt` and of `c6` in the middle of a search. It passes with nothing around.
- `bt:watch`, by hand: 30 s, prints each peer.

Then all of the board's tests, `make test`.

## Documents

- `doc/internals/nano.md`: a section "Bluetooth": threads, limits, values. `doc/internals/drivers.md` `bluetooth.h`: `set_on` returns before the radio is ready.
- `modules/kernel/drivers.md`, Code map.
