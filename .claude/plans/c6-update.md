# Update the C6's firmware (2.4b1)

**Goal:** the ESP32-C6 runs `esp_hosted` 3.1.0, the same version as the P4's driver, with Wi-Fi and Bluetooth LE. The P4 sends it over SDIO; no wires, nobody present.

## Decisions

`DECISIONS.md`, "The C6's firmware is updated over SDIO (2.4b1)", and the older "Radio software" and "How the C6 is tested".

## What the library imposes

Read in `esp_hosted` 3.1.0 (`bringup/c6/managed_components/espressif__esp_hosted`, "lib" below); nothing tried yet.

- **Calls** (`eh_host_cp_ota.h`): `eh_host_cp_ota_begin()`, `_write()` in pieces, `_end()`, `_activate()`. The first three exist since firmware 0.0.6, `_activate()` since 2.6.0 (lib `docs/design/rpc-reference.md`).
- **Never call `_activate()` or ask the version on the factory firmware**: it is older than 1.0.0 and unknown calls get no answer. By the library's example, a firmware before 2.6.0 switches by itself at `_end()` and restarts some seconds later (5 s in the similar `eh_cp_feat_rpc_ext_v1_ota_reqs.c`). That ours does so is inferred.
- **Nothing may reset the C6 while it restarts.** Connecting resets it (GPIO 54), and so does restarting the P4's test. Wait 10 s after `_end()`.
- The C6 writes to its other flash area and checks the whole image before switching. Its bootloader and partition table stay the factory's. The size of the area is unknown: too big an image fails in `_write()`, and the old firmware stays.
- `eh_host_deinit()` never returns after a failed connection (2.4a): don't call it here at all.
- The example C6 firmwares have either Wi-Fi or Bluetooth, not both.

## Steps

Two new folders. Don't change the other test folders.

1. **`bringup/c6-firmware`**, the C6's program. `main.c`, its `CMakeLists.txt` and `partitions_eh_cp_ota_4m.csv` from lib `examples/wifi/iperf/cp`, with `espressif/esp_hosted: "==3.1.0"`.
   - One `sdkconfig.defaults`: `CONFIG_IDF_TARGET="esp32c6"`, then the active lines of that example's `sdkconfig.defaults` and `sdkconfig.defaults.esp32c6`, but with Bluetooth on: `CONFIG_BT_ENABLED=y`, `CONFIG_BT_CONTROLLER_ONLY=y`, `CONFIG_ESP_HOSTED_CP_FEAT_BT=y`, `CONFIG_ESP_HOSTED_CP_BT_ENABLED=y`, `CONFIG_ESP_HOSTED_CP_FEAT_BT_HCI_VHCI=y` (from lib `examples/bluetooth/esp_hosted_custom/hci_demo/cp`). No `CONFIG_BT_ENABLED=n` may remain.
   - Its `CMakeLists.txt` sets `SDKCONFIG_DEFAULTS` to this file only: `sdkconfig.common`, which the Makefile passes, is the P4's.
   - Check in the generated `sdkconfig`: target esp32c6, SDIO as the transport with 4 lines and streaming mode, Wi-Fi and Bluetooth on, flash mode DIO, 4 MB.
   - Print the size of the `.bin`. Over 0x1C0000 it doesn't fit even Espressif's own layout: stop.
2. **`bringup/c6-update`**, the P4's program, with the project files and `sdkconfig.defaults` of `bringup/c6`.
   - It embeds `../c6-firmware/build/<name>.bin` (`EMBED_FILES`). If the file is missing, CMake stops with a message naming `make build T=c6-firmware`.
   - Its own `partitions.csv` with one app area of 4 MB: the default 1 MB is too small with the image inside.
3. **Its flow**:
   1. Check the embedded image: first byte 0xE9, chip id ESP32-C6 (`esp_image_header_t`), and print its size, project and version (`esp_app_desc_t`, after the image and segment headers).
   2. Connect as `bringup/c6` does, and find the version: `eh_host_mcu_transport_get_fw_version() == 0` means older than 1.0.0; only otherwise ask.
   3. If it is 3.1.0: say so, print the capabilities, check Wi-Fi and Bluetooth in them, `RESULT: ok`. Nothing is sent.
   4. If it isn't and the P4 has just restarted itself (`esp_reset_reason() == ESP_RST_SW`): the update didn't take. `RESULT: failed`, and don't send again.
   5. Otherwise send: `begin`, pieces of at most 1400 bytes and never over `EH_HOST_CP_OTA_CHUNK_MAX`, `end`. Print progress every 10% and the total time. For a firmware from 2.6.0 on, `activate` too. Any error: name the call and the byte, `RESULT: failed`, and no retry.
   6. Wait 10 s, then `esp_restart()`. The next start ends in 3 or 4; `log.py` keeps reading through the restart.
   - `FORCE_UPDATE`, a constant that is false in the commit, sends even when the version is already 3.1.0: for a firmware rebuilt with other settings. It must not send again after the restart.

## Tests

Hold `TEST.lock` while a command runs. **Between the start of the sending and the RESULT line, never reset or flash the board.**

1. `make build T=c6-firmware`, then `make build T=c6-update`. Never `make flash T=c6-firmware`: that port is the P4's (`esptool` should refuse, as the chip is another).
2. Before sending: `make flash T=c6 && make log T=c6` still passes with the old firmware.
3. The image check itself: with one wrong byte in the header of the embedded copy, the test must fail before `begin`.
4. `make flash T=c6-update`, `make log T=c6-update WAIT=300`: `RESULT: ok`. Flashing restarts the board, so the sending begins before `make log`, which resets again in the middle. To avoid it, the program waits 10 s before `begin`, printing that it does; start `make log` right after the flash.
5. `make log T=c6-update` again: "already 3.1.0", nothing sent.
6. `make flash T=c6`, `make log T=c6`: three rounds, each with firmware 3.1.0 and with Wi-Fi and Bluetooth LE. This is the task's proof; read the version in the log, since this test also passes with an old one.

## If it goes wrong

- **It failed and the old firmware still answers** (test 6 says "older than 1.0.0"): report to Andre with the call that failed and stop.
- **The C6 doesn't answer**: cut the power once (Andre), run `bringup/c6` once more, then stop. The rescue needs Andre:
  1. Measure the WCH-Link's TX: it must be 3.3 V. Its port is another `/dev/ttyACM*`.
  2. With the board off, wire on P2: WCH-Link GND to a GND pin, its TX to pin 20 (C6 RX), its RX to pin 22 (C6 TX), and pin 24 (C6 IO9) to GND.
  3. Power the board with `bringup/board` on the P4, which leaves the C6 alone. The C6 starts in download mode.
  4. `esptool --chip esp32c6 -p <port> --before no-reset --after no-reset read-flash 0 0x400000 <file>` first: a copy of all there is. Then, in `c6-firmware/build`, the same options with `write-flash @flash_args`: bootloader, partition table and firmware.
  5. Take the wire off pin 24, cut the power and run `bringup/c6`.

## When done

- `.claude/design.md`, "Radio": the C6's version, the size of the firmware and how long the update took; that the factory firmware never told its version stays as history. `TASKS_DONE.md`, and delete this plan, in the same commit. No `doc/` pages.
