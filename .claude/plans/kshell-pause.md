# 4.2b Pausing the programs

**Goal:** all programs can be paused and let go on. On the PC; the Nano has no programs yet (5.1c does its side). After 4.1a.

**Decisions:** DECISIONS "While kshell is open, the programs pause and the kernel and drivers keep running", "Kshell: how it is built (4.2)".

## Interface

`kernel/platform.h`:

```c
/* Stops the program that t runs, or its next one, until code_resume. When this returns, none of
 * its instructions is running. A call to the kernel goes on, and then stops before returning to
 * the program. code_stop still ends it. t must not have ended, and isn't this thread. */
void code_pause(Thread *t);
void code_resume(Thread *t);
```

`kernel/program.h`:

```c
/* All programs, also those that start afterwards. Pausing twice is as once. */
void programs_pause(void);
void programs_resume(void);
```

## How, on the PC (`platform/pc/code.c`)
- `ProgramState` gets `atomic_bool pausing, paused`. A pause sets `pausing` with the thread's mutex held and sends `STOP_SIGNAL` if it is `running`, as `code_stop` does.
- The signal's handler, if `in_program`: with `stopping`, leaves as now; with `pausing`, parks. `enter_program` checks the same two, in this order, after `in_program` is true.
- Parked: `paused` true, then `sigsuspend` in a loop while `pausing` and not `stopping`, with `STOP_SIGNAL` blocked outside it, so that a resume between the check and the wait isn't lost. Then `paused` false, and leave if `stopping`.
- `code_pause` waits, 1 ms at a time, until `paused` or not `in_program` or not `running`. The mutex isn't held while waiting.
- The time goes on: a program that sleeps 1 s while paused for 5 s wakes as soon as it is let go.
- The freeze of a crash (`FREEZE_SIGNAL`) must still work on a parked thread, and a parked one mustn't leave the freeze.

`kernel/program.c`: a flag under `programs_lock`. `launch` pauses a new thread before it can run (it waits for that lock in `run_program`). `programs_stop` needs no change: `code_stop` ends a paused one. `programs_pause` must not hold the lock while `code_pause` waits if a call that needs the lock could be what it waits for: it isn't, since a program inside a call counts as paused. Say so in a comment.

## Tests
- `test/kernel/programs.c` (`count.c` or a new small program that changes a variable the test can see through log calls): paused, it does nothing for 100 ms; resumed, it goes on where it was. One in a long sleep; one that only calls the kernel (`call-loop`); one that never calls it (`stuck`, in `test/pc/stuck.c`); pausing twice; a program started while paused doesn't log until resumed; stopping a paused one, and `programs_stop` with several paused.
- 1,000 pauses and resumes in a row of a calculating and of a calling program: the results are right.
- A program paused as it ends, or crashes: no thread waits forever.
- `crashes.sh`: a kernel crash while a program is paused.
- `make test`, `make test-threads`, `make test-memory`.

## Documentation
`platform.md` (both calls), `kernel-programs.md` (pausing; what happens to time).

## Open
How the Nano pauses: 5.1c, together with its stop. Add a line on that to 5.1c's notes in `design.md` "Platforms".
