# The shell tools

`ls`, `grep`, `sed` and the others of `/rom/bin` (8.4). Why sbase, and what comes from elsewhere: `modules/kernel/posix.md` "The shell tools come from sbase (8.4)" and "The shell tools, from planning (8.4)".

## Code map

What they do: `doc/user/tools.md`. How they are built and tested: `doc/internals/rom.md` "The tools".

| File | |
|---|---|
| `programs/tools.mk` | The names, the files and the flags. The rules are in the `Makefile`, beside those of `/rom/bin` |
| `programs/tools/port.h` | What comes before each file of others: `PATH_MAX` |
| `third_party/sbase/` | sbase, with our changes marked `Two of Hearts:` |
| `rom/bin/` | Links: `[` to `test` |
| `test/user/tools.py` | The tables of command lines, compared with Linux, what depends on the computer, and the board's smoke test |
| `test/tools-linux.c` | Linked into the tools that the PC runs: UTF-8, as here |

## Decisions
