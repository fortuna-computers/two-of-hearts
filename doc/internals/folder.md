# resolver/folder.h

Files and folders as [resources](resolver.md#resource), the same for every module that has them:
[fs](fs.md) for the cards, [ramdisk](ramdisk.md) for `/tmp` and [rom](rom.md) for `/rom`. The folders of [ipc](ipc.md), with streams,
blocks and databases, work the same way, but have no files. `kernel/resolver/folder.h` has the code that they share.

- [Names](#names)
- [Links](#links)
- [A folder as a database](#a-folder-as-a-database)
- [Changing a folder](#changing-a-folder)
- [Files that are open](#files-that-are-open)
- [Telling of new and written files](#telling-of-new-and-written-files)
- [Errors](#errors)
- [Functions](#functions)
- [resolver/named.h](#resolvernamedh)

## Names

The path that a module gets has `/` between names and none at the start or end; `""` is its own folder. An
empty name, `.`, `..`, and one of more than 255 characters (UTF-16 units, so an emoji counts as two) are
`ERROR_FILE_BAD_NAME`. The rest depends on the module:

| | Cards | PC folder | `/tmp` | `/rom` |
|---|---|---|---|---|
| Control characters, `\ : * ? " < > \|` | `ERROR_FILE_BAD_NAME` | as cards | allowed | allowed |
| A dot or a space at the end | not found; to create it, `ERROR_FILE_BAD_NAME` | as cards | allowed | allowed |
| Not valid UTF-8 | | `ERROR_FILE_BAD_NAME` | `ERROR_FILE_BAD_NAME` | not found |
| More than 255 bytes | allowed | `ERROR_FILE_BAD_NAME` | allowed | allowed |
| `A.txt` and `a.txt` | the same file | the same file | two files | two files |

## Links

A link is a small thing with the path of something else, of 1 to 1,023 bytes without control characters. It
doesn't have to lead to anything. A module never follows one: the [resolver](resolver.md#links) does.

## A folder as a database

`list` of a folder gives the names in it, with their details. Each name is an object, whose values describe
the thing:

| Key | | Of | Can be changed |
|---|---|---|---|
| `song.mp3/type` | `"file"`, `"folder"` or `"link"`; in the folders of other modules also `"database"`, `"stream"`, `"block"` or [`"given"`](ipc.md#giving-something-open) | all | |
| `song.mp3/size` | bytes | files | by writing in it |
| `song.mp3/date` | when it was changed, such as `"2026-12-28T12:34:56.789012Z"`, in UTC | all | yes |
| `song.mp3/executable` | true or false | files | yes |
| `song.mp3/read_only` | true or false | all | yes |
| `song.mp3/to` | where it leads | links | |
| `song.mp3/id`, `song.mp3/device` | together: [which file it is](#which-file-it-is) | all | |

In a key, a `~` of a name is written `~0`. A missing name or value is `ERROR_NOT_FOUND`.

Each value that is asked for by its key makes the module look for the name again, which is slow on a card. Who wants
several goes through the values of the name, `db_keys_start(folder, "song.mp3", &keys)`: one search gives them all, and
only `to` of a link takes another. They are those of that moment: what changes in the file after `db_keys_start` isn't
seen, and a file removed meanwhile still gives them, all but `to`.

A date may have no fraction of a second, or a shorter one. It goes from the year 1 to 9999. A card keeps
dates from 1980 to 2107, in steps of 2 seconds: others become the nearest one, and only the
[last changes](fs.md#exact-dates) are exact.

### Which file it is

Two paths lead to the same file or folder if `id` and `device` are both equal. Both are whole numbers, and only
whether they are equal means anything: a large `id` comes out negative.

- `device` is one number for all that is on a card, for `/tmp` and for `/rom`. A card that is taken out and put in
  again gets a new one, and none is used twice.
- `id` may change when the file is renamed or moved. A link has its own.
- They are in the listing of one name, `db_keys_start(folder, "song.mp3", &keys)`, but not in what
  [`db_keys_enter`](database.md#db_keys_enter) gives from the listing of a whole folder: on a card, finding the `id`
  means opening the file, and that for each one would be slow.
- Setting one is `ERROR_NOT_SUPPORTED`, from the flush.
- A name with changes that weren't flushed doesn't have them until the flush: `ERROR_NOT_FOUND`. Neither do the names
  in `/` and `/dev`.

What is open tells the same with [`stream_info`](stream.md#stream_info), `block_info` or `db_info`.

## Changing a folder

`update` takes the changes in the order in which they were made:

- **Create** a folder or a link: the name as an empty object, then its values, one after the other:
  `music` = {}, `music/type` = `"link"`, `music/to` = `"/sd2/music"`. A name that exists is
  `ERROR_FILE_EXISTS`. A file is created by [opening](#files-that-are-open) it, so the type `"file"` is
  `ERROR_NOT_SUPPORTED`. So are `"stream"`, `"block"`, `"database"` and `"pty"`, which only [ipc](ipc.md#creating) takes.
- **Change** the date or a mark. Another value is `ERROR_BAD_REQUEST`, and `executable` of a folder is
  `ERROR_NOT_SUPPORTED`.
- **Remove** a file, a link or an empty folder.
- **Move** to another name, to another folder of the same device, or both. What is there is replaced only
  if the change says so: a file or link by a file or link, an empty folder by a folder. A folder can't go
  inside itself.

What has the mark `read_only` can't be opened to write, removed or replaced. It can be moved, and
the mark can be taken off. In the emulator's [PC folder](emulator.md#a-folder), nothing can be created,
removed or moved in a folder with the mark, and a link can't have marks (`ERROR_NOT_SUPPORTED`).

All changes are checked before the first is made, so a mistake in one of them leaves all as it was. What
can't be known before, such as a full memory or a card that fails, stops at that change, and the earlier ones stay. A change of
a name that an earlier one is about is checked only when its turn comes.

A folder that was removed while it is open has nothing in it, and takes no changes. One of `/rom` or of a read-only card
has no `update`, so each change is `ERROR_FILE_READ_ONLY` at once, before the flush.

## Files that are open

How it is opened is in [`resolver_open`](resolver.md#resolver_open). In a module:

- Everybody who opens one file has the same resource, by any of its names. All see each change at once; the last write wins.
- **Removing** an open file takes away its name, which is free for another. Those who have it open go on
  reading and writing, and its space comes back when the last one closes it. So does a file that is
  replaced.
- **Moving** it, or a folder above it, changes nothing for who has it open.
- **A folder that is being listed** can be changed, moved or removed. What was there all the time comes once;
  what is created or gets another name meanwhile may come or not.
- **The mark `read_only`** counts for who opens the file later. Who was writing goes on.
- A write past the end fills the gap with zeros; if it doesn't fit, nothing changes. If the space ends
  in the middle, what fitted stays, `*written` says how much, and the error is `ERROR_FILE_NO_SPACE`.
- **Replacing all the contents** (`replace`) does all or nothing: after an error, or a power cut, the file has the
  old contents or the new ones, never a part. They are on the disk when it returns. It stays the same file, with
  its name and marks, and all who have it open see the new contents. The old and the new must fit at once, or it is
  `ERROR_FILE_NO_SPACE`. Only [a folder of the PC](emulator.md#a-folder) can be left with a part.
- **What it is** (`details`) is what its folder tells of it, after a rename too. After it was removed, or replaced,
  the `id` is 0 and the rest is still right. Of a removed folder only the type and `device` are left.
- **Its name** (`name`) is as the folder has it: on a card, maybe with other capitals than those it was opened with.

## Telling of new and written files

A program may [subscribe](database.md#hearing-of-changes) to a folder. The resolver tells it of what goes through
`update`. The module calls [`resolver_changed`](resolver.md#resolver_changed) for the rest, on the folder that has
the file, with the file's name as the key:

| What happened | When |
|---|---|
| An open created the file | at once |
| It was written, got another size, was replaced, or was emptied by its open | when its last user closes it |

- A write, a flush, or a save by the module itself tells nobody, so a long recording doesn't wake a file manager
  again and again.
- At the close, the folder has the final size already.
- A file that was removed meanwhile tells nobody. One that was moved tells the folder where it is now.
- Only the folder itself hears of it, not those above.
- The key is the name as the folder has it, whatever the file was opened as, with `~0` for a `~`
  (`db_key_inside`). If there is no memory for it, the key is `""`: a message too many does no harm.

## Errors

| Error | Meaning |
|---|---|
| `ERROR_BAD_REQUEST` | A mistake of the caller |
| `ERROR_NOT_FOUND` | `get` and `list`: no such name or value |
| `ERROR_FILE_NOT_FOUND` | Nothing there, or a folder of the path is missing |
| `ERROR_FILE_EXISTS` | Something is already there, of any type |
| `ERROR_FILE_NOT_FOLDER` | It is a file, or one is in the middle of the path |
| `ERROR_FILE_IS_FOLDER` | A folder can't be replaced by a file |
| `ERROR_FILE_IS_LINK` | A link is in the middle of the path |
| `ERROR_FILE_NOT_EMPTY` | The folder has something in it |
| `ERROR_FILE_BAD_NAME` | See [Names](#names) |
| `ERROR_FILE_READ_ONLY` | The device, or the mark |
| `ERROR_FILE_NO_SPACE` | The device is full |
| `ERROR_FILE_TOO_BIG` | More bytes than a file can have there |

## Functions

For a module that has files. None of them keeps anything.

### folder_type_name

```c fragment
const char *folder_type_name(ResourceType type);
```

The type as the field `type` has it, such as `"file"`.

### folder_is_identity

```c fragment
bool folder_is_identity(const char *field);
```

Is it `id` or `device`, which [nobody can set](#which-file-it-is)?

### folder_split

```c fragment
Error folder_split(const char *key, char *name, const char **field);
```

`song.mp3/size` is the name `song.mp3`, without `~0`, and the field `size`; a key without `/` has the field
`""`. `name` has `NAME_SIZE` bytes. A key with a third part is `ERROR_NOT_FOUND`.

### folder_get

```c fragment
Error folder_get(const Details *details, const char *target, const char *field,
                 DbValue *value);
```

The answer to `get`, from the [details](resolver.md#names_add) of the thing. `target` is where a link leads,
or NULL.

### folder_list_fields

```c fragment
Error folder_list_fields(const Details *details, Names *names);
```

The answer to `list` of one name: `type`, `size` and the others that it has; `id` and `device` only if `details->id`
isn't 0. It also gives the details themselves, with [`names_tell`](resolver.md#names_add), so that nobody has to ask for
each value. The options of a stream are for its module to add.

### folder_next_change

```c fragment
Error folder_next_change(const DbChange **changes, FolderChange *change);
```

Reads the next thing to do, which may take several changes, and moves `*changes` after it. After the last
one its `action` is `FOLDER_END`. The `type` of something new can be any but a file: a module of files answers
`ERROR_NOT_SUPPORTED` if `folder_creates_in_memory`. A pty has the type of a folder, and `pty` is true. A `FolderChange` has more than 1.5 KB, so it isn't for the stack.

### folder_changes_name

```c fragment
bool folder_changes_name(const DbChange *first, const DbChange *end, const char *name);
```

Is one of the changes before `end` about this name? Then what is there now doesn't tell whether a later
change is right.

### folder_date_to_text

```c fragment
void folder_date_to_text(int64_t date, char text[DATE_SIZE]);
bool folder_date_from_text(const char *text, int64_t *date);
```

Between microseconds since 1970, UTC, and the text of `date`. False if it isn't a date.

## resolver/named.h

For the modules whose folders are in memory, [ramdisk](ramdisk.md) and [ipc](ipc.md): the names, the lists that
folders are, and the walk of a path. A `Named` is the first member of the module's own struct. It has no lock:
the module's covers it.

| Function | |
|---|---|
| `named_is_name` | may something have this name? |
| `named_find` | what is at a path, or the folder where it would be |
| `named_in` | the same for one name in a folder |
| `named_after` | the next one of a list, by `id` |
| `named_put`, `named_take` | into a folder, as its last one, and out of it |
| `named_check_move` | not into itself, and only a folder takes the place of a folder |
| `named_move` | gives it another name or folder |
| `named_copy_text` | a text of its own |

What else can go wrong, such as a folder that isn't empty, is for the module to check, and so is removing what
was replaced.
