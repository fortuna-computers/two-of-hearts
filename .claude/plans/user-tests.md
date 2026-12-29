# Tests as a user (3.7b2)

Goal: a way to write tests that use the whole system from the PC, the same on the emulator and the Nano, and the first five. After 3.6c2 and 3.6c3.

Decisions: DECISIONS "User tests: each task adds its own (3.7b)"; `modules/kernel/pc-link.md` "Small choices of the tool's new commands and of the user tests (3.6c, 3.7b)"; `design.md` "PC link" (what a test does, and how).

## A test

`test/user/programs.py`:

```python
"""Programs: input, output, and stopping them."""
from pc_link.user_test import check, program_file

def test_input_and_output(computer):
    computer.write_file("/tmp/echo.prog", program_file("echo-input"))
    program = computer.start_program("/tmp/echo.prog", pipes=("input", "output"))
    ...
```

- One file per subject; each function `test_*` gets a `computer`. They run in the order of the file, each with a link of its own: closing it ends what the test left. Its files in `/tmp` are its own to remove; the runner removes everything in `/tmp` after each one.
- `scripts/pc_link/user_test.py`: `check(condition, text)`, `program_file(name)` (`build/pc/test/programs` or `build/nano/programs`, by the computer), the runner of one file: `run_file(path, connect) -> [(name, error or None, seconds)]`.
- They wait for events, never a fixed time. Limits only for what hangs: 60 s in the emulator, 10 s on the Nano (`SOON_S` of the runner).
- Only `/tmp`, never the card: on the Nano it is Andre's.
- They don't open kshell and don't restart the computer. A test that must do so isn't one of these.

## Running

They are names for the tool's `test`, `user/programs`, or `user/programs:input_and_output` for only one:

- **Emulator**: each file gets a new one, the ordinary `emulator` of the same build, all files at once beside the kernel's tests. In the Makefile `BUILD_NAMES` and `THREAD_NAMES` get `user/` and each file; `make test-memory` has them too. `test/small` doesn't.
- **Nano**: `board_tests.py`, after the kernel's tests: a reset, the action `start` of the test build, `kernel: started`, then all the files in that one start. `make nano-test TESTS="user/"` runs only these. The programs are those that `nano-tests` compiles. After a crash: the report, as for a kernel test, a reset, and the next test goes on. All inside `ALL_S`, 5 minutes.
- A failure shows the exception with its line, and what the log and the program wrote during the test. One line for each file: `ok      user/programs (3 tests)`.
- `start` is refused after a kernel test (DECISIONS, 3.7a1): hence the reset.

## The first five

| File | Test |
|---|---|
| `files.py` | 100 KB there and back, equal; listed with its size; renamed; removed |
| `programs.py` | `echo-input`: two lines, each answered before the next; the end of the input ends it, with its result |
| `programs.py` | `stuck`: "stop" does nothing, `end` ends it, and another program starts at once |
| `keyboard.py` | `read-events /dev/keyboard/events`: `type("aB é")` and `press("c+C")` arrive in order |
| `mouse.py` | the same program with `/dev/mouse/events`: a position, a click, the wheel |

New `test/programs/read-events.c`: opens the stream of its first argument, writes `ready`, then each message as a line, to `output`, until "stop" in its `signals`.

Expected on the Nano: under 10 s for all, with the reset. Write in the commit what they took.

## Tests of the runner

`test/pc/pc-link.py`, with files written to a temporary folder: a check that fails, an exception, a program left running and a file left in `/tmp` (the next test sees neither), a kernel crash in the middle, a name that doesn't exist, a file with a mistake in Python.

## Documents

`doc/internals/pc-tool.md`: "User tests", with a whole example, so that later tasks add theirs; `emulator.md` and `nano.md` "Tests". `.claude/skills/planning/SKILL.md` "Tests (in plans)" gets a line: a task that a user can see adds a user test in `test/user/`. Code map. `STATUS.md`: the PC link has everything but pictures (3.6c4, 3.7b3).
