# Emulator base 1: the platform interface on the PC (6.1a)

**Goal:** `kernel/platform.h`, its PC version on Linux threads, and tests that use only that header, so that the Nano can run the same ones later (5.1). No kernel yet: 6.1b (`emulator-start.md`) builds it on this.

## Decisions

`DECISIONS.md`: "The platform interface", "A plain Makefile builds the emulator", "The emulator's base: smaller choices". Older: "Each platform brings its own scheduler", "Only the drivers and the platform interface differ".

## The interface

`kernel/platform.h`, as Andre approved it. Don't add, remove or rename a call without asking.

```c
#define FOREVER UINT32_MAX
enum { PRIORITY_LOW = 1, PRIORITY_NORMAL, PRIORITY_HIGH };

typedef struct Thread Thread;
Thread *thread_create(const char *name, void (*run)(void *), void *arg,
                      size_t stack, int priority);
Thread *thread_self(void);
bool    thread_sleep(uint32_t ms);
void    thread_wake(Thread *t);

void lock_init(Lock *l);        void lock(Lock *l);        void unlock(Lock *l);
void irq_lock_init(IrqLock *l); void irq_lock(IrqLock *l); void irq_unlock(IrqLock *l);

uint64_t time_now_us(void);
void    *mem_alloc(size_t size);  void mem_free(void *p);
void     random_bytes(void *buf, size_t size);
void     console_write(const char *text, size_t size);
_Noreturn void platform_restart(void);
_Noreturn void platform_halt(void);
```

`Lock` and `IrqLock` come from `platform_types.h`, which each platform's folder supplies and `platform.h` includes.

What each call promises (goes to the `doc/` page; short comments in the header):

- **`thread_create`**: `stack` in bytes. NULL if there is no memory. The thread ends when `run` returns, and its `Thread *` is invalid from then on: whoever may still wake it must know that it hasn't ended.
- **`thread_self`**: NULL in a thread that `thread_create` didn't make (on the PC, such as SDL's later).
- **`thread_sleep`**: true if woken, false if the time ran out. Never returns before the time without a wake. A wake that came before the sleep makes it return true at once; several count as one. 0 only checks. A wake can be left over from an earlier wait, so callers check again, in a loop, what they were waiting for.
- **`thread_wake`**: from any thread and from interrupts, but not between `irq_lock` and `irq_unlock`.
- **`lock`**: not recursive, not from interrupts. **`irq_lock`**: for data shared with interrupts, a few instructions on plain memory; between it and `irq_unlock`, no other call of this interface.
- **`time_now_us`**: since the start, never goes back.
- **`mem_alloc`**: NULL when there isn't enough. Contents undefined. Aligned to 16 bytes. `mem_free(NULL)` does nothing.
- **`console_write`**: usable after a crash, so it takes no lock and allocates nothing.

Two calls go the other way, from the platform to the common code (`kernel/kernel.h`): `void kernel_main(void)`, which each platform runs in the first thread, and `_Noreturn void kernel_crash(const char *format, ...)`.

## The PC version

In `platform/pc/`:

- **`platform_types.h`**: both lock types are a `pthread_mutex_t` plus an atomic `owner`.
- **`thread.c`**: `struct Thread` has the function, its argument, a mutex, a condition variable and `bool woken`.
  - The condition variable uses `CLOCK_MONOTONIC` (`pthread_condattr_setclock`), so changing the PC's clock doesn't disturb sleeps. `thread_sleep` loops on `woken`, since condition variables can wake by themselves.
  - `thread_wake` sets `woken` and signals with the mutex held, so the thread can't end and free its `Thread` in between.
  - Threads are detached; the start function frees the `Thread` after `run` returns. `thread_self` is a `_Thread_local` pointer.
  - Stack: the larger of `stack` and 256 KB. The name also goes to `pthread_setname_np`, cut at 15 characters, for `gdb`. The priority is ignored.
- **`lock.c`**: `owner` is the address of a `_Thread_local` variable, so it also works in threads that aren't ours. It is checked *before* the mutex is touched. Taking a lock already held by this thread, or releasing one it doesn't hold, is a `kernel_crash` that says which.
  - A `_Thread_local` flag says that this thread holds an `irq_lock`. With it set, `thread_sleep`, `thread_wake`, `thread_create`, `lock`, a second `irq_lock` and `mem_alloc`/`mem_free` are a `kernel_crash`. On the Nano they would hang or corrupt, so the emulator must catch them.
- **`memory.c`**: `malloc` with a 16-byte header holding the size, and an atomic total; above 32 MB, NULL. Thread stacks are not counted.
- **`system.c`**: time (`CLOCK_MONOTONIC` minus its value at the start of `main`), `getrandom` in a loop, `console_write` as a `write` loop on standard output, `platform_restart`, `platform_halt`.
  - Restart: `execv("/proc/self/exe", argv)` with the original arguments. So **every file the emulator opens needs `O_CLOEXEC`**. If it fails, `kernel_crash`.
  - Halt: `abort()`. It ends with an error (134 in a shell), and `gdb` stops there.
- **`main.c`**: keeps `argv` and the start time, creates the thread `kernel` with `kernel_main`, and waits. 6.1b adds the options and signals.

`kernel/crash.c`: a minimal `kernel_crash` for now: formats into a static buffer, `console_write`, `platform_halt`. 6.1b completes it.

## Steps

1. `Makefile` at the root: `make` (builds `build/pc/emulator`; until 6.1b with a `kernel/main.c` that only prints a line and returns), `make test`, `make test-threads`, `make clean`. Every `.c` of `kernel/` and `platform/pc/`, header dependencies with `-MMD`. Flags: `-std=c17 -Wall -Wextra -Werror -g -Og -fno-omit-frame-pointer`, `-pthread`, link with `-rdynamic`; `_GNU_SOURCE` only for `platform/pc` and `test/pc`, so that common code can't use Linux by accident. `test-threads` builds into its own folder with `-fsanitize=thread`.
2. The headers, then the PC files above.
3. `test/test.h`: `CHECK(condition)` prints file, line and condition when false and counts it; `test_end()` prints `RESULT: ok` or `RESULT: failed`. It uses only `platform.h`, except for how the program ends (`test/pc/end.c`: `exit`).
4. The tests, and `test/run.sh`, which runs each program with a 30 s limit and prints one line for each. It fails if one of them has no `RESULT: ok` or a non-zero exit.
5. Documents, in the same commit:
   - `doc/README.md`, `doc/internals/README.md` and `doc/internals/platform.md` (the interface, by the "Two of Hearts headers" template in `DOCUMENTATION.md`; its fragments are ` ```c fragment `).
   - `.claude/modules/kernel/platform.md` with a Code map, and its line in `design.md` "Modules".

## Tests

Each `test/platform/*.c` is a program with its own `kernel_main`, linked with everything except `kernel/main.c`.

- **thread**: 20 threads run, each with its argument and its own `thread_self`; a woken sleep returns true; without a wake, `thread_sleep(50)` returns false after at least 50 ms (upper limit generous: 1 s); a wake before the sleep isn't lost; three wakes count as one; `thread_sleep(0)` with and without a wake; `FOREVER` ends with a wake; two threads wake each other 10,000 times; 1,000 threads are created and end, one after the other.
- **lock**: 4 threads add 100,000 times each to one counter, once with `lock` and once with `irq_lock`; the total is exact.
- **queue**: the pattern the kernel will use. One thread fills a small queue under `irq_lock` and wakes the reader after unlocking; the reader gets 100,000 numbers in order, none lost.
- **memory**: alignment; the 32 MB run out with NULL and come back after `mem_free`; `mem_free(NULL)`.
- **system**: time never goes back in 100,000 readings; two sets of 32 random bytes differ.

`test/pc/misuse.c`, one run per case, chosen by the environment variable `TEST_CASE`: lock taken twice, lock released by another thread, `irq_lock` twice, sleeping, waking and allocating inside `irq_lock`. Each must end with 134 and its message. Not run by `test-threads`.

`make test` and `make test-threads` pass, five times in a row. Break one thing on purpose (remove the lock in the counter test) and see both fail, then restore it.

## Checked on Andre's Pi (2026-12-25)

GCC 14.2 with ThreadSanitizer runs and finds a race; `execv` of `/proc/self/exe` works.

## Open

- What only the Nano can show: priorities, small stacks, `irq_lock` against real interrupts (5.1).
- The three priorities are Claude's pick; `OPEN_QUESTIONS.md`.
