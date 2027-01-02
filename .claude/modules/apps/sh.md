# `sh`: the Unix shell for ported programs

`programs/sh/` (11.7): the shell of Ace of Clubs on `posix.1`. Why this one, and what it can't do: `modules/kernel/posix.md` "The first port is Ace's `sh` (8.3, 11.7)". The shell to type in is another, ours: `shell.md`.

## Code map

How it behaves: `doc/user/sh.md`. The typing isn't there yet: 11.7.2 adds `sh_edit.*` and `sh_complete.*`, and what `sh.c` lost of it.

| File | |
|---|---|
| `programs/sh/sh.c` | Its own commands, jobs, starting a pipeline, `-c`, scripts and its input. `interactive` is always false until 11.7.2; `run_rc` waits for it |
| `programs/sh/sh.h` | The limits, and what the next two do |
| `programs/sh/sh_parse.c`, `sh_expand.c` | A line into pipelines; `$` and quotes, `NAME=value`, the prompt |
| `programs/sh/sh_alias.c`, `sh_alias.h` | Aliases |
| `test/pc/sh-parts.c` | Ace's tests of these parts, alone |
| `test/user/sh.py` | The program, on both |
| `test/programs/posix-echo.c`, `posix-cat.c` | What the tests run, until the coreutils |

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
  - What needs the editor was left out of `sh.c`, and comes back from Ace's file in 11.7.2.
