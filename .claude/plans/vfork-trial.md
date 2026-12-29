# Trial: `vfork` followed by `exec` (8.1)

Goal: find out whether a library can do `vfork` alone, with `process_start` and nothing new in the kernel. A trial: it ends with a report to Andre. After 7.8b2 and 7.8c1.

Decisions: `modules/kernel/posix.md` "How `vfork` is tried (8.1)"; DECISIONS "`vfork` next to spawn", "`vfork` only, confirmed".

## How it works

There is no child until `exec`. The parent's own thread runs the child's lines, on the parent's stack:

1. `vfork` saves the registers, puts a copy of the descriptors and the folder in use, and returns 0.
2. `execv` calls `process_start` with that copy. If it works, the library puts back the parent's descriptors and folder, and jumps to where `vfork` returned, now with the child's number. If not, it returns -1 and the child's lines go on.
3. `_exit` in the child's lines: the same way back, with an invented number, whose result `waitpid` gives later.

As in a real `vfork`, variables that the child's lines changed stay changed, and those lines must not return from the function that called `vfork`.

## The code

`test/programs/vfork.h`: the small library, only for the two programs below, all in the header, since each test program is one file and `start.o`. Names as in POSIX, so that the test reads like a ported program.

```c
int vfork(void) __attribute__((returns_twice));   /* explicit: don't count on GCC knowing the name */
int execv(const char *path, char *const args[]);  /* env: the program's own */
_Noreturn void _exit(int result);                 /* outside of a child: program_exit */
int waitpid(int number, int *result, int options);  /* options: 0 only; *result: the plain number, no macros */
int dup2(int from, int to);
int close(int descriptor);
int chdir(const char *folder);
```

### The jump

Assembly at the top level of the header, for RISC-V, AArch64 and x86-64, two functions:

- `vfork`: makes room on the stack for the registers, fills it, calls the C function `vfork_begin(const Saved *)`, gives the room back and returns what that returned. `vfork_begin` copies `Saved` to a static one only if no child is running, so a refused `vfork` doesn't damage the saved ones.
- `vfork_jump(const Saved *, int result)`: puts the registers back and jumps to the return address, with `result` as what `vfork` returns.

| | Registers to save |
|---|---|
| RISC-V (`ilp32f`) | `ra`, `sp`, `s0`-`s11`, `fs0`-`fs11` (4 bytes each) |
| AArch64 | `x19`-`x30`, `sp`, `d8`-`d15` |
| x86-64 | `rbx`, `rbp`, `r12`-`r15`, `rsp`, and **the return address as a value** |

- `sp` is the one that the caller has after `vfork` returned. On x86-64 the place of the return address is written over by the next call that the child's lines make, so jumping needs the copy.
- The code is position-independent; the symbols are hidden, as the rest of a program.

### Descriptors

An array of 16, each NULL or an `Opened { Stream *stream; int users; }`; several numbers may share one (`dup2`). At the start 0, 1 and 2 are `input`, `output` and `error`, those that were inherited. Copying the array adds a user to each. `close` lets go of one, and closes the stream with the last. After the child's lines, the child's array is let go of in the same way, so what only the child opened is closed.

`execv` passes every descriptor of the child's array as an `InheritedResource`: 0, 1, 2 with the three standard labels, the others with their number (`3`) as the label.

### Waiting

`waitpid` opens `/proc/<own number>/signals` the first time and reads `ended 14 0` (7.8c1). Messages about other children are kept in a small array. Results of invented children come from the same array. From then on "stop" is only a request: note it in the report, since it depends on 7.8e3 (`posix.md` "Second check").

Errors: -1, and the kernel's `Error` in a variable `last_error`. No `errno`: that is for the real library.

## Programs

- `test/programs/vfork.c`: `main(argc, argv)` with the case as its first argument; returns 0, or the line of the check that failed.
- `test/programs/vfork-fast.c`: only `#include "vfork.c"`, compiled with `-O2` in place of `-Og`: a rule in the `Makefile` for the PC and one for the Nano (`NANO_PROGRAM_CC`).
- `test/programs/vfork-child.c`: writes its arguments, its folder and the labels among `input`, `output`, `error`, `3` that it finds, one per line, to `output`; its result is its first argument after the name.

## Tests

`test/kernel/vfork.c`, on both, each case with both programs. The output goes to files in `/tmp`; with pipes too if 7.6a is done.

1. `ls > out.txt`: a file opened by the parent, `dup2(file, 1)` in the child, `execv`. The child's text is in the file, and what the parent writes to its `output` afterwards goes to its old place.
2. The number that `vfork` returned is the child's, and `waitpid` gives its result: 0, 7, 255.
3. `close(1)`, `close(0)` and `chdir` in the child: nothing changed for the parent; the child's folder is the new one. A descriptor opened by the child's lines and not by the parent is closed afterwards.
4. Two numbers that share one stream; the position goes on where the child stopped.
5. `execv` of a missing file, then `_exit(127)`: `vfork` returns 1,000,000,000 or more, `waitpid` gives 127, and the parent's descriptors are as before. `execv` fails, and a second one, of another path, works, as a search in `PATH` does.
6. `_exit(3)` without `execv`.
7. `vfork` inside the child's lines: -1, and the first one still works.
8. Variables: 12 whole numbers and 12 decimals calculated before `vfork` and used after it, so that they are in registers; a `volatile` one changed by the child is changed for the parent.
9. The child's lines call a function with 4 KB of local variables before `execv`, writing over the stack below.
10. `vfork` from a function 10 calls deep, and in a loop of 1,000, half of them failing: no memory, handles or stack lost (`/proc/N/info`, `memory`).
11. Two children at once, waited for in the other order.
12. The parent is stopped while the child's lines run (they sleep): nothing is left.

`make test`, `make test-memory`, `make test-threads`, and the board. In the emulator it must be run on an Intel/AMD PC as well as on the Raspberry Pi; if the session has only one, say in the report which is missing.

## At the end

- **It works**: `design.md` "Programs" says so in one line, and "(tried, 8.1)" goes to the entry "`vfork` next to spawn". The programs and their test stay; section 8 takes the code from them.
- **It doesn't**: the entry says why, `vfork` leaves `posix.md` and `design.md`, and the code goes.
- The report to Andre: works or not, on which processors; lines of code; the time of `vfork` + `execv` compared with a plain `process_start`, on the Nano; what ported programs must not do.

## Documents

Nothing in `doc/user`. `doc/internals/process.md`: one line on the test programs only if it lists the others. The Code map of `process.md`: the new files.

## Open

- In the real library the saved registers and the child's array are of the thread, not static: threads are after this task (7.8d2). Other threads go on during the child's lines, and use the parent's descriptors.
- What the child's lines do to signals and process groups (`sigaction`, `setpgid`, `setsid`) must be copied and undone too: for the real library, when it has them.
