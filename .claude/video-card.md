# A separate or weaker video card

What the driver `graphics` will need for video hardware that isn't the Nano's own: a separate chip, reached by SPI or a parallel bus, perhaps much more modest. None of this is being built (Andre, 2026-12-30); it is kept here so that today's interface doesn't get in its way. What is already in the interface for such a card, and why, is in `modules/kernel/video.md` "Decisions".

## Agreed, to build when there is such a card

- **Images kept on the card.** Uploaded once, never changed, with an optional transparent color, drawn many times on the screen or in offscreen windows. Optional in the driver. It may be what makes games possible on a slow link: by calculation, a frame of 320x240 takes 61 ms over SPI at 10 MHz, and 50 "draw image 7 at (x, y)" commands of about 10 bytes take under 1 ms.
  - An image on the card can only be drawn onto something that is also on the card. The button of a window whose buffer is in the computer's memory must be there too.
  - Without images in the driver, or when the card has no more room, the module `screen` keeps the image in the computer's memory and uses `copy`.
- **Offscreen windows kept on the card.** Optional, and separate from images. Each mode says whether it has them. Without them the buffers are in the computer's memory, and the module sends what is visible.
- **Exposure events** (the program is asked to redraw a part of its window) only if neither the card nor the computer has room for the windows' buffers: `modules/kernel/video.md` "No exposure events for now". They would come from the module, not from the driver.
- **The graphics libraries implement both methods** (Andre): drawing by the CPU into a buffer in the computer's memory, and using what the card has, such as an image that is already there. The programs that use the libraries don't see the difference. The same goes for the game library (10.8), which chooses between the framebuffer and `copy`.

## The link

- Designed for 1 MB/s or more, so SPI (1 bit) at 10 MHz at least; 4-bit SPI at 20 MHz (10 MB/s) is comfortable. Plus a "ready" line from the card. The driver says how fast its link is. (Direction, not decided.)
- What crosses it: pixels, and commands that draw an image. No other drawing commands, as DECISIONS "Windows are split between the kernel and the WM".

## Sizes and boards

- The GUI's smallest modes (Andre): 640x480 with 16 colors, or 320x240 with 256. Whole screen, by calculation: 154 KB and 77 KB, so 123 and 61 ms at 10 MHz, 15 and 8 ms at 4-bit 20 MHz.
- The minimum isn't defined: `modules/kernel/video.md` "Other video hardware may be much more modest, or better".
- Boards Andre has in mind: WROOM, ESP32-S3, RP2040, RP2350, ESP32-C3, ESP32-C6, STM32F411, perhaps ESP8266. Claude's estimates, neither measured nor checked in the datasheets: RAM limits them more than the link; S3 (with PSRAM) and RP2350 are the best, the F411 has RAM only for 320x240, the C3 is poor and the ESP8266 unsuitable.

## Still to discuss

- The calls for images and offscreen windows, and how the driver says how much room is left.
- An optional call to move a rectangle within the screen (scrolling, dragging), which spares a slow link. Filling one is already in the interface.
- A call to read the colors of a fixed palette. The mode already says that it is fixed; programs ask for a color and get the nearest one.
- Screenshots: without a framebuffer there is no `/dev/screen/pixels0` and no `screenshot` (`modules/kernel/video.md` "`/dev/screen/pixels` (14.9)").
- How long the crash calls of the text mode may wait for the card's "ready" line (the text mode itself is settled: `modules/kernel/video.md`).
- The system palette with 16 colors; windows and dialogs that fit 320x240.
