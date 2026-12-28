# The calls of databases (7.5a3)

Goal: `db_open`, the get and set calls, `db_flush` and `db_close`, for what modules give as `RESOURCE_DATABASE` or `RESOURCE_FOLDER`. After 7.5a1. Files are 7.5a6; going through the values and moves, 7.5a4.

Decisions: `modules/kernel/resolver.md` "The calls of programs" and Decisions "The plan of the databases (7.5a)".

## Interface

`kernel/database.h`, `kernel/resolver/database.c`. For the kernel; `process` (7.8) will check what comes from programs and keep the handles. The signatures of `resolver.md`, "The calls of programs", as they are: `db_open`, `db_close`, `db_get_*`, `db_set_*`, `db_set_empty`, `db_remove`, `db_get_comment`, `db_set_comment`; and:

```c
Error db_flush(Database *db);     /* res_flush, for databases */
void db_undo(Database *db);       /* forgets the changes that weren't flushed */
void db_abandon(Database *db);    /* closes without saving: the program crashed */
```

One new function in `Resource`, optional, only for who keeps comments (files, 7.5a6). Without it, `db_set_comment` is `ERROR_NOT_SUPPORTED`, `db_get_comment` gives an empty text, and `update` never gets a `DB_COMMENT`:

```c
Error (*get_comment)(Resource *resource, const char *key, char *text, size_t size, size_t *needed);
```

`OpenResource` gets a lock, `updating`: one `update` at a time for each resource.

## What was changed and not flushed

- `Database`: the `OpenResource`, `how`, a lock held during each call, the list of `DbChange` with its own copies of keys and texts, and the overlay.
- The overlay: a `MemoryDatabase` with only the first-level keys that a change touched, copied whole from the module (`get`, and `list` for what is inside), and the list of the first-level keys that were removed. A read looks at the first part of its key: in the overlay, removed, or else asked of the module. If the root is a list, or the key is `""`, all of it is copied.
- Each change is made in the overlay at once, so its errors come from the call: missing parent, wrong position, missing key for `db_remove`. What only the module knows (read-only, limits, the type it wants, a name that exists in a folder) comes from the flush.
- `kernel/resolver/db-overlay.h`, `.c`, if `database.c` passes about 400 lines.
- A simple value set again replaces the earlier `DB_SET` of the same key in the list, unless a removal, move or `db_set_empty` came after it. So a refused value can be corrected.

## Rules

- `db_open`: `OPEN_READ` or `OPEN_WRITE`; the flags for files are for 7.5a6, and here `OPEN_CREATE` does nothing if the thing exists, `OPEN_NEW` is what the module answers, `OPEN_EMPTY` and `OPEN_END` are `ERROR_BAD_REQUEST`. A stream or block: `ERROR_WRONG_TYPE`. A file, until 7.5a6: `ERROR_NOT_SUPPORTED`. `*bad_line` (can be NULL) is 0. `limit_ms` has no effect yet (OPEN_QUESTIONS).
- Any change without `OPEN_WRITE`, or if the resource has no `update`: `ERROR_FILE_READ_ONLY`, from the call.
- `db_get_*`: missing key `ERROR_NOT_FOUND`, another type `ERROR_WRONG_TYPE`; the variable stays as it was. `db_get_decimal` also takes a whole number. `db_get_text`: `needed` (can be NULL) counts the zero; if it doesn't fit, `ERROR_BAD_REQUEST` and nothing is written.
- `db_set_null`: `ERROR_NOT_SUPPORTED`; a decimal that is infinite or not a number: `ERROR_BAD_REQUEST`, both until 7.5a6. `db_set_empty` with another type than list or object, `db_set_text` with NULL or invalid UTF-8: `ERROR_BAD_REQUEST`.
- `db_flush`: without changes, `OK` and nobody is called. Otherwise `update` with the whole list, inside `resolver_begin` and `resolver_end`, with `updating` held. `OK`: list and overlay are emptied. An error: both stay, for another try.
- `db_close`: flushes, then always closes. `db_undo` empties list and overlay.
- After the device went away every call is `ERROR_GONE`, except `db_undo`, `db_abandon`, and closing, which frees all and returns `ERROR_GONE` only if there were changes.
- Locks, always in this order: the `Database`'s, `updating`, then the resolver's own. None of the resolver's is held during a function of a module.

## In kshell

`do resolver get PATH KEY`, beside `find`: `/tmp a.txt/size` gives `12`. A text in quotes, a list or object as its type and names (`object: type, size`), cut to the size of the answer. The key `/` stands for `""`, since an argument can't be empty (check in `commands-parts.c`).

## Tests

`test/kernel/database.c`, on both, with a module of its own (values in a struct; `update` checks a range and refuses all or takes all) and the folders of `ramdisk`:

- Every call with every type of value, missing keys and wrong types; texts that just fit and just don't.
- Two open databases on the same resource: a change is seen by the other only after the flush; different keys are both kept; the last flush of one key wins.
- A refusal: nothing changed in the module, the reader still sees the change, correcting the value and flushing works, `db_undo` brings back the module's.
- In a folder: create a folder and a link, flush, find them; a name that exists fails at the flush; remove; a date and a mark; a folder with 1,000 files where one change doesn't ask for the others (count the module's `get`s in the test's own module).
- Without `update`; opened to read; a stream; a missing path.
- The device goes away with changes pending, and during an `update` that waits.
- `db_abandon` changes nothing. No leaks after 100 rounds of open, change and each of the three ends.
- 4 threads that change their own keys through their own `db_open`, and 2 that share one; also in `make test-threads`.
- `test/pc/pc-link-tool.sh`: `do resolver get`.

## Documents

`doc/internals/database.md`: the calls, who sees a change, errors. `doc/internals/resolver.md`: `get_comment`, the action, "The resolver calls only...", and that reading and writing by path exists for databases. Code map.
