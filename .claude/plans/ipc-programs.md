# `shared` of programs and threads (7.6b)

Goal: `/proc/12/shared` and `/proc/12/threads/2/shared`, which end with the program or thread. After 7.6a, 7.8c2, 7.8d2, 7.8e2.

Decisions: `modules/kernel/ipc.md`.

## How

- `Process` and `ProcessThread` get a `CreatedFolder *`, made by the first `open` that needs it, with the list's lock: most programs never create anything. An ending program or thread makes none: `ERROR_GONE`.
- In `kernel/process/folder.c`, `12/shared` and what is after it goes to `created_folder_open`; the same for `12/threads/2/shared`. The `list` of `12` and of `12/threads/2` always has `shared`, a folder. In `update` of `12`, `shared` is one of the kernel's names: it can't be created, removed or renamed, `ERROR_FILE_READ_ONLY`, as `info`.
- `pc-link` (7.8e5) has one too, if that is built: what the PC creates there ends with the link.
- **When it ends**: a program's after its handles are closed (7.8b1) and before `ended` is told to the parent, so a parent that hears it finds nothing left. First those of its threads. A thread's when it ends (7.8d2), after its locks. By `created_folder_end`, once: a stop and an end at the same time must not both do it.
- What the program itself has open there closes before, so a pipe whose only writer it was gives its reader `ERROR_STREAM_END`, not `ERROR_GONE`.
- `process_replace` (7.8e2): the program's stays, the threads' go.
- `signals` (7.8c1) at the end of the program: `memory_stream_end`, so that who has it open to write gets `ERROR_GONE`. It is after its children were told; `process_tell` to a program that is gone does nothing, as before.
- The sender of a message is the program's number already (`stream_write_as`, 7.8b1).

For programs nothing is new in the gate: they create with `db_open`, `db_set_*` and `res_flush`. For the tests' programs, helpers in `test/programs/resources.h`: `create_stream(folder, name, pipe, message)`, `create_block(folder, name, size)`. The path of its own folder comes from `ProcessStart.number`.

## Tests

`test/kernel/process-shared.c`, on both, with programs:

- A server and a client: the client creates `/proc/N/shared/answers`, writes its request with that path to `/shared/requests`; the server answers there.
- The server's stream is in its own `shared`, and the client waits in it, to read, then to write to a full queue, then in `res_wait`: the server finishes, crashes, is stopped; `ERROR_GONE` each time.
- `a | b`, with the pipe in the `shared` of a program that ends right after it started both: 1 MB arrives, and `b` ends with `a`.
- A block mapped by another program when its owner ends: still readable and writable; a database too. The memory comes back when the last one ends.
- A mutex: an empty block in the `shared` of a thread, `res_lock` by two threads, 100,000 rounds; the one that holds it crashes, and the other program is told.
- One program creates in the `shared` of another, which ends.
- Moving from `/proc/12/shared` to `/proc/13/shared` and to `/shared`: `ERROR_NOT_SUPPORTED`. Creating, removing and renaming `/proc/12/shared` itself: refused.
- A registered name: `/proc/player/1/shared/commands`.
- `process_replace`: the program's `shared` is there, that of its thread isn't.
- Writing to `signals` of a program that ended, opened before: `ERROR_GONE`.
- 1,000 programs that create one of each and end in different ways, while another lists and opens them; no leaks; `make test-threads`.

## Documents

`process.md`: "`shared`", and `signals` after the end. `ipc.md`: programs and threads, with the server and its client as the example, and the shell's pipe. `calls.md` if it lists paths. Code map of `process.md` and `ipc.md`. `STATUS.md`: `ipc` is done.
