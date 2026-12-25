# Programs on the PC 2: the list of programs and the numbered calls (6.2b)

**Goal:** `make run PROGRAM=hello` runs a program inside the emulator. Common code keeps the list of programs, gives them numbers, ends them and says how they ended; programs call the kernel by number, and every number is documented. **After 6.2a**, whose calls it uses (`doc/internals/platform.md`).

## Decisions

DECISIONS "Programs and the gate (6.2)".

## `kernel/program.h`, `program.c`

```c
typedef enum { PROGRAM_FINISHED, PROGRAM_CRASHED, PROGRAM_STOPPED } ProgramEndReason;
typedef struct { ProgramEndReason reason; int result; } ProgramEnd;

/* Called once, in the program's own thread, after its memory is free. May come before
 * program_start returns. */
typedef void ProgramEndedEvent(int number, const ProgramEnd *end, void *arg);

void programs_init(void);
CodeStatus program_start(const char *name, const void *file, size_t size,
                         ProgramEndedEvent *ended_event, void *arg, int *number);
bool program_stop(int number);   /* asks and returns at once; false if there is none */
void programs_stop(void);        /* ends all and waits */
```

- The end is an event, not a wait, because section 7 turns it into the parent's `ended 14 0`; nothing is kept of a program that ended.
- Numbers start at 1, go up and aren't reused, until they pass the largest `int`.
- One `Lock` for the list. `program_start` holds it while creating the thread, and the thread takes it before anything else, so the `Thread *` is stored before the program can end. The thread takes its program off the list, under the lock, before it ends: `program_stop` can then safely call `code_stop` with the lock held.
- One thread per program, stack `PROGRAM_STACK` 64 KB (provisional: OPEN_QUESTIONS), `PRIORITY_NORMAL`. A failed thread creation is `CODE_NO_MEMORY`.
- Each program has `ending`, set before `code_stop`: every kernel function that waits during a call checks it in its loop. This is the rule for all later calls; it goes in `doc/`.
- `programs_stop`: from then on `program_start` answers `CODE_REFUSED`, a new value at the end of `CodeStatus` that only it uses ("the computer is stopping"); stops all; sleeps until the list is empty; if it takes over 10 s, logs once which program is left.
- A crash is logged: `program: ERROR: hello (3) crashed: write to 0x8, in crash, hello.c:5`. Nothing else is logged for each program.

## `kernel/calls.h`, `calls.c`

`calls.h` has only the numbers, because programs include it too:

```c
enum { CALL_EXIT = 1, CALL_SLEEP = 2, CALL_LOG = 3 };
```

| Number | Arguments | |
|---|---|---|
| 1 exit | result | Ends the program; never returns. As finished, with this result |
| 2 sleep | milliseconds | Returns 0. Longer than asked, never shorter; ends early only if the program is ending. `FOREVER` allowed |
| 3 log | text, size | Returns 0. A line in the log, part = the program's name. Cut and cleaned as `log_info` does. Temporary, until `/dev/log` |

- `calls.c` is a table from number to function, `[CALL_SLEEP] = call_sleep`, and `call_handle`, the `GateHandler` given to `code_run` with the program as context.
- `exit` keeps the result in the program and calls `code_stop` on its own thread; `program.c` then reports finished instead of stopped. A result returned by `main` and one by exit look the same. If somebody else stopped the program first, it is stopped.
- **Bad address**: `program_memory_ok(program, p, size, write)`, used before touching anything a program points to. If false, the call does nothing more and the program ends as a crash: `hello (3) crashed: bad address 0x8 in call 3 (log)`. The same ending for a number that isn't in the table: `unknown call 77` (OPEN_QUESTIONS).

`test/programs/program.h` gets the wrappers `program_exit`, `sleep_ms`, `log_text`; the SDK (section 9) replaces them.

## `make run PROGRAM=hello`

- Option `--program FILE` of the emulator (help, `doc/`). After `kernel_main`, the same thread reads the PC's file and calls `program_start`. Its end is logged: `program: hello (1) finished, result 0`. The emulator stays up. A file that can't be read or isn't a program: the reason in the log, and the emulator goes on. Texts: `not a program`, `compiled for another platform`, `not enough memory`.
- The Makefile turns `PROGRAM=hello` into `--program build/pc/test/programs/hello.prog` and builds it. An example `hello.c` that logs a line, sleeps and ends.
- A restart repeats the option, so the program runs again.

## Start and stop

- `programs_init()` in `kernel_main`, before "started".
- `kernel_stop` and `kernel_restart` call `programs_stop()` first of all, before the drivers stop. It sleeps, so it needs a kernel thread. 5.2a makes that change in `platform/pc/main.c` (`plans/drivers-common.md`, step 4); if it isn't there yet, do that step here.
- Tests have their own `kernel_main`: `programs_stop` without `programs_init` must do nothing.

## Every number is documented (Andre)

`doc/internals/calls.md`: the theory first (what the gate is, by trap or direct; the numbers and that they become permanent with the SDK; bad addresses; how a program is stopped; how to add a call), then a table `| 1 | exit | ... |` and a section per call with the arguments, the result and the errors.

`test/pc/calls.sh`, part of `make test`: the numbers and names in `kernel/calls.h`, in the page's table and in its sections must be the same, with none repeated. It fails naming the call that is missing. Try it by removing a row and by adding a number.

## Steps

1. `calls.h`, `calls.c`, `program.c`, with tests. 2. Stop and restart. 3. `--program`, `make run`. 4. Documents, in the same commit: `calls.md`; `kernel-programs.md` for `program.h` (one page per header); `emulator.md` (the option, `make run PROGRAM=`); both READMEs. New module file `.claude/modules/kernel/programs.md` with a Code map, and its row in `design.md` "Modules".

## Tests

`test/kernel/programs.c`, only common code, except for a way to read the `.prog` files: put that in one function in `test/pc/`, as `test_exit` is. A `.c` in `test/kernel` must be picked up by the Makefile: today they are all run by `log.sh` (5.2a, step 5, changes that; do it here if it hasn't).

- Finished with a result, by `return` and by exit; exit from a deep function; negative results.
- Crashed: the event and the log line, exactly one. Another program goes on.
- Stopped: during a long sleep (returns quickly), during `FOREVER`, while calling in a loop, just after `program_start`. Stopping one that has ended, or number 0: false.
- Numbers never repeat over 100 programs, and memory is as at the start after all ended.
- 20 programs at once, of the same file, each logging its lines: none broken or missing.
- Log: empty; 256 bytes and 257; a newline inside; a bad address; a size reaching past the program's memory; a constant as text works. An unknown call; number 0; a negative number.
- Sleep 0; sleep 50 takes at least 50 ms.
- `programs_stop` with 5 programs in different states; then the list is empty. With none; twice.
- In `test/pc/stuck.c` (outside `test-threads`): a stuck program ended by `program_stop` and by `programs_stop`.

`test/pc/emulator.sh`: `--program` with hello logs its lines and its end; Ctrl-C while a program sleeps ends with "stopped" as the last line and status 0; the same with a stuck one; a file that doesn't exist, and a text file: the reason in the log, and the emulator goes on.

`make test` and `make test-threads` pass, then `make run PROGRAM=hello` by hand.
