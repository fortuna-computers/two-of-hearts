# VGA picture in RGB332 (2.2b)

**Goal:** the first real picture on Andre's monitor, 800x600 at 60 Hz with 256 fixed colors, and a check of all 12 color lines, so that 2.2c starts from wiring known to be good. A smoke test: stop and report to Andre before 2.2c.

## Decisions

`modules/kernel/video.md` "Decisions", "The VGA picture test checks its own wiring (2.2b)"; also DECISIONS "One small firmware per hardware test, in `bringup/`".

## Needs (confirm with Andre before flashing)

All 12 color lines soldered with their resistors, the sync lines, and GND on VGA pins 5-8 and 10 (`pinout.md` "VGA connector", "VGA resistors"). The code can be written and built without it.

## Project

`bringup/vga-picture`: the CMake files of `bringup/vga-sync` with `project(vga-picture)` and `PRIV_REQUIRES esp_lcd esp_driver_gpio esp_timer esp_hw_support`. No change to `Makefile`, `log.py`, `sdkconfig.common` or `vga-sync`. Suggested files: `main.c` (the sequence), `wiring.c/.h` (lines table, wiring check), `screens.c/.h` (drawing only, into an 800x600 byte buffer).

Copy the timing and the panel configuration from `vga-sync/main/main.c`, all `data_gpio_nums` at -1. Our own code routes the color pins, because a bus bit may feed two pins and the driver takes one pin per bit.

## Lines

One table drives everything: GPIO, name (R3...), color.

| | bit 3 | bit 2 | bit 1 | bit 0 |
|---|---|---|---|---|
| Red | 20 | 21 | 22 | 3 |
| Green | 23 | 26 | 27 | 2 |
| Blue | 32 | 33 | 47 | 48 |

A **routing** gives each of the 12 pins a bus bit (0-7) or "off":

| Routing | Pins |
|---|---|
| picture (RGB332) | R3 R2 R1 = bits 7 6 5, R0 = 7; G3 G2 G1 = bits 4 3 2, G0 = 4; B3 B2 = bits 1 0, B1 = 1, B0 = 0 |
| red and green lines | R3 R2 R1 R0 G3 G2 G1 G0 = bits 7..0; blue off |
| blue lines | B3 B2 B1 B0 = bits 3..0; red and green off |

- Bus bit n to a pin: `gpio_matrix_output(pin, LCD_DATA_OUT_PAD_OUT0_IDX + n, false, false)` from `esp_private/gpio.h`, which is what the RGB driver calls (`esp_lcd_panel_rgb.c:1061`). The eight signals are 154-161 (`soc/gpio_sig_map.h:289-302`). It also frees GPIO 26/27 from the USB pads (`gpio_ll.h:691`). One signal may go to any number of pins.
- Off: `gpio_set_level(pin, 0)`, then `gpio_output_enable`, which also disconnects the LCD signal (`esp_driver_gpio/src/gpio.c:226`).

## Steps

1. **LDO 4**: `esp_ldo_acquire_channel` (`esp_ldo_regulator.h`), `chan_id = 4`, `voltage_mv = 3300`, before touching any pin. On an error print it, `RESULT: failed`, stop.

2. **Wiring check**, before the panel exists. For each of the 14 pins (12 colors, HSYNC 5, VSYNC 4): that pin is the only output (its input side on too), all the others are inputs. Pins of the same color have no pull (a pull-down would eat the level that arrives through 4.7k); all the others have the pull-down on. Drive it high, wait 100 us, read all; drive it low, wait 100 us, read all. Another pin **follows** when it reads 1 and then 0. Make the pin an input again before the next one. The driven pin must read its own two levels: if not, it is shorted to GND or 3.3 V, a failure.

   | Seen | Meaning | Result |
   |---|---|---|
   | a pin follows one of another color, or a sync pin is involved | short between lines | failed, name both |
   | all 12 ordered pairs of every color follow | the four resistors of each color are joined; cable out | ok, print "all joined" |
   | no pair of any color follows | cable in (75 ohm holds the joint low), or nothing soldered | ok, print "monitor connected: open lines not checked" |
   | anything else | open line, or a short inside a color | failed; name a pin that is in no pair, else list the pairs |

   A short inside one color looks normal with the cable out and shows up with it in, so both runs count. On a failure print `RESULT: failed` and stop: **never start video on shorted lines**.

3. **Start the panel** (as in 2.2a), get the framebuffer with `esp_lcd_rgb_panel_get_frame_buffer`, draw into it and flush with `esp_lcd_panel_draw_bitmap`, the whole screen, passing the framebuffer itself: the driver then copies nothing and only syncs the cache (`esp_lcd_panel_rgb.c:831-899`).

4. **Colors at 0 V during sync.** Fill with 0xFF, picture routing, then `gpio_input_enable` on the 12 pins and HSYNC, wait 100 ms. For 200 ms: read HSYNC, the 12 pins, HSYNC again.
   - Samples with HSYNC high both times: every color pin must read 0. Any 1 is a failure: name the pin and the share.
   - All samples: each color pin is high 72.4% of the time (480,000 / 663,168), within 2 points. This proves that all 12 pins carry the signal, GPIO 47/48 included.
   - Read the pins through the registers (`GPIO_IN_REG`, and `GPIO_IN1_REG` for 32 and up), so one sample is quick next to the 3.2 us pulse.
   - If the colors are not 0: stop and tell Andre. It is a design question (blanking), not a fix to improvise.

5. Print `RESULT: ok` or `failed`; go on to the screens only on ok. `log.py` exits here, the firmware keeps running.

6. **Screens**, changed by pressing BOOT (GPIO 35, input with pull-up, low when pressed; poll every 20 ms and act on the press edge), round and round. Changing: fill black, switch the routing, draw. Print the screen's name.
   1. **Red and green lines** (their routing): eight vertical bars of 100 pixels, one per pin, in the order R3 R2 R1 R0 G3 G2 G1 G0. Each lights only its own pin, so brightness falls from left to right inside each color. The GPIO number is above the bar, large, with all eight bits on, so it can be read even when its own line is dead.
   2. **Blue lines**: the same, four bars of 200 pixels, B3 B2 B1 B0.
   3. **Picture** (picture routing): a 1-pixel white border at the very edge; eight color bars (white, yellow, cyan, green, magenta, red, blue, black); ramps of red (8 steps), green (8) and blue (4); all 256 colors as a 16x16 grid; an area of alternating 1-pixel vertical lines and one of horizontal lines.

   Digits: a 3x5 bitmap table for 0-9, scaled up. No font.

## Tests

`make build`, `flash`, `log` with `T=vga-picture` (in `bringup/`). Hold `TEST.lock` during each command, not while waiting for Andre.

1. Ask Andre to unplug the monitor cable from the connector. `make log`: "all joined", `RESULT: ok`.
2. Ask Andre to plug it in and turn the monitor on. `make log`: "monitor connected", `RESULT: ok`.
3. In both logs, no line with `LCD underrun` (`esp_lcd_panel_rgb.c:1514`; `log.py` doesn't look for it). If there is one, report it: it is data for 2.2c.
4. Ask Andre, screen by screen:
   - 1 and 2: are all bars there, in the right color, each darker than the one on its left (inside a color)? A missing bar is an open line, a wrong color a swapped line, a wrong order a wrong resistor.
   - 3: is the whole border visible (after the monitor's auto-adjust), are the colors right, do the ramps rise at every step, are the 1-pixel lines sharp, is the picture steady?

If the wiring check fails, tell Andre which pins and stop; the fix is the soldering iron, not the code.

## When done

- `modules/kernel/video.md`: the result in "Bring-up" (item 2) and in the "Tested so far" sentence at the top. DECISIONS "Video: VGA straight from the P4's pins" says "the colors are not tried yet": update it.
- No `doc/` pages: bring-up firmwares are not part of the system.
- Move 2.2b to `TASKS_DONE.md` and delete this plan, in the same commit.

## Open

- Whether the hardware puts the colors at 0 V in blanking: nothing found in the driver that says so. Step 4 answers it.
