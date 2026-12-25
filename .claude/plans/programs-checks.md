# Programs on the PC 3: the build with memory checks (6.2c)

**Goal:** `make test-memory` runs the tests with programs that check every memory access: one that touches memory that isn't its own ends as a crash, even if Linux would let it. **After 6.2b.**

## Decisions

DECISIONS "Programs and the gate (6.2)". GCC's ordinary checker doesn't start on Andre's Pi; the replacement was tried (`design.md` "Emulator", "To test early").

## How

- Programs get, besides their usual options: `-fsanitize=kernel-address --param asan-instrumentation-with-call-threshold=0 --param asan-stack=0 --param asan-globals=0`, and lose `-Wl,--no-undefined`. GCC then calls a function before each access. Only programs: the kernel is compiled as always.
- `platform/pc/checks.c` has those functions, which the program finds in the emulator (`-rdynamic`): `__asan_load1_noabort`, `2`, `4`, `8`, `16` and `__asan_loadN_noabort(address, size)`; the same with `store`; `__asan_handle_no_return`, empty. Always compiled in; nothing calls them from an ordinary program.
- Each checks the address as `code_owns_memory` does. They run with `in_program` true, so a stop or a second fault can interrupt them anywhere: **no lock, no memory, no log**. The stack's limits and the program's segments are already in `struct Thread` and `Code` (6.2a).
- Outside: the same ending as a fault, with `what` as `write to 0x...: not the program's memory` (make `CodeEnd.what` longer if needed) and `where` from the return address minus one byte, since it follows a call. Share that ending with `fault.c`.
- `make test-memory`: `BUILD=build/pc-memory` and a variable with the options, as `test-threads` does. All of `make test`, except crashes of the kernel, plus the test below.
- Later calls that give a program more memory (its pieces, shared blocks) must tell `code_owns_memory` about it, or this build will refuse it: note it in the Code map of `modules/kernel/programs.md`.

## Tests

`test/pc/checks.c`, only in `test-memory`. The program under test finds the address of a variable of the test through an undefined symbol (`extern int outside;`), as it finds the checks:

- writing to it, and reading it: crashed, with the right `what` and `where`, and the variable unchanged after the write;
- writing to the variables of another running program, whose address the test's handler hands over: crashed, and the other goes on;
- with sizes 1, 2, 4, 8 and a struct copied whole; the last byte of its own variables works and the next one doesn't;
- a local, a constant, an array and a deep function: no false alarm. A null address: crashed, as without the checks;
- a stuck loop that writes to memory all the time: can still be stopped.

Every other test passes unchanged in this build, within the runner's 30 s (memory accesses are about 15 times slower).

## Documents, in the same commit

`doc/internals/emulator.md`, "Tests": the command, what it finds, and what it doesn't: going past the end of an array while still inside the program's own memory. New file in the Code map.

## Open

- Only tried on ARM. On an Intel PC the options are the same, but nobody ran them.
