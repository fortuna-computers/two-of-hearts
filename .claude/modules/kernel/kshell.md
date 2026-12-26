# Kshell

The small shell beside the kernel, in `kshell/`. How to use it: `doc/user/kshell.md`. How it works, and how to add a command: `doc/internals/kernel-kshell.md`. Its design and all its commands: `design.md` "Kshell". Why it is so: DECISIONS "Kshell: how it is built (4.2)" and the other entries on kshell of 2026-12-26.

## Code map

| File | What it has |
|---|---|
| `kshell/kshell.h`, `kshell.c` | `kshell_init`, `kshell_ask` (declared in `kernel/kernel.h`); the two threads, opening and closing, reading a line, showing the output |
| `kshell/internal.h` | What the files below share |
| `kshell/key.h` | `KshellKey` |
| `kshell/utf8.c` | Characters to bytes and back |
| `kshell/cable.c` | The terminal: bytes to keys, its size, text and colors to codes |
| `kshell/view.c` | All the places where it shows, as one; the display comes in 4.2e |
| `kshell/output.c` | The 128 KB of a command's output, `kshell_print`, and its division into rows |
| `kshell/less.c` | The mode for long output |
| `kshell/line.c` | The line being typed, and the history |
| `kshell/command.c` | The tables of commands, words, Tab, `help` |
| `kshell/commands-basic.c` | `log`, `restart`, `exit` |
| `kernel/log.c` | `log_set_console` |
| `test/kshell/*.c` | Each part alone, also on the board; `less.c` has the output too, and `line.c` UTF-8 |
| `test/pc/kshell.c` | The whole, through pipes and through a terminal |
