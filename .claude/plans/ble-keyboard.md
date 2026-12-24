# Bluetooth LE keyboard (2.4c)

**Goal:** Andre's Rii RK302 pairs with the Nano through the C6, its keys arrive, and it comes back by itself after being switched off and after a reset of the board. We learn whether it can confirm the pairing with a typed number. First use of Bluetooth here: after step 3, stop if pairing doesn't work, and report to Andre.

Needs only 2.4b1 (done: the C6 runs 3.1.0 with Bluetooth on), not Wi-Fi.

## Decisions

`DECISIONS.md`, "Bluetooth keyboard software: NimBLE and our own HID part (2.4c)", "How the Bluetooth keyboard is tested (2.4c)" and "Radio software: Espressif's esp_hosted (2.4)".

## What the libraries impose

Read in IDF 6.1.1 (`components/bt/host/nimble`) and `esp_hosted` 3.1.0; nothing tried yet.

- **Start order** (the library's `examples/bluetooth/esp_hosted_nimble/bleprph_gatt/mcu_host`): `nvs_flash_init()`, `esp_hosted_bt_host_stack_setup()` with `ESP_HOSTED_BT_HOST_STACK_CONFIG_DEFAULT()`, `nimble_port_init()`, fill `ble_hs_cfg`, `nimble_port_freertos_init()`. Nothing may be asked of NimBLE before its `sync_cb`. That example relies on the library starting by itself; ours calls `eh_host_init()` and `eh_host_connect_to_slave()` first, as `bringup/c6/main/main.c` does. Check that `setup()` accepts that.
- **The number:** with `ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY` and `sm_mitm = 1`, a keyboard that can type a number causes `BLE_GAP_EVENT_PASSKEY_ACTION` with action `BLE_SM_IOACT_DISP`; we answer with `ble_sm_inject_io()`, giving the number we chose (`esp_random() % 1000000`, printed with six digits). A keyboard that says it has no keys for this pairs without it. `sec_state.authenticated` in the connection's description tells which one happened.
- **Pairing gives up after 30 s** (`ble_sm.c:69`).
- **Keeping the keys:** `CONFIG_BT_NIMBLE_NVS_PERSIST=y` (off by default), `sm_bonding = 1`, both `sm_our_key_dist` and `sm_their_key_dist` with `BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID`, and a call to `ble_store_config_init()`, which has no header: declare it, as the examples do.
- **Wait for encryption** (`BLE_GAP_EVENT_ENC_CHANGE` with status 0) before reading the keyboard: it may refuse earlier reads.
- NimBLE's callbacks run in its own task and must not block: they only queue events for the main task. Its answers to requests also arrive there, so never wait for one inside a callback.
- NimBLE's task on core 0 (the default), because core 1 will be the video's.

## Steps

New firmware `bringup/ble-keyboard`. Don't change the other test folders.

1. **Project files** as in `bringup/c6` (`CMakeLists.txt` included), `esp_hosted` at 3.1.0. `sdkconfig.defaults`: those of `bringup/c6` plus `CONFIG_ESP_HOSTED_HOST_FEAT_BT=y`, `CONFIG_BT_ENABLED=y`, `CONFIG_BT_CONTROLLER_DISABLED=y`, `CONFIG_BT_NIMBLE_ENABLED=y`, `CONFIG_BT_NIMBLE_TRANSPORT_UART=n`, `CONFIG_BT_NIMBLE_42_FEATURE_SUPPORT=y`, `CONFIG_BT_NIMBLE_50_FEATURE_SUPPORT=n`, `CONFIG_BT_NIMBLE_NVS_PERSIST=y`, and `CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y` if the program needs it. Check in the generated `sdkconfig` that all took.
2. **`link.c`, `link.h`:** start, search, connect, pair, forget. Refuse to go on unless the C6 says 3.1.0. The search is active and keeps, per address, the name, the appearance, the services and the strongest signal, because the name often comes in a separate answer. A keyboard is a device with appearance 0x03C1 or service 0x1812. Search for 10 s from the first keyboard seen, or fail after 60 s with none; print every keyboard found and take the strongest.
3. **Pairing** (the smoke test): connect, `ble_gap_security_initiate()`, and print the number in a line of its own that is easy to see. Print whether it was typed or the keyboard paired without it, whether Secure Connections was used if NimBLE tells, and the time taken. If pairing with `sm_mitm = 1` is refused, try once more with 0 and say so; a wrong number or a timeout is asked again, up to three times. **Develop up to here first and run it with Andre. If it fails, report and stop.**
4. **`hid.c`, `hid.h`:** the keyboard service, on an encrypted connection.
   - Find service 0x1812 and its characteristics: Report Map (0x2A4B, a long read), every Report (0x2A4D) with its Report Reference (descriptor 0x2908: ID and type) and its notification switch (0x2902). Ask for a bigger MTU first.
   - Print the Report Map once in hex, and each report's ID, type and size.
   - Turn on the notifications of every input report. If the keyboard has the Battery service (0x180F), read its level once, only to print it.
   - The Caps Lock light: write 1 byte (bit 1) to the keyboard's output report, if there is one.
   - After a reconnection within the same run, keep the table already read and accept keys as soon as they come, so that reading it again doesn't lose the first one.
5. **`keys.c`, `keys.h`:** pure functions from a report's bytes to presses and releases. Read from the Report Map which report ID is the keyboard's (usage page 0x07) and check that it has the usual layout: modifiers, a reserved byte (it may be missing), an array of keys. Any other layout: raw bytes only, and say so. Print presses and releases by HID usage number, with the letter for A-Z. Other reports: raw bytes.
6. **`main.c`:** the reset reason chooses the half of the test. Anything but our own restart (`ESP_RST_SW`) is a new test: it forgets the old pairings (`ble_store_clear()`) and starts at step 1. A panic or watchdog reason prints `RESULT: failed` and stops, so that a crash can't loop. Ask for one step at a time, `STEP n: ...`, and go on when the board has seen it, or fail after 60 s (step 6 has its own limit).
   1. Put the RK302 in pairing mode; type the number and Enter.
   2. Press A, Shift, Enter and an arrow, in any order; then Caps Lock twice.
   3. Hold A+S+D together: three keys at once.
   4. Three times: switch the keyboard off (the board sees it leave), then on, and press a key. The board asks NimBLE to connect to the known address with no time limit (`BLE_HS_FOREVER`) and never pairs again. Print the time from its connection to its first key.
   5. The board calls `esp_restart()`, connects again without pairing, and asks for a key. Print the time from start to connection.
   6. Leave the keyboard alone until it disconnects, 15 min at most; then press B once, and after it C. Print how long it took to sleep, how long to come back, and whether B arrived. **Only reported.** If it never disconnects, say so and go on.
7. In steps 4 to 6 a new pairing request, or an encryption failure, is an error and is printed with its number. Print the free internal RAM before starting Bluetooth, after connecting, and at the end of steps 4 and 6.
8. `RESULT: ok` if steps 1 to 5 passed, number typed or not. A keyboard without a Caps Lock light passes too; the log says there is none.

## Tests

`make build T=ble-keyboard` and `make flash T=ble-keyboard`, holding `TEST.lock`. Then **Andre runs the test in his own terminal**, because the number must be typed within 30 s: `make log T=ble-keyboard WAIT=1800`. Tell him the steps and how to put the RK302 in pairing mode before starting (its manual, or ask him). Turn Bluetooth off on any PC or phone already paired with it, or it may connect there instead.

1. `RESULT: ok`. Ask Andre whether the Caps Lock light followed the key.
2. A wrong number typed on purpose the first time: a clear message, a new number, and the second attempt works. Skip it if the keyboard doesn't use the number.
3. The keyboard off during the whole search: `RESULT: failed` with a clear message, no hang and no restart.

## What stays open

- If the RK302 can't type the number, the decision "No keyboard at start: the kernel searches by itself" needs another way to avoid a neighbor's keyboard: Andre decides, with the result.
- With Wi-Fi, the card and the video: 2.4d. The mouse: 2.4e. Several keyboards at once: not tested.

## When done

- `.claude/design.md`: "Radio" gets the results, "measured": the keyboard's name (is it the "Bluetooth Keyboard" the PC saw?), number or not, times, sleep, lost key, RAM. "Devices", `/dev/bluetooth`: replace the "To test" with the answers, including how long to wait for a paired keyboard at start.
- `OPEN_QUESTIONS.md`: the number, if the keyboard can't do it.
- No `doc/` pages. Move 2.4c to `TASKS_DONE.md` and delete this plan, in the same commit.
