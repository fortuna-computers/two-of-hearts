# Going through a database, and moves (7.5a4)

Goal: `db_keys_start`, `db_keys_next`, `db_keys_enter`, `db_keys_end` and `db_move`. After 7.5a3, in `kernel/database.h`.

Decisions: `modules/kernel/resolver.md` "The calls of programs", "Going through a database gives the values", "`db_move` renames and moves", "A move happens at the flush of the database it leaves" and "The plan of the databases (7.5a)".

## Going through (`kernel/resolver/db-keys.c`)

- `db_keys_start` takes the names at once, through `list`, into memory of the `Keys`: the module's first, without those removed, then the new ones of the overlay. About 1 MB for 10,000 files. A simple value inside: `ERROR_WRONG_TYPE`. Missing: `ERROR_NOT_FOUND`.
- `db_keys_next` asks for each value then. One that is gone meanwhile is skipped. An item of a list is asked by its position, and the end is when a position isn't there any more.
- `name` is the plain name, without `~0` or `~1`. A key made from it needs them: `doc/` says so, and that `db_keys_enter` avoids it. `name` or text that doesn't fit: `ERROR_BAD_REQUEST`, `value->text_size` says how much is needed, and the place doesn't move.
- `db_keys_enter` goes into the value that `db_keys_next` just gave: `ERROR_BAD_REQUEST` before the first, `ERROR_WRONG_TYPE` for a simple value. The result is a `Keys` of its own.
- In a folder, the `Details` from `list` are kept with each name, and inside it `folder_list_fields` and `folder_get` answer from them. Only `to` of a link is asked of the module. This is what makes `ls -l` fast; it applies when the `Database` is a `RESOURCE_FOLDER` and the name isn't in the overlay.
- `Database` counts its users: a `Keys` keeps it after `db_close`, which has flushed and emptied the overlay, so the listing goes on with what the module has. `Keys` has a lock, so that two threads can share it.

## `db_move`

The change is made in the overlay of `from` at once. If `to` is the same `Database`, the new name is seen there too; another `to` shows it only after the flush. `to` needs `OPEN_WRITE`. The change keeps the `OpenResource` of `to` open.

What the flush of `from` does, by what the two are:

| `from` and `to` | |
|---|---|
| The same resource | `DB_MOVE` in the list of `update` |
| Two folders of the same device | `DB_MOVE`, with `to` |
| Two folders of different devices, or a folder and something else | `ERROR_NOT_SUPPORTED`, from `db_move` itself, until `copy` (7.7) |
| Two databases that aren't folders | first `update` of `to` with the value, then `update` of `from`, where the move is a `DB_REMOVE` |

- `places.h` gets a function that says if two `OpenResource`s are of the same `Place`.
- In the last row the value is copied, with its comments if both have them, when `db_move` is called. Several `to`s: in the order of the moves. `replace` false and the key exists in `to`: `ERROR_FILE_EXISTS`, checked with `updating` of `to` held.
- If `to` took its part and then `from` fails, the value is in both. The change remembers that the first half is done, so another flush does only the second. `db_undo` then doesn't take it out of `to`: say so in `doc/`.
- Two `updating` locks are taken in the order of their addresses, or two moves in opposite directions would wait for each other.

## Tests

`test/kernel/database-keys.c`, on both:

- A module's values and nested lists, in order; an empty one; two levels with `db_keys_enter`; a buffer that is too small, then a larger one, loses nothing; `ERROR_KEYS_END` again and again.
- With changes not flushed: a removed, a new and a changed key. After `db_close` the listing goes on. The device goes away in the middle: `ERROR_GONE`.
- A folder of 1,000 files with all details, counting that the module isn't asked for each (except `to`). Files created and removed meanwhile. A name with `~`.
- Two threads on one `Keys`: each value once.
- Moves: rename a file, to another folder of `/tmp`, onto one that exists with and without `replace`, from `/tmp` to a card (refused), between two databases of the test's module; the first refuses; the second refuses, then accepts; two threads moving in opposite directions, 1,000 times.

## Documents

`doc/internals/database.md`; Code map.
