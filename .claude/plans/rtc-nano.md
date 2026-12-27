# The Nano's clock (5.4b)

Goal: the driver `rtc` on the Nano, over the P4's own clock. It keeps the time through a restart by software, and says that the time is lost after a reset or a power cut. After 3.7a2.

Decisions: `modules/kernel/drivers.md` "The Nano's I2C bus, RTC and NVRAM (5.4)". The interface: `kernel/devices/rtc.h`. Measured in 2.9a: `design.md` "Clock battery".

## Facts

- IDF's `gettimeofday` runs on the main crystal, and `settimeofday` also writes the start's time in two low-power registers (`RTC_BOOT_TIME_*`, `esp_time_impl.c`). So IDF by itself goes on with the right time after `esp_restart` and `esp_restart_noos`. During the restart only the RTC counter runs. That is IDF's default (`CONFIG_ESP_TIME_FUNCS_USE_RTC_TIMER` and `_ESP_TIMER`): check that both are in the built `sdkconfig`.
- Which oscillator feeds the counter matters only for those tenths of a second, so it stays IDF's default, the internal one, not the 32 kHz crystal, which would make the start slower.
- `LP_SYSTEM_REG_LP_STORE0_REG` is used by neither the ROM nor IDF. It is kept by a software restart and erased by the reset line (`bringup/clock/main/main.c`, 2.9a).

## The code: `platform/nano/rtc.c`

- `RtcDriver rtc_driver`: name `rtc`, uses nothing, one device, "P4 clock". In `drivers.c` after `i2c_bus` if that is there, else first.
- A marker in STORE0 means "the time was set". A constant of our own, with a comment on what else is in those registers.
- `start`: without the marker, `settimeofday` to 2000-01-01 00:00 UTC, unless the clock is already past it (a restart of the driver alone), and a log line that the time is lost. With the marker, nothing.
- `read`: `gettimeofday`; `trusted` is whether the marker is there.
- `set`: a time before 1970 is `ERROR_BAD_REQUEST`, since IDF keeps the start's time without a sign. Erase the marker, set, write the marker: a restart in between leaves the time lost, not wrong.
- One `Lock` around both.
- No values or actions: `/dev/clock` (7.9) will show the time.

## Tests

`test/nano/rtc.c`, with the test's name after `:` as its argument:
- `rtc` (`fresh`): the reset has erased the time, so it isn't trusted and is within 10 s of 2000-01-01. Set 2026-12-27 12:00: trusted, and right. After 2 s it has moved by 2 s, within 10 ms, compared with `time_now_us`. Twice in a row it never goes back. -1 is `ERROR_BAD_REQUEST` and changes nothing. A `driver_restart` keeps time and trust.
- `rtc:set` sets 2026-12-27 12:00. `rtc:kept`, right after it, finds the time trusted, between 0 and 20 s later.
- `rtc:kept` needs a new mark in `test/tests.txt`, `restarted`: the board is restarted by software before it, with the link's `restart`, not with the reset line. A few lines in `scripts/pc_link/board_tests.py`, next to `fresh`, and in the list's comment. The emulator's runner leaves out `test/nano`, so it needs nothing.

Write in the commit how far the time was off after the restart, against the PC's: `rtc:kept` logs what it read.

## Documents

- `doc/internals/nano.md`: a section "Clock": what keeps the time and what loses it. The mark in "Tests".
- `doc/internals/drivers.md` "rtc_set": the smallest time.
- `modules/kernel/drivers.md`: the Code map.

Size: about 150 lines, tests included.
