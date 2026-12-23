# The palette under load; PSRAM against SRAM (2.2c2)

**Goal:** the numbers that decide where the framebuffer lives, by the rule already agreed. Needs 2.2c1 done and its report seen by Andre.

## Decisions

`modules/kernel/video.md` "Decisions", "What the palette may cost, and how it is measured (2.2c)"; DECISIONS "A windowed game keeps its own palette".

## Steps

All in `bringup/vga-palette`, using its timing code. Use the `BUFFER_LINES` that 2.2c1 ended with.

1. **`bringup/Makefile`**: `WAIT ?= 15`, passed to `log.py` as its second argument (it already takes seconds), and a line in the header comment. Here: `make log T=vga-palette WAIT=300`.

2. **Framebuffer in either memory.** Allocate the SRAM one first, before the panel and the tasks: 480,000 bytes in one block, of 496 KB at most (`design.md` "Clock and memory"). The lookup takes the framebuffer from a pointer that changes when `pos_px == 0`, like the palette. If the block can't be had, print the largest one, skip the SRAM cases and go on: that is a result, not a failure.

3. **Load** (`load.c/.h`): a task on core 0 that copies 1 MB from one PSRAM block to another with `memcpy`, nonstop (1 MB is well past the L2 cache). A `vTaskDelay(1)` about every 100 ms keeps the watchdog quiet. Report its MB/s in every case, so that we know the load was real.

4. **Window**: a rectangle of 640x480 at (81, 60), odd on purpose so that no edge is aligned. On its lines the lookup runs in three parts: desktop palette, game palette, desktop palette. Use one lookup function for a run of pixels, any start and length.

5. **Cases**, in this order, each with 2.2c1's report on one line:

   | Case | Framebuffer | Window | Load | Seconds | Decides |
   |---|---|---|---|---|---|
   | A | PSRAM | no | no | 10 | |
   | B | PSRAM | no | yes | 60 | yes |
   | C | PSRAM | yes | no | 10 | |
   | D | PSRAM | yes | yes | 60 | yes |
   | E | SRAM | no | no | 10 | |
   | F | SRAM | no | yes | 60 | |

   One minute where the load runs, because a late buffer is rare. Run them one after another: they share the board.

6. **`RESULT: ok`** when B and D have no lost frame, no late buffer and a worst time used of at most 90%; else `failed`. Print it after F, before the flash case. If it fails only on time with 10 lines, run again built with 20.

7. **Writing to flash**, after the result, a record only. It starts at the first BOOT press, so that the log can be reopened:
   - What to expect: each erase or write turns the cache off, and the video interrupt with it (`LCD_RGB_ISR_IRAM_SAFE` is off). Frames are lost and, on the P4, the picture may stay shifted (see 2.2c1's facts). Leave that option off: with it the callback would read PSRAM with the cache off and crash.
   - Where: 64 KB at 0xF00000 with `esp_flash_*` on `esp_flash_default_chip`, far past the firmware. Read it first: if it is not all 0xFF, print that and skip the case. Never erase something found there.
   - Write 64 KB of a pattern, read it back, erase it again. Print the time taken, the lost frames, and whether frames are complete afterwards.
   - Wait for a second BOOT press, so Andre can see whether the picture is shifted; then delete the panel and create it again (from `VIDEO_CORE`), and print whether that brings it back.

8. Then 2.2c1's screens, plus one: the same 256-index grid inside and outside the window, with the system palette outside and the hues inside.

## Tests

`make build`, `flash`, then `make log T=vga-palette WAIT=300` (about 4 minutes). Hold `TEST.lock` while a command runs.

The flash case comes after `RESULT`, where `log.py` stops: read its lines by running `idf.py monitor` with `--no-reset`, or ask Andre to; it must not start before the first BOOT press.

Ask Andre:
1. During the cases: any glitch, jump or shifted picture? When?
2. At the flash case: what does the picture do, does it stay shifted, does restarting bring it back?
3. On the window screen: are the window's edges straight and in place, with the right colors on both sides?

## When done

- **PSRAM passes:** it is the framebuffer's place. In `modules/kernel/video.md`, turn the open question "Where the framebuffer lives" into a decision with the numbers, and remove "To measure: the cost of switching palettes within a line".
- **PSRAM fails:** decide nothing. Give Andre the numbers and stop.
- The flash result goes in `video.md` "Bring-up", and as an open design question there if the picture breaks. A candidate to name, not to try: `CONFIG_SPIRAM_XIP_FROM_PSRAM`, which runs the code from PSRAM and can leave the cache on during flash writes, for more PSRAM traffic.
- No `doc/` pages. Move 2.2c2 to `TASKS_DONE.md` and delete this plan, in the same commit.
