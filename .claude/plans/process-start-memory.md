# Arguments in a program's memory (7.8a2)

Goal: a program starts with a `ProcessStart` in its memory: number, arguments, `env`, `folder`. After 7.8a1.

Decisions: `modules/kernel/process.md` "Arguments, `env` and `folder` are in the program's memory from the start (7.8a)"; the struct is under "The calls of programs" there.

## Interface

`kernel/process-start.h`, which programs include too: `ProcessStart`. In `platform.h`, `code_run` takes a struct, which 7.8d1 extends:

```c
typedef struct {
    GateHandler *handler;
    void *context;       /* for both functions */
    size_t start_size;   /* bytes at the top of the program's stack; 0: none, and the address is NULL */
    /* Fills them in. They stay at this address, aligned to 16. Must be short: it may use only
     * about 500 bytes of stack. */
    void (*write_start)(void *context, void *to);
} CodeRun;

void code_run(Code *code, const CodeRun *run, CodeEnd *end);
```

The program's first function becomes `int program_entry(Gate *, const void *start)` for the platform.

`process_start_file` gets the arguments, as a small struct of the kernel (`args`, `env`, `folder`; NULL: only the name as the first argument).

## How

- Common code (`kernel/process/start-memory.c`): `start_memory_size(...)`, then `start_memory_write(...)`: the struct, the two arrays, then the texts. The kernel keeps its own copy from the start of the call until it was written. More than `ARGUMENTS_SIZE` (new in the `platform_limits.h` of each platform, 7.27a: 16 KB, and 1 KB in `test/small`, if 7.27b is done): `ERROR_PROCESS_TOO_MANY_ARGS`, new, at the end of `error.h` and in `scripts/pc_link/library.c`.
- PC (`platform/pc/code.c`): memory in `code_run`'s own frame (`alloca`), below `stack_end`, which `find_stack` takes from the frame's address (`code.c`, `code_run`). So `code_owns_memory` already says yes.
- Nano (`code.c`, `gate.S`): the bytes must be inside the limits that `PROGRAM_STACK` has, for `code_owns_memory` and for 5.1d2. Today `program_call` takes the end from its `sp`. Instead, `code_run` calculates it: 1 KB below its own frame, aligned to 128, then the bytes below `SAVE_AREA`, and `program_call` gets the first `sp` and the end ready. The 1 KB is for `program_call`, for `write_start` and for an interrupt that comes before the program is entered: all of them use the stack below `code_run`'s frame. `prepare_stacks` checks that at least `PROGRAM_STACK_MIN` is left under the bytes.
- If 5.1d2 is done first, its first entry and list of areas are what changes; the rules above are the same.

`test/programs/start.c`: `program_entry` keeps the address and calls `main(int argc, char **argv)`; `program.h` gives `process_own()`, which returns the `ProcessStart`. The programs with `main(void)` stay as they are (C allows the call if `start.c` declares `main` without a prototype; if the compiler refuses, change them all).

The emulator's option `--program` takes no arguments yet: only the name.

## Tests

- `test/programs/start-memory.c`: returns a sum over all it got, writes to it (it's its own memory), and logs it.
- `test/kernel/processes.c`: no arguments; several; an empty one; UTF-8; exactly `ARGUMENTS_SIZE`, and one byte more; `env` and `folder`; two programs at once with different ones; the caller frees its texts at once.
- `test/platform/code.c`: sizes 0, 1, 16 KB; the address is aligned; `code_owns_memory` for the first and last byte, and not after them; the program uses nearly all the rest of its stack and the bytes don't change; stop and pause before the first instruction, 1,000 times.

## Documents

`platform.md` (`code_run`), `process.md`, `nano.md` "Programs" (the stack). Code map.
