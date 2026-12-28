# `process_start` (7.8a3)

Goal: a program starts another by the path of its file. After 7.8a2. Inherited resources come with 7.8b2.

Decisions: DECISIONS "A program is started by a call of its own (7.8)", "Programs go on when their parent ends..."; `modules/kernel/process.md` "The calls of programs", "The plan of `process` (7.8)".

## Interface

`ProcessDescription` and `InheritedResource` in `kernel/process-start.h`, whole from now on. A `resource_count` other than 0 is `ERROR_NOT_SUPPORTED` until 7.8b2; `ends_with_parent` is kept in the `Process` and has effect in 7.8c1.

- `CALL_PROCESS_START`: the address of the description, and of the number.
- For the kernel: `Error process_start_from(int parent, const ProcessDescription *, int *number)`, with a description in the kernel's memory. `pc-link` (3.5c) and kshell (4.3) will use it.

New errors: `ERROR_NOT_A_PROGRAM`, `ERROR_OTHER_PLATFORM`; `ERROR_STOPPED`, if 7.5b1 hasn't added it, when the computer is stopping. `CodeStatus` stays the platform's, and one function translates it.

## What comes from a program (`kernel/process/program-memory.c`, `.h`)

All later calls use these. Another thread of the program may change its memory during the call, so everything is copied first and checked after:

```c
bool copy_in(Process *, void *to, const void *from, size_t size);
bool copy_out(Process *, void *to, const void *from, size_t size);
/* A text of the program, in new memory. NULL: the process is ending as crashed, or *error says why. */
char *copy_text_in(Process *, const char *text, size_t most, Error *error);
```

- A bad address ends the program as a crash, as now (`process_memory_ok`).
- The end of a text is looked for in steps that don't pass the end of the memory it is in: ask `code_owns_memory` for 1 byte, then up to each next multiple of 256.
- The arrays `args` and `env`: pointer by pointer, until NULL; the total has the limit of `ARGUMENTS_SIZE`, so an array without an end stops there.
- `path` or `args` NULL, or `args` without a first one: `ERROR_BAD_REQUEST`. `folder` NULL is `"/"`.

## Starting

1. Copy the description.
2. `resolver_open(path, OPEN_READ)`; anything but a `RESOURCE_FILE`: `ERROR_NOT_A_PROGRAM`. Read it whole with `size` and `read_at`, each inside `resolver_begin` and `resolver_end`, in pieces of 64 KB, and check between them whether the caller is ending. `MEMORY_KEPT_FREE` (`platform_limits.h`, 7.27a) must stay free, as in `ramdisk`.
3. `process_start_file`, with the parent's number. The process keeps `path` as given; its name is the last part of it, without `.prog`, cut to 31 bytes.
4. The number is written before the call returns, though the new program may have ended by then.

When a process ends, `parent` of its children becomes 0, under the list's lock.

A caller that is stopped during the load: nothing starts, and all is freed.

## Tests

`test/kernel/process-start.c`, on both; the programs' files are in `/tmp`, put there by the test, and on the board also in `/rom/programs`:

- `test/programs/start-other.c` starts the path in its first argument with the rest as arguments, and returns the error or 0; the child logs its `ProcessStart`.
- Missing file; a folder; a stream; a text file; a cut program; one for the other platform; a link to a program; a path without `/` in front.
- The parent ends first: the child goes on, with `parent` 0. The child ends before the call returns.
- Bad addresses: the description, each pointer in it, a text that runs into the end of the memory, an array without an end: the program crashes alone, or gets the error.
- Stopped while it loads a large file; no memory for it. 20 programs that each start 5; no leaks.
- `scripts/pc_link`: the errors' names.

## Documents

`calls.md`, `process.md`; `doc/internals/README.md`: opening a program by path is built. Code map.
