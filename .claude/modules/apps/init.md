# `init`: the first program

What it is and why: `design.md` "Init". Two parts: the kernel starts it and notices its end (11.9.1), and the program `programs/init/` (11.9.2).

## Code map

How it behaves: `doc/internals/init.md`. 

| File | What it has |
|---|---|
| `kernel/first-program.c`, `first-program.h` | The kernel's part: the thread that starts it, its end, the part `init` with `stop` and `start` |
| `kernel/process/start-path.c` | `process_start_from_kernel`, which tells the kernel of the end |
| `kshell/kshell.c` | `kshell_ask_because`, the reason below the title |
| `programs/init/main.c` | The program: what it opens, the falls, "stop", the key |
| `programs/init/message.c` | Its lines on the screen |
| `programs/shell/words.c` | The shell's, built into it too: reads the setting |
| `test/pc/init.py`, `test/programs/as-init.c` | The kernel's part, and the program when nothing works, with an image for each case |
| `test/user/init.py`, `test/kernel/init-program.c` | The program, on both; without a screen |

## Decisions

- **2026-12-31, If init ends or can't start, the kernel opens kshell, with the reason (11.9).** (Andre, Claude's pick.) Why: nobody else looks after init, and kshell works without any program. A shell that is already open goes on when kshell closes. Rejected: starting init again, since the old terminal still has the keyboard, which only one program can read, so the kernel would have to end it and all that runs in it; only a line in the log, which leaves a dead screen.
- **2026-12-31, The small choices of init (11.9).** (Claude's picks, Andre agreed.)
  - The setting is `program` in `/settings/init`: one text with the path and its arguments, with quotes around what has spaces.
  - Too many falls: 3 in a row, each less than 5 s after opening, whatever the result.
  - After any end but the result 0, init waits 2 s before it opens the next one. Why: a new terminal empties the screen, and the reason would never be seen.
  - The terminal itself writes that its program crashed or was stopped, and ends with 1. Why: -1 and -2, the provisional numbers, could also be a program's own result.
  - It starts its program in `/sd`, or `/` without a card. (Since 2027-01-01 in `/home`, below.)
  - `PATH` is only in init's code.
  - **A computer without init**: `do init stop` ends it, with the terminal and the shell, and `do init start` brings them back; `--no-init` in the emulator. Why: the terminal always has the keyboard and the screen, which the user tests and the try-out programs need.
  - An image without `/rom/bin/init`, as those of the tests: only a line in the log, no kshell.
- **From planning, not discussed** (Claude): on "stop" init turns `text_mode` off, so that the screen is as before it.
- **2026-12-31, The kernel's part, as built (11.9.1).** (Claude's, not discussed.)
  - `do init stop` before the computer has come to starting init keeps it from starting, and doesn't wait for the start as the plan said. Why: the result is the same, and the line `kernel: started` may come before the thread that starts it.
  - After the end by force it waits 2 s more, then answers `ERROR_TIME_LIMIT`. Why: an action ends within a known time.
  - `do init start` that fails doesn't open kshell: who asked gets the error.
  - If init ends while kshell is open, kshell doesn't open again after it closes, as with `kshell_ask`.
- **2027-01-01, The program, as built (11.9.2).** (Claude's, not discussed.)
  - The setting is read with the shell's `words.c`, built into init; `|`, `<`, `>` and `&` outside of quotes are refused. Why: one way of writing a command in the whole system.
  - A setting that can't be read, or a path that isn't full, is as a file that isn't there: one try, then the default. Why: trying again changes nothing.
  - The third fall always has a reason on the screen, with the result if it isn't 0. Why: a terminal that can't start shows nothing, and a program that ends with 0 says nothing.
  - If init can't wait for anything, it ends with that error. Why: nothing works without it, and the kernel then opens kshell.
- **2027-01-01, Init starts in `/home` (11.9.3).** (Andre, Claude's pick.) Init's own current folder is `/home`, and all that it opens inherits it, with `HOME=/home`: the terminal, the shell, later the window manager. Without a card it is `/`. Why: what one creates without thinking of the folder lands among one's own files, not at the top of the card. The cost: seeing the whole card takes a `cd /sd`. Replaces `/sd`, decided before there was a `/home`.
  - The small choices (Claude's picks, Andre agreed):
    - Init looks for the home, and creates it, before each opening of its program. Why: a card that is put in later gets it at the next `exit`, without a restart.
    - If it can't be created or used (a read-only or full card, a file with the name), the folder is `/sd`, then `/`, and the reason goes only to the log. Why: the computer still works.
    - `HOME` is `/home` also without a card. Why: programs that already run find it once a card with a home is in.
    - The new home is empty.
- **2027-01-01, The home folder, as built (11.9.3).** (Claude's, not discussed.) An error of creating `/sd/home` is logged only if it isn't there afterwards. Why: a read-only card answers "read-only", not "exists", also for a folder that is there.
