# `terminal`: shows a program and gives it the keys

What it is and why: `design.md` "Terminal". Built: the core (7.30.1), the program (7.30.2), the last 1,000 lines with the mouse (7.30.3), and the message about the first keyboard (14.13).

## Code map

How the core behaves: `doc/developer/terminal.md`. The program: `doc/user/terminal.md`.

| File | What it has |
|---|---|
| `library/terminal/terminal.h`, `terminal.c` | The interface; libvterm's memory, the text on its way to it, and the cells made from its screen |
| `library/terminal/keys.c` | The keys of `base2h` as libvterm's |
| `library/terminal/mouse.c` | The mouse as libvterm's; looks inside it, for whether the program asked |
| `library/terminal/history.c` | The ring of the lines that left the screen |
| `library/terminal/colors.c` | 24 bits to the nearest of xterm's 256 |
| `library/terminal/resized.c` | What libvterm leaves outside of a new size; looks inside it too |
| `library/terminal/inside.h` | Between these files |
| `third_party/libvterm/` | libvterm, with a `README.md`: the version, the one change, and what it does badly |
| `library/files.mk` (`TERMINAL_FILES`), `Makefile` (`terminal-rules`, `ALONE`) | How it is built into a program, and into the test on the PC |
| `test/pc/terminal.c` | Most of the tests, without the kernel, with GCC's checks of memory |
| `test/kernel/terminal-core.c`, `test/programs/terminal-core.c` | A shorter test in a program, on both |
| `programs/terminal/main.c` | The program: the pty, the child, the loop, the keys, the mouse and its pointer, how it ends |
| `programs/terminal/screen.c`, `screen.h` | `/dev/screen/text`: the cells, the 16 colors, the cursor, the pointer, the message over the last rows, another size |
| `programs/terminal/notice.c`, `notice.h` | The message about the first keyboard: looks for `/dev/bluetooth/first_keyboard` and follows it |
| `programs/terminal/notice-rows.c`, `notice-rows.h` | How it is broken into rows, tested alone by `test/pc/notice-rows.c` |
| `test/pc/terminal-notice.py` | The message, on an emulator without a keyboard |
| `test/user/terminal.py`, `test/programs/terminal-inside.c` | The program's tests, on both, and what runs in it |
| `test/kernel/terminal.c` | The program without a screen, and one that comes later |
| `test/nano/terminal-speed.c`, `test/programs/terminal-speed.c` | The memory and the speed on the board, in the log |

## Decisions

Those of the whole terminal are in `design.md` "Terminal".

- **2027-01-01, libvterm is as its authors wrote it, and `library/terminal/` protects it (7.30.1).** (Claude's.) Random bytes made it write outside of its memory in several ways (`third_party/libvterm/README.md`). Why not fix them there: a newer version can be copied over it.
- **2027-01-01, Small choices of the core (7.30.1).** (Claude's, not discussed.)
  - libvterm gets only whole characters of good UTF-8. Why: that closes three of its mistakes at once.
  - It has at least 2 columns; with 1, the second isn't shown. Why: a wide character would be written outside.
  - Without memory, `terminal_create` comes back from inside libvterm with `longjmp`, and a resize takes all that it needs before it begins. Why: libvterm never looks whether it got memory.
  - A 24-bit color becomes one of 16 to 255. Why: the first 16 are different in each terminal.
  - Bold is bright also for the ink of who chose no color, and hidden text is spaces.
- **2027-01-01, Small choices of the program (7.30.2).** (Claude's, not discussed.)
  - The text mode goes on only after the program started. Why: one that can't start leaves the screen as it was, and only an error.
  - After the program's end at most 4 KB are read, what the pty holds. Why: what it left running may write for ever, and the terminal would never end.
  - What a key sends goes to the pty in one write. Why: a program that reads each key would otherwise find half of an arrow.
  - Without memory for another size, the terminal goes on with the old one. Why: the program in it isn't lost.
- **2027-01-01, Small choices of the history and the mouse (7.30.3).** (Claude's, not discussed.)
  - A line of the history ends at its last cell that shows something, and has 4 bytes per cell, without the marks. Why: less memory and time, and the text mode shows no marks.
  - Lines that leave while the other screen shows, when the size changes, are dropped. Why: libvterm gives those of the wrong screen.
  - While looking back, a program gets the mouse's row on its own screen, or the first one for what is above it. Why: it knows nothing of the history, and a release is never lost.
  - At the program's end the newest lines show, without the pointer. Why: that text stays on the screen.
- **The history on the Nano** (2027-01-01, 135x36, the whole system running): 147 KB/s of plain lines and 104 of colored ones, 181 and 136 without it; 960 KB of memory with 1,000 whole lines.
- **The program on the Nano** (2027-01-01, 135x36): 1 MB of lines takes 6.8 s, drawn 38 times per second; 744 KB of memory with the core.
- **Measured on the Nano** (2027-01-01, 135x36): 448 KB of memory; 236 KB/s of plain lines, 180 of colored ones, 1,091 without scrolling; 2.1 ms to read all the cells. Scrolling costs most: libvterm moves all of its screen for each line.
- **2027-01-02, The terminal shows the message about the first keyboard (14.13).** (Andre, Claude's pick.) On a computer without a keyboard, what `/dev/bluetooth/first_keyboard` says to do covers the last rows of the terminal, until a keyboard connects. Why: the computer now starts into the shell, where nothing says that it searches for a keyboard, nor which number to type. Rejected: init showing it alone, before it opens anything, since then not even a program that needs no keyboard would open. Dropped by Claude: the module `screen` drawing it over any text, which would have to know of Bluetooth. The window manager will need its own.
  - The small choices (Claude's picks, Andre agreed): white on blue, in one or two rows, and the text below comes back; the database gets a key `message` with the whole sentence, so that no program has to make it; at any keyboard it goes at once, without "Keyboard connected."; a keyboard lost later doesn't bring it back, and BOOT with kshell searches again.
  - While building it (Claude's, not discussed): it is in the last rows of the part that the terminal and the screen both have. Why: what it covers can then always come back, also when there was no memory for another size. The breaking into rows is a file without the system, so that it is tested alone.
