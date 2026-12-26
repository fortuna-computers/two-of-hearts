# 4.2a Platform calls for looking inside the kernel

**Goal:** the platform interface can read the console, list the threads, describe the memory, check an address and freeze the other threads. On the PC and on the Nano. Kshell (4.2d on) is their first user. After 4.1a.

**Decisions:** DECISIONS "Kshell: how it is built (4.2)".

## Interface (`kernel/platform.h`)

```c
/* The bytes that have arrived on the console, at most size. Never waits: 0 if none. One thread
 * at a time. Works after a crash too. */
size_t console_read(char *buf, size_t size);

#define CPU_TIME_UNKNOWN UINT64_MAX
typedef struct {
    const Thread *thread; /* NULL: not made by thread_create. Only to compare */
    char name[16];
    int priority;         /* PRIORITY_..., or 0 if thread is NULL */
    uint64_t cpu_us;      /* processor time since it started, or CPU_TIME_UNKNOWN */
    size_t stack, stack_used; /* bytes; the most it has ever used. 0, 0: unknown */
} ThreadInfo;
/* Fills at most size entries and returns how many threads there are. */
size_t threads_list(ThreadInfo *list, size_t size);

typedef struct { size_t total, free, largest; } MemInfo; /* largest: the largest free piece */
void mem_info(MemInfo *info);

/* Can all these bytes be read (or written) without a fault and without side effects? True for
 * size 0. An answer for now: another thread may free the memory. */
bool mem_accessible(const void *p, size_t size, bool write);

/* After a crash: stops every other thread for good, wherever it is; its locks stay taken. */
void threads_freeze(void);
```

`threads_list`, `mem_info` and `mem_accessible` work after `threads_freeze` too, and then take no lock and allocate nothing.

## PC
- `console_read`: `read` on standard input, only if `poll` says there is something. End of file or an error: 0. On its first call, if the input is a terminal and we are in its foreground (`tcgetpgrp`), it turns `ICANON` and `ECHO` off; `ISIG` stays, so Ctrl-C still stops the emulator. The terminal is put back at the end, in every way out: `exit`, `abort` in `platform_halt` and `window.c`, and before the `execve` of `platform_restart`. `tcsetattr` is safe in a signal handler.
- `threads_list`: `thread.c` gets a list of its `Thread`s with a mutex, which isn't taken once `frozen`. Processor time from `pthread_getcpuclockid`. The stack: `start()` fills what is free of it with 0xa5 (leave 1 KB below its own frame, and don't touch the guard page), because glibc reuses old stacks; `stack_used` counts from the first byte that isn't 0xa5. `stack` is the real size (at least `MIN_STACK`), not the one asked for. The filling and the scan need `no_sanitize("thread")`.
- `mem_info`: total `MEMORY_LIMIT`; `largest` is `free`, since Linux has no fragmentation to show.
- `mem_accessible`: read, one byte of each page with `process_vm_readv` on our own process, which fails instead of faulting. Write: `/proc/self/maps`, with `open` and `read` into a static buffer (no `fopen`); it needs a lock of its own while the kernel is alive.
- `threads_freeze`: exists in `platform/pc/thread.c`; move its declaration from `pc.h`.

## Nano
- `console_read`: the receive FIFO of UART0, as `read_line` in `test/nano/runner.c`. (With the serial driver, 5.3, its interrupt empties the FIFO: open, 3.3.)
- `threads_list`: alive, `uxTaskGetSystemState`, with IDF's own tasks (`CONFIG_FREERTOS_USE_TRACE_FACILITY` and `CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS` with `esp_timer`, in `sdkconfig.defaults`). `stack` is known only for ours; for the others 0, 0. After the freeze, a list of our own `Thread`s, with the 0xa5 counted by hand and `CPU_TIME_UNKNOWN`, since FreeRTOS's functions take its lock.
- `mem_info`: `heap_caps_get_info(MALLOC_CAP_SPIRAM)`. To check in IDF's source: that after the freeze its lock can be taken again by the core that held it. If not, say so in the commit and give zeros then.
- `mem_accessible`: ranges, not a trial: internal RAM, PSRAM and mapped flash (`esp_memory_utils.h`), the last only to read. Registers are refused: reading one can change it.
- `threads_freeze`: stalls the other core, masks this core's interrupts for good, and turns off the interrupts' watchdog (`esp_panic_handler_disable_timg_wdts`, now in `platform_halt`), or it would restart the board.
- `platform/nano/code.c`: so that code which mentions programs links before 5.1c. `code_load` returns `CODE_NOT_A_PROGRAM` with a comment; the others are kernel crashes, except `code_stop`, which nobody can reach. Leave out what already links without it.

## `kernel_crash`
It calls `threads_freeze()` right after taking `taken`, before `log_crash`. The loop of the second thread stays for the moment before it is frozen. This settles "Two crashes at once on the Nano" (OPEN_QUESTIONS): remove that entry.

## Steps
1. The header and the PC. 2. The Nano. 3. `kernel_crash`. 4. Code map of `modules/kernel/platform.md`.

## Tests
- `test/platform/inside.c`, also on the board (`tests.txt`): a new thread is in the list with its name and priority and gone after it ends; one that calculates for 100 ms has at least 50 ms more processor time; one that uses 8 KB of a 32 KB stack shows between 8 KB and 8 KB plus the C library's use (compare with one that uses nothing); a list with room for 1 still returns the full count. `mem_info` before and after 1 MB. `mem_accessible`: a variable, a constant (not to write), NULL, freed address space at the top, a range that starts well and ends badly, size 0.
- `test/pc/console.c`: standard input is a pipe: nothing, some bytes, more than `size`, closed. With a terminal (`posix_openpt`): it leaves line mode on the first call and is as before at the end, also after a crash.
- `crashes.sh`: `two-at-once` still gives one CRASH line. On the board, a new case `crash:two`: the first thread crashes by call and, while it prints, one of higher priority faults; the first report must be whole. Make sure that it fails without step 3.
- `make test`, `make test-threads`, `make test-memory`; `make nano-test TESTS="inside crash thread memory"`.

## Documentation
`doc/internals/platform.md`: the six calls. `nano.md`: `crash:two` needs no text; the refusal of registers does.

## Open
Nothing.
