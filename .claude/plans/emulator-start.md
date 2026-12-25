# Emulator base 2: start, log, crash, restart, several at once (6.1b)

**Goal:** `make run` starts the kernel as a Linux program. It logs to the terminal, stays up until Ctrl-C, reports a kernel crash with the functions that led to it, can restart itself, and several run at once, each in its own folder. **After 6.1a**, whose files and rules it uses (`doc/internals/platform.md`, Code map in `modules/kernel/platform.md`).

## Decisions

`DECISIONS.md`: "The emulator's base: smaller choices", "The emulator's defaults", "Several emulators at once; only the board needs a lock".

## Common code (`kernel/`)

`kernel.h` gains, besides `kernel_main` and `kernel_crash`:

```c
void kernel_stop(void);                /* the platform calls it before a clean end */
_Noreturn void kernel_restart(void);   /* logs, then platform_restart */
```

- **`log.c`, `log.h`**: `log_info(part, format, ...)` and `log_error(part, format, ...)`, checked by the compiler as `printf` (`__attribute__((format))`).
  - A line: `12.345 kernel: started`; an error: `12.345 kernel: ERROR: ...`. Seconds since the start, three decimals.
  - Up to 256 bytes per line; a longer one is cut and ends in `...`. Control characters become `?`, so one call is always one line.
  - The last 64 KB stay in memory (static, a ring). `size_t log_read(char *buf, size_t size)` copies the most recent whole lines that fit, for the tests now and `/dev/log` later.
  - One `lock` covers the ring and `console_write`, so lines never mix. Not from interrupts.
- **`crash.c`**: `kernel_crash` completed. It can run in a signal handler or with the log's lock held, so it uses no lock and no `mem_alloc`:
  - It formats into a static buffer and writes `12.345 kernel: CRASH: <reason> (thread <name>)` with `console_write`. It also appends it to the ring through a function of `log.c` that takes no lock.
  - An atomic remembers which thread is crashing. The same thread again (a crash inside the crash): `platform_halt` at once. Another thread: it waits forever, so the first message isn't cut.
  - The thread's name isn't in the platform interface: on the PC the platform's fault and halt code print it. If it proves awkward, leave the name out; don't add a call.
- **`main.c`**: `kernel_main` logs `Two of Hearts <version>` and `started`, then returns; the emulator stays up. `kernel_stop` logs `stopped`. The version is `git describe --always --dirty`, in `build/version.h`, which the Makefile rewrites only when it changes.

## The PC (`platform/pc/`)

- **`main.c`**, in this order:
  1. Options: `--dir PATH` and `--help`; anything else is an error with the usage, exit 2.
  2. The folder (below).
  3. Block SIGINT and SIGTERM **before creating any thread**, so that all inherit it.
  4. Install the fault handler; log the platform and memory: `platform: PC, 32 MB, folder <path>`.
  5. Create the `kernel` thread, then `sigwait`. On either signal: `kernel_stop()` and exit 0. A second Ctrl-C while stopping ends at once with an error.
- **`folder.c`**: the default is `$HOME/.two-of-hearts`. Creates the last folder of the path if missing (0700), not its parents. Opens `<folder>/lock` with `O_CLOEXEC`, takes `flock(LOCK_EX | LOCK_NB)`, then writes the process number in it.
  - Taken: `<folder> is already in use by process 4242`, exit 1. Any other failure names the path and the reason, exit 1.
  - A restart drops the lock and takes it again in the new program (`O_CLOEXEC`).
- **`fault.c`**: SIGSEGV, SIGBUS, SIGFPE and SIGILL become `kernel_crash("memory fault at 0x...")` or the like. On an alternate stack (`sigaltstack`, 64 KB per thread, set in `thread.c`'s start function), so a stack overflow is reported too. In 6.2 a fault in a program ends only that program; keep the handler easy to extend, but build nothing for it now.
- **`platform_halt`** prints the thread's name and the functions (`backtrace`, `backtrace_symbols_fd`), then `abort()`. Call `backtrace` once at start: its first call loads a library, which isn't safe inside a handler. Functions that are `static` appear as an address only; `addr2line -e build/pc/emulator <offset>` gives the line.

## Steps

1. Log and its test. 2. Crash and faults. 3. Folder, options, signals, restart. 4. `make run`, with `DIR=<path>` passed on as `--dir`. 5. Documents, in the same commit: `doc/internals/emulator.md` (starting it, options, the folder, stopping, crash, `gdb`, the tests) and `kernel-log.md` (`log.h`), with their links in both READMEs; the new files in the Code map.

## Tests

`test/kernel/log.c` (uses only common code, so it also runs on the Nano):
- the format of a normal line and an error; a line of exactly 256 bytes, and one of 257 cut; a newline in the text becomes `?`; an empty message;
- after more than 64 KB, `log_read` returns the newest lines, starting at a whole line; a small buffer gets only whole lines;
- 4 threads log 1,000 lines each: no line is broken or missing on the terminal (checked by the script).

`test/pc/emulator.sh`, always in temporary folders, never `~/.two-of-hearts`. It waits for a log line rather than for a fixed time:
- starts, logs the version, SIGINT: `stopped`, exit 0; the same with SIGTERM;
- two at once in two folders; a second in the same folder is refused with the message and exit 1, and the first goes on;
- after `kill -9`, the same folder starts again;
- `--dir` in a missing parent, on a file, and in a folder without write permission: a clear error, exit 1. An unknown option: exit 2.

`test/pc/crash.c`, one run per `TEST_CASE`, not in `test-threads`: `kernel_crash` called; a write to address 0; a stack overflow; a fault while the log's lock is held; two threads crashing at once. Each ends with 134, with one `CRASH` line; the write to 0 also lists the function that did it.

`test/pc/restart.c`: the first run leaves a mark in its folder and calls `kernel_restart`; the second finds the mark, the time starting from zero again, the same process number and options, and the folder locked again.

By hand: `gdb` stops at the write to 0, with the function on top.

`make test` and `make test-threads` pass, five times in a row, then `make run` and Ctrl-C.

## Checked on Andre's Pi (2026-12-25)

`backtrace` from a SIGSEGV handler lists the faulting function and its caller. After `execv`, `flock` with `O_CLOEXEC` is taken again by the same process.

## Open

- The design says a restart happens in the same window. This one replaces the whole program, so the SDL3 window will probably close and open again: 6.3 decides whether that is good enough.
- `kernel_stop` has nothing to save yet; 6.4 and later add to it.
