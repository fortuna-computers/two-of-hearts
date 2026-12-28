# Databases in memory, and JSON (7.5a1)

Goal: the part of the databases that knows nothing of resources, paths or programs: values in memory with keys, lists, comments and changes, and JSON text to and from them. Used by files (7.5a6), and later by `ipc` (7.6). TOML is 7.5a2 (`database-toml.md`).

Decisions: `modules/kernel/resolver.md` "Databases" (keys, limits, refused files) and Decisions "The plan of the databases (7.5a)".

## Files

- `kernel/resolver/db-value.h`: `DbType`, `DbValue`, `DbAction`, `DbChange`, moved out of `resource.h`, which includes it. `DbChange.to` needs only `typedef struct Resource Resource`. New action `DB_COMMENT`: `value.text` is the comment of `key`, NULL removes it.
- `kernel/resolver/db-key.h`, `.c`: goes through a key: splits it at `/`, decodes `~0`, `~1` and `~2` (the empty name), and writes a name as a part of a key. Any other `~x`, or an empty part, is `ERROR_BAD_REQUEST`. `folder.c` has its own `~0`; let it use this if it stays simpler.
- `kernel/resolver/db-node.h`, `.c`: `Node`, one value. For the text formats and `db-memory.c`.
- `kernel/resolver/db-memory.h`, `.c`: `MemoryDatabase`.
- `kernel/resolver/json.h`, `.c`.

The Makefile and `platform/nano/kernel.cmake` take `kernel/resolver/*.c` already.

## `Node`

- Type, value, name (NULL in a list), comment (NULL almost always), and for a list or object a table of pointers to its items, in order. So item 17 of a list is found at once.
- An object with more than 32 keys also gets a hash table of positions (open addressing, FNV-1a), or a big file would take the square of its size to open and to go through.
- Up to 32 levels, the root being level 0. Nothing here is recursive: threads' stacks are small. Reading, writing, copying and freeing keep the path of open nodes in an array of 33.
- All memory from `mem_alloc`. Reading a text stops with `ERROR_NO_MEMORY`, and frees all, when less than 2 MB would be left: ask `mem_free_size` once for every 64 KB taken, not for each node. The limit is a parameter, for the tests.

## `MemoryDatabase`

```c
typedef struct MemoryDatabase MemoryDatabase;

/* Takes the node; NULL: an empty object. NULL without memory, and then the node is freed. */
MemoryDatabase *db_memory_create(Node *root);
void db_memory_free(MemoryDatabase *);

/* As the functions of a Resource with the same names. */
Error db_memory_list(MemoryDatabase *, const char *inside, Names *names);
Error db_memory_get(MemoryDatabase *, const char *key, DbValue *value);
Error db_memory_get_comment(MemoryDatabase *, const char *key, char *text, size_t size, size_t *needed);
Error db_memory_update(MemoryDatabase *, const DbChange *changes);  /* prepare, then accept */

/* update in two halves, so that a file can be saved between them. One at a time; others may read
 * meanwhile, and see the old values. */
Error db_memory_prepare(MemoryDatabase *, const DbChange *changes, Node **next);
void db_memory_accept(MemoryDatabase *, Node *next);
void db_memory_drop(MemoryDatabase *, Node *next);
```

- It has a lock, held only while it reads or swaps memory. `names_add` is called without it, one name at a time, by position; or on a copy of the names if that is simpler.
- `prepare` makes a new root that shares with the old one the first-level values that no change touches, and has copies of the others. A root that is a list, or a change of the key `""`, copies all of it. If any change fails, all copies are freed and nothing has changed. `accept` swaps the roots and frees what only the old one had.
- The key `""` is the root. It can be of any type (JSON allows it); `db_memory_create(NULL)` is an object.

What each change does:

| Change | Rule |
|---|---|
| `DB_SET` | The parent must exist and be a list or object: otherwise `ERROR_NOT_FOUND`, or `ERROR_WRONG_TYPE` if it is a simple value. A new key goes at the end. An old one keeps its place and its comment, and what was inside it goes |
| in a list | `players/-` adds at the end. A position equal to the number of items adds too; a larger one is `ERROR_NOT_FOUND`. A name that isn't a number in its shortest form (`01`, `x`) is `ERROR_NOT_FOUND` |
| `DB_REMOVE` | With all inside; the later items of a list move down. Missing: `ERROR_NOT_FOUND`. `""`: `ERROR_BAD_REQUEST` |
| `DB_MOVE` | Inside the same database (`to` isn't looked at). `replace` false and the name exists: `ERROR_FILE_EXISTS`. Into itself: `ERROR_BAD_REQUEST`. To the same key: nothing. In a list: taken out first, then put in before the item that has that position. The comment goes along |
| `DB_COMMENT` | The key must exist. Control characters other than a line end or a tab: `ERROR_BAD_REQUEST` |

A level past 32 is `ERROR_BAD_REQUEST`. Texts that aren't UTF-8 are `ERROR_BAD_REQUEST` (move `character_size` of `ramdisk.c` to `kernel/utilities/utf8.h`, and use it from both; `kshell/utf8.c` first: see if it already serves).

## JSON

```c
/* bad_line: from 1, for ERROR_BAD_TEXT; otherwise 0. */
Error json_read(const char *text, size_t size, size_t keep_free, Node **root, int *bad_line);

/* The text, to be freed. ERROR_NOT_SUPPORTED: a decimal that is infinite or not a number. */
Error json_write(const Node *root, char **text, size_t *size);
```

- Strict JSON (RFC 8259): no comments, no final commas. A BOM at the start is skipped. Empty, or only spaces: an empty object.
- `ERROR_BAD_TEXT`: a key that appears twice in one object, a whole number that doesn't fit in 64 bits, a zero character (also `\u0000`), text that isn't UTF-8, half of a surrogate pair, more than 32 levels, a decimal too large for a double.
- A number with `.`, `e` or `E` is a decimal, any other a whole number, also `-0`, which is 0.
- More than 1 MB is `ERROR_FILE_TOO_BIG`, in both directions.
- Written with 2 spaces for each level, one item a line, `[]` and `{}` for empty ones, a line end at the end. Characters above 127 as they are. A decimal in the fewest digits that read back the same (15, 16, then 17), always with a `.` or an `e`, so that it stays a decimal.
- Comments aren't written.
- Check on the Nano that `snprintf("%.17g")` and `strtod` are exact there, before relying on them (a test with the hard cases: `5e-324`, `1.7976931348623157e308`, `0.1`, `2.2250738585072011e-308`).

New errors, at the end of `error.h`, with their texts: `ERROR_WRONG_TYPE` ("of another type"), `ERROR_KEYS_END` ("no more values"), `ERROR_BAD_TEXT` ("not valid TOML or JSON").

## Steps

1. `db-value.h`, the errors, `db-key`.
2. `Node` and `MemoryDatabase`, with their tests.
3. JSON, with its tests, and the comparison with Python.
4. Code map in `modules/kernel/resolver.md`; `doc/internals/database.md` begins (link it in `doc/internals/README.md` and `resolver.md`).

## Tests

- `test/kernel/db-memory.c` (`tests.txt`, both platforms): each row of the table above, with each of its errors; several changes together, of which the last fails, and all is as before; two on the same first-level key; positions after a removal; `~0`, `~1`, `~2`, and wrong ones; the 32nd and the 33rd level; an object of 5,000 keys; no memory at each allocation, if the tests already have a way to make `mem_alloc` fail (`grep`), otherwise only through `keep_free`; no leak after 100 rounds (DECISIONS "Tests don't expect the free memory to be the same to the byte"); a thread that reads while another updates sees only whole updates.
- `test/kernel/json.c`: each rule above, `bad_line` on the first and last line and after `\r\n`, and write then read gives the same.
- `test/pc/database-text.py`, with a small program `test/pc/database-text.c` that reads a file and writes it as JSON: some 2,000 random documents, and as many with one character changed, against Python's `json`. A fixed seed, printed on failure. Python also accepts `NaN`, repeated keys, big numbers and half pairs: those differences are expected, by name. Under 10 s.

`make test-all` at the end; the board's run may stay for later if the Nano isn't there, but then say so in STATUS.

## Documents

`doc/internals/database.md`: keys, JSON, limits, the functions for modules. No mention yet of the calls of programs.
