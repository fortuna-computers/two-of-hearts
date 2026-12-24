# Does the clock survive the reset line? (2.9a)

**Goal:** learn, without a cell, whether the P4's RTC counter keeps counting while its reset line (EN) is low. On the Nano EN falls with the main power, so if the counter restarts here, no cell can keep the time on an unmodified board. A smoke test: it ends with a report to Andre, who then decides 2.9b.

## Decisions

`DECISIONS.md`, "The clock is tested first without a cell (2.9)". The background is in `design.md`, "Clock battery".

## What the board and IDF impose

Read in the Nano's schematic, Espressif's documents and IDF 6.1.1; nothing tried yet.

- **VDD_BAT has power without a cell**: 3.3 V through D2. So the test changes EN only.
- **IDF never turns on the automatic switch while the chip is awake**: `CONFIG_ESP_VBAT_INIT_AUTO` only prepares deep sleep. Leave that option off and do what Espressif's "ESP32-P4 Battery Backup Solution" page shows, after every start, since IDF's startup writes 0 there (`pmu_param.c`, `vddbat_mode`):
  ```c
  REG_SET_FIELD(PMU_HP_SLEEP_LP_DIG_POWER_REG, PMU_HP_SLEEP_VDDBAT_MODE, 2);  // 2 = automatic
  REG_SET_BIT(PMU_VDDBAT_CFG_REG, PMU_VDDBAT_SW_UPDATE);
  // then wait until REG_GET_FIELD(PMU_VDDBAT_CFG_REG, PMU_ANA_VDDBAT_MODE) is 2
  ```
  The page loops forever there; give ours a limit (100 ms) and an error. The TRM describes only modes 0 and 1; mode 2 is only on that page, which calls the whole scheme "for testing".
- **Read the raw counter**, `rtc_time_get()` (`soc/rtc.h`). `esp_rtc_get_time_us()` and `gettimeofday()` add corrections kept in memory that a reset may lose, which would hide the answer.
- **The crystal**: `CONFIG_RTC_CLK_SRC_EXT_CRYS=y`. If it doesn't start, IDF only warns and uses the internal oscillator (`clk.c`, `select_rtc_slow_clk()`), so check `rtc_clk_slow_src_get()`.
- **The firmware can't remember the phase of the test**, since what it would store may be what the reset erases. The PC runs the sequence.
- **A free register**: `LP_SYSTEM_REG_LP_STORE0_REG` ("Reserved" in `rom/rtc.h`). It shows whether the low-power side lost its contents.
- **EN from the PC**: RTS on with DTR off holds it low, as `reset()` in `bringup/log.py` does; here for 5 s instead of 0.1.

## Steps

New folder `bringup/clock`. Don't change the other test folders, the Makefile or `log.py`.

1. **Project files** as in `bringup/sd`, plus a `sdkconfig.defaults` with the crystal option. The Makefile's environment names only the common file, so `CMakeLists.txt` sets both before the `include`:
   `set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/../sdkconfig.common;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")`.
2. **`main.c`**. At start, before changing anything, one line that the PC can parse:
   `BOOT reason=<n> source=<xtal32k|other> counter=<n> store=<hex> mode=<n>`.
   Then it obeys one-letter commands from the console:
   - `a` / `v`: automatic switch on (2) / off (0). Prints the mode read back.
   - `m`: writes a marker (0x2A0C10C5) to the store register.
   - `c`: `COUNTER <n>`.
   - `f`: ticks in 10 s of `esp_timer`: the frequency and its error in ppm.
   - `s`: `esp_restart()`.
3. **`reset_test.py`**, run with IDF's Python (`. ~/esp/esp-idf/export.sh`, then `python bringup/clock/reset_test.py /dev/ttyACM0`). It prints everything the board says, and does:
   1. Start the board; `f` once. The source must be the crystal, within 200 ppm (a guess; report the number).
   2. Control: `a`, `m`, `c`, then `s`. The counter must go on and the marker stay. If not, the reading is wrong and the rest means nothing: `RESULT: failed`.
   3. Three rounds with `a`, then three with `v`: `m`, `c`, EN low for 5 s, release, read the BOOT line.
   4. Each round gets one word, comparing the counter's advance (at 32,768 per second) with the PC's clock: `kept` (within 1 s), `paused` (went on from the old value, but lost the 5 s) or `restarted` (lower than before). Print also the marker's fate and the reset reason.
   5. `ANSWER: <word>` for each mode, then `RESULT: ok` if the control passed and the three rounds of each mode agree. **`ok` means the answer can be trusted, not that the time survives.**

The whole sequence takes about a minute and a half.

## Tests

Hold `TEST.lock` while a command runs. Nothing is needed from Andre but the board connected, and **no cell on the battery connector**.

1. `RESULT: ok`, twice.
2. The script can fail: run it once with the control's expected marker changed (not committed); it must end with `RESULT: failed`.

## When done

- `design.md`, "Clock battery": the answer, the crystal's error in ppm and the reset reason, marked "measured".
- `OPEN_QUESTIONS.md`, "How does the computer keep the time without power?": replace the provisional text with the result.
- Report to Andre, with what follows for 2.9b, and stop:
  - `restarted` or `paused` with the automatic switch: the cell can't work on the unmodified Nano. Pick: a DS3231 module on the Qwiic connector.
  - `kept`: 2.9b is the cell, its resistor (1k was Claude's pick) and a real power-off, which this test doesn't prove: there the 3.3 V falls too. It also means the RESET button doesn't lose the time.
- No `doc/` pages. Move 2.9a to `TASKS_DONE.md` and delete this plan, in the same commit.
