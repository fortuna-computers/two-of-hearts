# screen

`/dev/screen`: what programs show on the monitor. Built: the text (14.17), the picture, the palette and the size (14.9.2), the second picture and screenshots (14.9.3). Next: the windows (14.10).

The decisions are in `video.md`, under "Decisions": "`/dev/screen/text` (14.17)", "Who ends the text mode when kshell closes (14.5)", and the entries of 14.9. Why it exists: `design.md` "Terminal".

## Code map

In `kernel/screen/`; how it behaves is in `doc/internals/screen.md`.

- `screen.h`, `screen.c`: the device, the thread that prepares it when it comes, turning the driver's text mode on and off, a change of size, the folder, the part.
- `pixels.h`, `pixels.c`: a block whose memory is the driver's, the two pictures as such, and which of them shows.
- `frames.h`, `frames.c`: the stream `frames`, and the count of frames.
- `screenshot.h`, `screenshot.c`: a copy of the picture that shows, for each open.
- `palette.c`: the palette as another, and the system colors.
- `mode.h`, `mode.c`: the list `modes`, and checking and setting a size.
- `text.h`, `text.c`: the grid as a resource, its two copies, and what goes to the driver.
- `settings.c`: the database `settings`.
- `first-mode.h`, `first-mode.c`: the mode of a screen that has none, and the size that was chosen; kshell uses it too.
- Tests: `test/kernel/screen.c`, on both, with a driver of its own; `test/pc/screen.c`, the emulator's pixels, with kshell; `test/user/screen.py` with `test/programs/write-text.c`, `draw-picture.c` and `swap-pictures.c`, programs, on both.
