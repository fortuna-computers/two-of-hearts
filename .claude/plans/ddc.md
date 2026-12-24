# Reading the monitor's EDID over the VGA cable (2.10)

**Goal:** the Nano reads the monitor's EDID (its name and the resolutions it supports) through the level shifter, reliably, and the sound codec on the same bus keeps answering whatever happens to the monitor. First use of the I2C bus: if step 2 or 3 fails, stop and report to Andre.

## Decisions

`DECISIONS.md`, "How the monitor's I2C is tested (2.10)", "The computer reads the monitor's EDID" and "Small hardware picks". Wiring: `pinout.md`, "Level shifter" and "VGA connector".

## What the board and IDF impose

Read in IDF 6.1.1 and the EDID standard; nothing tried yet.

- **Bus**: SDA is GPIO 7, SCL is GPIO 8. `driver/i2c_master.h`, component `esp_driver_i2c`; `trans_queue_depth` 0 makes each call wait for its end.
- **Internal pull-ups off** (`enable_internal_pullup = 0`), so that the test measures the level shifter's own. None is drawn beside the codec (2.6a's plan), so with the shifter disconnected the bus has none.
- **Addresses, 7 bits**: codec 0x18, monitor 0x50.
- **Codec's identity**: registers 0xFD and 0xFE, expected 0x83 and 0x11. Not verified that they can be read without its MCLK; if it acknowledges but the ID is wrong, say exactly that.
- **`i2c_master_probe()` always runs at 100 kHz** (`i2c_master.c:1399`). It returns `ESP_ERR_NOT_FOUND` when nobody answers and `ESP_ERR_TIMEOUT` when the bus itself is in trouble. The speed of real transfers belongs to the device (`scl_speed_hz`): to change it, remove the device and add it again.
- **Recovery**: `i2c_master_bus_reset()` sends 9 clock pulses by hardware on the P4 (`i2c_ll.h:34,87`).
- **EDID**: write the offset (0), then read 128 bytes, in one `i2c_master_transmit_receive()`. 128 bytes take about 12 ms at 100 kHz. Byte 126 is the number of extra blocks; the first one is at offset 128 of the same address. More than one needs a segment register (0x30): only print the count.
- **The monitor may answer without power**: its EDID memory can live from the 5 V of VGA pin 9. That is normal, not an error.

## Steps

New firmware `bringup/ddc`. Don't change the other test folders, the Makefile or `log.py`.

1. **Project files** as in `bringup/sd`.
2. **`bus.c`, `bus.h`: the lines, before I2C starts.** Pins as inputs:
   - With the internal pull-down on (about 45k), each line must still read high: the shifter's pull-up is there and stronger. If low: shorted to GND, shifter without 3.3 V, or a loose wire. If the monitor's cable is in, the message also says to try with it out.
   - Drive one line low (open drain) and the other must stay high, both ways; else they are shorted to each other. The driven line must read low, and high again after release.
   - Each failure names the line and its GPIO. Any failure: `RESULT: failed`, and I2C doesn't start.
3. **`bus.c`: the devices.** Start I2C. The codec must answer and give its ID; else `RESULT: failed`, with "the board's own bus doesn't work". Then print every address that answers from 0x08 to 0x77. If the monitor's 0x50 is missing: `RESULT: failed`, with "the codec answers, the monitor doesn't: check VGA pins 9, 12, 15, the shifter's HV side and the cable".
   If a call returns a timeout, print both lines' levels, call `i2c_master_bus_reset()` once, and say whether the lines are high and the codec answers after it.
4. **`main.c`: the readings.** At 100, 50 and 20 kHz, 100 readings of the first block each. A good one has the header `00 FF FF FF FF FF FF 00`, the 128 bytes adding to 0 modulo 256, and the same bytes as the first good one. One line per speed: good, no answer, timeout, bad header, bad sum, different; and for the first bad one, the offset and the two values. At 100 kHz, read also the first extra block, if announced, and check its sum.
   - 100 good of 100 at 100 kHz: pass. Otherwise `RESULT: failed`, after all three speeds are printed.
5. **`edid.c`, `edid.h`: the decoder**, pure functions over 128 bytes, with no I2C in them. Print the raw bytes in hex (16 per line), then:
   - manufacturer (3 letters, bytes 8-9), EDID version (18-19), input analog or digital (bit 7 of byte 20; VGA should say analog), size in cm (21-22);
   - established modes (35-37) and standard modes (38-53; the unused pair is 01 01);
   - the four descriptors (54-125): detailed timings with resolution, pixel clock and refresh rate, of which the first is the preferred one; name (tag 0xFC); frequency limits (0xFD). **Skip the serial number** (0xFF, and bytes 12-15) in the decoded text;
   - the shape, from the preferred resolution: `4:3`, `5:4`, `16:10`, `16:9` or other;
   - whether our signals are inside the frequency limits: 800x600 (37.9 kHz, 60 Hz) and 960x540 (33.75 kHz, 60 Hz).
6. **`main.c`: the watch, with Andre.** After the readings, print "press BOOT within 10 s to watch the bus". BOOT is GPIO 35, low when pressed. Without it, print the RESULT line. With it:
   - Every 500 ms read the codec's ID and the first 8 bytes of the EDID at 100 kHz. Print a line with the time only when something changes, e.g. `12.5 s: codec yes, monitor no`.
   - **A single failed codec reading counts**, even if the next one works: a disturbance while the cable is pulled is what we want to know. Count failures of each.
   - BOOT again ends it: print the counts, then `RESULT: ok` if the codec never failed. If it did, `RESULT: failed`, with how long the longest failure lasted.

## Before the first run (Andre)

With the power off: the level shifter wired as in `pinout.md`, and VGA pins 9, 12 and 15. Check by the printed names that **LV goes to 3.3 V and HV to 5 V**; swapped, they can damage the P4. Then the VGA cable to the Dell P2422H, on.

## Tests

`make build`, `flash`, then `make log T=ddc WAIT=60` (from `bringup/`; hold `TEST.lock` while a command runs).

1. `RESULT: ok` three times in a row, without pressing BOOT. The name must be the Dell's and the preferred resolution 1920x1080, its real one.
2. With Andre, `WAIT=600` and BOOT: monitor in standby, back on, its power cord out, back in, VGA cable out, back in; about 10 s each. DEVELOP says when to change each, and notes which line belongs to which.
3. The test can fail: one run with the VGA cable out must end in `RESULT: failed` with step 3's message about the monitor.
4. Optional: one run with the A1703-T, for an example of another shape.

**If 100 kHz isn't perfect** in test 1: report the three speeds to Andre, who adds two 2.2k resistors, from 5 V to HV1 and to HV2 (the monitor's SDA and SCL), and run it again. If it still fails, stop and report: the next choice (a slower bus, a shorter cable) is Andre's.

**If the codec fails with the monitor off or the cable out**: stop and report. Sharing the bus must be decided again (a bus of its own on GPIO 24/25 was the rejected option).

## When done

- `design.md`, "Monitor DDC": the results, marked "measured": the speeds, what the monitor answers in standby and without power, whether the codec was ever disturbed.
- `modules/kernel/video.md`, "Modes": what the Dell's EDID says about shape and limits. An EDID probably doesn't list 960x540, so the OS would have to choose it by the shape; if so, add that as an open design question there.
- `pinout.md`: the level shifter's wiring is tried; the two resistors, if they were needed.
- Don't copy the monitor's serial number into any document (it is in the raw bytes too).
- No `doc/` pages. Move 2.10 to `TASKS_DONE.md` and delete this plan, in the same commit.
