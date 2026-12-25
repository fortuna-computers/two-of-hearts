# Programs on the PC 1: load, run, stop, crash (6.2a)

**Goal:** four calls (and a small fifth) in `kernel/platform.h` that put a program in memory, run it in a kernel thread and bring the thread back whatever happens: it finished, crashed, or was stopped, even in an endless loop. With the build of test programs. Who starts programs and what they can ask of the kernel is 6.2b.

## Decisions

DECISIONS "Programs and the gate (6.2)". What was already tried, with the traps: `design.md` "Emulator", "To test early".

## The interface, added to `kernel/platform.h`

```c
typedef struct Code Code;
typedef enum { CODE_OK, CODE_NOT_A_PROGRAM, CODE_OTHER_PLATFORM, CODE_NO_MEMORY } CodeStatus;

/* The gate: a program's only way into the kernel. */
typedef long Gate(long number, long a, long b, long c, long d, long e, long f);

/* The kernel's side of it. `context` is what code_run received. */
typedef long GateHandler(void *context, long number, const long args[6]);

typedef enum { CODE_FINISHED, CODE_CRASHED, CODE_STOPPED } CodeEndReason;
typedef struct {
    CodeEndReason reason;
    int result;        /* CODE_FINISHED: what the program returned */
    char what[48];     /* CODE_CRASHED: "write to 0x8" */
    char where[128];   /* CODE_CRASHED: "crash, hello.c:5" */
} CodeEnd;
```

| Call | What it does |
|---|---|
| `CodeStatus code_load(const char *name, const void *file, size_t size, Code **code)` | The whole file is in memory; the caller may free it afterwards |
| `void code_unload(Code *)` | When no thread is running it |
| `void code_run(Code *, GateHandler *, void *context, CodeEnd *end)` | Runs the program in the current thread, which `thread_create` made. Returns when it is over |
| `void code_stop(Thread *t)` | From any thread, also for oneself. If `t` is in `code_run`, or gets there later, that `code_run` returns with `CODE_STOPPED`. Inside a call to the kernel, `t` is woken and the call ends first. Several stops count as one; each `code_run` uses it up when it returns. `t` must not have ended, as for `thread_wake` |
| `bool code_owns_memory(const void *p, size_t size, bool write)` | Only in a thread inside `code_run`: are all these bytes in the program's variables, code (not for writing) or this thread's stack? True for size 0. Must not overflow with a huge `size` |

A kernel function that waits during a call sees only a wake; how it knows that the program is ending is common code (6.2b).

## A program's file

- Compiled as (checked on the Pi): `-std=c17 -Wall -Wextra -Werror -g -Og -fno-omit-frame-pointer -fPIC -fvisibility=hidden -ffreestanding -nostdlib -shared -Wl,-Bsymbolic -Wl,-z,now -Wl,--no-undefined`. **Never with `$(SANITIZE)`**: under ThreadSanitizer programs stay ordinary, or two copies at the same address are reported as races.
- `test/programs/start.c` is linked into each: the exported function `program_entry(Gate *gate)`, which keeps the gate and returns `main()`; `memcpy`, `memmove`, `memset`, `memcmp`, which GCC calls by itself (compile that file with `-fno-builtin -fno-tree-loop-distribute-patterns`, or they call themselves); and the mark: an ELF note, name `TwoOfHearts`, type 1, no content.
- `test/programs/program.h`: declares `kernel_call(number, a, ..., f)`, which goes through the gate. In 6.2b it also gets the wrappers.
- The result is `$(BUILD)/test/programs/<name>.prog`, one `.c` each.

## The PC (`platform/pc/code.c`)

- **Checks before `dlopen`**, since it trusts what it gets (a cut file would be SIGBUS). In this order: ELF magic, otherwise not a program; `e_machine` (same place in 32 and 64 bits) different from ours: other platform; 64-bit, `ET_DYN`, program headers and each segment's bytes inside the file, and our mark: otherwise not a program.
- **Loading**: copy to a `memfd_create(name, MFD_CLOEXEC)`, `dlopen("/proc/<process number>/fd/<n>", RTLD_NOW | RTLD_LOCAL)`, `dlsym("program_entry")`. Keep the descriptor open until `code_unload`. Never `/proc/self` in the path (`gdb` hangs), never close it earlier (copies would share variables).
- **Memory**: the sizes in memory of its segments count towards the 32 MB; so does the stack asked for in `thread_create` (what was asked, not the 256 KB minimum). A function in `memory.c`, for `platform/pc` only, reserves and releases the count; `mem_alloc` uses it too. `test/platform/memory.c` doesn't depend on the exact number.
- **State in `struct Thread`** (`thread.c`; move the struct to `pc.h`): the way out (`sigjmp_buf`), `in_program`, `stopping`, `running`, the `pthread_t`, the current `Code`, handler, context and stack limits.
  - `code_run`: under the thread's mutex, if `stopping`, clear it and return stopped; else set `running`. `sigsetjmp(way_out, 1)` **before** `in_program` becomes true: a stop arriving earlier would jump nowhere (it hung the trial). When it is over: `in_program` false first, then `running` and `stopping` cleared under the mutex. Locals used after the jump are `volatile`.
  - The gate: `in_program` false; the handler; `in_program` true; then, if `stopping`, jump to the way out. In this order, so that a stop falls either in the check or in the signal.
  - `code_stop`: under the thread's mutex: `stopping`; the wake; if `running`, `pthread_kill(SIGUSR1)`. The signal's handler jumps only if `in_program` and `stopping`; a late one does nothing. Install it with `SA_RESTART | SA_ONSTACK`.
- **Faults** (`fault.c`): with `in_program`, save the signal, address, read or write and the instruction's address, and jump to the way out. Otherwise a kernel crash, as today. Nothing else in the handler: no lock, no memory.
  - Read or write: on ARM the `ESR_MAGIC` record in `uc_mcontext.__reserved`, bit 6 (checked); on Intel bit 1 of `gregs[REG_ERR]` (not tried: Andre's Pi is ARM). `what` is `read from`, `write to`, `arithmetic error` or `invalid instruction`.
- **`where`**: after the jump, in normal code: `addr2line -s -f -e /proc/<process number>/fd/<n> <offset>` with `posix_spawnp`, waiting at most 2 s, then `"<function>, <file>:<line>"`. The faulting instruction's own address, without the "one byte earlier" of `system.c`. Without `addr2line` or an answer: `position 0x290`. If the address isn't in the program (a call to a null function): `outside the program`.
- Every descriptor `O_CLOEXEC`; the child process must not keep any.

## Steps

1. Makefile: rules for `.prog`, made before the tests; the folder of the programs reaches the tests as an environment variable, as `BUILD` does. 2. `code_load`/`code_unload` and their tests. 3. `code_run`, faults. 4. `code_stop`. 5. Documents, in the same commit: the five calls in `doc/internals/platform.md` (and "Thread stacks aren't counted" there changes); `doc/internals/emulator.md`: a program's crash, and `gdb` (`handle SIGUSR1 nostop noprint pass`; it stops at a program's fault, and `continue` goes on). New files in the Code map of `modules/kernel/platform.md`.

## Tests

`test/pc/code.c` (it reads `.prog` files from the PC; the cases use only `platform.h` calls, so the Nano can reuse them later). The test's own handler answers its programs' calls. One small program per behavior in `test/programs/`:

- Returns 42: finished, 42. The same `Code` run twice, one after the other: variables keep their values (the code isn't loaded again).
- Two copies loaded at once: separate variables. 100 loads and unloads: memory and descriptors as before.
- Six arguments and the result pass through the gate unchanged, negative ones too, and `context` arrives.
- Writes to 0x8, reads from 0x8, runs out of stack, calls a null function: crashed, with the right `what` and `where`; another program that is running goes on; the thread can run a program again.
- A fault in the handler itself: still a kernel crash (a case in `crash.c`).
- Stop: a program stuck in a loop; one waiting in a call; before `code_run` starts; twice; by its own thread inside a call; after it finished but before the thread ends. A call that takes 200 ms finishes before the stop takes effect.
- 1,000 programs that call the kernel in a loop, four at a time, each stopped after a different short time: all return within 3 s, none is lost.
- `code_owns_memory`: a variable, a constant (reading yes, writing no), a local, one byte past the end, the kernel's memory, NULL, a size that overflows, size 0.
- `code_load`: an empty file, a text file, a cut one, the emulator itself, a Linux library, one with the mark removed: not a program. A copy whose `e_machine` is changed to RISC-V (243): other platform. Bigger than the free memory (32 MB of variables): no memory, and nothing stays counted.

ThreadSanitizer delays signals, so a stuck loop can't be ended under it: that case and the 1,000 programs go in a separate `test/pc/stuck.c` that `test-threads` leaves out. Everything else runs there too (checked: a program waiting in a call, crashes, and stops of programs that call the kernel). `make test` and `make test-threads` pass five times in a row.

By hand: `gdb` stops at the line of a program's bad write.

## Open

- A program with constructors (`__attribute__((constructor))`) runs them inside `dlopen`, where a crash is a kernel crash. Not handled; our programs have none.
- ARM gives 0 for an integer division by zero, without a fault; Intel faults. The P4 gives no fault either (RISC-V).
