# Platform and kernel base

The platform interface (`kernel/platform.h`) and its version for the PC, with the kernel's start, log and crash. What each does: `doc/internals/platform.md`, `emulator.md`, `kernel-log.md`. Why it is so: DECISIONS "The platform interface", "The emulator's base: smaller choices".

## Code map

| File | What it has |
|---|---|
| `Makefile` | The emulator, `make run`, `make screenshot`, `make test`, `make test-threads` |
| `kernel/platform.h` | The interface |
| `kernel/kernel.h` | What the platform calls: `kernel_main`, `kernel_stop`, `kernel_crash`; and `kernel_restart` |
| `kernel/main.c`, `stop.c`, `crash.c` | Those functions |
| `kernel/log.h`, `log.c` | The log: lines, the 64 KB in memory |
| `platform/pc/platform_types.h` | `Lock`, `IrqLock` |
| `platform/pc/pc.h` | Shared by the files of `platform/pc` only |
| `platform/pc/thread.c`, `lock.c`, `memory.c`, `system.c` | The calls of the interface |
| `platform/pc/main.c` | Options, signals, start and stop |
| `platform/pc/folder.c` | The emulator's folder and its lock |
| `platform/pc/screen.c` | The screen driver, and `screen_snapshot`: what a monitor would show |
| `platform/pc/screenshot.c`, `scripts/screenshot.sh` | Saves it as PNG when SIGUSR1 comes; `make screenshot` |
| `platform/pc/fault.c` | Memory faults become kernel crashes |
| `test/test.h`, `test/run.sh` | `CHECK`, `test_end`; runs the tests, all at once, with a time limit |
| `test/platform/*.c` | Tests for every platform, each a program with its own `kernel_main` |
| `test/kernel/log.c` | The log, also for every platform; `test/pc/log.sh` runs it and checks the terminal |
| `test/pc/emulator.sh`, `restart.c` | The emulator as a program: start, stop, folder, options, restart |
| `test/pc/screen.c` | The screen driver, through its header |
| `test/pc/screenshot.sh`, `picture.c` | Screenshots of a test picture, compared with the same picture calculated in Python |
| `test/pc/crashes.sh`, `misuse.c`, `crash.c` | What must end in a kernel crash |
| `test/pc/end.c` | How a test ends on the PC |
