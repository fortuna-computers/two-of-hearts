# Platform

The platform interface (`kernel/platform.h`) and its version for the PC. What each call does: `doc/internals/platform.md`. Why it is so: DECISIONS "The platform interface", "The emulator's base: smaller choices".

## Code map

| File | What it has |
|---|---|
| `Makefile` | The emulator, `make test`, `make test-threads` |
| `kernel/platform.h` | The interface |
| `kernel/kernel.h` | What the platform calls: `kernel_main`, `kernel_crash` |
| `kernel/crash.c`, `kernel/main.c` | `kernel_crash`, `kernel_main` |
| `platform/pc/platform_types.h` | `Lock`, `IrqLock` |
| `platform/pc/pc.h` | Shared by the files of `platform/pc` only |
| `platform/pc/thread.c`, `lock.c`, `memory.c`, `system.c` | The calls of the interface |
| `platform/pc/main.c` | The program's start |
| `test/test.h`, `test/run.sh` | `CHECK`, `test_end`; runs each test with a time limit |
| `test/platform/*.c` | Tests for every platform, each a program with its own `kernel_main` |
| `test/pc/` | Only for the PC: `misuse.c` and `crashes.sh` (what must crash), `end.c` |
