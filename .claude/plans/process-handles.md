# Handles, and the calls for streams (7.8b1)

Goal: programs open, read, write and close streams. After 7.8a4 and 7.5b1. Files as streams work as soon as 7.5b2 is done.

Decisions: DECISIONS "The calls for resources are safe with threads"; `modules/kernel/process.md` "The plan of `process` (7.8)"; `modules/kernel/resolver.md` "The calls of programs".

## Handles (`kernel/process/handles.h`, `.c`)

What a program sees as `Stream *` is a number: the place in its process's table (low 16 bits) and the count of times that the place was used (high 16, from 1), so 0 is never one. The table grows by doubling. Programs keep the opaque types of the headers.

```c
typedef enum { HANDLE_STREAM = 1, HANDLE_BLOCK, HANDLE_DATABASE, HANDLE_KEYS } HandleType;

typedef struct Shared Shared;   /* something open, with a count: several processes may have it (7.8b2) */

Error handle_add(Process *, HandleType, void *open, long *handle);
/* Around each use. Wrong number or type, or closed: ERROR_BAD_REQUEST. */
Error handle_begin(Process *, long handle, HandleType, void **open);
void handle_end(Process *, long handle);
Error handle_close(Process *, long handle);   /* with the error of the close, if it was the last */
void handles_close_all(Process *, bool abandon);
```

- `Shared`: type, the `Stream *`, users. A handle is one user, and so is each call in progress. The last one out closes it, with no lock held.
- **Closing while another thread uses it**: the handle is gone at once. Calls that wait on it must end with `ERROR_GONE`, though the stream itself may stay open for another process. So each thread of a program keeps the handle it is waiting on; `handle_close` marks those threads and wakes them, and the function of `waits_set_stopped` (7.5b1) answers true for a marked one. `calls-streams.c` turns `ERROR_STOPPED` into `ERROR_GONE` for it.
- That same function answers true when the process is ending; what the call returns then doesn't matter.
- **At the end**, after the program's last instruction and before its ended event: finished normally: `stream_close` for each; crashed or stopped: `abandon`, where 7.5c3 has one. An error of a save goes to the log, with the program's name.

## Calls (`kernel/process/calls-streams.c`)

`stream_open`, `stream_close`, `stream_read`, `stream_read_from`, `stream_write`, `stream_move` (if 7.5b2 is done), with the next numbers of `calls.h`. The table of `calls.c` stays the only list; each group of calls gets a file.

- Memory is checked before the call and used directly by the kernel, without a copy: only `process_memory_ok`, since it is data and not addresses. Results (`got`, a new handle) go out with `copy_out`; if the program's address for a new handle is bad, it crashes and the handle closes with it.
- `stream_read_from` is one address of `{ size_t size; void *to; size_t *got; char *sender; size_t sender_size; uint32_t limit_ms; }` besides the handle.
- `stream_write` uses `stream_write_as` (7.5b3) with the program's number, if it is there; otherwise 7.5b3 adds it here. Put that line in its plan if it still exists.
- A program that is stopped: every wait ends at once (rule of `calls.md`, "Stopping a program").
- A database call that can take long on the card ends first; that is the rule too.

For programs: `test/programs/resources.h` and `.c`, linked into every program, with the functions as `resolver.md` declares them. They include `kernel/stream.h` for the types.

## Tests

`test/kernel/process-streams.c`, on both, with programs that work on a stream of the test's module (7.5b1) and on `/dev/null`:

- Open, write, read, close; a missing path; every wrong number: 0, -1, closed, closed and its place used again, another type.
- Bad addresses for each parameter: the program crashes, and the kernel and the stream go on.
- Waits for ever and is stopped; its turn is free afterwards. The module's device goes away: `ERROR_GONE`.
- Ends with 100 streams open: finished, crashed, stopped; none leaks. 70,000 opens and closes, so that the count of a place goes around.
- `handles.c` alone, from kernel threads: closing during a wait; the last user closes; 4 threads, 10,000 rounds; `make test-threads`.
- Measure the kernel's stack on the Nano (`code_kernel_stack_used`) in the deepest call, and settle or update OPEN_QUESTIONS "Is 16 KB enough for the kernel's stack of a program?".

## Documents

`calls.md`; `process.md`: handles; `stream.md`: from a program. Code map.
