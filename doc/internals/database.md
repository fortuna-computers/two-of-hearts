# Databases

Values with names, as in a TOML or JSON file. The first half of this page is about the values, and about reading and
changing those of any module, folder or file, by its path, from the kernel or [a program](#from-a-program). The second
half, from [db-memory.h](#db-memoryh) on, is what the kernel builds them with: values kept in memory, and JSON and TOML text.

- [Values](#values)
- [Keys](#keys)
- [Changes](#changes)
- [Who sees a change](#who-sees-a-change)
- [Hearing of changes](#hearing-of-changes)
- [Going through the values](#going-through-the-values)
- [Moving](#moving)
- [Files](#files)
- [As text](#as-text)
- [JSON](#json)
- [TOML](#toml)
- [Limits](#limits)
- [From a program](#from-a-program)
- [database.h](#databaseh)
- [db-memory.h](#db-memoryh)
- [db-node.h](#db-nodeh)
- [db-compare.h](#db-compareh)
- [json.h](#jsonh)
- [toml.h](#tomlh)
- [db-key.h](#db-keyh)

## Values

A value is null, true or false, a whole number of 64 bits, a decimal (`double`), a text, a list or an object.
A list has values in order, and an object has values with names, also in order. The outermost value, the root, is
nearly always an object, but can be any of them. Texts and names are UTF-8, without a zero character.

A value can have a comment: a text of one or more lines, which explains it. Reading or listing values never
shows it.

## Keys

A key says which value is meant, as names with `/` between them:

| Key | |
|---|---|
| `volume` | in the root |
| `players/1/name` | the name of the second player |
| `players/-` | a new item at the end of the list, only to put something there |
| `""` | the root |

In a name, a `~` is written `~0` and a `/` is `~1`. An empty name is `~2`. Any other `~`, or nothing between two
`/`, is `ERROR_BAD_REQUEST`.

A position in a list is a number from 0, in its shortest form: there is no `players/01`.

## Changes

An update takes a list of [changes](resolver.md#dbchange), makes them in their order, and makes all or none of
them. Whoever reads meanwhile sees the values from before it, and then all the new ones.

| Change | Does | Errors |
|---|---|---|
| `DB_SET` | A new key goes at the end. One that exists keeps its place and its comment, and loses what was inside it | `ERROR_NOT_FOUND`: what it would be in isn't there. `ERROR_WRONG_TYPE`: that isn't a list or object |
| `DB_REMOVE` | Takes it out, with all that is inside it | `ERROR_NOT_FOUND`. `ERROR_BAD_REQUEST`: the root |
| `DB_MOVE` | Gives it another key, in the same database. Its comment goes along. `to` isn't used | As `DB_SET`. `ERROR_FILE_EXISTS`: the new key exists, and `replace` is false. `ERROR_BAD_REQUEST`: into itself |
| `DB_COMMENT` | `value.text` becomes the comment of the key, or NULL removes it | `ERROR_NOT_FOUND`. `ERROR_BAD_REQUEST`: a control character that isn't a line end or a tab |

In an object, a moved value goes at the end, or takes the place of the one it replaces.

In a list:
- Setting the position after the last one adds an item, as `-` does. A larger one is `ERROR_NOT_FOUND`.
- After a removal, the later items move down.
- A move first takes the value out. Then it goes before the item that has the new position now. Nothing is
  replaced.

## Who sees a change

Whoever opens a database with [`db_open`](#db_open) changes it one value at a time, and then flushes:

```c fragment
Database *db;

if (db_open("/dev/screen/settings", OPEN_WRITE, &db, NULL, 0) == OK) {
    db_set_int(db, "width", 800);
    db_set_int(db, "height", 600);
    e = db_close(db); /* flushes: the module takes both, or refuses both */
}
```

- Before the flush, only who reads through the same `Database` sees the change. After it, everybody does.
- If two flushes change the same key, the last one wins. Different keys are both kept.
- A mistake that can be seen in the values, such as a missing key, is an error of the call that makes it.
  What only the module knows, such as a range, or a name that exists in a folder, is an error of the flush.
- A flush that is refused keeps the changes. Setting the same key again takes the place of the earlier value, so a
  wrong one can be corrected; not one that was added with `-`, nor one set before a later removal, or a later new
  list or object. [`db_undo`](#db_flush) forgets them all.
- What a change touches is copied from the module, with all that is under the same first name: for
  `players/1/name`, all of `players`. Until the flush, that `Database` doesn't see what others change there.
- On a card, `A.txt` and `a.txt` are the same file, but not before the flush: a change of one isn't seen by the
  other name.

After the device went away, every call is `ERROR_GONE`, but for `db_undo` and `db_abandon`. `db_close` then
returns it only if there were changes, which are lost.

In kshell, `get` of the [resolver](resolver.md#looking-and-commanding) shows a value.

## Hearing of changes

[`db_subscribe`](#db_subscribe) gives a [stream](stream.md) that has a message when a key, or anything inside it,
was changed. The message is empty: it says only that something changed, and the program reads again what it needs.

```c fragment
Stream *changes;

if (db_subscribe(db, "players", &changes) == OK) {
    do
        draw_players(db);
    while (stream_read(changes, NULL, 0, NULL, FOREVER) == OK);
    stream_close(changes);
}
```

- **Subscribe first, and read the values after.** Then no change is missed: the message stays until it is read.
- There is one message at most, also after many changes.
- It comes after a flush that worked, also one's own, and also if the new value is the same as the old one. Changes
  that weren't flushed, or that were refused, tell nobody.
- A module also tells of values that change by themselves, such as a volume with its key on the keyboard
  ([`resolver_changed`](resolver.md#resolver_changed)).
- The key needs not exist yet. `""` is everything.
- In a list, a removal, a move or a new item with `-` is told to all who care about anything in that list, since the
  positions change.
- A [move](#moving) is told at both keys, also in two databases.
- Keys are compared as they are written: on a card, a change of `A.txt` isn't told to who wrote `a.txt`.
- A file keeps its subscriptions when it is renamed. A change saved [as text](#a-file-as-text-and-as-a-database) is told too.
- A folder tells of what is changed through it, of files that are created, and of files that were written, when the
  last user closes them ([more](folder.md#telling-of-new-and-written-files)). It tells only of what is directly in it.
- With [`stream_wait`](stream.md#stream_wait), a thread waits for several of them, and for other streams.

The stream goes on after `db_close`, until `stream_close`, and until then a file counts as open. When the device goes
away, it is `ERROR_GONE`.

## Going through the values

[`db_keys_start`](#db_keys_start) begins a listing, which gives each value with its name:

```c fragment
Keys *files, *details;
char name[NAME_SIZE], text[64];
DbValue value = { .text = text, .text_size = sizeof text };

e = db_keys_start(db, "", &files);
while (e == OK && (e = db_keys_next(files, name, sizeof name, &value)) == OK)
    if (db_keys_enter(files, &details) == OK) { /* the size, the date... */
        ...
        db_keys_end(details);
    }
```

- The values come in order, with the changes of that `Database` that weren't flushed. New keys come last.
- The names of an object are taken at the start, and each value is read when its turn comes. One that was removed
  meanwhile is skipped, and a new one isn't seen. A list is read by position, until there is none.
- In a folder, the details of each file come with its name, so [`db_keys_enter`](#db_keys_enter) doesn't search the
  folder again; only `to` of a link does. A file removed meanwhile may still come. 10,000 files take less than 1 MB.
- The values of one name in a folder, `db_keys_start(db, "song.mp3", &details)`, also cost one search, and are those of
  that moment. They have [`id` and `device`](folder.md#which-file-it-is) too.
- The name is as it is, without `~0` or `~1`. A key made from it needs [them](#keys); `db_keys_enter` doesn't.
- A listing goes on after `db_close`, with what the module has then.

## Moving

[`db_move`](#db_move) gives a value another key, or puts it in another database. It is a change as the others: it
happens at the flush of the database that the value leaves, for both sides. Until then, only who reads through that
`Database` sees that it left, or its new name if that is in the same database.

| From and to | At the flush |
|---|---|
| The same database or folder, also opened twice | One change, of the module |
| Two folders of one device | One change, of the module |
| Two databases that aren't folders | The other one gets a copy, then the value is removed here |
| Folders of two devices, or a folder and a database | `ERROR_NOT_SUPPORTED`, from the call |

Between two databases:
- What is copied is the value at the time of the call, with its comments if both have them.
- In a list, `-` adds an item. A position that exists is as any key that exists: replaced, or an error. Inside one
  database a moved value goes [before it](#changes) instead.
- If the other one took its copy and then the flush fails here, the value is in both. The next flush doesn't send it
  again, and `db_undo` doesn't take it out of the other one.
- Each value is sent alone, in the order of the calls. If one is refused, those before it are there already.
- It is sent before the lock of the database that it leaves is taken, since one may be kept in the other:
  `/settings/editor` is in the file `/sd/settings/editor`.

## Files

A file whose name ends in `.json`, in any capitals, is JSON. Any other is TOML.

```c fragment
Database *db;
int line;

if (db_open("/sd/game.toml", OPEN_WRITE | OPEN_CREATE, &db, &line, 0) == OK) {
    db_set_int(db, "score", 100);
    e = db_close(db); /* saves the file */
}
```

- The first `db_open` reads the whole file into memory, and the others share its values, by whatever path or link they
  came. The last `db_close` frees them. While they are there, a file can also be changed
  [as text](#a-file-as-text-and-as-a-database).
- A flush with changes [replaces](folder.md#files-that-are-open) all the contents: after an error or a power cut the
  file has the old ones. Nobody sees the new values before they are saved. Without changes the file isn't written, so its
  date stays.
- A new file is empty, and so is its database, until the first flush with changes.
- `OPEN_EMPTY` begins with an empty object, and is a change as any other: the file keeps its text until the flush, and
  [`db_undo`](#db_flush) takes it back. The old text isn't read, so this also replaces a file that isn't valid.
  `db_close` then always saves. What others flushed after the open goes away too, also what a [move](#moving) put
  there: flush once before moving something into it.
- A file that is renamed while it is open, or whose folder is, is saved with its new name, in the format of that name.
  One that was removed isn't brought back.
- What only one format has:

| | TOML | JSON |
|---|---|---|
| Null | `ERROR_NOT_SUPPORTED` | yes |
| Comments | yes | setting one is `ERROR_NOT_SUPPORTED`, and reading gives an empty text |
| Infinite, or not a number | yes | `ERROR_BAD_REQUEST` |
| A root that isn't an object | no | yes |

- What the format of a new name can't have is `ERROR_NOT_SUPPORTED` at the flush, until it is removed.
- A file of [`/rom`](rom.md), or any without `replace`, can only be read.

On the Nano, a file with 2 KB of settings on a card is opened in 9 ms and saved in 22 ms.

## As text

A database that isn't a file can be opened as a [stream](stream.md) or a [block](block.md) too. It is then a file
with its values as [TOML](#toml), whatever its name, comments included. So `cat` shows it, and an editor changes it:

```c fragment
Block *block;
int line;

if (block_open("/dev/audio/settings", OPEN_WRITE, &block) == OK) {
    /* ... shows the text, and the user changes it ... */
    block_resize(block, 0);
    block_write(block, 0, text, size, NULL);
    if (block_flush(block, &line) == ERROR_BAD_TEXT)
        ...                      /* shows the line; the user corrects it, and it is flushed again */
    e = block_close(block);
}
```

- **The text is that of the open**, and stays so until it is closed, whatever changes in the database.
- **What is written is seen by nobody else** until it is saved, by `stream_flush`, `block_flush` or the close. Each
  who opens it has a text of their own.
- **A save changes only what was edited**: the text is compared with what it was when it was opened, or at the last
  save, and the module gets the differences as one [update](#changes), all or nothing. A value that changed by itself
  meanwhile isn't put back, and what others changed stays. If two change the same key, the last save wins.
- So **keep it open from reading to saving**. A program that closes it, and opens it again to write all of the text,
  is compared with the text of the second open. That puts back what changed between the two.
- If nothing was written, or only the spaces, or the order of the keys, the module isn't called.
- After an error of a flush the text stays, to be corrected and flushed again. A close always closes, and what it
  couldn't save is lost. `stream_abandon` and `block_abandon` close without saving, for a program that crashed.
- With `OPEN_EMPTY` the text begins empty. An empty text is an empty database: saving it removes all the keys, which
  most modules refuse. That is so also if nothing is written before the close.
- In a list, the items are compared by position: without the first one, all the others change, and the last one is
  removed.
- A comment that was edited is ignored if the module keeps none.

The errors, besides those of streams and blocks:

| Error | |
|---|---|
| `ERROR_FILE_READ_ONLY` | from the open: `OPEN_WRITE`, and the module has no `update` |
| `ERROR_NOT_SUPPORTED` | from the open: TOML can't have its values, such as a null. From `block_map`: always |
| `ERROR_WRONG_TYPE` | from the open: it is a folder |
| `ERROR_FILE_TOO_BIG` | more than [1 MB](#limits). A write goes in whole or not at all |
| `ERROR_BAD_TEXT` | from a save: it isn't valid. A flush also says the line |
| `ERROR_BAD_REQUEST` | from a save: also a decimal that is infinite or not a number |
| `ERROR_NOT_FOUND` | from a save: also if what an edit is inside of was removed by another |
| `ERROR_GONE` | from every call, after the device went away. From the close, only if something was written |

### A file as text and as a database

A [file](#files) opened as text is the bytes of the file. What else can be done with it depends on who has it open:

| Already open | To read as text | To write as text | As a database | [`block_map`](block.md#mapping) |
|---|---|---|---|---|
| as text, to read | yes | yes | yes | yes |
| as text, to write | yes | yes | `ERROR_FILE_BEING_WRITTEN` | yes |
| as a database | yes | yes, a text of its own | yes, shared | `ERROR_FILE_OPEN` |
| mapped | yes | yes | `ERROR_FILE_OPEN` | yes |

If it is both mapped and being written, it is `ERROR_FILE_BEING_WRITTEN`. An open that was refused works after the
others close.

Who writes the text of a file that is open as a database works as with [any database](#as-text): nobody sees the text
until it is saved, a text that isn't valid is refused, and `OPEN_EMPTY` empties only that text. What is different:

- **The file becomes exactly that text**, with its spaces and its order, if nobody else saved since it was opened. So a
  save that changes only the spaces is written too, and tells no subscriber.
- **If somebody else did**, only what was edited is changed, and the file is written as at [any save](#what-a-save-changes).
  Later saves of the same open are done in this way too, since its text doesn't have what the others changed.
- Changes of a `Database` that weren't flushed stay there, and are flushed later over the new values. In a list whose
  items moved meanwhile, they may land on another item. Programs that share lists must agree on who changes them.
- The text must be in the format of the name that the file has at the save.
- The file counts as open as a database until the last of them closes, a text of this kind or a
  [subscription](#hearing-of-changes) included.
- If the other `Database` was opened with `OPEN_EMPTY` over a text that isn't valid, that text can be corrected here.
- To give a JSON file a root of another type works only if nobody else saved: otherwise it is `ERROR_NOT_SUPPORTED`.

Who only reads the text gets what is in the file, as of the last save. A save between two reads gives parts of two
texts, as with any file.

### Inside: draft.h

Each `Stream` or `Block` with a text of its own has a `Draft` (`kernel/resolver/draft.h`), with the text and, if it may
be written, the text to compare with. So it takes twice the memory to write. `bytes.c` reads and changes it in place of
the module's functions. For a file, `db-file.c` reads and saves the text: the `FileDatabase` counts its saves, and the
draft remembers the number that it began with. Whoever writes to a file without a draft is counted in the open resource.
All of this is looked at and changed under the lock of its updates, so two opens can't both pass.

## JSON

Reading is strict (RFC 8259): no comments, and no comma after the last item. Also:
- A text that is empty, or only spaces, is an empty object. A byte order mark at the start is skipped.
- A number with `.`, `e` or `E` is a decimal, and any other is a whole number.

What isn't valid is `ERROR_BAD_TEXT`, with its line. So are some things that other programs accept:
- a name twice in one object
- a whole number that doesn't fit in 64 bits, or a decimal too large for a `double`
- `\u0000`, or half of a surrogate pair
- more than 32 levels

It is written with one item on each line, 2 spaces for each level, and a line end at the end. A decimal has 15 to
17 digits, as few as read back the same, and always a `.` or an `e`, so that it stays a decimal. The smallest
ones, below 2.2e-308, may be written with other digits on the Nano than on the PC, and are the same number. JSON has no
comments, so they are left out.

The Nano reads 85 KB in 83 ms, and writes them in 31 ms.

## TOML

All of [TOML 1.0](https://toml.io/en/v1.0.0) is read. Also:
- An empty text is an empty object. A byte order mark at the start is skipped.
- A date or time is checked, and becomes the text that is in the file: `born = 1979-05-27` gives
  `"1979-05-27"`. The next save writes it with quotes.
- Of a text of several lines, each line end becomes a single line feed.

What isn't valid is `ERROR_BAD_TEXT`, with its line. So are, as in JSON, a whole number that doesn't fit in 64
bits, a decimal too large for a `double`, a text with a zero, and more than 32 levels.

### Comments

A comment belongs to a key. It is kept without its `#` and without one space after it.

| Where it is | Of what |
|---|---|
| The lines above a key, `[part]` or `[[item]]`, also with blank lines between | That key, part or item, as one comment of several lines |
| At the end of the line of a key or header | The same, after those above it |
| Inside a list, or after its `]` | The list's key. In a list inside a list, the key of the outer one |
| After the last key of a part, before the next header | What that header defines |
| At the end of the file | The root, whose key is `""` |

The comment of `[a.b]` is of `a/b`, also if nothing else defines `a`.

### What a save changes

The values, their order and the comments stay. The layout is made again:
- In each object the simple values come first, and then the parts, each group in its own order.
- An object is a part, `[a.b]`, also if it was written as `a.b.c = 1` or `a.b = {c = 1}`. The header is left out
  if the object has only other parts in it and no comment.
- A list with only objects in it, and at least one, is `[[a.b]]` for each. Any other list is in one line, and so
  are the objects in it: `[1, { x = 2 }]`.
- Comments go above their key or header, as `# line`, and that of the root at the end. What is inside a list in
  one line has no line for its comment, so that joins the comment of the key. The list of `[[a]]` has none
  either: its comment goes to its first item.
- There is one blank line before each header, and none elsewhere.
- A text is in `"`, or in `"""` if it has a line end and at least 60 characters, and isn't inside a list. A name
  is without quotes if it has only `A-Za-z0-9_-`.
- Decimals are as in JSON, and also `inf`, `-inf` and `nan`.

What was saved once stays the same, byte by byte, at the next save.

A null can't be written, nor a root that isn't an object: `ERROR_NOT_SUPPORTED`.

The Nano reads 989 KB, with 20,000 keys, in 0.88 s, and writes them in 0.4 s. In memory they take
2.7 MB.

## Limits

- 32 levels, the root being level 0. A change that needs more is `ERROR_BAD_REQUEST`.
- 1 MB of text, read or written: `ERROR_FILE_TOO_BIG`.
- Whoever reads a text says how much memory must stay free; for a file, and for a database [as text](#as-text), it is
  [`MEMORY_KEPT_FREE`](platform.md#platform_limitsh). If it wouldn't, nothing is read, and the error is
  `ERROR_NO_MEMORY`. The free memory is looked at once for every 64 KB taken, so a little less may stay.

## From a program

Programs have the functions of [database.h](#databaseh) as they are, but for `db_abandon`, `db_flush` and `db_info`.
They are [calls 14 to 28](calls.md#call-14-db_open). What is different:

- A `Database *` or `Keys *` is only a number, a [handle](process.md#what-a-program-has-open). One that is wrong, already
  closed or of the other type is `ERROR_BAD_REQUEST`. `db_undo` and `db_keys_end` tell no errors, and then do nothing.
- An address that isn't the program's ends it as a crash. Nobody else notices.
- A key has at most 4,095 bytes, and a text 1 MB with its zero. A longer one is `ERROR_BAD_REQUEST`.
- In place of `db_flush` they have [res_flush](calls.md#call-37-res_flush).
- A program that finishes with a database open saves it; one that crashes or is stopped
  [doesn't](process.md#what-a-program-has-open).
- A program ends another by removing its number from `/proc`, and closing.
- The program never sees `ERROR_STOPPED`.

## database.h

The calls on databases, folders and files (`kernel/database.h`), from threads only. Several threads can use one
`Database`, and then share its changes: each should open its own.

### db_open

```c fragment
Error db_open(const char *path, unsigned how, Database **db, int *bad_line, uint32_t limit_ms);
Error db_close(Database *db);
void db_abandon(Database *db);
```

`how` is `OPEN_READ` or `OPEN_WRITE`, which can read too. `OPEN_CREATE` creates a file if nothing is there, and
`OPEN_NEW` is an error if something is. `OPEN_EMPTY` is for [files](#files). `bad_line` can be NULL. `limit_ms` is
for what [takes long to open](resolver.md#an-open-that-takes-long): `ERROR_TIME_LIMIT` when it passes, and it follows the
rules of [streams](stream.md#waiting). After an error `*db` is NULL. The errors are those of [`resolver_open`](resolver.md#resolver_open), and:

- `ERROR_WRONG_TYPE`: it is a stream or a block.
- `ERROR_FILE_BEING_WRITTEN`, `ERROR_FILE_OPEN`: somebody writes to the file as text, or has it
  [mapped](#a-file-as-text-and-as-a-database).
- `ERROR_BAD_TEXT`: the file isn't valid. `*bad_line` is the line, from 1; otherwise it is 0.
- `ERROR_FILE_TOO_BIG`, `ERROR_NO_MEMORY`: see [Limits](#limits).
- `ERROR_BAD_REQUEST`: also `OPEN_END`, and `OPEN_EMPTY` for what isn't a file.

`db_close` flushes, and always closes: after an error the changes are lost. `db_abandon` closes without saving, for a
program that crashed.

### db_flush

```c fragment
Error db_flush(Database *db);
void db_undo(Database *db);
```

Gives the module all the changes, in the order in which they were made, or forgets them. The error of a flush is what
the module answered, or that of [saving](#files) the file. Without changes the module isn't called. Of each resource there is one update at a time;
another flush waits.

### db_info

```c fragment
Error db_info(Database *db, Details *details);
```

What it is, as [`stream_info`](stream.md#stream_info). Of a folder, what the folder that it is in tells of it. Of a file,
what is saved, without the changes of this `Database`. A database that isn't a file has only its type.

### db_get_int

```c fragment
Error db_get_type(Database *db, const char *key, DbType *type);
Error db_get_bool(Database *db, const char *key, bool *value);
Error db_get_int(Database *db, const char *key, int64_t *value);
Error db_get_decimal(Database *db, const char *key, double *value);
Error db_get_text(Database *db, const char *key, char *text, size_t size, size_t *needed);
Error db_get_comment(Database *db, const char *key, char *text, size_t size, size_t *needed);
```

After any error the variable is as it was, so it can hold the value to use when there is none.

- `ERROR_NOT_FOUND`: no such key. `ERROR_WRONG_TYPE`: the value has another type; only `db_get_decimal` also
  takes a whole number.
- A text that doesn't fit with its zero is `ERROR_BAD_REQUEST`. `*needed` is how many bytes they need, also then;
  `needed` can be NULL.
- A comment that isn't there is an empty text.

### db_set_int

```c fragment
Error db_set_null(Database *db, const char *key);
Error db_set_bool(Database *db, const char *key, bool value);
Error db_set_int(Database *db, const char *key, int64_t value);
Error db_set_decimal(Database *db, const char *key, double value);
Error db_set_text(Database *db, const char *key, const char *value);
Error db_set_empty(Database *db, const char *key, DbType type);
Error db_set_comment(Database *db, const char *key, const char *text);
Error db_remove(Database *db, const char *key);
```

They make the [changes](#changes) of those names, with the same errors. `db_set_empty` makes an empty `DB_LIST` or
`DB_OBJECT`. A NULL comment removes it. Also:

- `ERROR_FILE_READ_ONLY`: it was opened to read, or its module has no `update`.
- `ERROR_NOT_SUPPORTED`: a null, or a comment where none is kept. [Files](#files) have some of these.
- `ERROR_BAD_REQUEST`: a decimal that is infinite or not a number, but for TOML files, a text that isn't UTF-8, or the key `""` of a
  folder.

### db_move

```c fragment
Error db_move(Database *from, const char *key, Database *to, const char *new_key, bool replace);
```

[Moves](#moving) a value, with all that is inside it. `to` can be `from`. It needs no flush, and can be closed before
that of `from`; what it has open stays open until then. Without `replace`, a new key that exists is
`ERROR_FILE_EXISTS`: from this call in one database, and from the flush in a folder or another database. The other
errors are those of the [change](#changes), and:

- `ERROR_FILE_READ_ONLY`: one of the two was opened to read, or can't be changed.
- `ERROR_NOT_SUPPORTED`: see the [table](#moving).
- `ERROR_BAD_REQUEST`: also if one of the keys is `""`.

### db_subscribe

```c fragment
Error db_subscribe(Database *db, const char *key, Stream **changes);
```

A stream to [hear of the changes](#hearing-of-changes) of this key and all that is inside it, to be closed with
`stream_close`. A read-only database can be subscribed to. After an error `*changes` is NULL.

- `ERROR_BAD_REQUEST`: the key is written wrong.
- `ERROR_GONE`: the device went away.

Reading it is `OK` with 0 bytes, or waits, and writing to it is `ERROR_FILE_READ_ONLY`.

### db_change

```c fragment
Error db_change(Database *db, const DbChange *change);
Error db_copy(Database *db, Node **root);
```

Only for the kernel. `db_change` makes a [change](resolver.md#dbchange) as the calls above do, for who has a list of
them; a `DB_MOVE` is inside this database. `db_copy` gives all the values with their comments as a
[tree](#db-nodeh), with the changes that weren't flushed, to be freed with `node_free`. After an error `*root` is NULL.

### db_keys_start

```c fragment
Error db_keys_start(Database *db, const char *inside, Keys **keys);
void db_keys_end(Keys *keys);
```

Begins to [go through](#going-through-the-values) the list or object with the key `inside`, `""` for all.
`ERROR_NOT_FOUND`: it isn't there. `ERROR_WRONG_TYPE`: a simple value. After an error `*keys` is NULL.

Each `Keys` has a place of its own. Threads can share one: each value goes to one of them.

### db_keys_next

```c fragment
Error db_keys_next(Keys *keys, char *name, size_t size, DbValue *value);
```

The next value and its name; in a list, the position. `name` can be NULL. `value->text` and `value->text_size` are the
memory for a text, and stay as they are, so the same `value` serves for the whole loop. Of a list or object only the
type is given.

- `ERROR_KEYS_END`: there are no more, also each time after that.
- `ERROR_BAD_REQUEST`: the text (`value->type` is `DB_TEXT`) or the name (`DB_NULL`) doesn't fit. `value->text_size`
  is what it needs, and the next call gives the same value.
- `ERROR_GONE`: the device went away.

### db_keys_enter

```c fragment
Error db_keys_enter(Keys *keys, Keys **inside);
```

Goes into the list or object that `db_keys_next` gave last, with a `Keys` of its own, to be ended too.
`ERROR_BAD_REQUEST`: nothing was given yet. `ERROR_WRONG_TYPE`: a simple value.

## db-memory.h

A database in memory (`kernel/resolver/db-memory.h`).

### db_memory_create

```c fragment
MemoryDatabase *db_memory_create(Node *root);
void db_memory_free(MemoryDatabase *db);
```

Takes the node, such as one from [`json_read`](#json_read); NULL is an empty object. Without memory it returns
NULL, and frees the node.

### db_memory_get

```c fragment
Error db_memory_get(MemoryDatabase *db, const char *key, DbValue *value);
Error db_memory_list(MemoryDatabase *db, const char *inside, Names *names);
Error db_memory_get_comment(MemoryDatabase *db, const char *key, char *text, size_t size,
                            size_t *needed);
```

As the functions of a [resource](resolver.md#resource) with the same names. Several threads can call them at
once, also during an update.

- Of a list or object, `get` gives only the type.
- `list` gives the names as they are, without `~`, and for a list the positions. It works on a copy of the names,
  so [`names_add`](resolver.md#names_add) may take its time. A value that has nothing inside is
  `ERROR_WRONG_TYPE`.
- The comment is an empty text if there is none. If it and its zero don't fit, the error is `ERROR_BAD_REQUEST`.
  `*needed` says how many bytes they need; `needed` can be NULL.

### db_memory_root

```c fragment
const Node *db_memory_root(const MemoryDatabase *db);
```

The values as a tree, until the next change. Only for who makes the changes, since it takes no lock.

### db_memory_update

```c fragment
Error db_memory_update(MemoryDatabase *db, const DbChange *changes);
```

Makes [changes](#changes), all or none. One update at a time: the caller sees to that.

### db_memory_prepare

```c fragment
Error db_memory_prepare(MemoryDatabase *db, const DbChange *changes, Node **next);
void db_memory_accept(MemoryDatabase *db, Node *next);
void db_memory_drop(MemoryDatabase *db, Node *next);
```

An update in two halves, for saving the new values before anybody sees them: `*next` is the new root. Then
either `accept` makes it the one that all see, or `drop` forgets it. It may be read meanwhile, but not changed: it
shares with the old one what the changes don't touch.

## db-node.h

One value and all that is inside it (`kernel/resolver/db-node.h`), for the text formats. A `Node` has a type, a
value, a name if it is in an object, and maybe a comment. A list or object has a table of its items, so any
position is found at once; an object with more than 32 names also has a table of hashes, to find a name.

No function is recursive, since the threads' stacks are small. There is no lock.

Whoever builds a tree makes each node with `node_create`, gives it its name with `node_text`, and adds it with
`node_add`. A `NodeLimit` in these calls refuses memory when less than its `keep_free` would stay free.

## db-compare.h

What differs between two versions of the values (`kernel/resolver/db-compare.h`).

### db_compare

```c fragment
Error db_compare(const Node *before, const Node *after, bool comments,
                 DbChange **changes);
void db_changes_free(DbChange *changes);
```

The [changes](#changes) that turn `before` into `after`, as a list that ends with an action 0, or NULL if there are
none. Without `comments` those aren't compared. Two roots of different types are `ERROR_NOT_SUPPORTED`. After an error
`*changes` is NULL.

- In an object, names that are missing are removed, and new ones are set. The order isn't compared.
- A list is compared item by item, by position. What is left at the end is added, or removed from the last one back.
- Another type is a `DB_SET`, also a whole number that became a decimal. A list or object is set empty, and then what
  is inside.
- An empty comment is as none.

## json.h

### json_read

```c fragment
Error json_read(const char *text, size_t size, size_t keep_free, Node **root,
                int *bad_line);
```

The [values of a text](#json). `*bad_line` is the line that isn't valid, from 1, with `ERROR_BAD_TEXT`, and
otherwise 0. After an error `*root` is NULL.

### json_write

```c fragment
Error json_write(const Node *root, char **text, size_t *size);
```

The text, which the caller frees, without a final zero. A decimal that is infinite or not a number is
`ERROR_NOT_SUPPORTED`. After an error `*text` is NULL.

## toml.h

### toml_read

```c fragment
Error toml_read(const char *text, size_t size, size_t keep_free, Node **root,
                int *bad_line);
```

The [values of a text](#toml), with their comments, as [`json_read`](#json_read).

### toml_write

```c fragment
Error toml_write(const Node *root, char **text, size_t *size);
```

The text with the comments, as [`json_write`](#json_write). A null, or a root that isn't an object, is
`ERROR_NOT_SUPPORTED`. An empty object is a text of size 0, which is freed too.

What the two formats have in common, such as reading digits and writing a text that grows, is in
`kernel/resolver/text-value.h`, only for them.

## db-key.h

### db_key_next

```c fragment
Error db_key_next(const char **key, char *name, size_t size);
```

Reads the first name of `*key`, without its `~`, and moves `*key` after it; after the last name it is NULL. As many
bytes as the key has, with its zero, are enough for any name in it. If it doesn't fit, the error is
`ERROR_BAD_REQUEST`, as for a wrong [key](#keys).

### db_key_is_valid

```c fragment
bool db_key_is_valid(const char *key);
```

Is all of the key written right? It looks only at the text, and needs no memory. NULL isn't valid.

### db_key_write

```c fragment
size_t db_key_write(const char *name, char *key, size_t size);
```

Writes a name as a part of a key, and returns how many bytes that takes, with its zero. If they are more than
`size`, what was written is of no use.

### db_key_inside

```c fragment
char *db_key_inside(const char *parent, const char *name);
```

The key of a name inside `parent`, which is `""` for the root. The caller frees it. Without memory it is NULL.
