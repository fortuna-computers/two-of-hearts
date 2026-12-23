# VGA with the 12-bit palette (2.2c1)

**Goal:** the framebuffer holds one-byte indexes, the CPU looks up their 12-bit colors, and the monitor shows them; then the cost with nothing else running. A smoke test: stop and report to Andre before 2.2c2.

## Decisions

`modules/kernel/video.md` "Decisions", "What the palette may cost, and how it is measured (2.2c)".

## Project

`bringup/vga-palette`, with the CMake files of `bringup/vga-picture` (other project name). Copy `wiring.c/.h` unchanged. Files: `main.c` (the sequence and the checks), `video.c/.h` (panel, palette, lookup, timing), `screens.c/.h` (drawing and palettes only). `Makefile`, `log.py`, `sdkconfig.common` and `vga-picture` don't change. 2.2c2 extends this firmware.

Constants: `BUFFER_LINES` 10 (600 must be a multiple of it), `VIDEO_CORE` 1.

## Facts to build on (IDF 6.1, `components/esp_lcd/rgb/esp_lcd_panel_rgb.c`)

- With `flags.no_fb = 1`, `num_fbs = 0` and `bounce_buffer_size_px = 800 * BUFFER_LINES`, the driver allocates two buffers in internal RAM and calls `on_bounce_empty(panel, buf, pos_px, len_bytes, ctx)` to fill the one just sent (`:1153-1163`, `:1202-1208`). It writes the cache back itself (`:1170`).
- Both interrupts belong to the core that creates the panel (`esp_intr_alloc.h:143`). So create, register, reset and init from a task pinned to `VIDEO_CORE`.
- `init` already calls the callback twice, outside any interrupt (`:1468-1473`): register the callbacks between `esp_lcd_new_rgb_panel` and `esp_lcd_panel_init`.
- The driver fills lines 0-19 of a frame at the end of the frame before. A palette changed in `on_vsync` would therefore miss the first 20 lines: change it in the callback, when `pos_px == 0`.
- **A late CPU is silent.** The DMA goes round the two buffers whatever happens and sends the old lines again; "LCD underrun" doesn't cover it.
- **A lost interrupt is permanent on the P4.** The driver only advances its position in the callback, and its resync in VSYNC and `esp_lcd_rgb_panel_restart` exist only for the S3 (`:61-63`, `:545-547`). The picture then stays shifted.
- The CPU reads the framebuffer through the cache it was written through, so no flush is needed (the driver's own copy, `:1167`, relies on the same).

## Steps

1. **LDO 4 and wiring check**, as in `vga-picture`'s `app_main`: never video on shorted lines.

2. **Panel.** Timing and sync pins from `vga-picture`; `data_width = 16`, `in_color_format = LCD_COLOR_FMT_RGB565` (it only means 16 bits per pixel, sent unchanged), all `data_gpio_nums` at -1. A palette entry is a `uint16_t` 0x0RGB, so the routing is R3..R0 = bits 11..8, G3..G0 = 7..4, B3..B0 = 3..0, through `route_colors()`.

3. **Framebuffer**: 480,000 bytes, `heap_caps_aligned_alloc(64, ..., MALLOC_CAP_SPIRAM)`. Print the free internal RAM and its largest block before the panel and after it.

4. **Lookup**, in the callback, `IRAM_ATTR`, the palette in internal RAM. Start with the clear version: read 4 indexes as one 32-bit word, write two 32-bit words. Try something faster only if step 6 fails.

5. **Palette change without tearing**: two tables and a `next` pointer. The callback takes `next` when `pos_px == 0` and gives a semaphore; the writer fills the table not in use and waits for the semaphore before touching the other.

6. **Timing**, all in CPU cycles (`esp_cpu_get_cycle_count`, 400 per us; use unsigned differences):
   - The callback stores its start and end in arrays, by its number k since the last `on_vsync`. `on_vsync` evaluates the frame and starts the next. Skip the first two frames.
   - Buffer period P = `BUFFER_LINES` * 1056 * 10 cycles: 105,600, or 264 us. Frame: 6,631,680 cycles.
   - Reference: the smallest `start[k] - k * P` of the frame, so a late start counts too, not only slow work. **Time used** by buffer k = `end[k] - (reference + k * P)`. Late: more than P. Too close: more than 90% of P.
   - A frame without exactly 600 / `BUFFER_LINES` callbacks is a **lost** frame; count it, don't evaluate it.
   - Report: frames, lost frames, late buffers, worst time used (us and % of P), and the cost: the sum of `end - start` over the frame, as % of one core and in cycles per pixel. It leaves out the interrupt's entry and exit; say so in the log.
   - Print also the core the callback runs on; anything but `VIDEO_CORE` is a failure.

7. **Signal check**, before measuring. Framebuffer all 0, so entry 0 colors the whole screen. For each of the 12 bits: entry 0 = that bit alone, wait two frames, sample the pins for 100 ms as `check_color_signal()` does.
   - Its pin is high 72.4% of the time, within 2 points; the 11 others 0%. This proves the bus' bit order without judging by eye.
   - With HSYNC or VSYNC high, every color pin reads 0.

8. **Measurement**: random indexes in the framebuffer, 5 seconds, nothing else running. Ok when no frame is lost and the worst time used is at most 90%. If it fails only on time, build once more with `BUFFER_LINES` 20 (64 KB instead of 32), and report both.

9. Print `RESULT: ok` or `failed`. The screens come next either way unless steps 1-3 or 7 failed: a glitch is worth seeing.

10. **Screens**, changed with BOOT (as in `vga-picture`), each with its own palette:
    1. **System palette**: the 256 entries as a 16x16 grid. Entries 0-215 the 6x6x6 cube (levels 0, 3, 6, 9, C, F); 216-225 the ten other grays (1 2 4 5 7 8 A B D E); 226-255 black (free).
    2. **Ramps**: four rows (red, green, blue, gray) of 16 steps, 50 pixels each, and the 1-pixel white border.
    3. **Animation**: pixel = `(x + y) & 255`, never redrawn; a palette of 256 hues turned by one entry every frame.

## Tests

In `bringup/`, with `T=vga-palette`: `make build`, `flash`, `log` (under 15 s, `log.py`'s limit). Hold `TEST.lock` during each command, not while waiting for Andre.

1. `RESULT: ok`; no `LCD underrun` in the log.
2. Ask Andre, screen by screen:
   - 1: is it a full set of colors, with a row of grays near the end and black last?
   - 2: do all 16 steps show in every row, evenly, with the grays neutral? Is the border whole?
   - 3: do the diagonals move smoothly, with no horizontal break near the top (a palette changed mid-frame) and no flicker?

If the wiring check fails, the fix is the soldering iron: tell Andre which pins and stop.

## When done

- `modules/kernel/video.md`: the result in "Bring-up" (item 3), the "Tested so far" sentence, and the measured cost instead of the estimate in "Palette".
- No `doc/` pages: bring-up firmwares are not part of the system.
- Move 2.2c1 to `TASKS_DONE.md` and delete this plan, in the same commit. Report the numbers to Andre and stop.
