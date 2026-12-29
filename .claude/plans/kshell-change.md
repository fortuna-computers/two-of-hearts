# Kshell: `set` and `unset` with paths, `rm`, `mkdir` (4.3d)

Goal: to change one value of a database, and to remove and create things. After 4.3a.

Decisions: `modules/kernel/kshell.md` "The commands on resources (4.3)"; DECISIONS "Kshell has one text editor, and `set` for a single value", "Kshell's list of commands and small choices".

## Commands (`kshell/commands-change.c`)

Each opens with `db_open`, changes, and `db_flush`es before `db_close`, so that its error is printed. After an error of the flush, `db_undo` before the close. `ERROR_BAD_TEXT` prints the line: `/sd/a.toml, line 12: not valid TOML`, or JSON.

- **`set PATH KEY VALUE`**: when the first word has a `/`; without one it is a driver or module, as now. `run_set` in `commands-parts.c` gives it to `set_key`, and says `not after a crash` itself, since `set` works then for parts.
  - The usage: `PART.VALUE|PATH TEXT...`; the help says both forms. Not three words: the usage of the second form, or that a text with spaces needs quotes.
  - **The type**: the key's own (`db_get_type`), if it exists.

| Its type | What is accepted |
|---|---|
| yes/no | `true`, `false`, `yes`, `no` |
| whole number | a whole number of 64 bits, also `0x...` |
| decimal | any number |
| text | anything |
| `null`, or a new key | `true` or `false`; a whole number; a decimal; else text |
| list or object | refused: `use edit` |

  - Something else: `volume is a whole number`, and nothing changes. A new key inside something that doesn't exist: the error of `db_set_...`.
  - `null` can't be set; a new text `40` neither, since the quotes are gone by then: `edit` does both. The help of `doc/` says so.
  - Numbers: with the kernel's own readers (`text_read_whole`, `text_read_decimal`, `kernel/resolver/text-value.h`) if they serve without a `NodeLimit`; else `strtoll` and `strtod`, checking the whole word.
  - Prints the value read again after the flush: `volume is 40`, as `set` of parts does.
  - A folder is a database too: `set /sd song.mp3/read_only true` works, by itself.
- **`unset PATH KEY`**: of a database that isn't a folder; for a folder, `rm removes files`. A missing key: `no such key`. `db_remove`, flush.
- **`rm PATH`**: the folder it is in, and its last name as the key (`db_key_inside`, `kernel/resolver/db-key.h`, writes `~` as it must), `db_remove`, flush. Doesn't ask. A link is removed, not where it leads. A folder with something in it: the error `ERROR_FILE_NOT_EMPTY`. `rm /`, `.` and `..` as the last name: refused. `rm /proc/12` works when `/proc` exists (7.8a4), by itself.
- **`mkdir PATH`**: `db_set_empty(folder, name, DB_OBJECT)`, flush. Exists: `ERROR_FILE_EXISTS`. Folders above it aren't created.
- `rm`, `mkdir` and those of 4.3e share `path_split`, to the folder and the last name, in `path.c`.

Tab: paths for the first word; for `KEY`, the keys of the database, with `/` after a list or object, by a `Keys` kept as in `complete_path`.

## Tests

`test/pc/kshell-change.c`, on `/tmp` and a database of the test:
- Each row of the table, right and wrong; limits of 64 bits; a new key of each type; inside a list (`players/-`), an object, one that is missing; a read-only key; a module that refuses at the flush; a `.json` and a `.toml` file; a file with a mistake, with its line, which stays as it was.
- `set sound.volume 40` as before; `set ./a.toml k 1` in the current folder; `set a.toml k 1` says that there is no part `a`, and that a path needs a `/`.
- `unset`: a value, an object, missing, of a folder.
- `rm`: a file, a link, an empty and a full folder, a name with `~`, one with the mark `read_only`, the current folder. `mkdir`: new, existing, in a missing folder, in `/rom`.
- `set` with a path after a crash, in `test/pc/kshell-crash.c`.
- `make test-all`.

## Documents

`doc/user/kshell.md`: "Files and other resources"; `set` in "Drivers and modules" points there. Code map.
