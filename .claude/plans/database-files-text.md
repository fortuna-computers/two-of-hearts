# A file as text and as a database at once (7.5c4)

Goal: the rules between those who have one file open as text, as a database and mapped. After 7.5c3 and 7.5b4.

Decisions: `modules/kernel/resolver.md` "A saved text is compared with the text that was opened", "The plan of databases with streams (7.5c)"; DECISIONS "A file being written as text can't be opened as a database", "Invalid text saved over an open database is refused", "Text of an open database shows it as it is now" (as last flushed).

## Who may open what

`OpenResource` counts its writers as text (`Stream`s and `Block`s with `OPEN_WRITE` and without a draft). It has the count of the `FileDatabase` (7.5a6) and the mapping (7.5b4) already. All three are looked at and changed under one lock of the `OpenResource`, so two opens at the same time can't both pass.

| Already open | To read as text | To write as text | As a database | `block_map` |
|---|---|---|---|---|
| As text, to read | yes | yes | yes | yes |
| As text, to write | yes | yes | `ERROR_FILE_BEING_WRITTEN` | yes |
| As a database | yes: the bytes of the file | yes: a draft | yes, shared | `ERROR_FILE_OPEN` |
| Mapped | yes (7.5b4) | yes (7.5b4) | `ERROR_FILE_OPEN` | yes |

- `ERROR_FILE_BEING_WRITTEN`, new, at the end of `error.h`: "being written by a program"; also in `scripts/pc_link/library.c`. When a file is both mapped and being written, this one.
- "As a database" includes a draft: a draft is a user of the `FileDatabase`, which goes on until the last of both closes. So another `db_open` meanwhile works, and shares it.
- To read, nothing is special: the file has the text of the last flush. A save between two reads gives parts of two texts, as with any file: say it in `doc/`.
- **`OPEN_EMPTY`**: the module's `open` empties the file at once (`fs.c:1320`, `ramdisk.c:763`), which must not happen under a database. So for `stream_open` and `block_open` of an existing file the resolver doesn't pass it on, and calls `resize` to 0 afterwards, in the writing turn, if there is no database; otherwise it makes an empty draft. This also serves the check for a mapped file in 7.5b4: replace that one. With `OPEN_NEW` it isn't needed. A program that empties a file and writes nothing must still leave it empty and with a new date: check that `resize` to 0 of an empty file does so in the three, and if not, accept the old date.

## Saving a draft of a file

`draft.c` (7.5c3) keeps also the `FileDatabase`, the format of `original` and the number of its version. `FileDatabase` gets `version`, which goes up at each save that worked. With `updating` held:

1. Nothing written, or the text is the same as `original`: nothing.
2. Read the text in the format that the name says now. `ERROR_BAD_TEXT` and its line; the database and the card stay.
3. `db_compare` with `original`, for the changes. `original` that isn't valid, possible after `db_open` with `OPEN_EMPTY` over a broken file: compare with what is in memory.
4. The version is the one of the open: `replace` the file with the text exactly as it is, then `db_memory_accept` with the new tree.
5. Another version: the `update` of the `FileDatabase` with the changes. One that isn't possible any more, such as a key inside an object that somebody removed, is the error of `update`; the draft stays.
6. It worked: `original` is the text; after 4 also the version, after 5 none, so the next save compares again, since the draft doesn't have what the others changed.
7. `subscriptions_tell` with the changes, on the `FileDatabase`.

- A change only in spacing or in the order of the keys gives no changes, but in case 4 it is saved.
- Changes that others haven't flushed are in their overlays, and are flushed later over the new tree. A list whose positions moved meanwhile: `doc/` says to use `res_lock`.
- Removed while open: 4 and 5 work and are lost with the file, as in 7.5a6. `db_undo` has nothing to do with drafts.
- A full card: the error of `replace`; the draft stays.

## Tests

`test/kernel/database-files-text.c`, on both, in `/tmp` and on a card:

- Each cell of the table, in both orders of closing, and that what was refused works after the other closed. With the file reached by a link.
- Text saved over an open database, with odd spacing, comments and order: byte by byte on the card, and the reader of the database sees the new values.
- With a flush of the database between the open and the save: both changes are there. The same key: the text wins. A second save of the same draft doesn't undo the other's change.
- Changes not flushed in the database, then the text saved, then the flush: both.
- Broken text: the line, the card and the database as before, corrected and saved. The same through the close.
- `OPEN_EMPTY` over an open database: until the save, the file has the old text. `OPEN_EMPTY` without a database: as before this task, `file-streams.c` passes. Appending a line with `OPEN_END`.
- Renamed to `.json` with a draft open: TOML text is refused, JSON accepted.
- A subscriber hears of the keys that the text changed. The database closed before the draft; `stream_abandon`.
- `/tmp` full at the save; the card goes away with a draft.
- 4 threads: one with drafts, two with databases, one that opens and closes as each kind, 500 times: no key is lost, no deadlock, no leaks. Also in `make test-threads`.

## Documents

`doc/internals/database.md`: "As text", for files, with the table. `stream.md`, `block.md`: the errors. `STATUS.md`: 7.5 is finished. Code map.
