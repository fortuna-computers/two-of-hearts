# Sound from the speaker (2.6a)

**Goal:** the Nano plays clean sound on its speaker, and Andre picks by ear the clock it runs from. First use of the codec, the amplifier and the speaker: if step 3 fails, stop and report to Andre.

## Decisions

`DECISIONS.md`, "Codec software in the tests: Espressif's (2.6)" and "How sound is tested (2.6)".

## What the board and the libraries impose

Read in the Nano's schematic, `esp_codec_dev` 1.6.2 and IDF 6.1.1; nothing tried yet.

- **Pins, from the P4's side**: MCLK 13, BCLK 12, WS 10, data out 9 (the codec's DSDIN), data in 11 (its ASDOUT). I2C: SDA 7, SCL 8. Amplifier: GPIO 53, high is on; a 10k pull-down keeps it off at start.
- **I2C address**: `ES8311_CODEC_DEFAULT_ADDR`, 0x30, is the 8-bit form (0x18 on the bus). No pull-ups are drawn beside the codec: enable the internal ones.
- **The library accepts only the rates in its table** (`es8311.c`, `coeff_div`). At any other, the codec's clock setup is skipped with an error in the log, but `esp_codec_dev_open()` still succeeds. So open it at 48000 with `mclk_div` 256, then change only the I2S clock ourselves. The codec works by ratio (MCLK is 256 times the rate), so its settings stay right.
- **Changing the I2S clock**: `i2s_channel_disable()` on both channels, `i2s_channel_reconfig_std_clock()` on both with the same settings, enable both. The driver refuses while a channel runs.
- **The even clock**: `sample_rate_hz = 48077` with `mclk_multiple` 256 and `I2S_CLK_SRC_PLL_160M`. IDF then rounds the divider to exactly 13 (`hal_utils_calc_clk_div_frac_accurate()`): 48,076.9 samples/s.
- **Volume 100 would clip**: with the example's `hw_gain` (5.0 and 3.3 V) the library adds 3.6 dB. Give both voltages as 3.3, so that 100 is 0 dB.
- **`auto_clear = true`** in the channel settings, or a gap repeats old sound instead of silence.
- **Gaps**: `on_send_q_ovf` fires when sent buffers were not refilled in time. Callbacks can only be registered while the channel is disabled.
- **The codec returns its own output**: with `no_dac_ref = false` the recording's left channel is the microphone and the right one is what the DAC was given. So silence can be placed: before the DAC, or after it.

## Steps

New firmware `bringup/sound`. Don't change the other test folders.

1. **Project files** as in `bringup/sd`, and `main/idf_component.yml` with `espressif/esp_codec_dev: "==1.6.2"`. Commit the `dependencies.lock` that the build creates; `managed_components/` is already ignored. If `MINIMAL_BUILD` leaves out something needed, drop it here.
2. **`sound.c`, `sound.h`**: I2C, I2S (both directions, 16 bits, stereo, 6 buffers of 240 frames), codec and amplifier. Functions: start; choose one of the three clocks; volume; amplifier on or off; write; read; frames sent and gaps since the last call. The amplifier pin is ours, not the library's (`pa_pin = -1`), so that it can be switched apart.
3. **`tones.c`, `tones.h`**: sine from a table, sweep, and a short tune with soft note edges. Phase comes from the clock's real rate, so the pitch is the same with every clock. The same sample goes to both channels. A 5 ms fade at each start and end.
4. **`main.c`, the part without Andre**, for each clock (APLL at 48000; 160 MHz at 48000; 160 MHz at 48077):
   - The codec's chip ID (registers 0xFD, 0xFE; expected 0x83, 0x11), once.
   - The real rate: frames sent in 10 s against `esp_timer`. Within 0.05% of the one wanted. A recording can't show this, since it uses the same clock.
   - A 1 kHz tone, recorded for 1 s after 0.5 s: its level by Goertzel in both channels, against the same with silence. Right channel: at least 40 dB above silence. Left: at least 20 dB (both limits are guesses; adjust them to what is measured, and say so).
   - The tone with the amplifier off: the left channel falls back to near silence, the right one doesn't.
   - No gap in any of it.
   - `RESULT: ok` if all pass.
5. **The part for Andre's ear**, after the RESULT line, forever; BOOT (`watch_boot()` and `next_wanted()` of `bringup/sd-video`) goes to the next item. Print each item's number only:
   1. Volume steps of a 1 kHz tone: 30, 40, ... 100, 1 s each.
   2. A sweep from 100 Hz to 10 kHz in 10 s, at volume 60.
   3. The clocks: four plays, A to D, each of 440 Hz, 1 kHz and 3 kHz, 2 s each, then the tune. One of the three clocks comes twice, as a control. The order is fixed in the code. **Don't tell Andre the order before he answers.**
   4. The amplifier off and on every 2 s, with silence: clicks?
   5. Silence with the amplifier on: hiss?

Start at volume 30. The speaker's power limit is not known: don't hold a tone at 100 for more than 1 s.

## Tests

`make build`, `flash`, then `make log T=sound WAIT=120` (hold `TEST.lock` while a command runs). The speaker must be in connector H4.

1. `RESULT: ok`, three times in a row.
2. Andre listens to the five items and says: from which volume it distorts; which of A to D sound worse, or none; clicks; hiss.
3. The gap counter works: build once with a 100 ms pause in the writing (not committed); gaps must be counted.

If the right channel is good and the left silent, the fault is after the DAC: check the speaker's connector and GPIO 53 with Andre. If both are silent, compare with IDF's own example (`examples/peripherals/i2s/i2s_codec/i2s_es8311`, copied outside the repository) before looking further.

## When done

- `.claude/design.md`, "Audio": the results, marked "measured": the clocks' real rates, what Andre heard, the highest clean volume, clicks and hiss. `pinout.md` needs no change.
- `OPEN_QUESTIONS.md`, "Which clock and rate does sound use?": the pick, from Andre's answer. If all sound equal: 160 MHz at 48000, the standard rate. If only the APLL is clean, stop and ask Andre: the widescreen video holds it.
- No `doc/` pages. Move 2.6a to `TASKS_DONE.md` and delete this plan, in the same commit.
