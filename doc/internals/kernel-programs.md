# program.h

The programs that are running (`kernel/program.h`): starting, stopping and pausing them, and
telling how they ended. It is common code, over the [platform's](platform.md#code_load) calls that load
and run a program. What programs ask of the kernel is in [Kernel calls](calls.md).

Each program has a number, from 1 up, and a thread of its own with a stack of 64 KB. A number
isn't used again until they have reached the largest `int`.

A program ends in one of three ways:
- `PROGRAM_FINISHED`: its `main` returned, or it called exit. `result` is the number it gave.
- `PROGRAM_CRASHED`: it did something it can't, and the log says what and where.
- `PROGRAM_STOPPED`: by `program_stop` or `programs_stop`.

```
3.120 program: ERROR: hello (3) crashed: write to 0x8, in crash, hello.c:5
```

Nothing is kept of a program that ended: whoever started it is told by an event, once.

On the [emulator](emulator.md#programs) all of this works. On the [Nano](nano.md#programs) programs run,
exit and crash, but so far they can't be stopped or paused from outside. The log there has a position in
place of the function and line, which the [PC tool](../user/pc-link.md#log) adds.

## Functions

- [`programs_init`](#programs_init): prepares the list.
- [`program_start`](#program_start): starts a program.
- [`program_stop`](#program_stop): stops one.
- [`programs_pause`](#programs_pause): pauses all (with `programs_resume`).
- [`programs_list`](#programs_list): describes them.
- [`programs_stop`](#programs_stop): stops all, before the computer stops.

## programs_init

### Synopsis

```c fragment
void programs_init(void);
```

### Description

`kernel_start` calls it once, before any program starts.

## program_start

### Synopsis

```c fragment
typedef void ProgramEndedEvent(int number, const ProgramEnd *end, void *arg);

CodeStatus program_start(const char *name, const void *file, size_t size,
                         ProgramEndedEvent *ended_event, void *arg,
                         int *number);
```

### Description

Loads a program and starts it in a new thread.

### Parameters

- `name`: for the log. 31 bytes are kept.
- `file`, `size`: the whole program file, in memory. It may be freed afterwards.
- `ended_event`: called once, when the program has ended and its code and variables are free,
  in the thread that was the program's.
- `arg`: given to `ended_event`.
- `number`: receives the program's number. Unchanged if it can't be started.

### Return value

- `CODE_OK`
- `CODE_NOT_A_PROGRAM`, `CODE_OTHER_PLATFORM`: as in [`code_load`](platform.md#code_load).
- `CODE_NO_MEMORY`: the program or its stack don't fit.
- `CODE_REFUSED`: the computer is stopping.

### Notes

The event may come before `program_start` returns. It must not call `programs_stop`, which
waits for it. `end` is valid only during the event.

## program_stop

### Synopsis

```c fragment
bool program_stop(int number);
```

### Description

Asks a program to end, and doesn't wait: the event comes when it has. It works on a program
stuck in a loop too. A call to the kernel in progress ends first.

### Parameters

- `number`: the program's.

### Return value

False if no program with this number is running.

### Notes

A program that finishes or crashes by itself at the same moment may still be told as such.

## programs_pause

### Synopsis

```c fragment
void programs_pause(void);
void programs_resume(void);
```

### Description

`programs_pause` stops all programs where they are, until `programs_resume`. One that is inside
a call to the kernel finishes the call first, without delaying `programs_pause`. A program
started meanwhile waits before its first instruction.

The kernel and the drivers go on, and so does the time: a program that sleeps for 1 second and
is paused for 5 continues as soon as it may.

### Notes

Pausing twice is the same as once. Only after `programs_init`, and never in a program's thread.

A paused program can be stopped. One that had already crashed, or called exit, still ends
during the pause, and its event comes.

## programs_list

### Synopsis

```c fragment
typedef struct {
    int number;
    char name[32];
    const Thread *thread;
    bool ending;
} ProgramInfo;

size_t programs_list(ProgramInfo *list, size_t size);
```

### Description

Describes the programs that haven't ended, the newest first:

- `number`, `name`: as in [`program_start`](#program_start).
- `thread`: only to find it in [`threads_list`](platform.md#threads_list), which has its
  processor time and its stack.
- `ending`: it was stopped, or ended itself, and its last call or its event isn't over yet.

### Parameters

- `list`, `size`: the entries to fill, and how many there are.

### Return value

How many programs there are, even if they don't all fit. It stops counting at 1,000.

### Notes

After [`parts_crashed`](parts.md#parts_crashed) it takes no lock. If the list is damaged, it
ends there: the programs after the damage are missing.

Before `programs_init` there are none.

## programs_stop

### Synopsis

```c fragment
void programs_stop(void);
```

### Description

Stops all programs and waits until they have ended and their events have returned. From then
on, `program_start` answers `CODE_REFUSED`. `kernel_stop` and `kernel_restart` call it before
stopping the drivers.

If it takes over 10 seconds, an error in the log says which program doesn't end, and it goes
on waiting.

### Notes

It sleeps, so only in a thread that `thread_create` made, and never in a program's.
Without `programs_init` it only refuses new programs.
