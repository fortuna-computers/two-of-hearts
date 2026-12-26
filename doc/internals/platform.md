# platform.h

What the kernel asks of the platform it runs on: threads, locks, time, memory and a few
other things. The kernel is common code; each folder of `platform/` implements this
header for one platform: `platform/pc` is the [emulator](emulator.md), which runs the kernel
as a Linux program, and `platform/nano` is the [board](nano.md).

```
kernel/            common code, uses only platform.h
platform/pc/       platform.h on Linux threads
platform/nano/     platform.h on FreeRTOS
```

The calls go one way, except for a few that the platform makes:
- `log_init` ([log.h](kernel-log.md)), once, before anything logs;
- `drivers_init` ([driver.h](drivers.md#drivers_init)), once, after it;
- `kernel_main` (`kernel/kernel.h`), in the first thread;
- `kernel_stop`, before a clean end, in a thread made with `thread_create`, because it waits
  for the drivers to stop;
- `kernel_crash`, for errors the kernel can't go on after, such as a memory fault.

It also gives the list of its drivers, `platform_drivers` ([Drivers](drivers.md)).

`Lock` and `IrqLock` are defined by the platform, in its `platform_types.h`.

## Functions

- [`thread_create`](#thread_create): starts a thread.
- [`thread_self`](#thread_self): the running thread.
- [`thread_sleep`](#thread_sleep): waits to be woken, with a time limit.
- [`thread_wake`](#thread_wake): wakes a thread.
- [`lock`](#lock): the ordinary lock (with `lock_init`, `unlock`).
- [`irq_lock`](#irq_lock): the lock for data shared with interrupts (with `irq_lock_init`, `irq_unlock`).
- [`time_now_us`](#time_now_us): time since the start.
- [`mem_alloc`](#mem_alloc): allocates memory (with `mem_free`).
- [`code_load`](#code_load): puts a program in memory (with `code_unload`).
- [`code_run`](#code_run): runs it until it is over.
- [`code_stop`](#code_stop): ends it from outside.
- [`code_owns_memory`](#code_owns_memory): tells whether an address is the program's.
- [`random_bytes`](#random_bytes): random numbers.
- [`console_write`](#console_write): writes where the log goes.
- [`platform_restart`](#platform_restart): starts again from zero.
- [`platform_halt`](#platform_halt): stops for good, after a crash.

## thread_create

### Synopsis

```c fragment
Thread *thread_create(const char *name, void (*run)(void *), void *arg,
                      size_t stack, int priority);
```

### Description

Starts a thread that calls `run(arg)`. The thread ends when `run` returns.

### Parameters

- `name`: for debugging. Only 15 characters are kept.
- `run`, `arg`: the function and its argument.
- `stack`: in bytes. The PC gives at least 256 KB, the Nano what is asked.
- `priority`: `PRIORITY_LOW`, `PRIORITY_NORMAL` or `PRIORITY_HIGH`. The PC ignores it;
  on the Nano, a thread runs only while none of higher priority wants to.

### Return value

The thread, or NULL if there is no memory.

### Notes

The `Thread *` is invalid once the thread has ended. Whoever may still wake it must know
that it hasn't.

## thread_self

### Synopsis

```c fragment
Thread *thread_self(void);
```

### Description

Tells which thread is running.

### Return value

The thread, or NULL in one that `thread_create` didn't make.

## thread_sleep

### Synopsis

```c fragment
bool thread_sleep(uint32_t ms);
```

### Description

Stops the running thread until another one, or an interrupt, wakes it, or until the time
runs out. A wake that came before the sleep makes it return at once; several count as one.

### Parameters

- `ms`: the limit in milliseconds. 0 only checks for a wake; `FOREVER` has no limit.

### Return value

True if woken, false if the time ran out. It never returns false before the time.

### Notes

A wake can be left over from an earlier wait. Always check again, in a loop, what you
were waiting for:

```c fragment
while (!queue_get(&item))
    thread_sleep(FOREVER);
```

## thread_wake

### Synopsis

```c fragment
void thread_wake(Thread *t);
```

### Description

Wakes `t`, or makes its next `thread_sleep` return at once. Works from any thread and from
interrupts, but not between `irq_lock` and `irq_unlock`.

### Parameters

- `t`: a thread that hasn't ended.

## lock

### Synopsis

```c fragment
void lock_init(Lock *l);
void lock(Lock *l);
void unlock(Lock *l);
```

### Description

`lock` waits until the lock is free and takes it; `unlock` releases it. `lock_init` comes
first, once.

### Parameters

- `l`: the lock.

### Notes

Not recursive, and not from interrupts. Only the thread that took it may release it.
Misuse is a kernel crash.

## irq_lock

### Synopsis

```c fragment
void irq_lock_init(IrqLock *l);
void irq_lock(IrqLock *l);
void irq_unlock(IrqLock *l);
```

### Description

Protects data that an interrupt also uses. Hold it for a few instructions on plain memory.

### Parameters

- `l`: the lock.

### Notes

Until `irq_unlock`, no other call of this header is allowed: on a board it would hang or
corrupt memory. The PC turns sleeping, waking, creating a thread, taking another lock,
allocating and freeing into a kernel crash. The Nano notices none of them.

## time_now_us

### Synopsis

```c fragment
uint64_t time_now_us(void);
```

### Description

Reads a clock that never goes back.

### Return value

Microseconds since the start.

## mem_alloc

### Synopsis

```c fragment
void *mem_alloc(size_t size);
void mem_free(void *p);
```

### Description

`mem_alloc` gives a block of memory with undefined contents; `mem_free` returns it.

### Parameters

- `size`: in bytes.
- `p`: a block from `mem_alloc`, or NULL, which does nothing.

### Return value

The block, aligned to 16 bytes, or NULL when there isn't enough.

### Notes

The PC stops at 32 MB, what the Nano has. The threads' stacks count, with the size that was
asked for, and so do the code and variables of the loaded programs. On the Nano the stacks and
the kernel itself are in the same 32 MB.

## code_load

Programs exist only on the PC so far: the Nano doesn't have these five calls yet.

### Synopsis

```c fragment
CodeStatus code_load(const char *name, const void *file, size_t size,
                     Code **code);
void code_unload(Code *code);
```

### Description

`code_load` makes a program ready to run from its file, which is whole in memory and may be
freed afterwards. Each load is a separate copy, with its own variables. `code_unload` frees it.

### Parameters

- `name`: for debugging.
- `file`, `size`: the program's file.
- `code`: receives the program. Unchanged if it can't be loaded.

### Return value

- `CODE_OK`
- `CODE_NOT_A_PROGRAM`: anything else than a whole file made for Two of Hearts, also a Linux
  program or library.
- `CODE_OTHER_PLATFORM`: a program for another processor.
- `CODE_NO_MEMORY`: its code and variables don't fit.

`CODE_REFUSED` is never its answer, only that of [`program_start`](kernel-programs.md).

### Notes

`code_unload` only when no thread is running it.

## code_run

### Synopsis

```c fragment
typedef long GateHandler(void *context, long number, const long args[6]);

void code_run(Code *code, GateHandler *handler, void *context, CodeEnd *end);
```

### Description

Runs the program in the current thread, and returns when it is over: it finished, crashed or
was stopped. The thread goes on as before, and can run a program again.

A program has only one way into the kernel, the **gate**: a function that it receives when it
starts, called with a number and six values. Each call through it runs `handler`, in the same
thread, whose result goes back to the program.

### Parameters

- `code`: the program. Run again without loading it again, its variables keep their values.
- `handler`, `context`: who answers its calls, and the first argument for it.
- `end`: how it ended. `reason` is one of:
  - `CODE_FINISHED`: `result` is what its `main` returned.
  - `CODE_CRASHED`: `what` says what it did, such as `write to 0x8`, and `where` the function
    and line, such as `crash, hello.c:5`.
  - `CODE_STOPPED`: by `code_stop`.

### Notes

Only in a thread that `thread_create` made, and not from a handler.

A fault inside the handler is the kernel's, so it is a kernel crash. The handler uses the
program's stack: if it runs out there, that is a kernel crash too.

## code_stop

### Synopsis

```c fragment
void code_stop(Thread *t);
```

### Description

Ends the program that `t` is running, even one stuck in a loop: its `code_run` returns with
`CODE_STOPPED`. It doesn't wait for that. If `t` isn't in `code_run`, its next one returns at
once.

If the program is inside a call to the kernel, `t` is woken, as with `thread_wake`, and the
call ends first. So a stop never leaves a lock taken.

### Parameters

- `t`: a thread that hasn't ended. It may be the current one.

### Notes

Several stops count as one. A program that crashed before the stop arrived still ends as
`CODE_CRASHED`.

## code_owns_memory

### Synopsis

```c fragment
bool code_owns_memory(const void *p, size_t size, bool write);
```

### Description

Tells whether all these bytes belong to the program that this thread is running: its variables,
its code and constants, or its stack. For a handler, before it uses an address that the program
gave.

### Parameters

- `p`, `size`: the bytes. Any values are safe.
- `write`: whether they will be written. Code and constants are then refused.

### Return value

True if they all do, and always for size 0.

### Notes

Outside `code_run` it is a kernel crash.

## random_bytes

### Synopsis

```c fragment
void random_bytes(void *buf, size_t size);
```

### Description

Fills a buffer with random bytes.

### Parameters

- `buf`, `size`: the buffer and its size in bytes.

## console_write

### Synopsis

```c fragment
void console_write(const char *text, size_t size);
```

### Description

Writes to the terminal on the PC, and to the Type-C cable on the Nano. It takes no lock and allocates nothing, so it also works
after a crash.

### Parameters

- `text`, `size`: the bytes to write.

## platform_restart

### Synopsis

```c fragment
_Noreturn void platform_restart(void);
```

### Description

Restarts the computer. The kernel's own code calls `kernel_restart`, which logs it first.
The PC runs the emulator's program again, with the same options and
process number.

### Notes

On the PC, every file the emulator opens needs `O_CLOEXEC`, or it stays open after the
restart.

## platform_halt

### Synopsis

```c fragment
_Noreturn void platform_halt(void);
```

### Description

Stops everything. The PC prints the thread and the functions that led here, then ends the
emulator with `abort`: a shell sees status 134, and `gdb` stops there. The Nano prints
the same, and the registers after a fault, then stops both cores until a reset: see
[Nano](nano.md#crashes).

## Tests

`test/platform/` uses only this header, so every platform runs the same tests: see
[Emulator](emulator.md#tests) and [Nano](nano.md#tests).
