# 7.27a: memory limits by platform

The sizes that use the most RAM leave `kernel/` and `kshell/` for a file in each platform's folder. The Nano and the emulator keep today's values: nothing behaves differently. The test with small limits is 7.27b (`memory-test.md`).

Decisions: DECISIONS "Memory limits belong to the platform (7.27, 3.9)".

## The file

`platform/pc/platform_limits.h` and `platform/nano/platform_limits.h`, both with all of these, each with a short comment. Only `#define`s of plain numbers, and no includes.

| Name | Value | Today |
|---|---|---|
| `LOG_SIZE` | 64 KB, a power of two | `RING_SIZE`, `kernel/log.c` |
| `KSHELL_OUTPUT_SIZE` | 128 KB, whole KB | `OUTPUT_MAX`, `kshell/internal.h` |
| `KSHELL_STACK_SIZE` | 16 KB | `STACK`, `kshell/kshell.c`, the thread `kshell` |
| `KSHELL_WORK_STACK_SIZE` | 16 KB | the same `STACK`, the thread `kshell-work` |
| `DRIVERS_STACK_SIZE` | 8 KB | `STACK`, `kernel/driver.c` |
| `FS_STACK_SIZE` | 8 KB | `STACK`, `kernel/fs/fs.c` |
| `PC_LINK_STACK_SIZE` | 16 KB | `STACK`, `kernel/pc-link/pc-link.c` |
| `PC_LINK_WORK_STACK_SIZE` | 16 KB | `STACK`, `kernel/pc-link/requests.c` |
| `PC_LINK_WORK_THREADS` | 4 | `THREADS`, `kernel/pc-link/requests.c` |
| `PROGRAM_STACK_SIZE` | 64 KB | `PROGRAM_STACK`, `kernel/process/process.c` |
| `EXACT_DATES` | 512 | `DATES`, `kernel/fs/dates.c` |
| `MEMORY_KEPT_FREE` | 2 MB | `KEEP_FREE`, `kernel/ramdisk.c` |
| `MEMORY_WARNING` | 1 MB | `LEAST_FREE`, `kshell/check.c` |

- `PROGRAM_STACK_SIZE`, not `PROGRAM_STACK`: `platform/nano/gate.h` has that name for an offset.
- Who uses a limit includes `platform_limits.h` itself. `platform.h` doesn't, so that a changed limit doesn't recompile everything. `-Iplatform/pc` and `${NANO_ROOT}/platform/nano` are already in the builds.
- Not moved (Andre): sizes that belong to a format or protocol (`PACKET_DATA_MAX`, `CONNECTION_MESSAGES`, `REQUESTS_MAX`: 3.9), names, paths, `DB_TEXT_MAX`. What only the Nano has stays in `platform/nano` (`KERNEL_STACK_SIZE`).

## Steps

1. The two files, and the constants above replaced where they are used. Delete the old names, also in tests (`OUTPUT_MAX` in `test/kshell/less.c` and `test/pc/kshell-script.c`).
2. `static_assert` beside each use that needs one: `LOG_SIZE` a power of two (`written` in `log.c` wraps around), `KSHELL_OUTPUT_SIZE` a multiple of 1024.
3. `kshell/output.c`: "the rest didn't fit in 128 KB" gets its number from `KSHELL_OUTPUT_SIZE`. The room after the text must fit the line with any number. `test/kshell/less.c` calculates the line it expects.
4. `kernel_start` receives the list of drivers: `void kernel_start(Driver *const *drivers)`, and `kernel/main.c` and `test/build/main.c` give `platform_drivers`. 7.27b needs it, to start the OS with only the card.
5. Look once more for others: a stack, or a buffer of 1 KB or more kept for good, in `kernel/` and `kshell/`. `arrived` (`pc-link.c`, 4 KB), the packet reader and kshell's history are known: they move only if they aren't tied to the packet's size.

## Tests

- No new test. `make test`, `make test-threads`, `make test-memory` and `make nano-test`: all as before.
- `size` of the emulator's kernel objects and of the Nano's ELF: `.bss` the same as before, but for a few bytes.

## Documents

- `doc/internals/platform.md`: a section `platform_limits.h`, with the table (name, what it is, values) and the rule for new code: a stack, or a buffer of 1 KB or more kept for good, gets its size there. Say that a new platform writes this file too.
- `ramdisk.md`, `fs.md` ("last 512"), `kernel-kshell.md`, `kernel-log.md`, `doc/user/kshell.md`: where they give one of these numbers, say that it is the platform's, with the name.
- OPEN_QUESTIONS "A program's stack": the new name and file.
- Code map of `.claude/modules/kernel/platform.md`: the two files.
