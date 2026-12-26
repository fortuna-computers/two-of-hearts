# 4.2d Kshell in the terminal

**Goal:** kshell opens in the emulator's terminal, with typing, history, Tab, the `less` mode and the commands `help`, `log`, `restart` and `exit`. No screen yet (4.2e). After 4.2a and 4.2b.

**Decisions:** DECISIONS "Kshell: how it is built (4.2)", "Kshell's list of commands and small choices", "Long output of any kshell command opens in the `less` mode". `design.md` "Kshell".

## Files (folder `kshell/`, beside `kernel/`)

| File | What it has |
|---|---|
| `kshell.h` | `kshell_init` |
| `kshell.c` | The thread, opening and closing, the main loop |
| `internal.h` | What the files below share |
| `key.h` | `KshellKey`: a Unicode character, or a constant above them (`KEY_UP`, `KEY_PAGE_DOWN`, `KEY_TAB`, ...) |
| `cable.c` | The cable: bytes to keys (UTF-8, escape codes), text and colors to terminal codes |
| `view.c` | One interface over the places where kshell shows: now only the cable, later the display |
| `output.c` | The 128 KB buffer, `kshell_print(color, format, ...)` |
| `less.c` | The `less` mode |
| `line.c` | The line being typed, and the history |
| `command.c` | The table of commands, words, Tab, `help` |
| `commands-basic.c` | `log`, `restart`, `exit` |

In `kernel/kernel.h`, for the platform:
```c
/* The user asked for kshell. Returns at once; also from interrupts. Nothing happens if it is open. */
void kshell_ask(void);
```
`kernel/main.c` calls `kshell_init()` after `drivers_start`. The kernel includes nothing else of kshell. An ask before `kshell_init` counts.

The Makefile and `platform/nano/kernel.cmake` compile `kshell/*.c`, with `-Ikshell`; tests are in `test/kshell/`.

## Behavior
- **Everything takes a state, not globals, where tests need it** (`line.c`, `less.c`, the parsers), and nothing calls `mem_alloc`: 4.2h uses the same code after a crash. Each function's local variables stay small (big ones static): the crash runs on what is left of a stack.
- **Opening**: the thread "kshell" (`PRIORITY_HIGH`, 16 KB) sleeps until asked. Then `programs_pause()`, `log_set_console(false)`, the title with the version and the time since the start, the prompt `kshell> `. `exit`, or Ctrl-D on an empty line: the reverse, with `programs_resume()` last.
- **`log_set_console(bool)`** in `log.h`: off, the lines only go to memory; on again, it prints those that were missed (or as many as memory still has, and says how many were lost). `log_crash` always prints.
- **Commands run in a second thread**, "kshell-work", so that 4.2h can notice a stuck one. Here the first simply waits.
- **Keys**: `console_read` every 10 ms. ESC alone is told from a code by 50 ms without another byte.
- **Size**: at the opening, ask the terminal: `ESC[999;999H`, `ESC[6n`; the answer within 200 ms is its size. No answer: nobody is there or it is a pipe, 80x24. What the user typed before the answer isn't lost.
- **The line**: 255 bytes of UTF-8; left, right, Home, End, Backspace, Delete, Ctrl-U; up and down through 16 lines of history, which survives closing. A line wider than the screen scrolls sideways. More than 255: ignored. Start from Ace's `kernel/kshell/kshell_line.c` (read only), which lacks moving inside the line.
- **Words**: separated by spaces; `"..."` for one with spaces, `\"` inside it. An unfinished quote is an error.
- **A command**: `{ name, arguments ("[NAME]"), help, after_crash, run(count, words), complete }`. `complete` gives the candidates for a word, one by one; NULL if none. An unknown command says so and mentions `help`. A wrong number of arguments shows the usage line.
- **Tab**: one candidate completes and adds a space; several complete the common part, and a second Tab lists them.
- **Output**: at most 128 KB, a static buffer, with a one-byte color mark per run of text; the rest is dropped and the last line says so. Longer than the screen less one line: `less`. A character that can't be shown is `?`.
- **`less`**: up, down, Page Up, Page Down, Home, End, `/` then text and Enter to search forward (exact, then around from the top), `n` again, `q` or ESC to leave. The last line shows the position and the keys. Long lines are wrapped. On leaving, the last page stays on the terminal. `log` opens at its end.
- **Colors**: 16, light gray on black. The first 8 of the terminal's codes 30-37, the others 90-97. Constants by use: normal, title, dim, error (red).
- Line ends are sent as `\r\n`.

## Opening it on the emulator
- `platform/pc/main.c` and `window.c`: SIGQUIT is one more of the blocked signals, and calls `kshell_ask`. So Ctrl-\ opens it, and `kill -QUIT` does it for scripts. Children started with `posix_spawn` already get an empty mask.
- `window.c`: Ctrl+Shift+F12, a key of the window like F11. `test/pc/window.c` says today that it isn't one.

## Tests
- `test/kshell/line.c`, `less.c`, `command.c`, `cable.c` (all also on the board): each key, at the start, middle and end of the line; accents; 255 and 256 bytes; history at its limits, and the draft kept; codes cut in two and unknown ones; quotes; each case of Tab; `less` with one line more than the screen, search found, not found, going around; output of exactly 128 KB and one byte more.
- `test/pc/kshell.c`, with standard input and output as pipes: opens by SIGQUIT, `help`, `log`, an unknown command, `exit`; a program is paused meanwhile; the lines logged while open come after closing, once; asking twice; Ctrl-C while open ends with status 0 and the terminal as before (`posix_openpt`); `restart`.
- `make test`, `make test-threads`, `make test-memory`; `make nano` still builds.

## Documentation
New `doc/user/kshell.md` (first page of `doc/user/`, with its index): opening, typing, `less`, the commands. New `doc/internals/kshell.md`: the parts, how to add a command. `emulator.md`: Ctrl-\, Ctrl+Shift+F12. `kernel-log.md`: `log_set_console`. Create `.claude/modules/kernel/kshell.md` with the Code map and add it to the index of `design.md`.

## Open
Nothing.
