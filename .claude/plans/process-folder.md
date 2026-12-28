# `/proc` (7.8a4)

Goal: `/proc` lists the running programs, `/proc/12/info` describes one, and removing `/proc/12` ends it. After 7.8a3.

Decisions: DECISIONS "Processes are `/proc/<number>`; names are registered", "The small choices of `process` (7.8)", "One thread can't be ended by force"; `modules/kernel/process.md` "The plan of `process` (7.8)".

## How

`kernel/process/folder.c`: `resolver_add("process", ...)` in the module's `init`, so the path is `/proc`. Its `open`:

| Path | Resource |
|---|---|
| `""` | folder; `list` gives the numbers, in order; `update` takes `DB_REMOVE` of a number |
| `12` | folder: `info`, and what later tasks add |
| `12/info` | database, without `update` |

- The resources are inside `Process`, so that the same thing gives the same pointer (`resolver.h`). `Process` gets a count of users: the list is one, each open resource another; the last frees it. After the end, `list` and `get` are `ERROR_GONE`.
- A name that isn't a plain number (`012`, `+1`, `-1`, too large): `ERROR_FILE_NOT_FOUND`. Registered names are 7.8c3.
- `update`: checks all the changes, then `process_end` for each. It doesn't wait for the end. The number stays listed, as `ending`, until the program is gone. Removing it again meanwhile is `OK`. Any other change: `ERROR_NOT_SUPPORTED`; inside `12` too.
- A program may remove its own folder: it ends as stopped when the call returns.
- `folder_get` and `folder_list_fields` (`kernel/resolver/folder.h`) answer for `12/type`. Dates: when it started, once `clock.h` gives real ones.

`info`:

| Key | Value |
|---|---|
| `name`, `path` | texts; `path` is `""` for `process_start_file` |
| `state` | `running`, `paused` (by kshell; more in 7.8c2), `ending` |
| `memory` | bytes: code, variables and stacks |
| `parent` | a number, or 0 |
| `cpu` | milliseconds; -1 if the platform doesn't know |

`memory` needs one function of the platform: `size_t code_memory(const Code *)`, with the kernel's stack on the Nano. `cpu` comes from `threads_list`; look for the thread without a large array on the 16 KB stack (a function of the platform for one thread, `bool thread_info(const Thread *, ThreadInfo *)`, if the present one can't).

Kshell's `ps` goes on using `processes_list`: it must work after a crash.

## Tests

`test/kernel/process-folder.c`, on both, through `resolver_open`, and through `db_` if 7.5a3 is done:

- Empty `/proc`; three programs; the names that aren't numbers; every key of `info`; writing to it is refused.
- Removing: a stuck program, one that sleeps, one paused by kshell, one that doesn't exist, twice; a list with a wrong change ends nobody.
- `info` open while its program ends: `ERROR_GONE`, and no leak. The program's number used again later doesn't mix the two.
- 4 threads that list and read while programs start and end, 1,000 times; `make test-threads`.
- `test/pc/pc-link-tool.sh`: `do resolver find /proc/1/info`.

## Documents

`process.md`: "In `/proc`". `doc/user/` only if a page about paths exists there. Code map.
