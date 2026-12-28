# Databases of modules as text (7.5c3)

Goal: `cat /dev/audio/settings`, and saving that text, through streams and blocks; with the comparison and the drafts that files use in 7.5c4. After 7.5a6, 7.5b2 and 7.5c1.

Decisions: `modules/kernel/resolver.md` "A saved text is compared with the text that was opened", "The plan of databases with streams (7.5c)", "Only `res_flush` gives the bad line of a save"; DECISIONS "A database that isn't a file is TOML when opened as text", "Invalid text saved over an open database is refused".

## The comparison (`kernel/resolver/db-compare.h`, `.c`)

Knows only `Node` (7.5a1), as the text formats do:

```c
/* What turns `before` into `after`, as a list that ends with { 0 }; NULL if nothing. comments:
 * also DB_COMMENT. */
Error db_compare(const Node *before, const Node *after, bool comments, DbChange **changes);
void db_changes_free(DbChange *changes);
```

- Objects by name: missing ones `DB_REMOVE`, new ones `DB_SET`, then what is inside. The order of keys isn't compared.
- Lists by position: the common part item by item, then `DB_SET` at the end, or `DB_REMOVE` from the last one back.
- Another type, whole number and decimal included: `DB_SET`; a list or object as an empty one and then its contents. `nan` is equal to `nan`.
- The root of another type: `ERROR_NOT_SUPPORTED`.
- No recursion: an array of open nodes, as in 7.5a1.

## The draft (`kernel/resolver/draft.h`, `.c`)

One for each `Stream` or `Block` that has the text of a database: the text, its size and capacity, and a lock. If it may be written, also `original`, the text as it was when opened, and whether anything was written.

- The text of a module's database: its whole tree by `list` and `get` (the overlay of 7.5a3 has a function that copies it), `get_comment` if there is one, then `toml_write`.
- `bytes.c` (7.5b2) gets the draft as well as the `OpenResource`, and reads, writes, asks the size and resizes in memory. So positions, `stream_move`, `OPEN_END`, `AT_END` and the gap of zeros are written once.
- **Saving**, at a flush and at the close, only if something was written: read `original` and the text with `toml_read`, `db_compare`, and one `update` with all, inside `updating`, then `subscriptions_tell` (7.5c1). It worked: `original` becomes the text of now. It failed: the draft stays, for another try.
- A comment that changed is sent only if the resource has `get_comment`; otherwise it is ignored.

## Interface

- `stream_flush` and `block_flush` get `int *bad_line`, which can be NULL; change their callers. 0 if the error isn't `ERROR_BAD_TEXT`.
- `Error stream_abandon(Stream *)`, `Error block_abandon(Block *)`: as the closes, but a draft isn't saved. For a program that crashed (7.8).

## Rules

- `stream_open` and `block_open` accept `RESOURCE_DATABASE`, which was `ERROR_WRONG_TYPE`. A `RESOURCE_FOLDER` still is.
- `OPEN_WRITE` without `update`: `ERROR_FILE_READ_ONLY`, from the open. `OPEN_EMPTY`: the draft begins empty and written; `original` is still the text. `OPEN_CREATE` does nothing, `OPEN_NEW` is what the module answers.
- Opened to read: the text of that moment, until it is closed.
- An empty text is an empty database: it removes all keys, which most modules refuse.
- More than 1 MB: `ERROR_FILE_TOO_BIG`, from the write. `MEMORY_KEPT_FREE` (`platform_limits.h`, 7.27a) stays free: `ERROR_NO_MEMORY`.
- `block_map`: `ERROR_NOT_SUPPORTED`. `stream_wait`: always ready.
- The device went away: every call is `ERROR_GONE`, though the text is in memory.
- The close always closes; a failed save is its error.
- `do resolver read PATH` shows the start of the text. Nothing to write there.

## Tests

- `test/kernel/db-compare.c`, on both: each rule; 2,000 random pairs of trees (fixed seed): `before` with the changes made by `db_memory_update` is equal to `after`, but for the order.
- `test/kernel/database-text.c`, on both, with the module of 7.5a3's test, to which a value that changes by itself and a read-only one are added:
  - The text, byte by byte; as a stream in pieces of 1 byte, and as a block.
  - One key edited: `update` gets only that one, also after the other value changed by itself. The same with `OPEN_EMPTY` and the whole text written again.
  - Two drafts at once, different keys: both kept. The same key: the last.
  - Refused by the module; broken text, with its line at the flush and only the error at the close; corrected and flushed again; two saves of one draft.
  - Opened to write and closed without writing: no `update`. Written the same: no `update`.
  - A subscriber hears of what the text changed, and only of that.
  - `stream_abandon`; no `update`; a folder; the limit of 1 MB; the device goes away with a draft.
  - No leaks after 100 rounds. 4 threads with a draft each, a key each. Also in `make test-threads`.
- `test/pc/pc-link-tool.sh`: `do resolver read` of a database that exists by then, such as one of 7.9b, or that of the test build.

## Documents

`doc/internals/database.md`: "As text", with what a program must do to save only its edits: keep the text open from reading to saving. `stream.md`, `block.md`: the new parameter, what can be opened. Code map.
