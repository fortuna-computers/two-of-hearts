# The calls for databases (7.8b4)

Goal: programs open, read, change and go through databases and folders. After 7.8b1, 7.5a4 and, for files, 7.5a6; `db_subscribe` is 7.5c1's, so it comes in this task only if that is done, or else with it.

Decisions: `modules/kernel/resolver.md` "The calls of programs"; `modules/kernel/process.md` "The plan of `process` (7.8)".

## Calls (`kernel/process/calls-databases.c`)

`db_open`, `db_close`, `db_get_type`, `_bool`, `_int`, `_decimal`, `_text`, `db_set_null`, `_bool`, `_int`, `_decimal`, `_text`, `_empty`, `db_remove`, `db_get_comment`, `db_set_comment`, `db_move`, `db_undo`, `db_keys_start`, `_next`, `_enter`, `_end`, `db_subscribe`. To have fewer numbers and one check of memory, the gate has one call for all the gets and one for all the sets, with the `DbType` as a value; the library has the functions that programs see.

- 64-bit numbers and decimals pass by address, on both platforms. A decimal is copied as its 8 bytes.
- Keys and texts: `copy_text_in`; keys up to 4 KB, texts up to 1 MB (the limit of a database).
- `db_get_text`: straight into the program's memory. `needed` goes out also with the error.
- `DbValue` of `db_keys_next`: copied in (for `text` and `text_size`), its `text` checked, copied out.
- `Keys` is `HANDLE_KEYS`: it holds the database by itself, so closing the database first is fine.
- `db_move`: two databases in one call, so `handle_begin` twice; the same handle for both is allowed.
- At the end of the program: finished: `db_close`, which saves, and an error goes to the log; crashed or stopped by force: `db_abandon`. A shared one: only when its last user goes, as that one ended. All `Keys` first.
- `db_close`'s error, a failed save, reaches the program; the handle is gone anyway.

## Tests

`test/kernel/process-databases.c`, on both, with programs on the module of 7.5a3's test, on `/proc` and on files in `/tmp`:

- Each call once with each type; `INT64_MIN`, `NaN`, texts that just fit and just don't; keys of 4 KB and more.
- Bad addresses of each kind; a `Keys` where a database is expected.
- Going through `/tmp` with 1,000 files, and entering; two threads on one `Keys` (when 7.8d2 is done, else from the kernel).
- A program that changes and finishes: saved. Changes and crashes, or is ended by force: not saved. A shared database, with parent and child.
- A program that ends another by `db_remove` of `/proc/N` and a flush.
- No leaks after 100 programs.

## Documents

`calls.md`, `database.md`: from a program. Code map.
