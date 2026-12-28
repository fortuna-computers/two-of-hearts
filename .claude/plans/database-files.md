# Files as databases (7.5a6)

Goal: `db_open` on a TOML or JSON file, shared by all who have it open, and saved whole. After 7.5a2, 7.5a4 and 7.5a5.

Decisions: `modules/kernel/resolver.md` "Databases", "A save follows a renamed file", "A module replaces the contents of a file (7.5a)", "The plan of the databases (7.5a)"; DECISIONS "The name of a file says if it is TOML or JSON", "`null` exists only in JSON files".

## How

`kernel/resolver/db-file.h`, `.c`: `FileDatabase`, which is a `Resource` of type `RESOURCE_DATABASE` over a `MemoryDatabase`, with `list`, `get`, `get_comment` and `update`. So `database.c`, `db-keys.c` and `db_move` treat it as any module's, and only `db_open` knows files.

- `OpenResource` gets a pointer to its `FileDatabase` and its count of users. One file has one `OpenResource`, whatever path or link leads to it, so it is found without searching. The first `db_open` reads the file; a second one meanwhile waits for it (a lock of the `OpenResource`; `updating` can serve). The last close frees it.
- `Database` asks its functions of the `FileDatabase`, still inside `resolver_begin` and `resolver_end`: when the card goes, every call is `ERROR_GONE`, also those that memory could answer.
- `update`: `db_memory_prepare`, the text, `replace` of the file, `db_memory_accept`. If the text or the save fails, `db_memory_drop`, and nobody saw anything. Readers aren't stopped while the card writes.

## Rules

- The format: `name` of the file ends in `.json`, in any capitals, or else TOML. Asked at the open, and again at each save. After it was removed: the last known format.
- Opening: more than 1 MB `ERROR_FILE_TOO_BIG`; not valid `ERROR_BAD_TEXT`, with `*bad_line`; `MEMORY_KEPT_FREE` (`platform_limits.h`, 7.27a) stays free.
- `OPEN_CREATE` and `OPEN_NEW` go to the module. A new file is empty, which is an empty database, and stays so on the card until a flush with changes.
- `OPEN_EMPTY` isn't passed on: the database is opened without reading the text, if nobody has it open, and begins with a removal of each first-level key, not flushed. So a broken file can be replaced. If others have it open, the same on what they have. A close always saves it then, also if it was empty already. `OPEN_END`: `ERROR_BAD_REQUEST`.
- Two may open it, one to read and one to write: the second open goes through `resolver_open` with `OPEN_WRITE`, and the module does the rest.
- No `replace` (`/rom`): `ERROR_FILE_READ_ONLY` at each change. Opening to write is refused by the module already.
- `db_set_null` is allowed when the file is JSON now. At a save as TOML, a null anywhere is `ERROR_NOT_SUPPORTED`, and so is a root that isn't an object: possible only after a rename. Infinite decimals and `nan`: allowed in TOML; in JSON `ERROR_BAD_REQUEST` from the call, `ERROR_NOT_SUPPORTED` from the save.
- `db_set_comment` when the file is JSON now: `ERROR_NOT_SUPPORTED`; `db_get_comment` gives an empty text.
- A text larger than 1 MB isn't saved: `ERROR_FILE_TOO_BIG`.
- Not here, but in 7.5c4: a file that is open as text for writing (nobody can yet), and text of an open database.

## Tests

`test/kernel/database-files.c`, on both, in `/tmp`, and on a card with `memory-cards.h` or `card-files.h`:

- Open, change, close; the text on the card, byte by byte, in both formats, with the comments. Nothing changed: the date of the file stays.
- Two databases on one file, by two paths, one through a link, one with other capitals on a card.
- Renamed while open to another name, to `.json` and back, with a null and with comments; its folder renamed; removed, and the save doesn't bring it back.
- A broken file: the line; `OPEN_EMPTY` on it works, and before the flush the card still has the broken text.
- A full `/tmp`: the save fails, the old text is there, `db_undo`; after making room, the same flush works.
- `db_move` between two files, and what is in both if the second save fails.
- `/rom`: reads, refuses changes. One file with settings goes into the test's image (`test/make-rom.sh`).
- The card goes away with changes pending. 4 threads with a key each: all 4 are there at the end.
- `test/pc/fs-cuts.c` needs nothing: 7.5a5 has it.
- In kshell, by `pc-link-tool.sh`: `do resolver get /rom/... KEY`.

On the Nano, the time of a save of a 2 KB settings file on a card, in `doc/`.

## Documents

`doc/internals/database.md`: files. `doc/internals/resolver.md`: what programs' calls are left (streams, blocks). The user's documentation gets nothing until a program can use it. Code map. `STATUS.md`: databases are done, but for 7.5c1 to 7.5c4.
