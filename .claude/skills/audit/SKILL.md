---
name: audit
description: Check whether the system keeps its limits (testing time, kernel size, flash, SRAM, PSRAM, the idle kernel's memory budget, stacks, the video's margin), and report it, changing nothing (`/audit`).
argument-hint: "[--no-build] [--no-board]"
disable-model-invocation: true
model: sonnet
---

Measure and report. Not a track: change no code, documents or limits, and commit nothing.

1. `git pull --rebase --autostash`. If `.claude/DEV.lock` exists, say in the report that the tree may hold unfinished code.
2. Run `.claude/skills/audit/audit.py $ARGUMENTS` once, in the foreground, with a timeout of 10 min. It builds (about a minute when little changed), runs `make test-small`, reads the last full battery's times from its report, and takes the board's lock, as `audit`, only while it asks the board. It doesn't run the battery, nor flash.
3. Report in the conversation:
   - first, in one line, what is past its limit (`OVER`, `UNDER`), or that nothing is;
   - the script's table, as a markdown table, with every row;
   - a line for each `OVER`, `UNDER` and `near`: the limit's source (below), and what makes it large, if `.claude/STATUS.md` or one quick look says so. Never propose raising a limit as the first way out: they are Andre's;
   - what is `NOT MEASURED`, and why. If kshell didn't open, a test may have left the board without drivers: suggest a restart (`scripts/pc-link.py --nano reset`). If a session holds the board, say who, and that `/audit --no-build` later gives the rest. Never take the board from it;
   - which commit each part is of: the build, the battery, and the board, which runs what was last flashed.
4. `no limit set` is a fact, not a fault: don't invent a limit for it.

## Where each limit comes from

| Limit | Decided in |
|---|---|
| Testing under 300 s, without building and flashing; the board's tests too | `.claude/DECISIONS.md` "The whole battery in under 5 minutes", "The board's tests: at most 5 minutes" |
| Kernel under 2 MB of flash | `modules/kernel/rom.md` "The kernel stays under 2 MB"; `platform/nano/partitions.csv` |
| `/rom` in its partition | `platform/nano/partitions.csv` |
| Idle kernel, with a small computer's buffers and without drivers and FreeRTOS: 260 KB | `.claude/DECISIONS.md` "The memory budget is half of a Pico 2"; `test/small/budget.txt` |
| 1 MB of PSRAM free, no kernel stack over 90% | `.claude/DECISIONS.md`, the line "`check` warns under 1 MB of free memory"; `kshell/check.c` |
| 256 KB of SRAM free, with the video and the drivers on; only reported, no test fails | `.claude/DECISIONS.md` "At least 256 KB of SRAM free" |

Three limits are only in the board's tests, and a green battery means they held: the video's slowest buffer takes at most 90% of its time (`test/nano/graphics.c`; the value in the table also counts the start of the computer, so it isn't compared), sound takes at most a quarter of a core (`test/nano/audio-speed.c`), and a test at most 30 s (`scripts/pc_link/board_tests.py`).

A new limit goes in `audit.py`, read from the file that holds it, and in this table.
