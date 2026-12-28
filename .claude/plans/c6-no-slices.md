# The C6 without slices of the radio's time (2.12)

Goal: with a Bluetooth keyboard connected the Wi-Fi stays fast. The C6 gets a firmware that doesn't divide the radio's time between Wi-Fi and Bluetooth.

Decision: DECISIONS "The C6 doesn't divide the radio's time (2.12)". The measurements behind it: `design.md` "Radio", "How the C6 shares its radio". Nothing changes in the OS: it only checks the version, 3.1.0, which stays.

Needs Andre for some 10 minutes, with the RK302: he presses a key when a STEP line asks, and turns the keyboard off and on once.

## Two ways to turn it off

1. **The build's setting, first.** `CONFIG_ESP_COEX_SW_COEXIST_ENABLE=n` in `bringup/c6-firmware/sdkconfig.defaults` (IDF's `components/esp_coex/Kconfig`). It is public, and leaves the whole sharing out. **Not tried**: what was measured is the other way.
2. **`coex_disable()`**, only if the first fails in the measurements below: as in `trial.c`, mode `SHARE_NO_SLICES`. It is internal to IDF (`private/esp_coexist_internal.h`). In the trial it was called with both radios already on; called earlier, starting the Wi-Fi may turn the sharing on again.

If both fail, put the old firmware back and report to Andre: Bluetooth on standby (`esp_coex_status_bit_set`, public) gave 1.8 MB/s.

## Steps

In `bringup/`. The C6 is only updated through `c6-update`; never reset the board while it sends.

1. **Keep the old firmware.** Copy `c6-firmware/build/c6-firmware-2026-12-24.bin` (sha256 `b2637536...61cf`) to `c6-firmware/build-old/c6-firmware.bin`, before any build. `c6-update` gets `MODE=old`, which sends it, beside `trial` and `usual`; also in the Makefile's help. Git ignores `build-*/`, so say in the Makefile that the file exists only on the Raspberry Pi.
2. **The setting**, with its reason in a comment. `sdkconfig.trial` sets it back to `y`, or the trial firmware has nothing to try. Delete the generated `c6-firmware/sdkconfig`, or the new default isn't taken; check both generated files. Build `T=c6-firmware`, with no mode and with `MODE=trial`.
3. **`make wifi` also measures late**: after its other runs, 30 s of silence and then one more download of 10 s, only shown (OPEN_QUESTIONS "Why did downloads slow down some 20 s after connecting?").
4. Measure with the old firmware, for comparison in the same hour: `make wifi`, `make together-keyboard ARGS=8`.
5. Send the new one: `make flash T=c6-update MODE=usual`, at once `make log T=c6-update WAIT=90`.
6. Measure the same again, then `make together` whole (6 minutes: with the card, and with Bluetooth searching, which was never tried without slices).
7. The keyboard off and on: it must come back by itself, as with the old firmware.
8. `make nano-flash`, and the log must say `c6: ready, firmware 3.1.0`. Then the board's test of `c6`: `make nano-test TESTS="c6"` (check the name in `test/tests.txt`).

## It passes when

- `make wifi`: `RESULT: ok`, and the late download is at least 2 MB/s.
- With the keyboard connected, sending gives at least 1.8 MB/s on average and the ping is under 12 ms on average.
- No lost connection and no wrong byte anywhere, the searches included, and the keyboard comes back.
- The video's limit of 90% is not part of it: that is 2.13. A late buffer or a lost frame is a failure.

If the late download is slow only with the new firmware, stop and tell Andre: the trial firmware had that too.

## Documents

- `bringup/c6-firmware/main/main.c` stays Espressif's example. `design.md` "Radio": the numbers. OPEN_QUESTIONS: remove or change the entry about the late downloads.
- `doc/internals/nano.md`, "Firmware" (line 404): that the C6's firmware is our build, without the sharing, and that the version doesn't tell it from Espressif's.
- STATUS "Next": which firmware the C6 has.
