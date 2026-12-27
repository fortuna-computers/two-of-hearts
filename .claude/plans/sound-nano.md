# The Nano's sound (5.9)

Goal: the driver `sound` on the Nano, over I2S and the ES8311, behind `kernel/devices/sound.h`; and an action `tone`, there and in the emulator. After 5.4a (`i2c_bus`).

Decisions: `modules/kernel/drivers.md` "The Nano's sound (5.9)". The interface: `doc/internals/drivers.md` "sound.h"; `platform/pc/sound.c` does the same for the emulator. Measured in 2.6: `design.md` "Audio". Code that worked: `bringup/sound-video/main/sound.c`, `tones.c`; `bringup/sound/main/main.c` has the measuring of a tone (Goertzel).

## Facts, read in IDF 6.1.1 and `esp_codec_dev` 1.6.2 (not tried, unless it says so)

- `driver/i2s_std.h`, component `esp_driver_i2s` (add to `NANO_REQUIRES`, with `esp_mm` for `esp_cache_msync` if it isn't there).
- `on_sent` comes at the end of each DMA buffer, in an interrupt, with the buffer's address (`i2s_common.c:824`). IDF writes the cache back after the callback, so the callback may fill or clear that buffer. The next buffer is already playing by then.
- No call gives the addresses of the buffers. They come always in the same order, so the first 7 callbacks tell them.
- IDF's own queue of free buffers fills up, which is harmless: we never call `i2s_channel_write`.
- The interrupt is on the core that made the channel: the thread "drivers" is on core 0, as it must be.
- `i2s_channel_disable` stops the DMA; no callback comes after it.
- Volume register 0x32: 0.5 dB a step, 0xBF is 0 dB. So for volumes 1 to 100 the value is `91 + volume`, and 0 for 0. That is the library's scale.

## Files

| File | What it has |
|---|---|
| `platform/nano/sound.c` | the I2S channel, the pieces, the amplifier, the driver |
| `platform/nano/es8311.c`, `es8311.h` | `Error es8311_start(void)` and `Error es8311_set_volume(unsigned)`: the registers, through `i2c_bus_exchange` |

`SoundDriver sound_driver`: name `sound`, `DEVICE_SOUND`, `uses` `i2c_bus`, one device, "Speaker". In `drivers.c` after `i2c_bus`.

### The codec

Address 0x18. `es8311_start` checks the chip (0xFD is 0x83, 0xFE is 0x11), else logs what it read and answers `ERROR_NO_ANSWER`. Then this table, in this order, worked out from the library's `es8311_open`, `es8311_set_fs` and `es8311_start` for 16 bits, 48,000 and MCLK x 256:

```
0D FA, 44 08, 44 08 (twice: the first may be lost), 01 30, 02 00, 03 10, 16 24, 04 10, 05 00,
0B 00, 0C 00, 10 1F, 11 7F, 00 80, 01 3F, 13 10, 1B 0A, 1C 6A, 44 58,
09 0C, 0A 0C, 07 00, 08 FF, 06 03, 00 80, 01 3F,
17 BF, 0E 02, 12 00, 14 1A, 0D 01, 15 40, 37 08, 45 00, 31 00
```

The library reads 06, 07, 09, 0A and 31 first and keeps some bits; here they are the chip's values after power-on, to be checked in step 1. The microphone's part stays in, although the OS doesn't use it: the table is then the one that worked, and the test needs it.

Every error ends it. `ERROR_I2C_NOBODY` becomes `ERROR_NO_ANSWER`, so that the kernel restarts the driver.

### The channel

As `start_i2s` in the bring-up, output only: port 0, master, 16 bits, stereo, Philips, `I2S_CLK_SRC_PLL_160M`, 48,000, MCLK x 256; 7 buffers of 240 frames, `auto_clear` off. Each sample goes to both sides. **The four outputs (GPIO 9, 10, 12, 13) get `GPIO_DRIVE_CAP_0` before the first word to the codec**: with the default, two of three I2C transfers failed.

### The pieces

One slot (5 ms) after another, each a buffer. Counted under an `IrqLock`: the present slot, whether it has a piece, and how many pieces wait for the next slots.
- `on_sent`: clears the buffer that ended (not during `tone`). If it had a piece, `sound_finished_event`. If a piece waits, the new slot has it; else, if playing and a first piece ever came, `gaps` and `sound_gap_event(d, 240)`. Events after the `IrqLock` is released.
- `play`: `ERROR_BAD_REQUEST` if not playing or 6 held, the one that plays included. The piece goes to the slot after the last waiting one. An `IrqLock` is only for a few instructions, so: find the slot, copy without it and write the cache back (`esp_cache_msync`, the whole buffer), then take it again and count the piece. If the slot has begun meanwhile, do it again with the next. A `Lock` around it all keeps two calls apart.
- `set_playing(true)`: the amplifier on (GPIO 53). `(false)`: the amplifier off, the pieces dropped, all buffers cleared, then a `sound_finished_event` for each. Repeating either does nothing.
- `set_volume`: above 100 `ERROR_BAD_REQUEST`; else the codec, and the new value is kept only if that worked.

### Start and stop

- `start`: amplifier pin low, channel, drive strength, enable, wait for the 7 addresses (at most 200 ms, else `ERROR_NO_ANSWER` with a log line), `es8311_start`, volume 100, `device_add`. A failure undoes it all.
- `stop`: amplifier off, channel disabled and deleted, nothing held, no events. It doesn't talk to the codec, which may be what is stuck.

### A kernel crash

`threads_freeze` (`platform/nano/thread.c`), which every kernel crash calls, also puts GPIO 53 low, through a function `sound_silence_crashed` in `nano.h`. One register write, no lock. It must do no harm if `sound` never started.

### Values and actions

- `volume`, `playing`, `gaps`: the table of `platform/pc/sound.c`, same texts and limits.
- `tone`, "plays 1 kHz for half a second", no arguments, on both platforms. 240 samples are exactly 5 turns of 1 kHz, so every piece is the same: a quarter of the full scale, starting at zero.
  - Nano: refused if playing; else the piece in all buffers, amplifier on, 500 ms, amplifier off, buffers cleared.
  - Emulator: 100 such pieces through its time line, so that they are also in the WAV file.
  - Meanwhile the module's calls wait, or answer as usual: no event for the tone, and no gap. At most 0.6 s. Refused: `ERROR_BAD_REQUEST` and the answer "something is playing".

## Steps

1. Compare the registers: `bringup/sound` with a temporary line that prints 0x00 to 0x45 once it is open, against ours after `es8311_start`. Only 0x16 (microphone gain) and 0x32 may differ. Don't commit the line.
2. The channel and the codec, with silence. Then the listener of the tests, on its own: if a second port can't listen on these pins, use a receiving channel of port 0, made by the driver only when the test asks through a function in `nano.h`, and say so in the commit.
3. Pieces, volume, values. 4. `tone`, on both. 5. The crash. 6. Documents.

## Tests

`test/nano/sound.c` (`sound`, `fresh`), as the module, with `drivers_start(platform_drivers)`. The listener: I2S port 1, slave, receiving only, BCK 12, WS 10, data from GPIO 9 (what we send) or 11 (what the codec sends back: left the microphone, right a copy of what it plays). Check that ours still come out: the four pins keep their function and strength.
- From 9: 200 pieces of numbered samples arrive whole, in order, the same on both sides, no gap; 200 `finished` events, in 1 s within 1%.
- A piece's memory is overwritten right after its `finished`: nothing wrong is heard.
- 6 pieces are accepted, the 7th is `ERROR_BAD_REQUEST`. Not playing: too.
- The module 20 ms late: no gap. 60 ms late: gaps, exactly as many silent slots at 9 as events, and then the sound goes on.
- `set_playing(false)` with 6 held: 6 events, silence at 9 within 10 ms; playing again starts clean.
- From 11: a tone at volume 30 is on the right at least 40 dB above silence. On the left at least 15 dB more than with GPIO 53 put low by the test. Limits of 2.6a.
- Volumes 0, 1, 100: register 0x32 is 0, 92, 191. 101: `ERROR_BAD_REQUEST`.
- `driver_restart` while playing: gone, back, volume 100, plays.
- The bus held low as in 5.4a's test: `set_volume` answers `ERROR_NO_ANSWER` within 1 s.
- `tone`: `OK` and heard at 9; while playing, refused.
- `crash:sound` in `test/nano/crash.c`: crashes while playing; GPIO 53 is low afterwards, seen in kshell with `ram` of `GPIO_OUT1_REG`, if it lets registers be read; otherwise by reading the code, and say so in the commit.

`test/pc/sound.c`: `tone` in the WAV file, 24,000 samples; refused while playing.

With the kshell on the board: `do sound tone`. The volume of all these tests is at most 30, except the registers' one, in silence.

By hand, for Andre, not needed for the commit (put it in `STATUS.md`): `do sound tone` at volumes 30 and 100, with no click or hiss before and after, and `restart` while it sounds.

## Documents

- `doc/internals/nano.md`: a section "Sound": pins, format, buffers, the amplifier, what a restart does, the crash, `tone`.
- `doc/internals/emulator.md` "Sound": `tone`. `doc/internals/drivers.md`: nothing changes in "sound.h"; check it.
- `modules/kernel/drivers.md`: the Code map.

Size: about 600 lines, tests included.

## Open

- The video at the same time comes with 5.5: sound and picture were together only in 2.6b, with IDF's writing instead of ours.
