# ipc

The module `ipc` (task 7.6): the streams, blocks and databases that programs create, in `/share` and in their `/proc` folders. Being planned since 2026-12-28; no plan file yet. The design: DECISIONS "The module `ipc` owns what programs create to communicate"; the keys that create each thing: `resolver.md` "The small choices of streams and blocks (7.5b)".

## Decisions

- **2026-12-28, A generic mutex is an empty block (7.6).** (Andre.) A program creates `type = "block"`, `size = 0`, opens it with `block_open` and uses `res_lock`. Why: every resource already has a lock, so the kernel needs nothing new, while a mutex of its own could not be opened by any of the three open calls. The cost: the name "block" doesn't say that it is a mutex; the C library can have a small `mutex_create`. Rejected: `type = "mutex"` with a call `mutex_open`.

- **2026-12-28, A program's streams end with it, except pipes (7.6).** (Andre.) When the program that created a stream in its folder ends, whoever has it open gets `ERROR_GONE`, also in the middle of a wait. Pipes go on, since they end with their last writer or reader, so `ls | more` survives the shell that created the pipe. Blocks and databases go on until their last user closes them, and `/share` belongs to no program. Why: a client learns at once that its server died, instead of filling a queue that nobody reads and waiting forever. The cost: two behaviours, and messages not yet read are lost. Rejected: all go on for who has them open, as files do.

## Still to settle

- **The interface with `process`** (asked, not answered). Claude's pick: `ipc` gives a `CreatedFolder`, one for `/share` and one for each program and thread, with `created_folder_new`, `_end` (removes all; streams give `ERROR_GONE`), `_open`, `_list`, `_get` and `_update`. `process` refuses its own names (`info`, `signals`, `pause`...) and passes it the others, so `ipc` knows nothing of programs. Moving between `/share` and a program's folder, or between two programs, is then `ERROR_NOT_SUPPORTED`. The alternative: `ipc` has all of `/proc/12`, and `process` adds its own things to it.
