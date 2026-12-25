# Platform and kernel base

The platform interface (`kernel/platform.h`) and its versions for the PC and the Nano, with the kernel's start, log and crash. What each does: `doc/internals/platform.md`, `emulator.md`, `nano.md`, `kernel-log.md`. Why it is so: DECISIONS "The platform interface", "The emulator's base: smaller choices", "The kernel on the Nano (5.1)", "The board's tests: at most 5 minutes".

## Code map

| File | What it has |
|---|---|
| `Makefile` | The emulator, `make run`, `make screenshot`, `make test`, `make test-threads`; the board: `make nano`, `nano-flash`, `nano-log`, `nano-test` |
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
| `platform/nano/platform_types.h`, `nano.h` | The Nano's locks; what its files share |
| `platform/nano/thread.c`, `lock.c`, `memory.c`, `system.c` | The calls of the interface, on FreeRTOS and IDF |
| `platform/nano/fault.c` | Faults, stack overflows and IDF's aborts become kernel crashes |
| `platform/nano/main.c`, `drivers.c` | The start; the list of drivers, empty |
| `platform/nano/kernel.cmake`, `sdkconfig.defaults` | The sources and IDF's options, for the OS and for the test firmware |
| `scripts/nano.py` | From the PC: shows the log, runs the board's tests, names the functions of a crash |
| `test/nano/tests.txt`, `runner.c` | The list of the board's tests; runs the one the PC names |
| `test/nano/cores.c`, `interrupt.c` | An `IrqLock` between the two cores; a real interrupt that wakes a thread |
| `test/nano/crash.c` | What must end in a kernel crash on the board, one case per run |
| `test/test.h`, `test/run.sh` | `CHECK`, `test_end`; runs the tests, all at once, with a time limit |
| `test/platform/*.c` | Tests for every platform, each a program with its own `kernel_main` |
| `test/kernel/log.c` | The log, also for every platform; `test/pc/log.sh` runs it and checks the terminal |
| `test/pc/emulator.sh`, `restart.c` | The emulator as a program: start, stop, folder, options, restart |
| `test/pc/screen.c` | The screen driver, through its header |
| `test/pc/screenshot.sh`, `picture.c` | Screenshots of a test picture, compared with the same picture calculated in Python |
| `test/pc/crashes.sh`, `misuse.c`, `crash.c` | What must end in a kernel crash |
| `test/pc/end.c` | How a test ends on the PC |
