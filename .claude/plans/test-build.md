# The one test build, in the emulator (3.7a1)

Goal: one emulator with the whole OS and the kernel's own tests, each asked for over the link. After 3.6a2. The Nano's is 3.7a2.

Decisions: DECISIONS "The test build starts only the link, and waits", "Tests that only make sense on the PC stay programs", "One test build, with the whole OS and the kernel's tests".

## How it starts

- `kernel/start.c`, `kernel_start()`, declared in `kernel.h`: all that `kernel_main` does today between the version's line and `pc_link_start`. `kernel/main.c` is then `pc_link_init(NULL)`, `kernel_start()`, `pc_link_start()`.
- `test/build/main.c` has the test build's `kernel_main`: the version's line, `pc_link_init(test_actions)`, `pc_link_start()`, the line `tests: waiting for the PC`, and nothing more.
- Its actions, in the part `pc-link`:
  - `test NAME ARGUMENT` (the argument may be an empty text): runs it in a thread of its own, `test`, with 16 KB of stack. OK, or `ERROR_BAD_REQUEST` with "no test NAME", or `ERROR_TEST_FAILED` (new, "the test failed") with "see the log". One at a time.
  - `start`: `kernel_start()`. A second time, or after a test: `ERROR_BAD_REQUEST` with the reason.
  - `end`, only in the emulator: `exit(0)`, so that ThreadSanitizer can say what it found (it changes the status). Not through `kernel_stop`, which needs what never started.
- While a test or `start` runs, the PC asks for nothing else: the list of parts may be changing.

## The tests

- `test/make-table.py` reads `test/nano/tests.txt`, moved to `test/tests.txt`, and writes the table of names and functions, for the Makefile and later for CMake. Each file is compiled with `kernel_main` renamed, as `test/nano/main/CMakeLists.txt` does. The emulator takes all but those in `test/nano/`; `skip` still means "not for the board".
- `$(BUILD)/emulator-tests`: `test/build/`, the table, those tests, and all of `KERNEL` without `kernel/main.o`. It gets `--rom $(BUILD)/test/kernel/rom.img`.
- `test_exit` for it: as in `test/nano/runner.c`, the test's thread stays for ever and the action goes on. `test/pc/end.c` stays for the programs of `test/pc`.
- `test_print` must not land inside a packet once the cable is shared: in the test build it writes with the log's lock (a function beside `log_write_packet`), or without it if `part_after_crash()`. `test.h` declares it, and each build has its own, as `test_exit`.
- Tests that must change because `pc-link` is there: those that check the whole list of parts (`test/kernel/parts.c`, `test/kshell/parts.c`, perhaps `introspection.c`, `kshell/stack.c`). They skip that part by name. Look also at those that count threads or measure memory; the link's memory never changes after its start, but its threads exist.
- `test/kernel/log.c` is both: a test of the list, and a program of `log.sh`, which stays.

## Running them

- `scripts/pc-link.py test NAME...`, with `--program FILE` (the emulator to start): for each name, a new emulator in a temporary folder; `test`; then `end`, whose status must be 0. Prints what the test wrote if it failed, and `RESULT: ok` or `RESULT: failed`. A crash is a failure, with its report. Limit: 150 s.
- `test/run.sh` accepts `test:NAME` besides programs, and runs the line above for it. So all are in one list, at the same time, with one total.
- Makefile: `PC_TESTS` loses the common ones, which become `test:NAME`, taken from the list by `make-table.py --names`. The same for `test-threads` and `test-memory`, each with its own `emulator-tests`.

## Steps

1. `kernel_start`, `test/build/`, the table, `emulator-tests`; one test by hand.
2. `pc-link.py test`, `run.sh`, the Makefile; all the tests, in the three suites.
3. The old rules out of the Makefile. Compare the names that ran before and after: none may be missing. Compare the time of `make test` too, and say both in the commit.
4. Documents: `emulator.md` "Tests" (both kinds, writing a new one), `doc/user/pc-link.md`, `pc-link.md` (the actions). The Code map. The board's build must go on working as it is: only the list's new place changes there.

## Tests

Besides all the existing ones, in `test/pc/pc-link.py`: `start` in the test build gives a whole OS (all drivers working); `start` twice; `start` after a test; an unknown test; a test that fails (a small one, `test/build/fails.c`, known to the build but not in the list), one that crashes and one that never ends, with a short limit: each reported as such, and the emulator gone.
