# Databases

Values with names, as in a TOML or JSON file, kept in memory (`kernel/resolver/`). Built so far: the values and
their changes, and JSON and TOML text to and from them. This part knows nothing of paths, files or programs.

- [Values](#values)
- [Keys](#keys)
- [Changes](#changes)
- [JSON](#json)
- [TOML](#toml)
- [Limits](#limits)
- [db-memory.h](#db-memoryh)
- [db-node.h](#db-nodeh)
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
- Whoever reads a text says how much memory must stay free. If it wouldn't, nothing is read, and the error is
  `ERROR_NO_MEMORY`. The free memory is looked at once for every 64 KB taken, so a little less may stay.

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

### db_key_write

```c fragment
size_t db_key_write(const char *name, char *key, size_t size);
```

Writes a name as a part of a key, and returns how many bytes that takes, with its zero. If they are more than
`size`, what was written is of no use.
