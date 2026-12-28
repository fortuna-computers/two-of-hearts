# Memory protection in the kernel (5.1d2)

Goal: on the board, a program that touches memory that isn't its own ends alone, as a crash.

**Read the results in `design.md` "Memory of a program" first.** The trial worked whole, and Andre agreed to build all of it (2026-12-28). The steps below were written before the trial: where they differ from its results, the results win. They add our own table of vectors (which changes steps 5, 7 and 8) and the module of permissions (step 2), and the lock on the kernel's code and constants stays.

Decisions: `modules/kernel/platform.md` "Memory protection on the Nano (5.1d)" and "Memory protection after the trial (5.1d2)".

## Steps

1. **The option**: `PROTECTION=0` on make's command line, for `nano`, `nano-flash` and `nano-test`; without it, on. One constant, `PROTECT_PROGRAMS`, in the build. The start's log line says which.
2. **The list of areas**: `platform/nano/protection.c` (5.1c1) takes the place of IDF's function, with the list that worked in the trial. With the option off, the list of 5.1c1.
3. **A program's areas**: code and constants (read, run), variables (read, write), stack without the reserve and without the frame of `code_run` (read, write). Calculated once, in `code_load` and `code_run`. Written when the program is entered and when FreeRTOS switches to a thread that is `in_program`. The blocks are already aligned to 128 bytes.
4. **Entering**: the gate's way back, and the first entry, by `mret` in user mode. A program's `main` that returns must come back by a call too: `program_entry` returns to an address in the program's own memory, a few instructions that the loader puts there and that call the gate with a number of its own.
5. **The gate**: the address that the program receives as its gate is also in its memory: `ecall` and `ret`. The numbers and arguments in `a0` to `a6`, as in a direct call, so that `start.c` doesn't change. In `__wrap_xt_unhandled_exception`, `mcause` 8 while `in_program`: `mepc` becomes the gate of 5.1c1 and the mode machine. Those instructions are one page of ours, the same for all, readable and runnable by every program: one entry.
6. **Crashes**: the table of 5.1c2 already covers it: `write to 0x4ff40000`.
7. **Stop and pause** (5.1c3): the frame of a program in user mode has its mode in `mstatus`, which the switch restores: `leave_program_stopped` and `leave_program_crashed` must run in machine mode, so change that in the frame too, or where FreeRTOS keeps it. The trial's question 5 shows where.
8. The wild stack pointer: what the trial found, if it was small enough.

## Tests

- `test/programs/`: `write-kernel`, `read-register`, `write-other` (the address of another program's variable, as an argument of a call), `write-code`, `jump-kernel`. In `test/nano/protection.c`, each ends as a crash with its address, while another program goes on, with the right values.
- All of the board's tests, with the option on and off. Under 5 minutes each.
- The time of a call, in the log of a test, next to the trial's.
- `make test-all`.

## Documents

`nano.md` ("Programs": what a program can touch, the option), `calls.md` (the trap), `kernel-programs.md`, `platform.md` (`code_owns_memory` stays, since the kernel isn't restricted). `design.md` "Platforms" and "Memory of a program": only what isn't built yet. The Code map.
