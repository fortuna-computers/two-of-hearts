# platform.h

What the kernel asks of the platform it runs on: threads, locks, time, memory and a few
other things. The kernel is common code; each folder of `platform/` implements this
header for one platform: `platform/pc` is the [emulator](emulator.md), which runs the kernel
as a Linux program, and `platform/nano` is the [board](nano.md).

```
kernel/            common code, uses only platform.h
platform/pc/       platform.h on Linux threads
platform/nano/     platform.h on FreeRTOS
platform/shared/   code for the drivers of more than one platform (drivers.md)
```

The calls go one way, except for a few that the platform makes:
- `log_init` ([log.h](kernel-log.md)), once, before anything logs;
- `drivers_init` ([driver.h](drivers.md#drivers_init)), once, after it;
- `kernel_main` (`kernel/kernel.h`), in the first thread;
- `kernel_stop`, before a clean end, in a thread made with `thread_create`, because it waits
  for the drivers to stop;
- `kernel_crash`, for errors the kernel can't go on after, such as a memory fault;
- `kshell_crashed`, and before it `kshell_show_crash` where it waits for a key, in `platform_halt`, with the other
  threads frozen;
- `kshell_ask`, when the user asks for [kshell](kernel-kshell.md), also from an interrupt.

It also gives the list of its drivers, `platform_drivers` ([Drivers](drivers.md)).

`Lock` and `IrqLock` are defined by the platform, in its `platform_types.h`. How much memory the
kernel may use is in its [`platform_limits.h`](#platform_limitsh).

## Functions

- [`thread_create`](#thread_create): starts a thread.
- [`thread_set_priority`](#thread_set_priority): changes how important a thread is.
- [`thread_self`](#thread_self): the running thread.
- [`thread_own_name`](#thread_own_name): its name.
- [`thread_sleep`](#thread_sleep): waits to be woken, with a time limit.
- [`thread_wake`](#thread_wake): wakes a thread.
- [`lock`](#lock): the ordinary lock (with `lock_init`, `unlock`).
- [`irq_lock`](#irq_lock): the lock for data shared with interrupts (with `irq_lock_init`, `irq_unlock`).
- [`time_now_us`](#time_now_us): time since the start.
- [`mem_alloc`](#mem_alloc): allocates memory (with `mem_free`).
- [`mem_alloc_area`](#mem_alloc_area): the same, for memory that a program will be given.
- [`code_load`](#code_load): puts a program and its libraries in memory (with `code_unload`).
- [`code_needs`](#code_needs): tells which libraries a file needs.
- [`code_check`](#code_check): tells whether a file is a program or a library.
- [`code_run`](#code_run): runs it until it is over.
- [`code_thread_create`](#code_thread_create): starts a further thread of it.
- [`code_stop`](#code_stop): ends it from outside.
- [`code_pause`](#code_pause): pauses it (with `code_resume`).
- [`code_set_interrupt`](#code_set_interrupt): gives the function of the program that can interrupt it.
- [`code_interrupt`](#code_interrupt): runs that function now.
- [`code_interrupt_waits`](#code_interrupt_waits): tells whether it will run when this call ends.
- [`code_owns_memory`](#code_owns_memory): tells whether an address is the program's.
- [`code_context`](#code_context): tells which program this thread is in.
- [`code_stack_has`](#code_stack_has): tells whether an address was in its stack.
- [`code_add_memory`](#code_add_memory): gives a program more memory (with `code_remove_memory`).
- [`code_memory`](#code_memory): tells how much memory a program takes.
- [`random_bytes`](#random_bytes): random numbers.
- [`console_write`](#console_write): writes where the log goes.
- [`console_send`](#console_send): the same, but sleeps while the port is busy.
- [`console_read`](#console_read): reads what was typed there.
- [`link_read`](#link_read): reads what came over the PC link.
- [`link_write`](#link_write): writes only there.
- [`platform_rom_read`](#platform_rom_read): reads the image of `/rom`.
- [`platform_restart`](#platform_restart): starts again from zero.
- [`platform_power_off`](#platform_power_off): the end, once all is saved.
- [`platform_start_is_empty`](#the-kernels-tests): tells whether this is an empty start.
- [`platform_build`, `test_memory_alloc`, `test_load`](#the-kernels-tests): for the kernel's tests.
- [`platform_halt`](#platform_halt): stops for good, after a crash.
- [`threads_list`](#threads_list): describes the threads (with `thread_info`, only one).
- [`mem_info`](#mem_info): tells how much memory is free.
- [`mem_free_size`](#mem_free_size): only the free bytes, quickly.
- [`mem_accessible`](#mem_accessible): tells whether an address can be used.
- [`thread_position`](#thread_position): tells where in its code a program is.
- [`threads_freeze`](#threads_freeze): stops the other threads, after a crash or when kshell ends the OS.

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
- `priority`: for the kernel's threads `PRIORITY_LOW`, `PRIORITY_NORMAL` or `PRIORITY_HIGH`. Those of programs
  have `PRIORITY_PROGRAM_LOW`, `PRIORITY_PROGRAM_NORMAL` or `PRIORITY_PROGRAM_HIGH`, all three below the kernel's.
  The PC only keeps it, for [`threads_list`](#threads_list); on the Nano, a thread runs only while none of higher
  priority wants to.

### Return value

The thread, or NULL if there is no memory.

### Notes

The `Thread *` is invalid once the thread has ended. Whoever may still wake it must know
that it hasn't.

## thread_set_priority

### Synopsis

```c fragment
void thread_set_priority(Thread *t, int priority);
```

### Description

Gives a thread another priority, at once.

### Parameters

- `t`: a thread that hasn't ended.
- `priority`: as in [`thread_create`](#thread_create).

### Notes

On the Nano, a thread that holds a [lock](#lock) which a more important one waits for has the priority of that one
until it unlocks, also if this function gives it a lower one meanwhile.

## thread_self

### Synopsis

```c fragment
Thread *thread_self(void);
```

### Description

Tells which thread is running.

### Return value

The thread, or NULL in one that `thread_create` didn't make.

## thread_own_name

### Synopsis

```c fragment
const char *thread_own_name(void);
```

### Description

Tells the name of the running thread, also of one that `thread_create` didn't make. Works in a kernel crash too.

### Return value

The name, or `"?"` if it has none. It is the thread's own: don't change it, or keep it after the thread ends.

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

## mem_alloc_area

### Synopsis

```c fragment
void *mem_alloc_area(size_t *size);
```

### Description

As [`mem_alloc`](#mem_alloc), but the memory can be given to a program with [`code_add_memory`](#code_add_memory).
`mem_free` returns it.

### Parameters

- `size`: in bytes. Receives how much it really takes. Unchanged after NULL.

### Return value

The block, or NULL when there isn't enough.

### Notes

On the Nano, with [memory protection](nano.md#memory-protection), the processor can only open to a program a power of
two that begins at a multiple of itself. So the size is rounded up, to at least 128 bytes and less than twice what was
asked for otherwise, and a large one may not fit though there is that much free. Elsewhere it is the same as
`mem_alloc`.

## code_load

How each platform does this and the next calls is in [Emulator](emulator.md#programs) and
[Nano](nano.md#programs).

### Synopsis

```c fragment
#define CODE_FILES_MOST 17 /* the program and 16 libraries */

typedef struct {
    const char *name;
    const char *path;
    const void *content;
    size_t size;
} CodeFile;

CodeStatus code_load(const CodeFile *files, size_t count, Code **code);
void code_unload(Code *code);
```

### Description

`code_load` makes a program ready to run from its file and those of its [libraries](#libraries), which are
whole in memory and may be freed afterwards. Each load is a separate copy, also of the libraries, with its own
variables. `code_unload` frees it all.

### Parameters

- `files`: the program first, then all the libraries that it and they need, each once. Each library comes
  before those that need it: that is the order in which they start.
  - `name`: of a library, as others name it, such as `core.1`. Of the program, for the log.
  - `path`: of a library, a second name by which others may name it, or NULL.
  - `content`, `size`: the whole file.
- `count`: how many files, 1 to `CODE_FILES_MOST`. Anything else is a kernel crash.
- `code`: receives the program. Unchanged if it can't be loaded.

### Return value

- `CODE_OK`
- `CODE_NOT_A_PROGRAM`: the first file is anything else than a whole program made for Two of Hearts, such as a
  Linux program or a library.
- `CODE_OTHER_PLATFORM`: a program for another processor.
- `CODE_NO_MEMORY`: the code and variables don't fit, or on the Nano the stack for its calls.
- `CODE_NO_LIBRARY`: something is missing, and the log says what and who needs it:
  - a function or variable that none of the libraries of a file has;
  - a library that a file names and isn't in `files`;
  - a library that is damaged, for another processor, or isn't a library.

`CODE_REFUSED` and `CODE_TOO_MANY_ARGS` are never its answers, only those of
[`process_start_file`](process.md#process_start_file).

### Notes

- `code_unload` only when no thread is in it.
- Both platforms use the same loader, `platform/shared/load.c`. It copies the segments and corrects the addresses in the
  variables; nothing in the files is believed before it is checked. The platform gives the memory, and protects it afterwards.
- The program's first function is the one that it exports as `program_entry`.
- Constructors (functions that a compiler marks to run before `main`) aren't run.
- The kernel finds the libraries: [process.h](process.md#libraries).

## code_needs

### Synopsis

```c fragment
const char *code_needs(const void *file, size_t size, size_t index);
```

### Description

Tells which libraries a program or library names, one at a time, in the file's order. Those that they need in
turn aren't included.

### Parameters

- `file`, `size`: the whole file. Any content is safe.
- `index`: from 0.

### Return value

The name, which is inside the file. NULL: there are no more, or the file is damaged, which
[`code_check`](#code_check) tells apart.

## code_check

### Synopsis

```c fragment
typedef enum { CODE_PROGRAM, CODE_LIBRARY } CodeKind;
CodeStatus code_check(const void *file, size_t size, CodeKind kind);
```

### Description

Tells whether a file is a program, or a library, of Two of Hearts, before it is loaded. It looks at the mark, the
processor and the table of segments, so `code_load` may still refuse it.

### Parameters

- `file`, `size`: the whole file. Any content is safe.
- `kind`: what it should be.

### Return value

- `CODE_OK`
- `CODE_NOT_A_PROGRAM`: it isn't of this kind, or it is damaged.
- `CODE_OTHER_PLATFORM`: it is for another processor.

## Libraries

A library is a file with functions and variables for programs, which each program loads with it. This is what the
loader wants of the files, for whoever writes a linker.

Programs and libraries are ELF files of the type `ET_DYN`, for the platform's processor. Each has:

- **The mark**: a note (`PT_NOTE`) with the name `TwoOfHearts` and no content. Its type is 1 in a program and 2 in a
  library.
- **`DT_NEEDED`**: the name of each library that it uses, in the order in which they are searched.
- **`DT_SONAME`**, only in a library: its own name, such as `core.1`. The linker copies it to `DT_NEEDED` of those
  that use the library; the loader doesn't read it.
- **`DT_HASH`, `DT_SYMTAB`, `DT_STRTAB`**: the table of symbols. GNU's own table (`DT_GNU_HASH`) isn't read, so
  GCC needs `-Wl,--hash-style=sysv`.
- **`DT_RELA`, `DT_JMPREL`**, with their sizes: the corrections of addresses. They may be only in variables:

| | `RELATIVE` | plain address | `GLOB_DAT` | `JUMP_SLOT` |
|---|---|---|---|---|
| RISC-V, 32 bits | 3 | 1 | 1 | 5 |
| x86-64 | 8 | 1 | 6 | 7 |
| AArch64 | 1027 | 257 | 1025 | 1026 |

`RELATIVE` is the file's own place in memory, and the others the address of a symbol. The plain address is
`R_RISCV_32`, `R_X86_64_64` or `R_AARCH64_ABS64`, and RISC-V uses it for `GLOB_DAT` too. It and `RELATIVE` add the
number of the correction. Any other type is refused, with its number in the log.

A name that a file uses is looked up:

1. in the file itself;
2. in the libraries that it names, in their order. Not in those that they need in turn, and never in the program:
   a program can have a function with the name of a library's, and each uses its own.

Only global and weak symbols with default visibility are found. One that isn't there is an error
(`CODE_NO_LIBRARY`), or 0 if the file marks its use as weak.

**The start.** A library may export `int library_entry(Gate *, const void *start)`. It gets the same as the program's
`program_entry`: the way into the kernel, and how the program was started. The loader lists these functions, in the
order of the files and with NULL at the end, and puts the list's address in the variable `library_entries` that the
program exports. The code that is linked into each program calls them before `main` (`library/c/start.c`), so they
run as the program, and a crash there is the program's. Further threads don't call them. Their result isn't used.

**In memory** the program comes first and then each library, whole, all in one piece. On the Nano a program can write
to its libraries' code; in the emulator that is a crash ([Nano](nano.md#memory-protection)).

## code_run

### Synopsis

```c fragment
typedef long GateHandler(void *context, long number, const long args[6]);

typedef struct {
    GateHandler *handler;
    void *context;
    size_t start_size;
    void (*write_start)(void *context, void *to);
    void (*run)(void *);
    void *data;
} CodeRun;

void code_run(Code *code, const CodeRun *run, CodeEnd *end);
```

### Description

Runs the program in the current thread, and returns when it is over: it finished, crashed or
was stopped. The thread goes on as before, and can run a program again.

Several threads can be in one program at the same time. The first is made by `thread_create`, the further ones by
[`code_thread_create`](#code_thread_create). Each has its own `code_run`, which ends only for that thread, however
it ends: the others go on, also after the first one is over. [`code_stop`](#code_stop) and
[`code_pause`](#code_pause) are for one thread too.

A program has only one way into the kernel, the **gate**: a function that it receives when it
starts, called with a number and six values. Each call through it runs `handler`, in the same
thread, whose result goes back to the program.

The program can also find something in its memory when it starts, at the top of its stack. Its first
function, `program_entry`, gets the gate and the address of that:

```c fragment
int program_entry(Gate *gate, const void *start);
```

What is there is up to the caller. The kernel's is a
[`ProcessStart`](process.md#what-a-program-finds-when-it-starts).

### Parameters

- `code`: the program. Run again without loading it again, its variables keep their values.
- `run`: how to run it. It must stay until `code_run` returns.
  - `handler`, `context`: who answers its calls, and the first argument for it and for
    `write_start`.
  - `start_size`: how many bytes the program finds at the top of its stack. With 0, it gets NULL, and
    `write_start` isn't called.
  - `write_start`: called once, before the program starts, to fill them in. They stay at this address,
    which is a multiple of 16, and are the program's: it may change them. It isn't called if a stop
    came first. It may use only about 500 bytes of stack.
  - `run`, `data`: what this thread runs, a function of the program that is called as `run(data)`. Then
    `start_size` and `write_start` aren't used. With NULL, the thread runs the program's first function.
- `end`: how it ended. `reason` is one of:
  - `CODE_FINISHED`: `result` is what its `main` returned, and 0 with `run`.
  - `CODE_CRASHED`: `what` says what it did, such as `write to 0x8`, or `bad function 0x8` if `run` isn't in the
    program's code, and then nothing ran; and `where` the function
    and line, such as `crash, hello.c:5`. The Nano gives a position, such as `position 0x15e`
    ([Nano](nano.md#a-program-that-crashes)). In a library, its name follows: `add, numbers.c:12 of numbers.1`, or
    `position 0x15e of numbers.1`.
  - `CODE_STOPPED`: by `code_stop`.

### Notes

Only in a thread that `thread_create` or `code_thread_create` made, and not from a handler. Two threads made by
`thread_create` in the same `Code` at once are a kernel crash on the Nano.

The bytes at the start come out of the thread's stack. On the Nano, too many for it are a kernel crash.

A fault inside the handler is the kernel's, so it is a kernel crash. So is a stack that runs out
there: on the PC the handler uses the program's stack, on the Nano another one, of 16 KB, that only the
calls of this thread use.

## code_thread_create

### Synopsis

```c fragment
Thread *code_thread_create(Code *code, const char *name, void (*run)(void *), void *arg, void *memory,
                           size_t stack, int priority);
```

### Description

As [`thread_create`](#thread_create), for each thread of a program but the first. All that the program's thread needs
is taken here, so `code_run` can't fail later for lack of memory.

### Parameters

- `code`: from [`code_load`](#code_load), of a program that hasn't ended.
- `run`, `arg`: a function of the kernel, and its argument. It must call [`code_run`](#code_run) with this `code`,
  once.
- `memory`: where the stack is, memory that the program can write already, or NULL for new memory. It has `stack` bytes,
  at least 4 KB, and both are multiples of 16. What it had is lost. It stays the program's, and isn't freed. The PC
  doesn't use it, and always takes new memory: there the kernel's functions are on the same stack, and need more than a
  program gives.
- `stack`: what the program gets, in bytes. The PC gives at least 256 KB. On the Nano `run` itself doesn't use it, but
  has 20 KB of its own; with memory protection it is rounded up to a power of two.
- `name`, `priority`: as in `thread_create`.

### Return value

The thread, or NULL if there is no memory, or the program has too many: 64 on the PC, with the first. On the Nano
with memory protection each takes one of the 8 places of [`code_add_memory`](#code_add_memory), unless it has `memory`.

### Notes

The program's other threads can use this stack until this thread's `code_run` returns. Its memory stays until the
thread ends: `run` can wait there for calls of other threads that still use an address in it. Given memory isn't used
any more once `code_run` has returned.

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

## code_pause

### Synopsis

```c fragment
void code_pause(Thread *t);
void code_resume(Thread *t);
```

### Description

`code_pause` stops the program that `t` is running, even one stuck in a loop, until
`code_resume`. When it returns, none of the program's instructions is running. If `t` isn't in
`code_run`, its next program waits before its first instruction.

If the program is inside a call to the kernel, `code_pause` returns at once. The call goes on,
and the program stops when the call ends. So a paused program never holds a lock of the kernel.

### Parameters

- `t`: a thread that hasn't ended, and not the current one.

### Notes

Several pauses count as one, and one `code_resume` ends them. `code_stop` also ends a paused
program.

The time goes on: a sleep that ends during the pause is over when the program continues.

## code_set_interrupt

### Synopsis

```c fragment
Error code_set_interrupt(void (*function)(void));
```

### Description

Gives the function of the program that [`code_interrupt`](#code_interrupt) runs in this thread. Each thread has its
own, and a new [`code_run`](#code_run) begins without one.

It also says that a function that was running is over. A program can leave the function by `longjmp`, which the
platform can't see: until this is called again, the thread isn't interrupted. What was asked meanwhile then runs the
new function, at the end of the call. The function may also call this and then return as usual.

### Parameters

- `function`: a function of the program. It gets nothing. The platform doesn't check the address: a wrong one crashes
  the program when it runs. NULL: nothing interrupts any more, and what was asked is forgotten.

### Return value

`OK`, or `ERROR_NOT_SUPPORTED`: on the Nano, in a kernel [without memory protection](nano.md#memory-protection).

### Notes

Only from a handler, in the thread that runs the program. Elsewhere it is a kernel crash.

## code_interrupt

### Synopsis

```c fragment
bool code_interrupt(Thread *t);
```

### Description

Asks `t` to run its function, and doesn't wait for it. When it runs depends on what the program is doing:

- Its own instructions are running: at once, even in the middle of a calculation, which then goes on with nothing
  changed.
- It is in a call to the kernel: when the call ends, before the program goes on. `t` is woken, as with `thread_wake`,
  so that a call that waits can end early ([`code_interrupt_waits`](#code_interrupt_waits)).
- It is paused: after [`code_resume`](#code_pause).
- The function itself is running: once more after it returns, however many times it was asked. It never runs inside
  itself.

The function can call the kernel, and be paused, stopped or crash, as any other part of the program. It uses the
stack of the thread. If there is no room for it, the program ends as `CODE_CRASHED`, with `stack overflow`.

### Parameters

- `t`: a thread that hasn't ended. It may be the current one.

### Return value

True: the function isn't running, and will run as soon as it can. False: it is running, or there is none, which is
always so on the Nano without memory protection.

### Notes

On the Nano the function counts as running from the moment that this call prepares it, even if `t` gets its turn only
later ([Interrupting a program](nano.md#interrupting-a-program)). So a second request before that makes it run twice,
and on the PC once. There too, this called on core 1 is a kernel crash.

## code_interrupt_waits

### Synopsis

```c fragment
bool code_interrupt_waits(void);
```

### Description

For a handler that waits: tells whether the program's function will run as soon as this call ends. Then the call
should end. It is false in the calls that the function itself makes.

## code_owns_memory

### Synopsis

```c fragment
bool code_owns_memory(const void *p, size_t size, bool write);
```

### Description

Tells whether all these bytes belong to the program that this thread is running: its variables,
its code and constants, those of its libraries, the stack of one of its threads, or one piece of what
[`code_add_memory`](#code_add_memory) gave it. For a handler, before it uses an address that the program gave.
A stack counts while its thread is in `code_run`.

### Parameters

- `p`, `size`: the bytes. Any values are safe.
- `write`: whether they will be written. Code and constants are then refused, and so is what was given only to read.

### Return value

True if they all do, and always for size 0.

### Notes

Outside `code_run` it is a kernel crash.

## code_context

### Synopsis

```c fragment
void *code_context(void);
```

### Description

Gives the `context` of the [`CodeRun`](#code_run) with which this thread is in `code_run`. So a function that is called
deep inside a program's call finds out whose call it is.

### Return value

NULL if the thread isn't in `code_run`.

## code_stack_has

### Synopsis

```c fragment
bool code_stack_has(const void *p);
```

### Description

Tells whether this address is in the stack that the program had in this thread, after `code_run` has returned. With it a
thread waits, before it ends, for [calls of other threads](process.md#threads) that still use an address there.

Until the thread ends, such a call may write there: `code_run` leaves room between the program's part of the stack and
the kernel's functions that run afterwards, 16 KB on the PC and 3 KB in the first thread on the Nano. So this wait must not
call much.

### Notes

Only in the thread that was in `code_run`. False if the program never began, and for a stack in
[memory that the program gave](#code_thread_create), which doesn't go away with the thread.

## code_add_memory

### Synopsis

```c fragment
Error code_add_memory(Code *code, void *start, size_t size, bool write);
void code_remove_memory(Code *code, void *start);
```

### Description

`code_add_memory` lets a program use memory that isn't its own, such as a mapped block, until `code_remove_memory`.
All its threads can. It is for [`code_owns_memory`](#code_owns_memory), for the checks of `make test-memory`, and on
the Nano for the processor. Whose memory it is doesn't change: `code_unload` forgets it, but frees nothing.

### Parameters

- `code`: from [`code_load`](#code_load), of a program that hasn't ended.
- `start`: from [`mem_alloc_area`](#mem_alloc_area).
- `size`: how much of it, at most what was asked for there.
- `write`: whether the program may write there too. It can never run it.

### Return value

- `OK`
- `ERROR_NO_MEMORY`: also, with memory protection, if the program has 8 already, counting the stacks of its further
  threads, or if `start` isn't as
  `mem_alloc_area` gives it.

### Notes

The same `start` twice counts twice, and needs as many removals. With two sizes, the program has the larger one until the
last removal: a [picture of the screen](screen.md#devscreenpixels0) keeps its address when its size changes. If one of the times had
`write`, the program may write until the last removal.

With memory protection the program can reach what was rounded up too, though `code_owns_memory` refuses it.

Removing what wasn't given is a kernel crash.

## code_memory

### Synopsis

```c fragment
size_t code_memory(const Code *code);
```

### Description

The bytes that a loaded program takes: its code and variables, and on the Nano also the 16 KB of the stack for its
first thread's calls to the kernel. The stacks of its threads aren't counted, nor what each further one takes.

### Parameters

- `code`: from [`code_load`](#code_load).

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

On the PC the user of the [link](emulator.md#the-link) gets the same bytes. If that one doesn't
read, a call may take a second, once.

### Parameters

- `text`, `size`: the bytes to write.

## console_send

### Synopsis

```c fragment
void console_send(const char *text, size_t size);
```

### Description

Writes the same as `console_write`, but on the Nano the thread sleeps while the bytes go out, so that
others can run. The [log](kernel-log.md) uses it.

### Parameters

- `text`, `size`: the bytes to write.

### Notes

It may sleep, so never call it from an interrupt or with an `IrqLock`. Only one thread at a time,
counting those in [`link_write`](#link_write). As there, the next [`thread_sleep`](#thread_sleep) may return
at once without a wake.

## console_read

### Synopsis

```c fragment
size_t console_read(char *buf, size_t size);
```

### Description

Reads the bytes that have arrived from the terminal on the PC, or from the Type-C cable on the
Nano. It never waits, and also works after a crash. On the PC, when the terminal has none, it
reads those of the [link](emulator.md#the-link).

### Parameters

- `buf`, `size`: where they go, and the most it may read.

### Return value

How many bytes it read. 0 if there are none, and on the PC also at the end of the input.

### Notes

Only one thread at a time.

On the PC, the first call changes the terminal: each key arrives at once, without Enter, and
isn't shown. Ctrl-C still stops the emulator, but Ctrl-S and Ctrl-Q are only keys. The terminal is as before when the emulator ends,
also after a crash. In the background nothing is read from it. After a crash it also answers
Ctrl-C, and ends the emulator when the link's user leaves and nobody else is there
([Crashes](emulator.md#crashes)).

The Nano keeps at most 4 KB that nobody has read, and 128 bytes after a crash. What doesn't fit is lost
([The PC link](nano.md#the-pc-link)).

## link_read

### Synopsis

```c fragment
size_t link_read(void *buf, size_t size);
```

### Description

Reads the bytes that have arrived over the PC link: the Type-C cable on the Nano, the
[socket](emulator.md#the-link) in the emulator. It never waits, and also works after a crash.

### Parameters

- `buf`, `size`: where they go, and the most it may read.

### Return value

How many bytes it read. 0 if there are none, or nobody is there.

### Notes

Only one thread at a time, and never while another one is in `console_read`: both take from the
same bytes.

## link_write

### Synopsis

```c fragment
void link_write(const void *bytes, size_t size);
```

### Description

Writes to the PC link only: in the emulator nothing shows in the terminal. On the Nano the bytes go
to the same cable as those of `console_write`, but the thread sleeps while they go out
([The PC link](nano.md#the-pc-link)). It also works after a crash.

### Parameters

- `bytes`, `size`: what to write.

### Notes

All of it is sent, or nothing if nobody is there. If the user leaves meanwhile, or doesn't read
for a second, the rest is lost.

The caller must keep the log out meanwhile, or a line may come in the middle.

It may sleep, so never call it from an interrupt or with an `IrqLock`. Only one thread at a time,
counting those in [`console_send`](#console_send). A wake that comes meanwhile isn't lost, but the next [`thread_sleep`](#thread_sleep) may return at once
without one.

## platform_rom_read

### Synopsis

```c fragment
Error platform_rom_read(size_t offset, void *to, size_t size);
```

### Description

Copies bytes of the [image of `/rom`](rom.md#the-image). From threads only, and many may call
it at once.

### Parameters

- `offset`: where they start in the image.
- `to`: receives them.
- `size`: how many.

### Return value

- `OK`
- `ERROR_GONE`: there is no image, or on the Nano no partition for it.
- `ERROR_BAD_REQUEST`: some are past its end, or on the Nano past the end of its partition.
  Nothing is copied.
- `ERROR_NO_ANSWER`: reading failed.

### Notes

The image never changes while the kernel runs.

## The kernel's tests

```c fragment
bool platform_start_is_empty(void);
const char *platform_build(void);
void *test_memory_alloc(size_t size);
void test_memory_free(void *memory);
typedef void TestEntry(const char *argument);
TestEntry *test_load(void *memory, size_t size, const char **reason);
```

Only for the PC link, which receives the [tests](emulator.md#how-a-test-runs).

- `platform_build` names this build of the kernel. On the PC it is the emulator's build ID, on the Nano the hash of its ELF file.
- `test_memory_alloc` gives memory for what arrives, or NULL. On the Nano it is where the test will run.
- `test_load` makes it ready to run, and takes the memory over, also after an error. NULL: `*reason` says why. The test
  stays loaded for ever.

## platform_restart

### Synopsis

```c fragment
_Noreturn void platform_restart(bool empty);
```

### Description

Restarts the computer. The kernel's own code calls [`kernel_restart`](system.md#kernel_restart), which logs it first.
`empty`: the next start is an
[empty one](emulator.md#how-a-test-runs), in which only the PC link starts; the one after it is normal again. The PC runs the emulator's program again, with the same options and
process number.

### Notes

On the PC, every file the emulator opens needs `O_CLOEXEC`, or it stays open after the
restart.

## platform_power_off

### Synopsis

```c fragment
_Noreturn void platform_power_off(void);
```

### Description

The last step of [`kernel_power_off`](system.md#kernel_power_off), which the kernel's own code calls: everything is saved and
the programs have ended, but the drivers still run.

The emulator sends itself a SIGTERM, and ends as with Ctrl-C. The Nano freezes its threads and
[shows a message](nano.md#turning-off).

## platform_halt

### Synopsis

```c fragment
_Noreturn void platform_halt(void);
```

### Description

Stops everything. The PC prints the thread and the functions that led here. If somebody is at a
terminal it then calls `kshell_crashed` ([kshell](kernel-kshell.md#after-a-kernel-crash)). It
ends the emulator with `abort`: a shell sees status 134, and `gdb` stops there.

The Nano prints the same, and the registers after a fault. It then calls `kshell_show_crash`, which puts the reason on
the monitor, and `kshell_crashed` when a key arrives over the cable. Both cores stay stopped until a restart: see
[Nano](nano.md#crashes).

## threads_list

### Synopsis

```c fragment
typedef struct {
    const Thread *thread;
    char name[16];
    int priority;
    uint64_t cpu_us;
    size_t stack, stack_used;
} ThreadInfo;

size_t threads_list(ThreadInfo *list, size_t size);
bool thread_info(const Thread *t, ThreadInfo *info);
```

### Description

`threads_list` describes the threads that haven't ended, in no particular order, and `thread_info` only one of
those that `thread_create` made:

- `thread`: NULL if `thread_create` didn't make it. Only to compare, since it may end at any
  moment.
- `name`
- `priority`: `PRIORITY_...`, or 0 if `thread` is NULL.
- `cpu_us`: the processor time it has used, or `CPU_TIME_UNKNOWN`.
- `stack`, `stack_used`: the size of its stack and the most it has ever used, in bytes. Both 0
  if unknown.

### Parameters

- `list`, `size`: the entries to fill, and how many there are.
- `t`: the thread. It may have ended.
- `info`: receives its description. Unchanged if it has ended.

### Return value

`threads_list`: how many threads there are, even if they don't all fit. `thread_info`: false if `t` has ended.

### Notes

After `threads_freeze` they take no lock and allocate nothing.

The PC lists only the kernel's threads. `stack` is the real size there, not the one asked for.

The Nano lists IDF's threads too. The time of a thread that is running counts only until it last
got the processor. After `threads_freeze` it lists only the kernel's own, without their
processor time.

## mem_info

### Synopsis

```c fragment
typedef struct {
    size_t total, free, largest;
} MemInfo;

void mem_info(MemInfo *info);
```

### Description

Tells how many bytes [`mem_alloc`](#mem_alloc) has in all, how many are free, and the size of
the largest free piece.

### Parameters

- `info`: receives them.

### Notes

After `threads_freeze` it takes no lock that could be held for ever.

On the PC `largest` is always the same as `free`. On the Nano all three are 0 after a crash if the
other core was stopped while it held the memory's lock.

## mem_free_size

### Synopsis

```c fragment
size_t mem_free_size(void);
```

### Description

The same number as `free` of [`mem_info`](#mem_info), but quick: on the Nano, `mem_info` goes
through every block of the heap, and this only adds up counters.

### Return value

The free bytes.

### Notes

It takes no lock, so after a crash it gives the number even where `mem_info` gives zeros.

## mem_accessible

### Synopsis

```c fragment
bool mem_accessible(const void *p, size_t size, bool write);
```

### Description

Tells whether all these bytes can be read, or written, without a fault and without side effects.
For code that follows addresses which may be damaged.

### Parameters

- `p`, `size`: the bytes. Any values are safe.
- `write`: whether they will be written. Code and constants are then refused.

### Return value

True if they all can, and always for size 0.

### Notes

The answer is for now: another thread may free the memory. After `threads_freeze` it takes no
lock.

The Nano refuses the [registers](nano.md#differences-from-the-pc).

## thread_position

### Synopsis

```c fragment
typedef struct {
    uintptr_t position;
    char library[32];
} CodePosition;

bool thread_position(const Thread *t, CodePosition *position);
```

### Description

Tells where the program that `t` runs is: the next instruction or, in a call to the kernel, the
instruction that made the call. The program must be in a call, paused by [`code_pause`](#code_pause), or
stopped by [`threads_freeze`](#threads_freeze).

- `position`: counted in the file of the program or library, as in `position 0x178` of a [crash](#code_run).
- `library`: the library that it is in: the last part of its name, at most 31 bytes of it. `""` if it is in the program
  itself.

Before its first instruction the program is at the start of the function that it will run.

### Parameters

- `t`: a thread that hasn't ended.
- `position`: receives it. Unchanged if there is none.

### Return value

False if `t` runs no program, or if the place is unknown or outside the code of the program and its libraries.

### Notes

After `threads_freeze` it takes no lock. A thread that was in its own instructions then has no position on
the Nano if it was the one running, since nothing saved its registers. On the PC the position may come a
moment after `threads_freeze` returns.

On the PC a program that runs its own instructions has no position until it is paused. In a function of
the emulator, or of Linux, that the program called, it is at that call.

On the Nano, calling it on core 1 is a kernel crash, but not after `threads_freeze`.

## threads_freeze

### Synopsis

```c fragment
void threads_freeze(void);
```

### Description

Stops every other thread for good, wherever it is. The locks they hold stay taken. `kernel_crash`
calls it before it writes anything, so that nothing disturbs its message, and
[`kshell_be_alone`](kernel-kshell.md#ending-the-os) when a command of kshell ends the OS. A second call
does nothing.

### Notes

Only then: there is no way back. From then on only the calls that say so work.

On the PC the threads of Linux's libraries go on, such as those that draw the window. On the Nano
the other core stops, and so do this one's interrupts.

## platform_limits.h

How much memory the kernel and kshell may use: the sizes of their large buffers and of their
threads' stacks, and the memory that must stay free. Each platform has its own file, with all these
names, so a new platform writes one too. The emulator has the same values as the Nano, except in
[`make test-small`](emulator.md#the-memory-budget), whose small ones are in `test/small/`.

| Name | What it is | PC and Nano |
|---|---|---|
| `LOG_SIZE` | the newest lines of the [log](kernel-log.md), in memory; a power of two | 64 KB |
| `KSHELL_OUTPUT_SIZE` | the output of one command of [kshell](kernel-kshell.md); whole KB | 128 KB |
| `KSHELL_PROBLEMS_SIZE` | what `check` tells of one driver or module | 2 KB |
| `KSHELL_HISTORY_LINES` | the commands that kshell remembers, 256 bytes each | 16 |
| `KSHELL_THREADS`, `KSHELL_PROGRAMS` | the most threads and programs that its commands list | 64 each |
| `PC_LINK_READ_SIZE` | what the [PC link](pc-link.md) takes from the cable at once | 4 KB |
| `EXACT_DATES` | the changed files whose [exact date](fs.md#exact-dates) is kept | 512 |
| `STREAM_QUEUE_SIZE` | the queue of a [stream in memory](memory-stream.md), unless its creator says | 4 KB |
| `ARGUMENTS_SIZE` | the [arguments](process.md#what-a-program-finds-when-it-starts) of a program, with its `env` and its folder; part of its stack | 16 KB |
| `COPY_BUFFER_SIZE` | the pieces in which [files are copied](copy.md#copying), from the heap, one for each copy | 64 KB |
| `AUDIO_VOICES` | how many [voices](audio.md#voices) the synthesizer has: a note takes one or two | 32 |
| `AUDIO_SAMPLE_STREAMS` | how many streams of [`/dev/audio/data`](audio.md#devaudiodata) there can be at once | 8 |
| `AUDIO_BUFFER_MS` | how much sound each of them holds, in ms; at least 20 | 200 |
| `AUDIO_MIDI_STREAMS` | how many streams of [`/dev/audio/midi`](audio.md#devaudiomidi) there can be at once | 8 |
| `AUDIO_MIDI_QUEUE_SIZE` | the bytes that each of them holds | 1 KB |
| `AUDIO_STACK_SIZE` | the stack of the thread `audio` | 4 KB |
| `DRIVERS_STACK_SIZE` | the stack of the thread `drivers` | 8 KB |
| `FIRST_PROGRAM_STACK_SIZE` | of `init`, which starts [the first program](init.md) and then ends | 16 KB |
| `FS_STACK_SIZE` | of `fs` | 8 KB |
| `INPUT_STACK_SIZE` | of `input` | 4 KB |
| `KSHELL_STACK_SIZE` | of `kshell` | 16 KB |
| `KSHELL_WORK_STACK_SIZE` | of `kshell-work`, which runs the commands | 16 KB |
| `LOG_STACK_SIZE` | of `log` | 4 KB |
| `PC_LINK_STACK_SIZE` | of `pc-link` | 16 KB |
| `PC_LINK_WORK_STACK_SIZE` | of each `pc-link-work` | 16 KB |
| `PC_LINK_WORK_THREADS` | how many `pc-link-work` there are from the start | 4 |
| `PC_LINK_WORK_THREADS_MAX` | the most: another is created when all are busy | 32 |
| `NET_STACK_SIZE` | of `net`, which [connects](net.md#inside) | 4 KB |
| `PROCESS_STACK_SIZE` | of `process`, which [ends programs by force](process.md#when-the-parent-ends) | 4 KB |
| `SETTINGS_STACK_SIZE` | of `settings`, which [saves the settings](settings.md#for-the-kernels-modules) of modules | 8 KB |
| `TIME_ZONE_STACK_SIZE` | of `time-zone`, which follows [its changes](system.md#the-time-zone) | 4 KB |
| `PROGRAM_STACK_SIZE` | the stack of a [program](process.md)'s main thread, and of the others that don't ask for a size | 64 KB |
| `THREAD_KERNEL_STACK_SIZE` | what each [further thread](process.md#threads) of a program takes besides its stack: another one, for its calls. The PC only counts it | 20 KB |
| `PROGRAM_MEMORY_FIRST` | the first piece of [`memory_more`](process.md#more-memory); a power of two | 64 KB |
| `MEMORY_KEPT_FREE` | what the files of [`/tmp`](ramdisk.md#the-limit), a file in memory, as a [database](database.md#files) or [mapped](block.md#mapping), and a new [stream](memory-stream.md) or [block](memory-block.md) in memory, the file of a program while it is [started](process.md#process_start_from), and the pieces of [`memory_more`](process.md#more-memory), must leave free | 2 MB |
| `MEMORY_WARNING` | under this much free memory, `check` says so | 1 MB |

In new code of `kernel/` and `kshell/`, a stack, or a buffer of 1 KB or more kept for good, gets its
size there, in all three files. Sizes that belong to a format or a protocol, such as a packet's, and those of names and
paths, stay in the common code. So does what only one platform has, in its own files.

The file has only `#define`s of plain numbers and includes nothing. Who uses a limit includes it;
`platform.h` doesn't, so that a changed limit compiles only what uses it.

## Tests

`test/platform/` uses only this header, so every platform runs the same tests: see
[Emulator](emulator.md#tests) and [Nano](nano.md#tests).
