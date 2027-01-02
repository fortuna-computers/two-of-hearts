# `sh`: the Unix shell for ported programs

`programs/sh/` (11.7): the shell of Ace of Clubs on `posix.1`. Why this one, and what it can't do: `modules/kernel/posix.md` "The first port is Ace's `sh` (8.3, 11.7)". The shell to type in is still another, ours (`shell.md`), until 11.13 makes this one the system's shell (DECISIONS, 2027-01-02), after it gets wildcards (11.12).

## Code map

How it behaves: `doc/user/sh.md`.

| File | |
|---|---|
| `programs/sh/sh.c` | Its own commands, jobs, starting a pipeline, `-c`, scripts and its input. With a terminal (`interactive`): the prompt, `.shrc` (`run_rc`), and who holds it |
| `programs/sh/sh.h` | The limits, and what the next two do |
| `programs/sh/sh_parse.c`, `sh_expand.c` | A line into pipelines; `$` and quotes, `NAME=value`, the prompt |
| `programs/sh/sh_alias.c`, `sh_alias.h` | Aliases |
| `programs/sh/sh_edit.c`, `sh_edit.h` | The line being typed, the earlier ones, and how it is drawn |
| `programs/sh/sh_complete.c`, `sh_complete.h` | What Tab can make of a word |
| `test/pc/sh-parts.c`, `test/pc/sh-edit.c` | Ace's tests of these parts, alone |
| `test/kernel/sh-typing.c`, `test/programs/sh-typing.c` | `sh` in a pty, on both: the program makes it, types and reads |
| `test/user/sh.py` | The program, on both, and a short session in the program `terminal` |

## Decisions

- **2027-01-01, All of Ace's `sh` comes, also the typing (11.7).** (Andre, Claude's pick.) Ported programs only use `sh -c` and scripts, but editing the line, the earlier lines, Tab, jobs and `.shrc`, about 1,000 of its 2,300 lines, are the first real program to use the terminal part of `posix.1`, with code that worked on Ace; and one gets a Unix-like shell. Two tasks: first without the typing, then the typing. The cost: a second shell to keep working. Rejected: only what ported programs use, where the terminal part would wait for vi.
- **2027-01-01, The small choices of `sh` (11.7).** (Claude's picks, Andre agreed.)
  - It is in `programs/sh/`, not in `third_party/`. Ace's files keep their style and structure, and only what our system needs changes. Why: they can still be compared with Ace's.
  - Ace is under the AGPL; Andre, the author, releases these files under this project's GPL.
  - `sh FILE [ARGS]` is new. Why: `posix.1` starts `#!/bin/sh` files and texts without `#!` with it.
  - Programs are found only in `PATH`. Ace's looked in the current folder first, where a file named `ls` would run by mistake. Without `PATH`: `/rom/bin:/sd/bin`.
  - A line of 4,096 bytes and 256 words, in place of 512 and 32. Why: ported programs build long commands. The cost: roughly 100 KB for each running `sh`, an estimate.
  - In the background, without `<`, the input is `/dev/null`.
  - Ctrl-C while typing clears the line.
  - The command `kshell` goes: a program has no call for it.
  - A program that was stopped or crashed gives 128 plus its signal.
  - Still missing: `&&`, `||`, `NAME=value command`, `if` and wildcards, each added when a real port needs it. Wildcards are passed on as typed; the others are errors.
  - Ace's tests of the parser, the aliases and the editor come along. `echo` and `cat` are small test programs until the coreutils.
- **2027-01-01, `sh` without the typing, as built (11.7.1).** (Claude.) Sizes and times: `reports/11.7.1.md`.
  - A line that is too long, in the input or in a script, is skipped, and its result is 2. Why: in Ace it left the last result, so a script could end well without having run all.
  - `sh FILE` looks for zeros only in a regular file. Why: a pipe can't be read again from its start.
  - A program ended by force gives 143 and not 137. Why: the kernel only says "stopped", and only who ended it knows more.
  - The program that a script names and isn't there is told in the log by `posix.1`, not by `sh`. Why: the error is the same as for a file that is missing, and every program that starts scripts needs it.
- **2027-01-01, The typing, as built (11.7.2).** (Claude.) Sizes and times: `reports/11.7.2.md`.
  - `PS1` gets its default only in a terminal. Why: with `-c` and scripts every program would find it in its variables.
  - The test in a pty is one of its own, `sh-typing`, and not in `posix`. Why: that one takes 27 of its 30 s on the board.
- **2027-01-02, Wildcards (11.12).** (Claude's picks, Andre agreed.) That a word that fits nothing is passed on as typed: DECISIONS "`sh` becomes the system's shell".
  - In the name of a file after `<` or `>`: one that fits is used, several are an error, and with none it is the name as typed.
  - `$X` with a wildcard in its value is expanded where it is used, `"$X"` isn't, and `X=*.txt` keeps the `*`. Why: as in Unix.
  - What comes out of wildcards has no limit but the kernel's 16 KB for all arguments and variables, roughly 1,000 short names. Why: with 256 words `rm *` would fail in a folder of 300 files. Beyond it, an error, and `find` or `xargs`.
- **2027-01-02, The prompt of `sh` stays `/home$ ` (11.13).** (Andre.) Rejected: the red heart of our own shell, `/home ♥> ` (Claude's pick), chosen on 2026-12-31 so that it clearly isn't a Linux shell.
- **2027-01-02, What `sh` gets as the system's shell (11.13.1).** (Claude's picks, Andre agreed.) A task of its own before the switch, which waits for all of 8.4.
  - After each program in a terminal it puts back the colors, the cursor and the normal screen, and turns the mouse off. Why: a program that crashed put nothing back.
  - When it is asked to stop, it stops what it started, also in the background. Why: `do init stop` must leave nothing running. `exit` still leaves the background running.
  - `help` lists its own commands and says where the programs are. No line about it at the start, which our own shell had.
  - The prompt always begins a row (from planning, not discussed). Why: after a text without a new line at its end the editor counts the columns wrong.
- **2027-01-02, `&&` and `||` come as a task of their own, 11.14.** (Claude's pick, Andre agreed.) Why: one misses them when typing every day, but the switch to `sh` doesn't wait for them.
