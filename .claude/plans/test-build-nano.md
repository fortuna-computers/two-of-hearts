# The one test build, on the Nano (3.7a2)

Goal: the board's tests over the link, with the same build and list as the emulator's, and `nano.py` gone. After 3.7a1 and 3.5b.

Decisions: as 3.7a1; DECISIONS "The board's tests: at most 5 minutes"; `modules/kernel/platform.md` "Spare memory below each stack".

## Start from the branch `skipped/3.7a2`

The queue built this plan twice on 2026-12-27 and stopped at one test, `crash:stack` (`QUEUE_REPORT.md`, the two entries 3.7a2). Don't build it again: `git merge --squash skipped/3.7a2`, the more complete one, with its documents. `skipped/3.7a2-2` is only for comparison.
- `master` went on (3.3, 3.6b1, 3.6b2), so expect conflicts: `pc-link.md` (module), `scripts/pc-link.py`, `scripts/pc_link/link.py`, `test/nano/console.c`, `test/nano/crash.c`, `test/tests.txt`, and `plans/nano-serial.md`, which stays deleted.
- 3.6b2 came first, so this task joins the two commands `kshell`: with commands it runs them, without any it is the interactive one.

## The spare memory below each stack

Part of this task, in `platform/nano/thread.c`. `Thread` gets `uint8_t *memory`; `thread_create` allocates `SPARE + stack` there, with `#define SPARE 2048`, and sets `t->stack = t->memory + SPARE`; `thread_free` frees `t->memory`. `stack_size` stays without the spare, so FreeRTOS and the crash report still see the overflow. 512 bytes weren't enough.

## The build

- `test/nano/CMakeLists.txt` and `main/`: `test/build/main.c` and the table from `test/make-table.py`, in place of `runner.c` and of the CMake code that makes the table. It has the real drivers too, for `start`.
- `test_exit` and `test_print` of 3.7a1 serve here as they are. `test_argument` too.
- `nano_init` logs the first digits of the program's hash (`esp_app_get_elf_sha256_str`) in its line: the tool reads it after a reset, and flashes only if it isn't the program just built. In the daily build as well.

## Running them

`scripts/pc-link.py --nano test [NAME...]`, in `scripts/pc_link/board_tests.py`: what `run_tests` and its helpers do in `scripts/nano.py`, over the link. The marks of the list keep their meaning (`doc/internals/nano.md` "Tests").
- One after the other. A reset at the beginning, before a `fresh` one, after a crash, after a time limit, and after a test with `keys=`.
- `expects=`: `Crashed` is the good result; its report is compared as today, with the names of the functions, and the silence too.
- `keys=`: typed as text, with kshell's prompt awaited. While kshell is open the link is paused, so the last answer in the text is the result, as today.
- `after a reset`: hello until it answers, at most 5 s.
- Limits: 30 s for a test, 300 s for all; then it stops and says which are missing.
- The same lines as today (`ok`, `FAILED`, `all N passed, S s`, `flashed in`): `test/all.sh` reads them.

`nano.py` is removed: `make nano-log` is `pc-link.py --nano reset` with `log`, `make nano-kshell` a new command `kshell` of the tool (`run_kshell`, moved, also for the emulator's socket; with commands after it, `kshell` is 3.6b2's: whichever comes second joins the two), `make nano-test` the command above. The names of the targets and `TESTS=` stay. It still runs in IDF's Python, for `esptool`.

## Steps

1. The build; one test by hand.
2. `board_tests.py`, flashing, the Makefile; all the tests.
3. `kshell`; `nano.py`, `runner.c` and `runner.h` out. Grep the repository for `nano.py`, `runner` and `tests.txt`: `doc/`, `.claude/` (also the skills `test` and `dev`), CLAUDE.md, comments in the code (`platform/nano/system.c`).
4. Documents: `nano.md` ("Tests", "Kshell", "Crashes"), `doc/user/pc-link.md`, `pc-tool.md`. The Code maps.

## Tests

- `crash:stack` passes, and kshell's `heap` works after it. Also `crash:core1`, `thread` and `memory`.
- All of the board's tests, with the names that ran before. The time: on 2026-12-27 they took 75 s and 22 s to flash. If it is much longer, find out why before the commit, and write both times in it.
- `start` on the board, then `show`: all parts working.
- `make nano-test TESTS=crash`, and with a name that doesn't exist.
- The cable pulled in the middle of a run: a clear error. That one is for Andre, by hand, and isn't needed for the commit.
- `make test-all`.
