# VGA sync signal (2.2a)

**Goal:** see whether Andre's monitor recognizes 800x600 at 60 Hz with only HSYNC and VSYNC connected. A smoke test: stop and report to Andre before 2.2b. Expected on the monitor: a black screen instead of "no signal", and 800x600 60 Hz in its menu.

## Decisions

DECISIONS "One small firmware per hardware test, in `bringup/`" and "Video: VGA straight from the P4's pins"; the split of 2.2 is in `modules/kernel/video.md` "Bring-up".

- New project `bringup/vga-sync`, a copy of `bringup/board`'s two CMake files with `project(vga-sync)` and `PRIV_REQUIRES esp_lcd esp_driver_gpio esp_timer`. No change to `Makefile`, `log.py` or `sdkconfig.common`.
- It uses the real RGB driver (`esp_lcd_new_rgb_panel`), not hand-made pulses: it is what 2.2b goes on with.
- The color pins stay unused: all entries of `data_gpio_nums` are -1.

## Wiring (Andre, before the test)

- GPIO 5 (P1-11) through 100 ohm to VGA pin 13 (HSYNC).
- GPIO 4 (P1-12) through 100 ohm to VGA pin 14 (VSYNC).
- **GND to VGA pins 5 and 10** (also 6, 7 and 8 if they are already wired). Without a common ground the monitor sees nothing.
- Colors, DDC and pin 9 can stay open: the monitor pulls its color inputs to 0 V, which is black.

## Signal

VESA 800x600 at 60 Hz, both syncs positive:

| | Active | Front porch | Sync | Back porch | Total |
|---|---|---|---|---|---|
| Horizontal (pixels) | 800 | 40 | 128 | 88 | 1056 |
| Vertical (lines) | 600 | 1 | 4 | 23 | 628 |

40 MHz pixel clock, 37.879 kHz lines, 60.317 Hz frames. The 160 MHz PLL gives 40 MHz exactly (divided by 2 and by 2, `esp_hal_lcd/lcd_hal.c:18`).

`esp_lcd_rgb_panel_config_t`, the fields that matter:
- `clk_src = LCD_CLK_SRC_PLL160M`; the timings above.
- `flags.hsync_idle_low = 1` and `flags.vsync_idle_low = 1`: idle low means positive pulses.
- `data_width = 8` with `in_color_format = LCD_COLOR_FMT_GRAY8`: the driver guesses a format only for 16 and 24 bits (`esp_lcd_panel_rgb.c:348`), and IDF has no RGB332. Gray here only means 8 bits per pixel, sent unchanged; 2.2b needs the same.
- `num_fbs = 1`, `flags.fb_in_psram = 1`, no bounce buffer. Nobody sees the pixels, so a late read does no harm.
- `hsync_gpio_num = 5`, `vsync_gpio_num = 4`; `de`, `pclk`, `disp` and all the data pins -1. Set every data pin: a 0 left there is GPIO 0.

## Steps

1. `main.c`: create the panel, `esp_lcd_panel_reset`, `esp_lcd_panel_init`. An error prints its name and `RESULT: failed`.
2. Check the signal on the Nano's own pins: `gpio_input_enable` on GPIO 4 and 5 after the panel starts (the outputs keep working), wait 100 ms, then read both in a loop for 1 s, counting rising edges and the share of samples that are high. This tells a wrong signal from a wrong wire without an oscilloscope.
3. Print, and check:

   | Line | Frequency | Within | High share | Within |
   |---|---|---|---|---|
   | HSYNC | 37,879 Hz | 1% | 12.1% (128/1056) | 1 point |
   | VSYNC | 60.3 Hz | 1 Hz | 0.64% (4/628) | 0.2 points |

   A high share near 88% or 99% means the polarity is inverted.
4. Print `RESULT: ok` or `failed` and return from `app_main`. The driver keeps sending the signal, so the monitor can be looked at for as long as needed.

## Tests

- `make build T=vga-sync`, `make flash T=vga-sync`, `make log T=vga-sync` (in `bringup/`): `RESULT: ok`, from two resets.
- Then ask Andre what the monitor shows and what its menu says, with the log already closed.

If the result is ok but the monitor says "no signal", in this order:
1. The input selected on the monitor is VGA.
2. GND, then pins 13 and 14 not swapped or mirrored (the connector seen from the solder side is reversed).
3. Continuity from the Nano's pin to the connector, and 100 ohm on each line.
4. The monitor may want 5 V-level syncs: 3.3 V normally passes (the TTL threshold is 2.0 V), so suspect this last.

## When done

- Write what the monitor showed in `modules/kernel/video.md` "Bring-up", and change its opening "Nothing built or tested".
- DECISIONS "Video: VGA straight from the P4's pins" says "Not tried yet": update it if the monitor recognizes the signal.
- No `doc/` pages: bring-up firmwares are not part of the system.
- Move 2.2a to `TASKS_DONE.md` and delete this plan, in the same commit.

## Open

- Nothing to decide. If the monitor refuses the signal after the checks above, stop: Andre decides what is next.
