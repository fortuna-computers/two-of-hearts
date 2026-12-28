# Pausing one program (7.8c2)

Goal: `/proc/12/pause`. Creating it pauses the program, removing it continues. After 7.8c1.

Decisions: `modules/kernel/posix.md` "4. Pausing a program (Ctrl-Z)"; `modules/kernel/process.md` "The plan of `process` (7.8)"; DECISIONS "`pc-link` has a folder in `/proc`, kshell doesn't".

## How

- In `update` of the folder `12`: `DB_SET` of `pause` with an object (what `db_set_empty(folder, "pause", DB_OBJECT)` and a flush give) pauses; there already: `ERROR_FILE_EXISTS`. A `type` in it, or any other key: `ERROR_NOT_SUPPORTED`. `DB_REMOVE` of `pause` continues; missing: `ERROR_NOT_FOUND`. `info` and `signals` can't be removed or created: `ERROR_FILE_READ_ONLY`.
- While paused, `12/pause` is there: a database without keys, read-only.
- `Process` has two reasons, `paused_by_user` and the list's `all_paused` (kshell). `code_pause` when the first comes, `code_resume` when both are gone. A new program or thread looks at both.
- A program that pauses itself: `code_pause` refuses the running thread (`platform.h`). Another thread has to do it, so the module's thread (7.8c1) does, and the call goes back to a program that then stops. `update` returns `OK` before.
- A call in progress goes on until its end, as with kshell; a read that gets a message meanwhile keeps it for the program.
- The parent is told `paused 12` and `continued 12`, but not for kshell's pause.
- A paused program can be ended. "stop" to one that opened its `signals` waits there until it continues; to one that didn't, it ends.
- `state` in `info`: `paused` for either reason.

## Tests

`test/kernel/process-pause.c`, on both: a counting program stops and goes on; twice; kshell's pause inside and around the user's, all four orders; itself; paused in a wait, with a time limit that passes meanwhile; ended while paused; the parent's messages; a paused program's children go on; 1,000 rounds against its end; `make test-threads`.

## Documents

`process.md`. Code map.
