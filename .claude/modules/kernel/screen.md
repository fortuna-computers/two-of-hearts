# screen

`/dev/screen`: what programs show on the monitor. Built: the first part, the text (14.17). Next: the pixels, the palette and the size (14.9), the windows (14.10).

The decisions are in `video.md`, under "Decisions": "`/dev/screen/text` (14.17)", "Who ends the text mode when kshell closes (14.5)", and the entries of 14.9. Why it exists: `design.md` "Terminal".

## Code map

In `kernel/screen/`; how it behaves is in `doc/internals/screen.md`.

- `screen.h`, `screen.c`: the device, the thread that prepares it when it comes, turning the driver's text mode on and off, the folder, the part.
- `text.h`, `text.c`: the grid as a resource, its two copies, and what goes to the driver.
- `settings.c`: the database `settings`.
- `first-mode.h`, `first-mode.c`: the mode of a screen that has none; kshell uses it too.
- Tests: `test/kernel/screen.c`, on both, with a driver of its own; `test/pc/screen.c`, the emulator's pixels, with kshell; `test/user/screen.py` with `test/programs/write-text.c`, a program, on both.
