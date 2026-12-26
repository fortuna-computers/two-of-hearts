# 4.2e Kshell on the screen, with the keyboard

**Goal:** kshell shows the same on the display and on the cable, and takes keys from both. After 4.2c and 4.2d.

**Decisions:** DECISIONS "Kshell: how it is built (4.2)", "The kernel monitor appears on the screen and on the Type-C cable at once", "One framebuffer, shared with kshell".

## Files

| File | What it has |
|---|---|
| `kshell/font.c`, `font.h` | Fortuna 7x14 as constants, and the shape of a character |
| `kshell/display.c` | A grid of characters drawn into a framebuffer: write, move, clear, scroll, cursor |
| `kshell/keyboard.c` | Key numbers to `KshellKey`, US layout, repeats |

## Details
- **Font**: from the graphics card's repository, `../fortuna-graphics-card/data/fonts/fortuna.txt` and `.png` (drawn by Andre; made into C in `src/fonts/builtin/`, format in `src/fonts/font.h`). Copy the built C data and adapt it; don't depend on that repository. 384 characters, one byte per row, leftmost pixel in bit 7, ranges sorted by code. A character it lacks shows `?`.
- **`display.c` knows only a `Framebuffer`, its width and height**, never a `Device`: after a crash it gets another one (4.2h). It draws with the processor. 960x540 gives 137 columns and 38 rows; what is left over stays black. The cursor is an inverted cell. Scrolling moves the pixels with `memmove`; if a full screen of output is slow on the board, that is measured later.
- **Palette**: the first 16 colors, those of `output.c`, rounded by the driver; the rest black.
- **`view.c`** now has two places. The size is the smaller of both, in columns and in rows; a cable that didn't answer the question of its size doesn't count. If neither counts, 80x24. The same text goes to both.
- **Opening**: `devices_borrow` for the screen and for the keyboard. In the screen's `added_event`: 960x540, 256 colors, one picture; if the monitor refuses it, or it fails, 800x600; if that fails too, only the cable. Then palette, and draw everything again from the output buffer. This also covers a screen that restarts while kshell is open. `added_event` runs in the thread "drivers": let it only note the device and wake kshell's thread, which does the rest.
- **Closing**: `devices_return` both.
- **At the start of the kernel**: if nobody registered for the screen, `kshell_init` borrows it, sets the same mode with a black palette, and returns it; the same after closing. So that a crash finds a framebuffer. Remove it when `windows` exists (7.17): a comment there, and a line in that task's row.
- **Keyboard**: every keyboard borrowed. US layout, Shift, Ctrl (letters to control characters), Caps Lock with its light, the numeric pad as with Num Lock on. A held key repeats after 500 ms, 30 times a second, timed by kshell's loop. A keyboard that goes away releases its keys. Events come from interrupts: a small queue under an `IrqLock`; when full, the key is lost.
- A mouse is not used.

## Tests
- `test/kshell/display.c`, also on the board, on a framebuffer of its own: a character's exact pixels, the last column and row, scroll, `bytes_per_line` larger than the width, nothing written outside (guard bytes around it), sizes that aren't multiples of 7 and 14.
- `test/kshell/keyboard.c`, also on the board: each layout key with and without Shift, Caps Lock with Shift, repeats, two keys at once, a keyboard that goes away with a key held, the release of an unknown key.
- `test/pc/kshell-screen.c`: open with keys through `input_key`; the screen's text, read back by comparing cells with the font, equals what the terminal got; a fake module of the screen sees a restart at the opening and at the closing; `driver_restart` of the screen while open redraws it; a terminal of 80x24 limits both.
- Take a screenshot (`make screenshot`) of `help` and of `log` in `less`, look at it and show it to Andre.
- `make test`, `make test-threads`.

## Documentation
`doc/user/kshell.md`: screen, keyboard, layout. `doc/internals/kshell.md`: the places, and who has the screen when. Code map of `modules/kernel/kshell.md`.

## Open
- How it feels to type in the window: Andre, by hand. Add it to the list "By hand, for Andre" in `STATUS.md`.
