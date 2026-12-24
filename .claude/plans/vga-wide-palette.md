# The palette's cost at 960x540 (2.2d2)

**Goal:** measure what the palette lookup costs on the chosen widescreen signal, and find how fast the other core may copy PSRAM meanwhile.

## Decisions

`modules/kernel/video.md` "Decisions": "What gives if 960x540 is too tight (2.2d2)", on top of "The framebuffer lives in PSRAM (2.2c2)".

Expected, by calculation from the 800x600 results: the slowest buffer at about 71% with no copying, 81% at 5 MB/s, 87% at 9, 89% at 18, 102% at 27. A buffer has 20% more pixels and 12% more time.

## Steps

New firmware `bringup/vga-wide-palette`, starting from `bringup/vga-palette`. Don't change the other test folders.

1. **Copy** all of `vga-palette` except `main/flash.c`, `main/flash.h` and `sdkconfig.defaults` (it only made room for the SRAM framebuffer). Project name `vga-wide-palette`; take `flash.c` and `spi_flash` out of `main/CMakeLists.txt`, keep `-O2` for `video.c`.
2. **`video.h`:** 960x540, `LINE_TOTAL` 1100, `FRAME_TOTAL` 562, `BUFFER_LINES` 10 (54 buffers per frame). The window stays 640x480, at X 161 (odd on purpose) and Y 30. Fix the comments that say 800x600 or speak of the internal framebuffer.
3. **`video.c`, the timing:** the row for 960x540 in `video.md` "Modes" (signal 5 in `bringup/vga-wide/main/main.c`), both syncs positive.
4. **`video.c`, the clock:** `LCD_CLK_SRC_APLL`, with the APLL set to 74.25 MHz before every panel creation, as `set_apll()` and `create_panel()` in `bringup/vga-wide/main/main.c` do. `video_restart()` goes through `create_panel()` too.
5. **`video.c`, the periods:** a pixel clock is no longer a whole number of CPU cycles (400 / 37.125 = 10.77), so `CYCLES_PER_PIXEL_CLOCK` goes. Compute the periods from the two clocks, multiplying before dividing, in 64 bits: `BUFFER_PERIOD` is 118,518 cycles (296.3 us), `FRAME_PERIOD` 6,660,740. The rounding adds up to under 30 cycles in a frame. They are compared with signed 32-bit values in `evaluate_frame()`: cast the results to `int32_t`.
6. **`main.c`:** remove the internal framebuffer, `line_buffers_fit()` and the flash case. `check_signal()` stays; its wanted share follows from the constants (83.9%).
7. **`main.c`, the cases,** all from PSRAM, each after a video restart as now:

   | Case | Window | Load asked (measured in 2.2c2), MB/s | Seconds | Decides |
   |---|---|---|---|---|
   | A | no | 0 | 10 | yes |
   | B | no | 5 (5) | 10 | yes |
   | C | no | 10 (9) | 60 | yes |
   | D | no | 15 (about 14, not measured) | 60 | yes |
   | E | no | 20 (18) | 60 | yes |
   | F | no | 30 (27) | 10 | no: the trend only |
   | G | yes | 0 | 10 | no |
   | H | yes | 20 (18) | 60 | no |

8. **The result:** the copy limit is the measured load of the last case, from A to E, before the first that fails (`video_report()` false). Print it on its own line, naming the case, or that none passed. `RESULT: ok` if the signal check and A, B and C pass.
9. After `RESULT`, the four screens with BOOT, as now, without the flash case. `screens.c` draws from `SCREEN_W` and `SCREEN_H`, so it should need no change.

## Tests

`make build`, `flash`, then `make log T=vga-wide-palette WAIT=400` (hold `TEST.lock` while a command runs; the run takes about 5 minutes). The monitor's cable may stay in.

Check in the log: the APLL's frequency; about 60.05 frames per second in each case (about 3,600 in 60 s); the lookup on core 1.

Then ask Andre, with the Dell on its VGA input:
1. Before touching Auto Adjust: is the picture complete and in place (the white line of "ramps" on all four sides)? If not, does Auto Adjust fix it?
2. Which resolution and refresh rate does the monitor's menu show?
3. System palette and ramps: are the colors right, with 16 even steps in each ramp?
4. Animation: does it move smoothly, without tearing or flicker?
5. Window: are its edges straight and its colors right?

## When done

- **If C, or a slower case, fails:** decide nothing. Record the numbers, give them to Andre and stop; 848x480 with the palette would be a new task.
- In `modules/kernel/video.md`:
  - "Bring-up": the results, in item 6;
  - "Modes": the copy limit on widescreen;
  - "Palette": the measured cost at 960x540 instead of the calculated one;
  - "Open design questions": remove "a window with its own palette at 18 MB/s of copying", if H ran;
  - the first paragraph ("Tested so far").
- The answers to 1 and 2 replace "Not noted" in item 5 of "Bring-up".
- `STATUS.md`: 2.2 is finished; next in the bring-up is 2.3.
- No `doc/` pages. Move 2.2d2 to `TASKS_DONE.md` and delete this plan, in the same commit.
