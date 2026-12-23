# The widescreen signal on a Dell P2422H (2.2d1)

**Goal:** find which widescreen signal Andre's Dell P2422H (1920x1080, VGA input) shows complete and sharp: 960x540, else 848x480.

## Decisions

`modules/kernel/video.md` "Decisions", "How the widescreen signal is chosen (2.2d)".

## Signals

| # | Resolution | Pixel clock | H: front, sync, back (total) | V: front, sync, back (total) | HSYNC, VSYNC | Line / frame rate |
|---|---|---|---|---|---|---|
| 1 | 960x540, close to VESA's CVT formula, at 40 MHz | 40 MHz | 32, 96, 96 (1184) | 3, 5, 14 (562) | -, + | 33.78 kHz / 60.1 Hz |
| 2 | the same, both syncs positive | 40 MHz | as 1 | as 1 | +, + | as 1 |
| 3 | 960x540, half of the 1080p timing | 37.125 MHz | 44, 22, 74 (1100) | 2, 3, 17 (562) | +, + | 33.75 kHz / 60.1 Hz |
| 4 | 848x480, VESA's standard | 33.75 MHz | 16, 112, 112 (1088) | 6, 8, 23 (517) | +, + | 31.02 kHz / 60.0 Hz |

- A sync is positive with `hsync_idle_low` / `vsync_idle_low` at 1, negative at 0.
- 160 MHz divides evenly only for 1 and 2. For 3 and 4 the driver uses a fractional divider, so single pixels can be a few ns longer or shorter: if their 1-pixel lines shimmer, suspect this before the monitor. For 4, a try that should avoid it: 32 MHz with H 16, 80, 88 (1032 total). The driver runs at twice the pixel clock, and 160 / 64 is 2.5, so every pixel should take the same 5 periods.

## Steps

New firmware `bringup/vga-wide`, starting from `bringup/vga-picture`. Don't change the other test folders.

1. Copy `CMakeLists.txt` (project name `vga-wide`), `main/CMakeLists.txt`, `main/wiring.c` and `main/wiring.h` from `vga-picture`. Its `power_blue_pins()`, `check_wiring()`, RGB332 bus, `picture_routing` and framebuffer in PSRAM stay as they are.
2. **Signals as data:** one table of name and `esp_lcd_rgb_timing_t`, with the four rows above. The size comes from the timing; no `SCREEN_W` / `SCREEN_H` constants.
3. **Changing signal:** delete the panel (`esp_lcd_panel_del`), create it with the new timing, get its new framebuffer, draw, flush, then `route_colors(picture_routing)`. The colors are routed again every time because creating a panel doesn't do it (`bringup/vga-palette/main/main.c:204`, after `video_restart()`, does the same; proven on the board in 2.2c2).
4. **Check:** for each signal in turn, measure the sync lines for 1 s, as `measure_signal()` in `bringup/vga-sync/main/main.c` does, with its margins. A negative sync is high for 100% minus its pulse's share. One line per sync, with the signal's number. `RESULT: ok` if all four pass; it says nothing about the monitor.
5. **Picture**, the same for every signal, drawn from the width and height:
   - a white line, 1 pixel wide, around the whole screen (also what the monitor's Auto Adjust needs to find the edges);
   - the signal's number, large, with `draw_digit()`;
   - a circle, 1 pixel wide, centered, of radius 200;
   - the 8 color bars;
   - two areas of 1-pixel lines, on and off: one vertical, one horizontal.
6. After `RESULT`, start at signal 1; BOOT goes to the next, around. Print the number, name and timing at each change.

## Tests

`make build`, `flash`, then `make log T=vga-wide` (hold `TEST.lock` while a command runs). The monitor's cable may stay in.

Then ask Andre, with the Dell on its VGA input, for each signal, after the monitor's Auto Adjust:
1. Which resolution and refresh rate does its menu show, or which message?
2. Is the white line there on all four sides, and does the picture fill the screen?
3. Is the circle round? (If not, try the menu's aspect ratio setting, and note which one is right.)
4. Are the 1-pixel lines sharp and even, or blurred, in bands, or shimmering?

## When done

- **The choice:** the first of 1, 2, 3 that is complete, round and sharp; else 4 if it is. If none is, decide nothing: give Andre the answers and stop.
- In `modules/kernel/video.md`: the results in "Bring-up"; the chosen timing in "Modes"; remove "To test: 960x540". If 848x480 won, or the monitor needs a setting changed by hand, say so there.
- Put the chosen signal in the row of 2.2d2 in `TASKS.md`.
- No `doc/` pages. Move 2.2d1 to `TASKS_DONE.md` and delete this plan, in the same commit.
