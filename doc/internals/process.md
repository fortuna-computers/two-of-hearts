# process.h

The programs that are running (`kernel/process.h`): starting, stopping and pausing them, and
telling how they ended. It is common code, over the [platform's](platform.md#code_load) calls that load
and run a program. What programs ask of the kernel is in [Kernel calls](calls.md).

Each program has a number, from 1 up, and a main thread with a stack of 64 KB, the
platform's [`PROGRAM_STACK_SIZE`](platform.md#platform_limitsh), and a [priority](#settings) that can be changed. A number
isn't used again until they have reached the largest `int`.

A program ends in one of three ways:
- `PROCESS_FINISHED`: its `main` returned, or it called exit. `result` is the number it gave.
- `PROCESS_CRASHED`: one of its threads did something it can't, and the log says what and where.
- `PROCESS_STOPPED`: by `process_end` or `processes_end`.

```
3.120 program: ERROR: hello (3) crashed: write to 0x8, in crash, hello.c:5
```

Nothing is kept of a program that ended: the part of the kernel that started it is told by an event, once.

A program that starts another is its **parent**, and hears in its [`signals`](#signals) how it ended. The new one
goes on when its parent ends, and has none from then on: its `parent` becomes 0, as in those that the kernel starts.
One that was started with `ends_with_parent` is [told to stop](#when-the-parent-ends) instead.

All of this works on the [emulator](emulator.md#programs) and on the [Nano](nano.md#programs). The Nano's
log has a position in place of the function and line, which the [PC tool](../user/pc-link.md#log) adds.

## Modules in /proc

`pc-link` is there as if it were a program, since it is the parent of what the PC starts: it has a number, usually 1,
and a folder in [`/proc`](#in-proc), so it hears in its [`signals`](#signals) how its children ended, as any parent
does. A module gets there with [`process_add_module`](#process_add_module). What is different:

- It has no program and no thread. In `info`, `path` is empty, `memory` and `parent` are 0, and `cpu` is -1.
- It has neither `settings` nor `threads`. It has [`jobs`](#jobs), for the copies that it makes, and a
  [`shared`](#shared), which ends with [`process_forget_all`](#process_forget_all).
- It never ends, and can't be paused: `state` is always `"running"`. Removing its folder, creating or removing `pause`,
  and [`process_end`](#process_end) are `ERROR_NOT_SUPPORTED`.
- "stop" to it is a message like the others, from the start.

It opens things and calls the kernel as a program does, with [handles](#what-a-program-has-open) of its own, but gives
the kernel's memory, which isn't checked. `kernel/process/calls-kernel.h` has those functions, such as
`process_stream_read`, and the [calls](calls.md) of the programs are made with them.

## What a program finds when it starts

The kernel writes a `ProcessStart` (`kernel/process-start.h`, which programs include too) at the top
of the program's stack, and gives its address to the program's first function:

```c fragment
typedef struct {
    int number;
    int arg_count;
    char **args;
    char **env;
    const char *folder;
} ProcessStart;
```

- `number`: the program's own.
- `arg_count`, `args`: its arguments, with NULL after the last. The first is the program's name, as
  in C.
- `env`: texts such as `NAME=value`, with NULL after the last.
- `folder`: the path of the folder where it starts.

`args` and `env` are never NULL. All of it, texts included, is the program's own memory: it may
change it, and nobody else sees that. The kernel doesn't look at what the texts say.

Together they take at most `ARGUMENTS_SIZE`, [16 KB](platform.md#platform_limitsh), counting the struct,
an address for each text, and the zero at its end. They come out of the program's stack.

The code that is linked into each program (`library/c/start.c`, or `test/programs/start.c` in the tests without the C library) calls
`main(argc, argv)` with them. There, `process_own()` returns the `ProcessStart`.

## Libraries

A program's file names the [libraries](platform.md#libraries) that it uses, and so does a library's. Before a program
starts, the kernel finds and reads them all (`kernel/process/libraries.c`), and gives them to
[`code_load`](platform.md#code_load) with the program. Each name is looked for in this order:

1. `/rom/lib/core.1`
2. `/sd/lib/core.1`, only if the first isn't there. A damaged one in `/rom` isn't replaced by the card's.

A name that begins with `/` is the whole path of the library, and is looked for only there. Any other name with a `/` is
wrong.

- Each program has its own copy of its libraries, which counts in its `memory` and goes away with it.
- The same path is loaded once for each program, whoever needs it and by whichever of its names.
- Each library is loaded, and starts, after those that it needs. Two that need each other are an error.
- At most 16 for each program, with those that the libraries need.
- While a program starts, its file and all those of its libraries are in memory at once.

Without one of them the program doesn't start: `ERROR_NO_LIBRARY`, or `CODE_NO_LIBRARY` from
[`process_start_file`](#process_start_file). The log says which one, and who needs it:

```
program: ERROR: cannot start hello: no library core.2, which text.1 needs
program: ERROR: cannot start hello: core.1, which it needs: is damaged
program: ERROR: cannot start hello: core.1 and text.1 need each other
platform: ERROR: cannot load hello: none of its libraries has add
```

"It" is the program. After the colon there is also `is for another platform`, `is a program, not a library`,
`is not a file`, `more than 16 libraries`, or the [`error_text`](drivers.md#error_text) of reading it.

`/rom/lib` has `res2h.1`, [our resource library](../developer/res2h.md) with the first part of the
[C library](c-library.md), and [`soundfiles.1`](../developer/soundfiles.md).

## What a program has open

What a program opens stays in the kernel. The program gets a **handle**, a number, even where the type is an
address, such as `Stream *` or `Database *`. Each program has a table of its own (`kernel/process/handles.h`), so a number means
nothing in another program:

```
handle 0x00030001:   place 1 of the table, used for the 3rd time
```

A place is used again after a close, with the next count, so that the old number stays wrong. The count goes from
1 to 65,535 and then begins again. 0 and -1 are never handles. A program can have 65,535 things open, if there is
memory; beyond that, opening is `ERROR_NO_MEMORY`.

**Closing** takes the handle away at once. If other threads of the program are in a call with it, their waits end
with `ERROR_GONE`, and what was open closes when the last of those calls has ended. If something couldn't be saved
then, there is nobody to tell, so the log says it. Closing a block also takes its
[mapped memory](block.md#from-a-program) from the program, at once.

The kernel keeps the path of each open too, for [res_info](calls.md#call-40-res_info).

**When the program ends**, all that it had open is closed, before its [`shared`](#shared) goes and its ended event
comes:

| How it ended | Its changes to a [database](database.md#from-a-program), and to [the text](database.md#as-text) of one |
|---|---|
| finished | are saved. An error goes to the log |
| crashed, or was stopped | are lost |

```
3.120 program: ERROR: hello (3): what it wrote couldn't be saved: not valid TOML or JSON
```

What was written to a file as a stream or a block is there in both cases, also through the memory of a
[mapped](block.md#mapping) one.

## More memory

A program starts with its code, its variables and its stack. With `memory_more` it gets pieces of memory:

```c fragment
void *address;
size_t size;

while (memory_more(&address, &size) == OK)
    add_to_malloc(address, size);      /* 64 KB, 128 KB, 256 KB, 512 KB... */
```

- The first piece has [`PROGRAM_MEMORY_FIRST`](platform.md#platform_limitsh), 64 KB, and each one is twice the last. If
  there isn't that much, it is half of that, and half again, down to 64 KB; then it is `ERROR_NO_MEMORY`. The next
  call tries again with twice the last one given. If two threads ask at once, both may get the same size.
- "That much" leaves [`MEMORY_KEPT_FREE`](platform.md#platform_limitsh) free, and doesn't pass the program's
  [`memory_limit`](#settings).
- A piece is all zeros, and its address is a multiple of 16. One isn't always next to the other.
- It can't be given back: all go when the program ends, in whatever way.
- On the Nano, with [memory protection](nano.md#memory-protection), a program has 8 areas for its pieces, its
  [mapped blocks](block.md#from-a-program) and its [further threads](#threads) together. Beyond that it is `ERROR_NO_MEMORY`, though there is memory.

## Threads

A program begins with one thread, the main one, and starts others with
[thread_start](calls.md#call-43-thread_start) (`kernel/process/threads.c`):

```c fragment
static void decode(void *data)
{
    Song *song = data;
    ...
}

static Song song;       /* it must outlive this function */
e = thread_start("decode", decode, &song, 0, &number);
```

- **All that the program has is of all its threads**: its variables, what it has open, its memory, and also the stacks
  of the others. Only [locks](#locks) belong to one thread.
- **What `data` points to must exist for as long as the thread uses it.** A variable of the function that calls
  `thread_start` is gone when that function returns, and the thread would then read something else, without any error.
- The main thread has the number 1. The others follow, and no number is used again in the program. The new thread's is
  already written when it begins, so `data` may point to it.
- The stack has from 4 KB to 1 MB, rounded up to a power of two, or 64 KB if the program doesn't say.
- How many: 64 on the PC, with the main one. On the Nano with [memory protection](nano.md#memory-protection), the others
  share 8 areas with the program's [pieces of memory](#more-memory) and [mapped blocks](block.md#from-a-program), but for
  those on [a stack of the program's own](#a-stack-of-the-programs-own). Beyond that, `ERROR_NO_MEMORY`.
- They all have the program's [priority](#settings), and are all [paused](#pausing-one) together.

### A stack of the program's own

A program can also give the memory for the stack, such as a part of what its `malloc` has. On the Nano such a thread
takes none of the 8 areas, so there may be as many as fit in memory:

```c fragment
static _Alignas(16) char stack[8192];

e = thread_start_on("decode", decode, &song, stack, sizeof stack, &number);
```

- **The memory stays the program's**, and counts only once for [`memory_limit`](#settings): the thread adds 20 KB, for its
  calls. What the memory had is lost when the thread starts.
- **It can be used again or freed when the thread is no longer in [`/proc/12/threads`](#in-proc).**
  From then on the kernel doesn't touch it. The end of its function is too early: the thread is still on that stack. A call
  of another thread that was given an address in there still writes to it, and the kernel doesn't wait for that call.
- **An overflow isn't stopped at once.** Below the stack is other memory of the program, which it damages. If the
  thread then crashes with its stack pointer below the memory, the log says `stack overflow`.
- If the memory goes away while the thread runs, such as a mapped block that is closed, the thread crashes.
- The PC checks the memory in the same way, but gives the thread another stack.

### How threads end


| What happens | Then |
|---|---|
| the function of a thread returns | that thread ends, and the program goes on |
| `main` returns, or any thread calls exit | the program finishes |
| any thread crashes | the program crashes, and the log names the thread, if it isn't the main one |
| the program is [stopped](#process_end) | all are |

```
3.120 program: ERROR: hello (3) crashed: write to 0x8, in decode, player.c:12 (thread decode)
```

The first of these to happen is the one that is reported, but for a crash, which counts more than a stop. The others are
stopped wherever they are, each after the call to the kernel that it is in. The last one to leave closes what the
program had open, and only then has the program ended.

Nothing ends only one thread from outside, since one stopped anywhere could leave its memory half changed. One that waits
is freed by closing what it waits for, which gives it `ERROR_GONE`.

**What a call uses stays until it ends.** A thread may be reading into a [mapped](block.md#from-a-program) block that
another one closes, or into the stack of one that ends. The block then closes, and the other thread's memory goes away,
only after that call (`memory_hold` in `kernel/process/handles.c`). Until then the thread that has ended is still
listed.

## Waiting

A program waits for several streams at once, or only for time, with [res_wait](calls.md#call-36-res_wait). To hear of
changes in a database it waits for the stream of [`db_subscribe`](database.md#hearing-of-changes). If another thread
closes any of the handles, the wait ends with `ERROR_GONE`.

## Locks

Everything that can be open has a lock, which a program takes with [res_lock](calls.md#call-38-res_lock) and gives back
with [res_unlock](calls.md#call-39-res_unlock) (`kernel/process/locks.c`). It is for programs that change something
together in more than one step, such as a [mapped](block.md#mapping) block:

```c fragment
bool died;

if (res_lock(HANDLE(block), FOREVER, &died) == OK) {
    if (died)
        ...                 /* the other ended in the middle: check the data */
    scores[0] = scores[0] + 1;
    res_unlock(HANDLE(block));
}
```

- **It only keeps out who asks for it.** Reading and writing never look at it.
- **It is of the thing, not of the handle.** Whoever opened the same file meets at the same lock, also by a link, or one
  as a stream and another as a block.
- **It belongs to a thread.** Another thread of the same program waits as any other, and only the one that took it can
  give it back. Taking it twice is `ERROR_BAD_REQUEST`.
- Those that wait get it in the order in which they came.
- **Closing the handle doesn't give it back.** The thread can still do it with another handle of the same thing.
- **If a thread or program ends with it**, in any way, also by finishing, the lock is free again, and the next one to
  take it is told, once, by `last_holder_died`: what it guards may be half changed. This is forgotten if nobody has the
  thing open meanwhile.
- **On the Nano a free lock takes 53 us**, to take it and give it back. Most of it goes to the kernel's own
  [locks](platform.md): 3.1 us for each, 14 times on the way.
- Nobody looks for deadlocks: two threads that each wait for the lock of the other wait until their limits, or forever.

## What a program inherits

A new program has open only what its parent gives it: a list of things that the parent has open, each with a
**label**. The program finds each by its label. Three labels are the usual ones, `input`, `output` and `error`; any
other may be used. This is `ls > list.txt` in a shell:

```c fragment
Stream *list;
e = stream_open("/sd/list.txt", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY,
                &list, 0);

InheritedResource resources[] = { { "output", HANDLE(list) } };
/* in the ProcessDescription: .resources = resources, .resource_count = 1 */
e = process_start(&ls, &number);
stream_close(list);
```

and in `ls`:

```c fragment
Stream *output;
e = get_inherited_stream("output", &output);
```

- **It is shared, not copied.** Parent and child have one position in a file, so of two children that write to the
  same `output`, one after the other, the second goes on where the first stopped.
- **Each closes its own.** The thing itself closes with its last user, so the parent may close its handle as soon as
  `process_start` returns, or even in another thread during it. A child that crashes takes nothing from the parent.
- **A label** has 1 to 31 bytes of UTF-8, and is there only once. The same thing may have two labels, such as
  `output` and `error`: the child then has two handles, and closes both.
- A block that the parent has mapped isn't mapped in the child until it calls `block_map` itself. Then both have the
  same memory.
- A program that gets a file as a stream, such as the `input` of `sort < list.txt`, can read any part of it, map it, or
  cut it, with [`block_from_stream`](block.md#block_from_stream). [res_info](calls.md#call-40-res_info) says whether it is
  a file, how big, and the path that the parent opened.
- What the program doesn't ask for stays open until it ends.
- A program that starts another passes on what it wants of what it got, in the same way.
- To a program that already runs, something open is given [in a `shared` folder](ipc.md#giving-something-open).

**With pipes, close your end.** A pipe ends for its reader when all who can write to it have closed. In `a | b`, a
parent that keeps its own end open leaves `b` waiting forever, after `a` has ended.

What the kernel starts by itself, such as the emulator's `--program`, inherits nothing.

## In /proc

The [resolver](resolver.md) finds the running programs in `/proc` (`kernel/process/folder.c`):

| Path | What it is |
|---|---|
| `/proc` | a folder that lists the programs, and the [modules](#modules-in-proc) that are there, by their numbers, in order, and then the [registered names](#registered-names) |
| `/proc/12` | the folder of program 12 |
| `/proc/12/info` | a database that describes it. It can't be changed |
| `/proc/12/jobs` | a folder with the [copies and moves](#jobs) that it is making |
| `/proc/12/jobs/1` | a database that describes one. It can't be changed, but removing it cancels |
| `/proc/12/pause` | an empty database, there only while the program is [paused](#pausing-one) |
| `/proc/12/settings` | a database with what [may be changed](#settings) of it |
| `/proc/12/shared` | a folder for [what is created to communicate](#shared), which ends with the program |
| `/proc/12/signals` | a stream with the [messages](#signals) for it |
| `/proc/12/threads` | a folder that lists its [threads](#threads) by their numbers |
| `/proc/12/threads/2` | the folder of one thread |
| `/proc/12/threads/2/info` | a database that [describes it](#a-threads-info). It can't be changed |
| `/proc/12/threads/2/shared` | the [`shared`](#shared) of the thread |
| `/proc/player/1` | a link to the folder of the program that registered this name |

A number is written without a sign or zeros before it. What isn't there is `ERROR_FILE_NOT_FOUND`.

The values of `info`:

| Key | Value |
|---|---|
| `name` | as in [`process_start_file`](#process_start_file) |
| `path` | the path that it was started with; an empty text if it was given to the kernel in memory |
| `libraries` | a list with the paths of its [libraries](#libraries), in the order in which they were loaded; empty without any |
| `state` | `"running"`, `"paused"` (by [its `pause`](#pausing-one) or by [`processes_pause`](#processes_pause)) or `"ending"` |
| `memory` | bytes: its code and variables, as in [`code_memory`](platform.md#code_memory), the stacks of its threads, and the pieces of [`memory_more`](#more-memory). Mapped blocks aren't in it |
| `parent` | the number of the program that started it, or 0 |
| `cpu` | the processor time that all its threads have used, in milliseconds; -1 if unknown |

```
kshell> cat /proc/2/info
name = "hello"
path = ""
libraries = []
state = "paused"
memory = 67376
parent = 0
cpu = 13
```

(Kshell pauses all programs while it is open.)

**Removing** `12` from `/proc` ends the program, as [`process_end`](#process_end) does, when the change is
flushed. That doesn't wait for the end: the number stays listed, with the state `"ending"`, until the program's
ended event has returned, and removing it again meanwhile is `OK`. A program may remove its own folder; it ends
when that call returns. If several are removed at once and one of them isn't there
(`ERROR_FILE_NOT_FOUND`), none is ended. Any other change in `/proc` is `ERROR_NOT_SUPPORTED`. In `/proc/12` only
[`pause`](#pausing-one) can be created and removed: creating, removing or renaming one of the other six is
`ERROR_FILE_READ_ONLY`, and any other name or change `ERROR_NOT_SUPPORTED`.

In a listing, the `date` of `12` and of what is in it is when the program started. They have no `id`.

What is open doesn't keep the program from ending. Afterwards `/proc/12` is no longer found, and reading what was
open is `ERROR_GONE`, also if another program gets the same number.

Nobody who [subscribed](database.md#hearing-of-changes) to `/proc` or to `info` hears that a program started or
ended, that it registered a name, or that a value changed, only that a number was removed there. Who subscribed to
`settings` hears of its changes, and who subscribed to `jobs` that one appeared or ended.

### A thread's info

| Key | Value |
|---|---|
| `name` | the one given to [thread_start](calls.md#call-43-thread_start), or the program's |
| `state` | `"paused"`, with the whole program; `"waiting"`, in a call that waits for something to happen or for time to pass; or `"running"` |
| `cpu` | the processor time it has used, in milliseconds; -1 if unknown |
| `stack` | bytes: the size of its stack. The emulator gives at least 256 KB, whatever was asked for |
| `stack_used` | bytes: the most it has ever used of it |
| `waits_for` | the path of what it waits for, as the program [opened it](calls.md#call-40-res_info). An empty text if it doesn't wait, or only for time. With several, the first |

```
kshell> cat /proc/1/threads/2/info
name = "reader"
state = "paused"
cpu = 0
stack = 8192
stack_used = 1184
waits_for = "/shared/pipe"
```

Nothing can be created or removed in `threads` or in a thread's folder, only in its [`shared`](#shared):
`ERROR_NOT_SUPPORTED`. The `date` of a thread is
when it started. After it has ended, its folder is no longer found, and what was open of it is `ERROR_GONE`.

### Jobs

While a program [copies or moves](calls.md#call-46-file_copy) something, `/proc/12/jobs` has a database for it, with the
lowest number that is free, from 1:

| Key | Value |
|---|---|
| `action` | `"copy"` or `"move"` |
| `from`, `to` | the paths, as the program gave them |
| `done` | bytes copied until now |
| `total` | bytes of all of it. It grows if somebody writes in the original meanwhile |

```
kshell> cat /proc/2/jobs/1
action = "copy"
from = "/sd/music"
to = "/sd2/music"
done = 73400320
total = 524288000
```

- **It appears** when the size is known and the first byte is about to be copied. So a move inside one device, which only
  changes the name, has none, and a large folder has none while it is being counted. A number may be missing for that
  reason.
- **It disappears** when the call ends, whose result says how it went. What was open of it is then `ERROR_GONE`.
- **Removing it cancels**, from any program, and the call returns `ERROR_CANCELLED`. That doesn't wait: the job stays until
  what was copied is removed, and removing it again meanwhile is `OK`. Once the copy is whole, and a move is
  only removing the originals, it is too late: `ERROR_NOT_SUPPORTED`.
- Who [subscribed](database.md#hearing-of-changes) to `jobs` hears when one appears and ends, but not of `done`: to show a
  bar, read it a few times a second.
- Any other change in `jobs` is `ERROR_NOT_SUPPORTED`. The `date` of a job is when its call began.

Kshell isn't a program, so its [`cp` and `mv`](../user/kshell.md#copying-and-moving) aren't here.

### Settings

`/proc/12/settings` has two values, and any program may change them:

| Key | Value | At the start |
|---|---|---|
| `priority` | `"low"`, `"normal"` or `"high"` | `"normal"` |
| `memory_limit` | bytes, or 0 for none | 0 |

A program starts with these, whatever its parent has. Changes that are flushed together are all made or none.
Another value, or one of another type, is `ERROR_BAD_REQUEST`; removing one, or adding another key,
`ERROR_NOT_SUPPORTED`.

```
kshell> set /proc/12/settings priority low
```

- **`priority`** says who gets the processor when several programs want it. On the Nano a program runs only while
  none with a higher priority wants to, and equal ones take turns. So **one that never waits leaves nothing for
  those below it**: they don't run, and don't even end, until it waits or ends. The kernel's own threads are above
  all programs, so a stuck one, even with `"high"`, holds back neither the drivers nor kshell. The emulator keeps
  the value, but Linux shares the processor as it wants.
- **`memory_limit`** is the most that `memory` in `info` may reach with [`memory_more`](#more-memory), which gives a
  smaller piece, or `ERROR_NO_MEMORY`, instead of passing it, and with a new [thread](#threads), which is then
  `ERROR_NO_MEMORY`. A thread counts with its stack and the [20 KB](platform.md#platform_limitsh) for its calls. The limit
  may be less than the program already uses: then it gets no more, but loses nothing.

### Pausing one

Creating `pause` in `/proc/12` pauses the program where it is, with all its threads, and removing it continues it. Any program may do it,
also to itself:

```c fragment
e = db_open("/proc/12", OPEN_WRITE, &folder, NULL, 0);
e = db_set_empty(folder, "pause", DB_OBJECT);
e = db_flush(folder);          /* paused */
e = db_remove(folder, "pause");
e = db_flush(folder);          /* continued */
```

Kshell can continue a program, with `rm /proc/12/pause`, but has no command that creates an empty database, so it
can't pause only one.

- `pause` is an empty database that can't be changed. Creating it when it is there is `ERROR_FILE_EXISTS`, and
  removing it when it isn't `ERROR_NOT_FOUND`. With anything in it, such as a `type`, it is `ERROR_NOT_SUPPORTED`. If
  the program is ending, both are `ERROR_GONE`.
- A call to the kernel in progress goes on until its end, and the time of its limit too. If a read gets a message
  meanwhile, the program has it when it continues.
- A program that pauses itself stops as that call ends, before its next instruction.
- Its parent gets [`paused 12` and `continued 12`](#signals), always in the order in which it happened. The program
  itself gets `continue`, if it has opened its `signals`, so that it can draw its screen again.
- Its children go on, and what they tell it waits in its `signals`.
- It can be ended. A "stop" waits there if it had opened its `signals`, and ends it if not.
- **The pause of kshell is another one** ([`processes_pause`](#processes_pause)): the program runs only when neither
  is there, and nobody gets a message about kshell's.

## shared

`/proc/12/shared` is a folder where streams, blocks and databases are created to communicate, as in `/shared`, but it
**ends with program 12**. `/proc/12/threads/2/shared` is the same for one thread. How to create there, with an example
of a server and its client, is in [ipc](ipc.md#those-of-a-program-or-thread).

- It is always listed, and takes memory only from the first time that somebody opens it (`kernel/process/owned-folder.c`).
- Any program may create in that of another. What it creates there still ends with the program whose folder it is.
- `shared` itself can't be created, removed or renamed.

**When the program ends**, in whatever way, this is the order:

1. The `shared` of each thread ends with the thread, after its [locks](#locks) are free.
2. What the program had open is closed. A pipe that only it wrote to so ends for its reader with `ERROR_STREAM_END`.
3. Its own `shared` ends: whoever has open a stream there that isn't a pipe gets `ERROR_GONE`, also in the middle of a
   wait. [The rest](ipc.md#who-ends-when) goes on until its last user closes it.
4. Its parent [hears of it](#signals), and finds nothing left.

Meanwhile, opening a `shared` that has ended, or that nobody had opened before the program began to end, is
`ERROR_GONE`.

## signals

`/proc/12/signals` is a stream of short messages for program 12 (`kernel/process/signals.c`). It is there from the
program's start, and anybody may write to it:

| Message | Who sends it | What it says |
|---|---|---|
| `stop` | whoever wants it to end: a shell, another program, or the kernel | please finish |
| `ended 14 0` | the kernel | program 14, which it started, finished with the result 0 |
| `ended 14 crash` | the kernel | it crashed |
| `ended 14 stopped` | the kernel | it was stopped |
| `paused 14`, `continued 14` | the kernel | program 14, which it started, was [paused or continued](#pausing-one) |
| `continue` | the kernel | this program was paused, and continues. Only if it had opened its `signals` |
| `resized` | the kernel | it is in front of a [terminal](pty.md#settings), whose size changed. Only if it had opened its `signals`, and only one waits there at a time |

Any other text also arrives, up to 64 bytes. A message has no zero or new line at its end, so `stop` with a new line
isn't "stop". Its [sender](memory-stream.md#senders) is the number of the program that wrote it, or `""` if it was the
kernel: a program can write `ended 14 0` too, but the sender shows that.

**"stop" ends a program that hasn't opened its `signals`**, at once, as [`process_end`](#process_end) does. So a simple
program needs no code for it. From the moment that a program opens its own `signals` to read, "stop" is a message
like the others, and what to do is up to the program:

```c fragment
/* path: "/proc/12/signals", with the number of process_own() */
e = stream_open(path, OPEN_READ, &signals, 0);
e = stream_read(signals, text, sizeof text, &size, FOREVER);
if (e == OK && size == 4 && memcmp(text, "stop", 4) == 0)
    save_and_finish();
```

- It stays so after the program closes the stream.
- An open by somebody else doesn't count, nor one with `OPEN_WRITE`.
- Messages that came before the open are kept, except "stop", which has ended the program.
- To end a program that doesn't answer, [remove its folder](#in-proc).
- Each message goes to one reader. Whoever else reads the stream takes messages from the program.

The queue has 4 KB, about 200 messages, taken at the first message or open. When it is full, a program that writes
waits for room, as in any stream, and one more writer waits behind it, also with a "stop". The kernel never waits:
its message is lost, and the log says so. The same happens without memory for the queue.

```
3.120 program: ERROR: shell (3) didn't get the message "ended 14 0": its signals are full
```

When the program ends, what it hadn't read is lost, and who has the stream open gets `ERROR_GONE`.

### Being interrupted

A program that calculates for long, or waits for something else, doesn't read its `signals` meanwhile. With
[process_on_signal](calls.md#call-48-process_on_signal) it gives a function that the kernel runs at each message, in the
main thread, wherever that is. When the function returns, the program goes on where it was. It's as a signal handler in
Unix.

```c fragment
static Stream *signals;
static volatile bool must_stop;

static void on_signal(void)
{
    char text[64];
    size_t size;

    while (stream_read(signals, text, sizeof text, &size, 0) == OK)
        if (size == 4 && memcmp(text, "stop", 4) == 0)
            must_stop = true;
}

e = stream_open(path, OPEN_READ, &signals, 0); /* first, or it is an error */
e = process_on_signal(on_signal);
while (!must_stop)
    calculate_more();
```

- **It reads until nothing is left**, with a limit of 0. The function gets nothing from the kernel, and several messages
  may have come for one run. It may also find nothing: a read that was just ending took the message.
- **It must not call `malloc` or `free`**, nor what uses them: the thread that it interrupts may be
  [inside them](c-library.md#threads), and it would wait forever.
- **It never runs inside itself.** What comes while it runs makes it run once more, after it returns.
- **It may leave by `longjmp`**. The kernel can't see that, so the program must then call `process_on_signal` again:
  until then nothing interrupts it. If something came meanwhile, the function runs at once. Called inside the function,
  before all is read, it would run inside itself.
- **A call that waits ends early**, with `ERROR_INTERRUPTED`, after the function has run. Which ones do, and which
  don't, is in ["Stopping a program"](calls.md#stopping-a-program). The program may simply call again.
- **A copy ends only for "stop"**: what was copied is removed, and the call returns `ERROR_INTERRUPTED`. If it is too late
  for that, the copy ends well. The function runs after it, in both cases. A copy that the function itself makes goes on,
  and so does one in another thread.
- Only the main thread is interrupted. The others go on, and their calls too.
- While the program is [paused](#pausing-one), the function waits, and runs when it continues.
- [Turning into another program](#turning-into-another-program) forgets the function.
- It uses the main thread's stack. Without room there, the program crashes with `stack overflow`.

In the kernel, the stream says that a message is in (`arrived`, in [memory-stream.h](memory-stream.md#looking-at-messages)),
and `process_interrupt` in `process.c` asks the [platform](platform.md#code_interrupt) to run the function.

### When the parent ends

After a program has ended, however it did, and what it had open is closed, the kernel first tells its parent, and
then looks at its children:

- those with `ends_with_parent` get `stop`. The ones still there 2 seconds later are ended by force, by the thread
  `process`, also if they were paused meanwhile.
- the others go on, with `parent` 0.

Only then comes the program's own ended event.

## Turning into another program

With [process_replace](calls.md#call-45-process_replace) a program becomes another one, as with `exec` in Unix. It gives
a `ProcessDescription`, as to start one, and any of its threads may do it.

```c fragment
const char *args[] = { "ls", NULL };
ProcessDescription ls = { .path = "/rom/bin/ls", .args = args };

e = process_replace(&ls); /* returns only if it didn't work */
```

| Stays | Changes |
|---|---|
| the number, the parent and `ends_with_parent` | the program, its arguments, `env` and `folder` |
| the children | `name`, `path` and `libraries` in `info` |
| [registered names](#registered-names) | what is open: only the resources of the description |
| the program's [`shared`](#shared) | the `shared` of its threads, which end; the main thread's too |
| [`settings`](#settings) | all the memory, and what `memory_more` gave |
| `cpu`, and the date in `/proc` | the other threads, which end |
| a [pause](#pausing-one), and what waits in [`signals`](#signals) | "stop" ends it again, until it opens its `signals` |

- The new program is loaded first, while the old one runs, so for a moment **both are in memory**. After any error the
  old one goes on, with all that it had.
- From then on it can't fail. The other threads end, as at the end of a program, and what the old one had open is saved
  and closed; an error of that goes to the log.
- What its other threads [copy or move](#jobs) is cancelled, as at the end of a program.
- If two threads do it at once, the first to have its program loaded wins. The other threads can then no longer end the
  program: a crash or an exit of theirs in that moment doesn't count. A stop from outside does, and the new program
  then ends before its first instruction.
- A "stop" that the old program hadn't read ends the new one.
- `memory_limit` doesn't keep a larger program from being loaded. As when the limit is lowered, it only gets no more.
- The parent hears nothing of it, only of the end of the last program.
- The numbers of threads go on: after a program with 3 threads, the first that the new one starts is 4. In kshell's
  `tasks`, the main thread keeps the name of the first program.

## Registered names

A program can be found by a name that it chose, such as `player/1`, with the call
[process_register](calls.md#call-12-process_register) (`kernel/process/names.c`). `/proc/player/1` is then a
link to `/proc/12`, so `/proc/player/1/info` describes it.

- A name has one or more parts, with `/` between them, and 63 bytes at most. Each part follows the rules of a
  file's name, and the first can't be only digits: those are the programs' numbers. Capitals count.
- A name belongs to one program. `player` and `player/1` can't both be there, since `player` would be a link and a
  folder at once.
- A program can have 16.
- They stay when the program [turns into another](#turning-into-another-program), and go away when it ends, before its [ended event](#process_start_file): who hears of the end can
  already give the name to another.

`player` is a folder with the names that begin with it, and it is there while there is one. In `/proc` and in
these folders the names are in alphabetical order. The `date` of a link is when it was registered, and that of a
folder is when the last of those in it was.

Nobody can remove a name, or change it: `ERROR_FILE_READ_ONLY`. A folder that is open when its last name goes away
answers `ERROR_GONE`, until somebody registers a name in it again.

## Functions

- [`processes_init`](#processes_init): prepares the list.
- [`processes_start_thread`](#processes_start_thread): starts the module's thread.
- [`process_start_file`](#process_start_file): starts a program that is in memory.
- [`process_start_from`](#process_start_from): starts one by the path of its file, as programs do (with `process_start_from_kernel`).
- [`process_own_name`](#process_own_name): the name of the one that is running.
- [`process_current`](#process_current): the number of the one that is running.
- [`process_end`](#process_end): ends one.
- [`process_tell`](#process_tell): sends a message to its `signals`.
- [`process_tell_listener`](#process_tell_listener): the same, only if it reads them.
- [`process_add_module`](#process_add_module): puts a module of the kernel in `/proc`.
- [`process_forget_all`](#process_forget_all): closes and ends all that a module had.
- [`processes_pause`](#processes_pause): pauses all (with `processes_resume`).
- [`processes_list`](#processes_list): describes them.
- [`process_threads_list`](#process_threads_list): describes the threads of one.
- [`process_details`](#process_details): the pause and the memory of one.
- [`process_open_thing`](#process_open_thing): what one has open.
- [`process_thread_details`](#process_thread_details): what a thread waits for, and where it is.
- [`process_thread_lock`](#process_thread_lock): the locks that a thread has.
- [`processes_end`](#processes_end): lets all save, and ends them, before the computer stops (with `processes_are_ending`).

## processes_init

### Synopsis

```c fragment
void processes_init(void);
```

### Description

`kernel_start` calls it once, before any program starts.

## processes_start_thread

### Synopsis

```c fragment
void processes_start_thread(void);
```

### Description

Starts the thread `process`, which ends by force the children that [don't answer "stop"](#when-the-parent-ends) in
time, and pauses the programs that [pause themselves](#pausing-one), since no thread can pause itself. `kernel_start`
calls it once, after the drivers have started. Programs may start before it; without it, those children are never ended
by force, and a program that pauses itself goes on.

## process_start_file

### Synopsis

```c fragment
typedef void ProcessEndedEvent(int number, const ProcessEnd *end, void *arg);

typedef struct {
    const char **args;
    const char **env;
    const char *folder;
} ProcessArguments;

CodeStatus process_start_file(const char *name, const void *file, size_t size,
                              const ProcessArguments *arguments,
                              ProcessEndedEvent *ended_event,
                              void *arg, int *number);
```

### Description

Loads a program and starts it in a new thread.

### Parameters

- `name`: for the log. 31 bytes are kept, without cutting a character in the middle.
- `file`, `size`: the whole program file, in memory. It may be freed afterwards.
- `arguments`: what the program finds in its
  [`ProcessStart`](#what-a-program-finds-when-it-starts). They may be freed afterwards. NULL is the same
  as a struct with three NULLs:
  - `args`: ends with NULL. If it is NULL, the only argument is `name`, whole.
  - `env`: ends with NULL. If it is NULL, there is none.
  - `folder`: if it is NULL, `/`.
- `ended_event`: called once, when the program has ended and its code and variables are free,
  in the last of the program's threads. It can be NULL.
- `arg`: given to `ended_event`.
- `number`: receives the program's number. Unchanged if it can't be started.

### Return value

- `CODE_OK`
- `CODE_NOT_A_PROGRAM`, `CODE_OTHER_PLATFORM`: as in [`code_load`](platform.md#code_load).
- `CODE_NO_LIBRARY`: one of its [libraries](#libraries) is missing or isn't good, or something that the program uses
  isn't in them. The log says what.
- `CODE_NO_MEMORY`: the program, its libraries or its stack don't fit.
- `CODE_REFUSED`: the computer is stopping.
- `CODE_TOO_MANY_ARGS`: `arguments` take more than `ARGUMENTS_SIZE`.

### Notes

Only in a thread of `thread_create`, since it reads the libraries.

The event may come before `process_start_file` returns. It must not call `processes_end`, which
waits for it. `end` is valid only during the event.

## process_start_from

### Synopsis

```c fragment
typedef struct {
    const char *path;
    const char **args;
    const char **env;
    const char *folder;
    const InheritedResource *resources;
    int resource_count;
    bool ends_with_parent;
} ProcessDescription;

Error process_start_from(int parent, const ProcessDescription *description, int *number);
Error process_start_from_kernel(const ProcessDescription *description,
                                ProcessEndedEvent *ended_event, void *arg,
                                int *number);
```

### Description

Starts the program that is in a file, wherever the [resolver](resolver.md) finds it. It is what the call
[process_start](calls.md#call-5-process_start) does for a program.

`process_start_from_kernel` is the same with parent 0, and calls `ended_event` with `arg` at the end, as
[`process_start_file`](#process_start_file) does. [Init](init.md) is started with it.

The file is read whole into memory, and freed once the program is loaded. The program's name is the last
part of the path, without `.prog`, cut to 31 bytes.

### Parameters

- `parent`: the number of the program that asks, or 0 for the kernel.
- `description`: may be freed afterwards.
  - `path`: the full path of the file. A link is followed.
  - `args`: ends with NULL. The first is the program's name, as in C, and must be there.
  - `env`, `folder`: as in [`process_start_file`](#process_start_file).
  - `resources`, `resource_count`: [what it inherits](#what-a-program-inherits), at most `INHERITED_MOST`, 1,000. The
    handles are those of `parent`, so if that is 0, there can be none.
  - `ends_with_parent`: it is [told to stop](#when-the-parent-ends) when its parent ends. With parent 0 it has no
    effect.
- `number`: receives the program's number. Unchanged if it can't be started.

### Return value

- `OK`
- `ERROR_BAD_REQUEST`: `path`, `args` or its first text is NULL; in the resources, a wrong count, a handle that isn't
  open or is of a listing of keys, a label that is wrong or there twice, or any resource with parent 0.
- `ERROR_NOT_A_PROGRAM`: also a folder, a stream or a cut file.
- `ERROR_OTHER_PLATFORM`: a program compiled for the PC, or for the board.
- `ERROR_NO_LIBRARY`: one of its [libraries](#libraries) is missing or isn't good: also damaged, for another platform,
  or impossible to read. Or something that the program uses isn't in them. The log says what.
- `ERROR_PROCESS_TOO_MANY_ARGS`: `args`, `env` and `folder` take more than `ARGUMENTS_SIZE`.
- `ERROR_NO_MEMORY`: the program, its libraries or its stack don't fit, or one of the files would leave less than
  [`MEMORY_KEPT_FREE`](platform.md#platform_limitsh).
- `ERROR_STOPPED`: the computer is stopping, or the parent is ending or has ended.
- Those of opening and reading the file, such as `ERROR_FILE_NOT_FOUND`, `ERROR_FILE_BAD_NAME` for a path
  that doesn't begin with `/`, or `ERROR_GONE` if its card was taken out.

### Notes

A parent that is stopped while the file or a library is read starts nothing: that is looked at every 64 KB.

Any file with a program in it can be started: the "executable" mark isn't asked for.

## process_own_name

### Synopsis

```c fragment
bool process_own_name(char *name, size_t size);
```

### Description

Copies the name of the program that the current thread runs. For a module that wants to know who called it, since the
functions of a module run in the thread of the program.

### Parameters

- `name`: receives it.
- `size`: its bytes. `PROCESS_NAME_SIZE` is enough for any; with less it is cut.

### Return value

True, or false in a thread that runs no program; then `name` stays as it was.

## process_current

### Synopsis

```c fragment
int process_current(void);
```

### Description

The number of the program that the current thread runs. For a module that notes who called it.

### Return value

The number, or 0 in a thread of the kernel.

## process_end

### Synopsis

```c fragment
Error process_end(int number);
```

### Description

Asks a program to end, and doesn't wait: the event comes when it has. It works on a program
stuck in a loop too. A call to the kernel in progress ends first.

### Parameters

- `number`: the program's.

### Return value

- `OK`
- `ERROR_GONE`: no program with this number is running.
- `ERROR_NOT_SUPPORTED`: it is a [module](#modules-in-proc).

### Notes

A program that finishes or crashes by itself at the same moment may still be told as such.

## process_tell

### Synopsis

```c fragment
Error process_tell(int number, const char *message);
```

### Description

Sends a message to the program's [`signals`](#signals), from any thread, and never waits. "stop" ends a program that
hasn't opened them. The kernel's modules use it, such as a [pty](pty.md#input) for Ctrl-C.

### Parameters

- `number`: the program's.
- `message`: up to 64 bytes.

### Return value

- `OK`
- `ERROR_GONE`: no program with this number is running.
- Any other error: the message is lost, and the log says so.

### Notes

The caller must hold no lock: the program may end, and what it created goes away. It can be the program of this very
thread, which then ends when its call to the kernel does.

## process_tell_listener

### Synopsis

```c fragment
Error process_tell_listener(int number, const char *message);
```

### Description

As [`process_tell`](#process_tell), for a message that may be lost, such as `resized` of a [pty](pty.md#settings). It does
nothing in these cases, each of which is `OK`, without a line in the log:

- The program hasn't opened its [`signals`](#signals). Nobody would read the message, and its queue would take 4 KB.
- The same message waits there already. So many of them still leave room for a "stop".
- The queue is full.
- The program has ended.

### Parameters

- `number`: the program's. A module of the kernel always gets the message.
- `message`: up to 64 bytes. Not "stop".

### Return value

- `OK`
- Any other error, such as `ERROR_NO_MEMORY`: the message is lost, and the log says so.

## process_add_module

### Synopsis

```c fragment
Error process_add_module(const char *name, int *number);
```

### Description

Puts a module of the kernel in `/proc`, [as if it were a program](#modules-in-proc). It stays there until the computer
stops.

### Parameters

- `name`: as in [`process_start_file`](#process_start_file).
- `number`: receives its number, to be given as `parent` to [`process_start_from`](#process_start_from). Unchanged
  after an error.

### Return value

- `OK`
- `ERROR_NO_MEMORY`
- `ERROR_NOT_SUPPORTED`: before `processes_init`. In an [empty start](emulator.md#how-a-test-runs) the PC link starts
  so early, so `pc-link` is in `/proc` only once the rest of the OS has started.

## process_forget_all

### Synopsis

```c fragment
void process_forget_all(int number);
```

### Description

What happens to a program's things when it crashes, for a module, which goes on. `pc-link` calls it when the PC is gone:

- What it had open is closed. Changes to a database that weren't flushed are lost. Calls in progress that wait end with
  `ERROR_GONE`.
- Its [copies](#jobs) are cancelled.
- Its [locks](#locks) are free, and the next to take each is told by `last_holder_died`.
- Its children with `ends_with_parent` get "stop", and are ended by force 2 seconds later. The others go on, with
  `parent` 0. It isn't told how any of them ends, but for one that was already ending.
- Its [`shared`](#shared) ends, and is empty from then on.
- Its `signals` are empty. Who had them open gets `ERROR_GONE`, and can open them again.

It doesn't wait for the children, nor for the calls in progress.

### Parameters

- `number`: the module's. With that of a program, or of nobody, nothing happens.

### Notes

What another thread opens or starts for the module meanwhile may stay, and a call that waits on nothing that is open
goes on. `pc-link`, whose calls run in several threads, puts each between `process_call_begin` and `process_call_end`
(`kernel/process/handles.h`): `process_stop_calls` then ends what they wait for, and cancels at once a copy that such a call begins later. It calls
`process_forget_all` again once they have returned.

## processes_pause

### Synopsis

```c fragment
void processes_pause(void);
void processes_resume(void);
```

### Description

`processes_pause` stops all programs where they are, until `processes_resume`. One that is inside
a call to the kernel finishes the call first, without delaying `processes_pause`. A program
started meanwhile waits before its first instruction.

The kernel and the drivers go on, and so does the time: a program that sleeps for 1 second and
is paused for 5 continues as soon as it may.

### Notes

A program that is [paused in `/proc`](#pausing-one) stays so after `processes_resume`.

Pausing twice is the same as once. Only after `processes_init`, and never in a program's thread.

A paused program can be stopped. One that had already crashed, or called exit, still ends
during the pause, and its event comes.

## processes_list

### Synopsis

```c fragment
typedef struct {
    int number;
    int parent;
    char name[PROCESS_NAME_SIZE];
    const Thread *thread;
    uint64_t cpu_us;
    bool ending;
    bool module;
} ProcessInfo;

size_t processes_list(ProcessInfo *list, size_t size);
```

### Description

Describes the programs that haven't ended, the newest first:

- `number`, `name`: as in [`process_start_file`](#process_start_file).
- `parent`: the program that started it. 0 if it was the kernel, or if the parent has ended.
- `thread`: the main one, only to find it in [`threads_list`](platform.md#threads_list), which has its stack. NULL
  if it has ended before the others.
- `cpu_us`: the processor time of all its threads, also of those that have ended, or `CPU_TIME_UNKNOWN`.
- `ending`: it was stopped, or ended itself, and its last call or its event isn't over yet.
- `module`: it is a [module of the kernel](#modules-in-proc). `thread` is NULL.

### Parameters

- `list`, `size`: the entries to fill, and how many there are.

### Return value

How many programs and modules there are, even if they don't all fit. It stops counting at 1,000.

### Notes

After [`parts_crashed`](parts.md#parts_crashed) it takes no lock. If the list is damaged, it
ends there: the programs after the damage are missing.

Before `processes_init` there are none.

## process_threads_list

### Synopsis

```c fragment
typedef struct {
    int number;
    char name[PROCESS_NAME_SIZE];
    const Thread *thread;
} ProcessThreadInfo;

size_t process_threads_list(int number, ProcessThreadInfo *list, size_t size);
```

### Description

Describes the [threads](#threads) of a program, the lowest numbers first. `thread` is only to find it in
[`threads_list`](platform.md#threads_list).

### Parameters

- `number`: the program's.
- `list`, `size`: the entries to fill, and how many there are.

### Return value

How many threads there are, even if they don't all fit. 0 if there is no such program.

### Notes

After [`parts_crashed`](parts.md#parts_crashed) it takes no lock, as `processes_list`.

## process_details

### Synopsis

```c fragment
typedef enum { LOOK_OK, LOOK_NONE, LOOK_DAMAGED } LookResult;

typedef struct {
    bool paused;
    size_t memory;
    size_t pieces, pieces_memory;
} ProcessDetails;

LookResult process_details(int number, ProcessDetails *details);
```

### Description

Tells more of one program or module than `processes_list`. It and the next three are for kshell, and also work after a
crash:

- `paused`: by [`/proc/12/pause`](#pausing-one). A pause by [`processes_pause`](#processes_pause) doesn't count.
- `memory`: in bytes, the same as in `/proc/12/info`.
- `pieces`, `pieces_memory`: how many pieces [`memory_more`](#more-memory) gave it, and their bytes, which are part of
  `memory`.

### Parameters

- `number`: the program's.
- `details`: where the answer goes.

### Return value

- `LOOK_OK`
- `LOOK_NONE`: there is no such program.
- `LOOK_DAMAGED`: a list or a text of the kernel can't be read. Only after a crash.

What was filled in is only to be used after `LOOK_OK`.

### Notes

After [`parts_crashed`](parts.md#parts_crashed) it takes no lock, and checks all before reading it.

## process_open_thing

### Synopsis

```c fragment
#define LOOK_PATH_SIZE 64

typedef struct {
    char path[LOOK_PATH_SIZE];
    HandleType type;
    bool inherited;
} ProcessOpenThing;

LookResult process_open_thing(int number, size_t index, ProcessOpenThing *thing);
```

### Description

Tells one of the things that a program or module [has open](#what-a-program-has-open):

- `path`: as it was opened, or `""` if it was opened without one. One of more than 63 bytes loses its beginning: it is
  `...` and the end, which never begins in the middle of a character.
- `type`: `HANDLE_STREAM`, `HANDLE_BLOCK`, `HANDLE_DATABASE`, or `HANDLE_KEYS` for a listing.
- `inherited`: it came [with the start](#what-a-program-inherits) of the program.

### Parameters

- `number`: the program's.
- `index`: which one, from 0.
- `thing`: where the answer goes.

### Return value

- `LOOK_OK`
- `LOOK_NONE`: there is no such program, or it has no more things open.
- `LOOK_DAMAGED`: a list or a text of the kernel can't be read. Only after a crash.

What was filled in is only to be used after `LOOK_OK`.

### Notes

If the program opens or closes something between two calls, a thing may come twice or not at all.

After [`parts_crashed`](parts.md#parts_crashed) it takes no lock, and checks all before reading it.
A damaged thing doesn't hide those after it.

## process_thread_details

### Synopsis

```c fragment
typedef enum { THREAD_WAITS_NOT, THREAD_WAITS_TIME, THREAD_WAITS_THING, THREAD_WAITS_LOCK } ThreadWait;

typedef struct {
    ThreadWait wait;
    uint64_t since_us;
    char path[LOOK_PATH_SIZE];
    size_t more;
    int holder, holder_thread;
    bool has_position;
    CodePosition position;
} ProcessThreadDetails;

LookResult process_thread_details(int number, int thread, ProcessThreadDetails *details);
```

### Description

Tells what a thread of a program is waiting for, and where it is:

- `wait`: nothing, only time ([res_wait](calls.md#call-36-res_wait) without streams), something that is open, or a
  [lock](#locks).
- `since_us`: when this wait began, as [`time_now_us`](platform.md#time_now_us). Each call to the kernel is a new wait.
- `path`: of what it waits for, cut as in [`process_open_thing`](#process_open_thing). `""` if it isn't known, as while
  something is being opened.
- `more`: of several things, how many there are besides that of `path`.
- `holder`, `holder_thread`: the numbers of the program and the thread that have the lock. `holder` is 0 if nobody has it
  any more. `holder_thread` is 0 if a module has it.
- `position`: as in [`thread_position`](platform.md#thread_position), also with the library, if `has_position`.

### Parameters

- `number`, `thread`: the program's, and the thread's in it.
- `details`: where the answer goes.

### Return value

- `LOOK_OK`
- `LOOK_NONE`: there is no such program or thread. A module has no threads.
- `LOOK_DAMAGED`: a list or a text of the kernel can't be read. Only after a crash.

What was filled in is only to be used after `LOOK_OK`.

### Notes

After [`parts_crashed`](parts.md#parts_crashed) it takes no lock, and checks all before reading it.

## process_thread_lock

### Synopsis

```c fragment
LookResult process_thread_lock(int number, int thread, size_t index, char path[LOOK_PATH_SIZE]);
```

### Description

Tells the path of one of the [locks](#locks) that a thread has: the one with which it opened the thing, also if it has
closed it since. It is cut as in [`process_open_thing`](#process_open_thing).

### Parameters

- `number`, `thread`: the program's, and the thread's in it.
- `index`: which lock, from 0, in no special order.
- `path`: where the answer goes.

### Return value

- `LOOK_OK`
- `LOOK_NONE`: there is no such program or thread, or it has no more locks.
- `LOOK_DAMAGED`: a list or a text of the kernel can't be read. Only after a crash.

What was filled in is only to be used after `LOOK_OK`.

### Notes

After [`parts_crashed`](parts.md#parts_crashed) it takes no lock, and checks all before reading it.

## processes_end

### Synopsis

```c fragment
void processes_end(void);
bool processes_are_ending(void);
```

### Description

Sends [`stop`](#signals) to all programs, so that those that answer it can save. Whoever is still there 2 seconds
later is ended by force. Then it waits until all have ended and their events have returned. With only programs that
don't open their `signals`, nothing waits for the 2 seconds. [Modules](#modules-in-proc) stay, and get no `stop`.

Paused programs continue, by whomever they were paused, or they couldn't answer. From the call
on, `process_start_file` answers `CODE_REFUSED`, and `process_start_from` `ERROR_STOPPED`. `kernel_stop` and `kernel_restart` call it before
stopping the drivers.

`processes_are_ending` is true from the call on, for who wants to know why a program ended.

If they take over 10 seconds after that, an error in the log says which program doesn't end, and it goes
on waiting.

### Notes

It sleeps, so only in a thread that `thread_create` made, and never in a program's.
Without `processes_init` it only refuses new programs.
