# Several threads in one program: the platform (7.8d1)

Goal: more than one thread runs inside the same `Code`. No call for programs yet. After 7.8b3 (`code_add_memory`).

Decisions: `modules/kernel/process.md` "A thread gets a pointer, not a list of resources (7.8d)", "The plan of `process` (7.8)" (stacks and areas); DECISIONS "One thread can't be ended by force".

## Interface (`platform.h`)

`CodeRun` (7.8a2) gets:

```c
    void (*run)(void *); /* in the program: what this thread runs. NULL: its first function */
    void *data;          /* for run */
```

- With `run`, `code_run` calls it; no `ProcessStart`. `CODE_FINISHED` when it returns, with result 0. An address that isn't in the program's code: `CODE_CRASHED`, "bad function 0x8", without running anything.
- Any number of threads may be in `code_run` with one `Code`. `code_unload` only when none is.
- `code_stop`, `code_pause`, `code_resume` stay for one thread; `process` calls them for each.
- `code_owns_memory`: the stacks of all the threads that are in `code_run` with this `Code`. Threads give each other addresses in their stacks, such as `&data` of `thread_start`.

## PC (`platform/pc/code.c`)

`ProgramState` is already for each thread. What is in `Code`: a list of the stacks in use, with a lock that is never held when a signal may jump out (`leave`): add before `in_program` is true, remove after it is false. `checks.c` asks for each access, so reading the list must be cheap and safe in the program's own instructions: a fixed array of atomics (64 threads), not a lock.

## Nano (`code.c`, `gate.S`, `load.c`)

- `kernel_stack` moves from `Code` to the thread: allocated by `code_run`, or before it so that lack of memory is an error of the start (`process` needs it: `Error code_prepare_thread(Code *)`, called by the thread's creator, if there is no better place). `code_kernel_stack_used` follows.
- `code->running` becomes a count.
- `program_call` calls `run(data)` in the same way as the entry: both are a function and one or two values.
- With protection (5.1d2): the first thread's stack is as now. Each further one takes one of the 12 areas, a power of two aligned to itself, from `mem_alloc_area`; so `thread_create` needs a form that takes a stack. All threads have all the areas, so nothing changes at a switch between them, except the first stack's two entries, which stay.
- A crash or overflow is found by the running thread, as today; check `threads_find(saved_too_low)` with several.

## Tests

`test/platform/threads.c`, on both, with a program whose first function publishes its functions' addresses to the test, by a call:

- 8 threads count, each its own; the sum in shared variables with atomics. Floating point in all.
- One stopped, the others go on; one paused; one crashes: its `CodeEnd` is right, and the others go on until stopped (`process` stops them).
- The overflow of one stack; which one is told.
- `&local` of another thread as a buffer of a call; the same address after that thread ended isn't owned.
- `run` outside the code, at an odd address, NULL data.
- Start and end, 1,000 times, no leaks. `make test-threads`, `make test-memory`.
- On the Nano, the memory that one thread takes, for `doc/`.

## Documents

`platform.md`, `nano.md`. Code map.
