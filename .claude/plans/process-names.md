# Registered names, and `settings` (7.8c3)

Goal: `/proc/player/1` leads to `/proc/12`, and `/proc/12/settings` has the priority and the limit of memory. After 7.8a4.

Decisions: DECISIONS "Processes are `/proc/<number>`; names are registered", "Registered names live inside `/proc`", "The small choices of `process` (7.8)"; `modules/kernel/process.md` "The plan of `process` (7.8)".

## Names

- `process_register(name)`: `CALL_PROCESS_REGISTER`. One or more parts with `/` between them, 63 bytes in all, each as a file's name; the first part can't be only digits: `ERROR_FILE_BAD_NAME`. Taken: `ERROR_FILE_EXISTS`. `player` when `player/1` exists, or the reverse: the same error, since one would be a link and a folder. A program can have several, at most 16: `ERROR_NO_MEMORY`.
- They go away when the program ends, before `ended` is told. `process_replace` keeps them.
- In `/proc`: the first parts are listed after the numbers. `player` is a folder that lists `1`; `player/1` is a `RESOURCE_LINK` to `/proc/12`. A path through it (`player/1/info`): `ERROR_FILE_IS_LINK`, and the resolver follows (`resolver.h`).
- Removing a name through the folder: `ERROR_FILE_READ_ONLY`.
- The link and folder resources must be the same pointer while open: a small struct with a count of users, as `Process`.

## `settings`

`priority` is `low`, `normal` or `high`; `memory_limit` is bytes, 0 for none. Any program may change them. Checked all before the first; another value: `ERROR_BAD_REQUEST`.

- **Priority**: `platform.h` gets three below the present ones, `PRIORITY_PROGRAM_LOW`, `_NORMAL`, `_HIGH`, and `void thread_set_priority(Thread *, int)`. Programs start with `_NORMAL`; today they have the drivers' `PRIORITY_NORMAL` (`process.c`). On the Nano: FreeRTOS's 1, 2 and 3; the others stay 4, 8 and 12. The thread keeps its Linux priority on the PC, and only shows the number. A kernel lock held by a slow program lends it the priority of who waits: `lock.c` uses FreeRTOS's mutexes, which do that. `IDF_PRIORITY` becomes a table. Kshell's `threads` shows the new three as `program low`...
- On the board a program that never waits leaves nothing for those with a lower one: say it in `doc/`.
- **`memory_limit`**: kept and shown here; a new one below what the program already uses is accepted, and only stops it from getting more. It is obeyed by 7.8d2 and 7.8e1.
- A child starts with `normal` and without a limit, whatever its parent has.

## Tests

`test/kernel/process-names.c`, `process-settings.c`, on both: each rule and error above; the name is free again when the parent hears `ended`; two programs race for one name, 1,000 times; a path through a link; the name of a program that ends while its folder is being listed. On the Nano: a stuck `high` program and kshell opens, the log flows, a driver restarts; two programs, `low` gets nothing while `normal` calculates, and goes on afterwards.

## Documents

`process.md`, `calls.md`, `platform.md`, `nano.md`; `doc/user/kshell.md` if the text of `threads` changes. OPEN_QUESTIONS "How many thread priorities does the kernel need?": now six. Code map.
