# Rectangle copies and fills by hardware, during video (2.2e)

**Goal:** find out whether the 2D-DMA can copy rectangles of 8-bit pixels, and the PPA fill them, correctly and without disturbing the 960x540 video, and whether they beat the CPU. It feeds the proposal "Offscreen window buffers" in `design.md` "Window manager".

It only measures: the design works with `memcpy` too. Nothing here decides how the window manager works.

## Facts from IDF 6.1 (read, not tried; paths under `~/esp/esp-idf/components`)

- **Copy:** `esp_driver_dma/include/esp_private/async_memcpy_dma2d.h`: `esp_async_memcpy_install_dma2d()`, `esp_async_memcpy_dma2d()`, with a callback in the interrupt when done. A private header ("do not use in applications"): keep it behind our own function. `ESP_COLOR_FOURCC_GREY` is 8 bits per pixel, copied without conversion. The default burst is 32 bytes.
- **Fill:** `ppa_do_fill()` (`driver/ppa.h`) with `PPA_FILL_COLOR_MODE_GRAY8`, only on chip revision 3 and up. The value is written with no color conversion (`ppa_ll.h`, `ppa_ll_blend_configure_filling_block_color`). `out.buffer` and `out.buffer_size` must be multiples of the cache line, 64 bytes.
- **Alignment:** odd positions and widths are refused only with PSRAM ECC or flash encryption (`dma2d.c`, `dma2d_check_transaction_alignment_constraint`). Both are off here.
- **Cache before the copy:** the driver writes the source back, and writes back and invalidates the destination. It covers whole rows, from the first byte of the rectangle to the last, whatever its width (`async_color_convert_dma2d.c`, `get_picture_window_bytes`).
- **Cache after the copy: nothing.** Whoever reads the destination meanwhile, as the video's core does with the framebuffer, can leave old lines in the L2 cache. The video sweeps 518 KB through a 128 KB cache, so they should be gone by the next frame; the CPU must invalidate before it checks a result.
- **No scaling, blending or transparency** on indexes: scaling is bilinear, and a GRAY8 picture can't be the blend's foreground.

## Steps

New firmware `bringup/vga-rect`, starting from `bringup/vga-wide-palette`. Don't change the other test folders.

1. **Copy** the folder without `build/` and `sdkconfig` (it must be generated again, with the code in PSRAM from `sdkconfig.common`). Project name `vga-rect`. Add `esp_driver_dma`, `esp_driver_ppa` and `esp_mm` to `PRIV_REQUIRES`.
2. **`rect.c`, `rect.h`:** a picture (`pixels`, `width`, `height`) and three operations that return when finished: copy by 2D-DMA, copy by CPU (`memcpy` per row) and fill by PPA. The copy by DMA waits on a semaphore given by the callback. Any error is printed with the rectangle, and returned.
3. **Correctness** (step "check" in `main.c`), in PSRAM buffers of its own, not the framebuffer, with the video running. Fill source and destination with different noise, work out the expected destination with plain CPU loops, do the operation, invalidate the destination (`esp_cache_msync`, `M2C`, whole buffer, with no CPU write to it since the operation), compare **every byte of the buffer**, so that writing outside the rectangle is caught too.
   - Copies, source position -> destination position: 1x1 at (1,1) -> (3,5); 7x14 at (0,0) -> (161,31); 64x64 at (0,0) -> (64,64); 333x201 at (5,3) -> (161,30); 960x540 whole; 481x270 whole, from a picture 481 wide (odd rows) -> (239,77).
   - Fills: the same destinations, with values 0x00, 0x01, 0x80 and 0xFF.
   - Overlap, within one picture: scroll the whole 960x540 up by 14 lines, and down by 14. Report each as right or wrong; **a wrong one doesn't fail the test**. If down is wrong, repeat it in bands of 14 lines from the bottom up, which don't overlap: that must be right.
4. **Time per operation**, video running, nothing else: 7x14, 64x64, 480x270 and 960x540, for DMA, CPU and fill. The mean of 100 (10 for the largest). For the DMA also the time until the start call returns, which is what the CPU really spends (cache work included).
5. **Load on the video.** Generalize `load.c`: a load is an operation, a piece size and a speed. The pacing stays: pieces with pauses between, the speed being an average. Source: a picture with the same noise as the framebuffer; destination: the framebuffer at the same position, so the screen doesn't change. The piece moves over the screen, so that the whole of it is covered.

   | Case | Operation | Piece | MB/s asked | Seconds | Decides |
   |---|---|---|---|---|---|
   | A | none | | 0 | 10 | yes |
   | B | CPU copy | 256x16 | 10 | 60 | no: the comparison |
   | C | DMA copy | 256x16 | 5 | 10 | yes |
   | D | DMA copy | 256x16 | 10 | 60 | yes |
   | E | DMA copy | 256x16 | 15 | 60 | yes |
   | F | DMA copy | 256x16 | 20 | 60 | yes |
   | G | DMA copy | 480x270 | 10 | 60 | no |
   | H | DMA copy, bursts of 128 | 256x16 | 10 | 10 | no |
   | I | PPA fill | 256x16 | 10 | 10 | no |

   - The limit is the measured speed of the last of A, C, D, E, F before the first that fails, by the rule of the earlier tests (`video_report()`: no frame lost, no buffer late or over 90%).
   - I fills a scratch picture, or the noise on the screen would be lost.
   - G matters because one DMA copy can't be slowed down once started: it shows whether the OS must cut windows into pieces.
   - A and B are new baselines. The limit of 9 MB/s (2.2d2) was measured with the code in flash.
   - `RESULT: ok` if step 3 passes and A, C and D pass.
6. **Demo**, after `RESULT`, changed with BOOT: a desktop picture and a 480x270 window picture, both offscreen. The window moves 2 pixels per frame, bouncing. Each step copies to the framebuffer the strips it uncovers, from the desktop, and then the window. Four screens: DMA in pieces of 256x16 at 60 and at 30 steps/s, the same with the CPU. The copies start at `video_wait_frames(1)`. Print the time of a step and the late buffers of each screen.

## Tests

`make build`, `flash`, then `make log T=vga-rect WAIT=500` (hold `TEST.lock` while a command runs; the cases take under 6 minutes). The cases of 60 s are long because a late buffer is rare. While developing, shorten them to 5 s; the final run uses the table.

Then ask Andre, for each demo screen: is the movement smooth? Is there tearing (the window cut in two, there is only one framebuffer)? Are bits of the old picture left behind (the cache trap above)?

## When done

- **If the DMA gives wrong pixels or a lower limit than the CPU:** decide nothing. Record it, give the numbers to Andre and stop.
- `modules/kernel/video.md` "Bring-up": the results, as an item 8; "Modes": the copy limit, if A and B show that it changed; "Open design questions": the entry on the accelerator.
- `design.md`: the PPA line in "Hardware", and "Offscreen window buffers" with measured numbers instead of the calculated ones.
- `STATUS.md`: 2.2e done.
- No `doc/` pages. Move 2.2e to `TASKS_DONE.md` and delete this plan, in the same commit.

## Open

- The piece of 256x16 (4 KB, as in the earlier load) and the demo's sizes are Claude's picks.
- Not in this task: showing a game at 2x directly from its own buffer in the palette lookup (`video.md` "Open design questions"), and the 800x600 signal, which is less tight.
