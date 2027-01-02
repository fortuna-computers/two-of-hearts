# The shell tools

`ls`, `grep`, `sed` and the others of `/rom/bin` (8.4). Why sbase, and what comes from elsewhere: `modules/kernel/posix.md` "The shell tools come from sbase (8.4)" and "The shell tools, from planning (8.4)".

## Code map

What they do: `doc/user/tools.md`. How they are built and tested: `doc/internals/rom.md` "The tools".

| File | |
|---|---|
| `programs/tools.mk` | The names, the files and the flags. The rules are in the `Makefile`, beside those of `/rom/bin` |
| `programs/tools/port.h` | What comes before each file of others: `PATH_MAX`, and where `bc.library` is |
| `third_party/sbase/` | sbase, with our changes marked `Two of Hearts:`, listed below |
| `rom/bin/` | Links: `[` to `test` |
| `test/user/tools.py` | The tables of command lines, compared with Linux, what depends on the computer, and the board's smoke test |
| `test/user/tools-files.py` | The same for `cp`, `mv`, `find`, `xargs` and `tar`, in an emulator of its own |
| `test/tools-linux.c` | Linked into the tools that the PC runs: UTF-8, as here |

Our changes in sbase:

| File | |
|---|---|
| `od.c` | `-t x1` reads the size |
| `find.c`, `xargs.c`, `time.c`, `setsid.c` | `vfork`. `find` and `xargs` count the arguments as our kernel does |
| `bc.y` | `dc` is the child, `bc` waits for it. `bc.c` is made of it |
| `tar.c` | `vfork`, waits for the filter and fails with it; no `mknod` |
| `ls.c` | colors; the paths of `-R` in `malloc` |
| `libutil/cp.c` | the paths in `malloc`, no `mknod`, no folder into itself |
| `libutil/fnck.c` | its two `stat`s aren't on the stack of each level |

## Decisions

- **2027-01-02, sbase, as built (8.4.1).** (Claude.) Sizes and times: `reports/8.4.1.md`.
  - The lines of a table run as one script on each side. Why: a start from the PC takes ten times as long as one from `sh`: 12 s in place of 57. The cost: a line that ends the script, such as one with `exit`, can't be in a table.
  - The tools for the PC's Linux call `setlocale`, in `test/tools-linux.c`. Why: here text is always UTF-8, and glibc without it takes each byte for a character. Rejected: a list of lines that differ, which would test less.
  - `text.1` and `math.1` are linked with `--as-needed`, as `core.1`. Why: a tool then loads only what it uses.
  - What sbase itself does badly stays (OPEN_QUESTIONS), but for `od -t x1`. Why: fewer changes to make again with a new version.
