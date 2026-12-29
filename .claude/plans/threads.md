# Threads of a program (7.8d2)

Goal: `thread_start`, `thread_number` and `/proc/12/threads`. After 7.8d1, 7.8b5 and 7.8c3.

Decisions: `modules/kernel/process.md` "A thread gets a pointer, not a list of resources (7.8d)"; DECISIONS "Threads are in the tree", "Only the whole program gets signals, not one thread", "One thread can't be ended by force", "The small choices of `process` (7.8)".

## How

- `Process` gets a list of `ProcessThread`: number (1 is the main one, then 2, 3... never used again), name, the platform's `Thread`, what it waits on (7.8b1, 7.8b5), the number of its call (`Process.call` moves here). The thread finds its own in the `context` of `code_run`, so the calls receive `ProcessThread *`, and `process_self` no longer searches: check how the folder's `open` finds it, with a pointer that the thread keeps.
- `CALL_THREAD_START`: name (31 bytes, NULL: the program's), `run`, `data`, stack, address of the number. Stack 0 is `PROGRAM_STACK_SIZE` (`platform_limits.h`, 7.27a); at least 4 KB, at most 1 MB, rounded up to a power of two: `ERROR_BAD_REQUEST` outside. Counted by `memory_limit`, with the kernel's stack.
- The number is written before the new thread runs its first instruction, so that `data` may point to it.
- `CALL_THREAD_NUMBER`.

**Ending**, all with the list's lock:

| What happens | Then |
|---|---|
| A thread's function returns | its locks are released, its stack is freed, the program goes on |
| `main` returns, or any thread calls `exit` | the program finishes: `code_stop` for all others |
| Any thread crashes | the program crashes, with that thread's reason; `code_stop` for all others |
| `process_end` | `code_stop` for all |

The first of these counts. The last thread to leave does what `run_program` does at the end today: handles, `code_unload`, the log, `ended`. So the main thread, if it isn't the last, only leaves. The log names the thread: `hello (3) crashed: write to 0x8, in decode, player.c:12 (thread decode)`; the PC tool must still read that line (`scripts/pc_link/functions.py`).

`thread_start` against the end of the program: refused once `ending` is true. Pauses and priorities go to all threads, and to new ones.

**The folder**: `12/threads` lists the numbers; `12/threads/2` has `info`, read-only: `name`, `state` (`running`, `waiting`, `paused`), `cpu`, `stack`, `stack_used`, `waits_for` (the path given at the open; `""` if nothing. `Shared` keeps it, also for `res_info`, 7.8b6). Removing a thread: `ERROR_NOT_SUPPORTED`. The resources that threads create, in `12/threads/2/shared`, are `ipc`'s (7.6b).

Kshell's `ps 12` shows the threads.

## Tests

`test/kernel/threads.c`, on both:

- `data` in a global, in the heap, on `main`'s stack; 32 threads; the number is right inside the thread.
- Every row of the table above, with the other threads calculating, waiting for ever, holding a lock, and in the middle of a write; two crashes at once.
- Two threads on one stream: closing it frees the other, with `ERROR_GONE`. `res_lock` between two threads of one program.
- The limits of the stack; no memory; `memory_limit`; a bad `run`.
- The folder, while threads start and end. Pause and continue with 8 threads.
- 1,000 programs with 4 threads each that end at any moment; no leaks; `make test-threads`.

## Documents

`process.md`: "Threads", with the warning that `data` must outlive the function that starts the thread; `calls.md`; `doc/user/kshell.md`. OPEN_QUESTIONS: the two about threads stay. Code map.
