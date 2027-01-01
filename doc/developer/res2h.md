# res2h.h

The resource library: opens, reads, changes and closes what is at a path, as a stream, a block or a database
(`library/res2h/`). It also moves, copies, removes, looks at and creates things by their paths. What these three are is in [Developer documentation](README.md#streams-blocks-and-databases).

```c fragment
#include "res2h/res2h.h"
```

It is in `res2h.1`, in `/rom/lib`. Most functions are one [call of the kernel](../internals/calls.md), so the pages of
the kernel, linked here, have all the rules. Removing, looking at and creating open the folder of the path as a database,
and close it.

- [What holds for all](#what-holds-for-all)
- [Functions](#functions)
- [Example](#example)

## What holds for all

**Paths** are full: they begin with `/`.

**`how`**, in every open, is `OPEN_READ`, or `OPEN_WRITE`, which can read too. With `OPEN_WRITE` it may also have,
joined by `|`:

| | |
|---|---|
| `OPEN_CREATE` | creates the file if it is missing |
| `OPEN_NEW` | creates it, and it is an error if anything is there |
| `OPEN_EMPTY` | begins with nothing in it |
| `OPEN_END` | each write goes to the end. Only for streams |

**`limit_ms`** is how long a call may wait, in milliseconds: 0 only tries, and `FOREVER` has no limit. When it passes, the
error is `ERROR_TIME_LIMIT`.

**Errors.** Nearly all return an [`Error`](../user/api.md#errors), which is `OK` if it worked. What was to be opened is NULL
after an error. [`res2h_error_text`](#res2h_error_text) gives it in words. In all of them:

| Error | |
|---|---|
| `ERROR_BAD_REQUEST` | what was given isn't open, or is of another type; or an argument makes no sense |
| `ERROR_GONE` | the device went away, or another thread closed it |
| `ERROR_INTERRUPTED` | a message came to the program's `signals` while it waited ([more](../internals/process.md#being-interrupted)) |

**A wrong address** ends the program as a crash.

**What isn't closed** is closed when the program ends.

## Functions

**Streams**

- [res2h_stream_open](#res2h_stream_open), [res2h_stream_close](#res2h_stream_close)
- [res2h_stream_read](#res2h_stream_read), [res2h_stream_read_from](#res2h_stream_read_from)
- [res2h_stream_write](#res2h_stream_write), [res2h_stream_move](#res2h_stream_move)

**Blocks**

- [res2h_block_open](#res2h_block_open), [res2h_block_from_stream](#res2h_block_from_stream),
  [res2h_block_close](#res2h_block_close)
- [res2h_block_read](#res2h_block_read), [res2h_block_write](#res2h_block_write)
- [res2h_block_size](#res2h_block_size), [res2h_block_resize](#res2h_block_resize), [res2h_block_map](#res2h_block_map)

**Databases**

- [res2h_db_open](#res2h_db_open), [res2h_db_close](#res2h_db_close), [res2h_db_undo](#res2h_db_undo)
- [res2h_db_get_...](#res2h_db_get_), [res2h_db_set_...](#res2h_db_set_)
- [res2h_db_remove](#res2h_db_remove), [res2h_db_move](#res2h_db_move)
- [res2h_db_keys_...](#res2h_db_keys_), [res2h_db_subscribe](#res2h_db_subscribe)

**By path**

- [res2h_move, res2h_copy](#res2h_move-res2h_copy), [res2h_remove](#res2h_remove)
- [res2h_info_at, res2h_exists](#res2h_info_at-res2h_exists)

**Creating**

- [res2h_create_stream](#res2h_create_stream), [res2h_create_block, res2h_create_database](#res2h_create_block-res2h_create_database)

**Any open resource**

- [HANDLE](#handle), [res2h_info](#res2h_info), [res2h_wait](#res2h_wait), [res2h_flush](#res2h_flush)
- [res2h_lock, res2h_unlock](#res2h_lock-res2h_unlock)
- [res2h_get_inherited_...](#res2h_get_inherited_), [res2h_give](#res2h_give), [res2h_error_text](#res2h_error_text)

## res2h_stream_open

### Synopsis

```c fragment
Error res2h_stream_open(const char *path, unsigned how,
                        Stream **stream, uint32_t limit_ms);
```

### Description

Opens what is at the path as a stream. A database is opened as [its text](../internals/database.md#as-text), in TOML. The limit is for what
takes long to open, such as a connection; files and devices open at once.

### Return value

`OK`, or an error, such as `ERROR_FILE_NOT_FOUND`, or `ERROR_WRONG_TYPE` for a folder or a block. All of them:
[stream_open](../internals/stream.md#stream_open).

## res2h_stream_close

### Synopsis

```c fragment
Error res2h_stream_close(Stream *stream);
```

### Description

Closes it, always.

### Return value

An error means that the text of a database couldn't be saved.

## res2h_stream_read

### Synopsis

```c fragment
Error res2h_stream_read(Stream *stream, void *to, size_t size,
                        size_t *got, uint32_t limit_ms);
```

### Description

Waits for the first byte, or for a message, and gives what there is, up to `size`. `got`, how much came, can be NULL. It
may be less than `size` also in the middle of a file.

### Return value

- `ERROR_STREAM_END`: the end, each time. In a file, until it grows.
- `ERROR_STREAM_LOST`: this reader fell behind, and some is gone. The next read goes on from the oldest that is left.
- `ERROR_STREAM_MESSAGE_TOO_LONG`: for `size`. It stays, and `got` is its length.

More: [stream_read](../internals/stream.md#stream_read).

## res2h_stream_read_from

### Synopsis

```c fragment
Error res2h_stream_read_from(Stream *stream, void *to, size_t size,
                             size_t *got, char *sender, size_t sender_size,
                             uint32_t limit_ms);
```

### Description

The same, and `sender` says who sent the message, or `""`. Of a program it is its number, such as `12`. `sender_size` is at
least `SENDER_SIZE` (64).

### Return value

As [res2h_stream_read](#res2h_stream_read). `ERROR_BAD_REQUEST`: `sender_size` is too small.

## res2h_stream_write

### Synopsis

```c fragment
Error res2h_stream_write(Stream *stream, const void *from, size_t size,
                         size_t *written, uint32_t limit_ms);
```

### Description

Returns when all is in, and nobody else writes in the middle. `written`, how much went in, can be NULL. It also counts
after an error.

### Return value

- `ERROR_FILE_READ_ONLY`: opened without `OPEN_WRITE`.
- `ERROR_STREAM_NO_READER`: a pipe whose readers are gone.

More: [stream_write](../internals/stream.md#stream_write).

## res2h_stream_move

### Synopsis

```c fragment
typedef enum { FROM_START, FROM_HERE, FROM_END } MoveFrom;

Error res2h_stream_move(Stream *stream, int64_t distance, MoveFrom from,
                        uint64_t *position);
```

### Description

Changes where the next read or write of a file begins. With a distance of 0 and `FROM_HERE` it only says where that is.
`position` can be NULL. Past the end is allowed.

### Return value

- `ERROR_NOT_SUPPORTED`: not a file.
- `ERROR_BAD_REQUEST`: before the start.

More: [stream_move](../internals/stream.md#stream_move).

## res2h_block_open

### Synopsis

```c fragment
Error res2h_block_open(const char *path, unsigned how, Block **block);
```

### Description

Opens what is at the path as a block. `OPEN_END` isn't for blocks: write at `AT_END`.

### Return value

As [res2h_stream_open](#res2h_stream_open). `ERROR_WRONG_TYPE`: a folder or a stream. More: [block_open](../internals/block.md#block_open).

## res2h_block_from_stream

### Synopsis

```c fragment
Error res2h_block_from_stream(Stream *stream, Block **block);
```

### Description

Gives a block of the file that a stream has open, such as the program's input. It may write if the stream may, and doesn't
move the stream's position. Each is closed by itself.

### Return value

- `ERROR_WRONG_TYPE`: not a file.
- `ERROR_FILE_OPEN`: the stream was opened to write while the file was open as a database.

More: [block_from_stream](../internals/block.md#block_from_stream).

## res2h_block_close

### Synopsis

```c fragment
Error res2h_block_close(Block *block);
```

### Description

Closes it, always. The memory of `res2h_block_map` is then gone.

### Return value

An error means that something couldn't be saved.

## res2h_block_read

### Synopsis

```c fragment
Error res2h_block_read(Block *block, uint64_t position, void *to,
                       size_t size, size_t *got);
```

### Description

Reads at a position. `got` can be NULL.

### Return value

At the end there are fewer bytes than asked, or 0, and that is `OK`.

## res2h_block_write

### Synopsis

```c fragment
Error res2h_block_write(Block *block, uint64_t position,
                        const void *from, size_t size, size_t *written);
```

### Description

Writes all of it at a position. Past the end, the gap is filled with zeros. `AT_END` finds the end and writes there in one
step. `written` can be NULL.

### Return value

- `ERROR_FILE_READ_ONLY`: opened without `OPEN_WRITE`.
- `ERROR_BLOCK_MAPPED`: past the end, while somebody has it mapped.
- `ERROR_FILE_NO_SPACE`, `ERROR_FILE_TOO_BIG`.

More: [block_write](../internals/block.md#block_write).

## res2h_block_size

### Synopsis

```c fragment
Error res2h_block_size(Block *block, uint64_t *size);
```

### Description

Says how many bytes it has.

### Return value

`OK`, or those of all.

## res2h_block_resize

### Synopsis

```c fragment
Error res2h_block_resize(Block *block, uint64_t size);
```

### Description

Cuts it, or adds zeros.

### Return value

As [res2h_block_write](#res2h_block_write).

## res2h_block_map

### Synopsis

```c fragment
Error res2h_block_map(Block *block, void **memory);
```

### Description

Gives all the contents as memory, until `res2h_block_close`. All who map the same thing share that memory, and its size can't
change meanwhile. A changed file is saved by [res2h_flush](#res2h_flush), or when the last one closes it. Without
`OPEN_WRITE` the memory is only for reading.

### Return value

- `ERROR_NO_MEMORY`: it is too big; or, on the board, the program has 8 mapped already.
- `ERROR_FILE_OPEN`: the file is open as a database.

More: [Mapping](../internals/block.md#mapping).

## res2h_db_open

### Synopsis

```c fragment
Error res2h_db_open(const char *path, unsigned how, Database **db,
                    int *bad_line, uint32_t limit_ms);
```

### Description

Opens settings, a folder, or a file: JSON if its name ends in `.json`, or else TOML. `bad_line` can be NULL. The limit is as
in [res2h_stream_open](#res2h_stream_open).

### Return value

- `ERROR_BAD_TEXT`: the text of the file isn't valid. `bad_line` is where, from 1.
- `ERROR_WRONG_TYPE`: a stream or a block.

More: [db_open](../internals/database.md#db_open).

## res2h_db_close

### Synopsis

```c fragment
Error res2h_db_close(Database *db);
```

### Description

Saves the changes and closes it, always. To see an error and try again, call [res2h_flush](#res2h_flush) before.

### Return value

An error means that the changes are lost.

## res2h_db_undo

### Synopsis

```c fragment
void res2h_db_undo(Database *db);
```

### Description

Forgets the changes that weren't saved.

### Return value

None.

## res2h_db_get_...

### Synopsis

```c fragment
typedef enum {
    DB_NULL, DB_BOOL, DB_INT, DB_DECIMAL, DB_TEXT, DB_LIST, DB_OBJECT
} DbType;

Error res2h_db_get_type(Database *db, const char *key, DbType *type);
Error res2h_db_get_bool(Database *db, const char *key, bool *value);
Error res2h_db_get_int(Database *db, const char *key, int64_t *value);
Error res2h_db_get_decimal(Database *db, const char *key, double *value);
Error res2h_db_get_text(Database *db, const char *key, char *text,
                        size_t size, size_t *needed);
Error res2h_db_get_comment(Database *db, const char *key, char *text,
                           size_t size, size_t *needed);
```

### Description

Read a value. A [key](../internals/database.md#keys) is names with `/` between them, such as `players/1/name`. `res2h_db_get_decimal` also reads
a whole number. Without a comment the text is empty. `needed`, how many bytes the text takes with its zero, can be NULL.

After an error the variable stays as it was, so it can hold the value to use when there is none.

### Return value

- `ERROR_NOT_FOUND`: no such key.
- `ERROR_WRONG_TYPE`: the value has another type.
- `ERROR_BAD_REQUEST`: the text doesn't fit in `size`.

## res2h_db_set_...

### Synopsis

```c fragment
Error res2h_db_set_null(Database *db, const char *key);
Error res2h_db_set_bool(Database *db, const char *key, bool value);
Error res2h_db_set_int(Database *db, const char *key, int64_t value);
Error res2h_db_set_decimal(Database *db, const char *key, double value);
Error res2h_db_set_text(Database *db, const char *key, const char *value);
Error res2h_db_set_empty(Database *db, const char *key, DbType type);
Error res2h_db_set_comment(Database *db, const char *key, const char *text);
```

### Description

Change a value, or create it. What it is inside of must exist. `res2h_db_set_empty` makes an empty `DB_LIST` or `DB_OBJECT`. A
NULL comment removes it.

Others see the changes only after [res2h_flush](#res2h_flush) or [res2h_db_close](#res2h_db_close), all together.

### Return value

- `ERROR_NOT_FOUND`: what it is inside of isn't there.
- `ERROR_FILE_READ_ONLY`: opened without `OPEN_WRITE`, or it can't be changed.
- `ERROR_NOT_SUPPORTED`: a null that isn't in a JSON file, or a comment where none is kept.

What the device or module refuses comes from the save. More: [db_set_int](../internals/database.md#db_set_int).

## res2h_db_remove

### Synopsis

```c fragment
Error res2h_db_remove(Database *db, const char *key);
```

### Description

Removes a value, with all that is inside it. In a folder: the file, the link or the empty folder.

### Return value

`ERROR_NOT_FOUND`: no such key. The others are as in [res2h_db_set_...](#res2h_db_set_).

## res2h_db_move

### Synopsis

```c fragment
Error res2h_db_move(Database *from, const char *key, Database *to,
                    const char *new_key, bool replace);
```

### Description

Gives a value another key, in the same database or in `to`. In a folder it renames the file. It happens when `from` is saved.
With `replace` it may take the place of another.

### Return value

- `ERROR_FILE_EXISTS`: there is another, and `replace` is false. From here, or from the save.
- `ERROR_NOT_SUPPORTED`: between two devices, or between a folder and another database.

More: [Moving](../internals/database.md#moving).

## res2h_db_keys_...

### Synopsis

```c fragment
typedef struct {
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;
    char *text;       /* before: your memory for a text */
    size_t text_size; /* before: how much fits there */
} DbValue;

Error res2h_db_keys_start(Database *db, const char *inside, Keys **keys);
Error res2h_db_keys_next(Keys *keys, char *name, size_t size,
                         DbValue *value);
Error res2h_db_keys_enter(Keys *keys, Keys **inside);
void  res2h_db_keys_end(Keys *keys);
```

### Description

Go through the values. `inside` is the key of a list or object, or `""` for all.

- `res2h_db_keys_next` gives the next value and its name. `name` can be NULL; `NAME_SIZE` bytes are enough for any file.
  With a `text_size` of 0 a text isn't written.
- `res2h_db_keys_enter` goes into the list or object that it gave last, with a listing of its own.
- `res2h_db_keys_end` ends a listing.

### Return value

- `ERROR_KEYS_END`: there are no more.
- `ERROR_BAD_REQUEST`: the name or the text doesn't fit. `value->text_size` is what it needs, and the next call gives the
  same value.
- `ERROR_WRONG_TYPE`: `inside`, or the last value, isn't a list or object.

More: [Going through the values](../internals/database.md#going-through-the-values).

## res2h_db_subscribe

### Synopsis

```c fragment
Error res2h_db_subscribe(Database *db, const char *key,
                         Stream **changes);
```

### Description

Gives a stream with one empty message when this key, or anything inside it, was changed since the last read; `""` is
everything. Subscribe first and read the values after, so that nothing is missed. `res2h_stream_close` ends it.

### Return value

`ERROR_BAD_REQUEST`: the key is written wrong. More: [Hearing of changes](../internals/database.md#hearing-of-changes).

## res2h_move, res2h_copy

### Synopsis

```c fragment
Error res2h_move(const char *from, const char *to, bool replace);
Error res2h_copy(const char *from, const char *to, bool replace);
```

### Description

Moves or copies a file, a link, or a folder with all that is in it, between any two places, and returns when it is done.
Moving also renames. `to` is the whole new path, never the folder to put it in. With `replace`, a file or link may take
the place of a file or link, and a folder that of an empty one.

`res2h_move` moves a link itself. `res2h_copy` goes through it.

While it runs, the program's folder [lists it in `jobs`](../internals/process.md#jobs), and removing the job cancels it.

### Return value

`OK`, or an error. After one, what was copied is removed, and the original is whole.

- `ERROR_FILE_NOT_FOUND`, `ERROR_FILE_EXISTS`, `ERROR_FILE_NO_SPACE` and the other errors of files.
- `ERROR_CANCELLED`: the job was removed.

More: [file_copy](../internals/calls.md#call-46-file_copy), [copy.h](../internals/copy.md).

## res2h_remove

### Synopsis

```c fragment
Error res2h_remove(const char *path);
```

### Description

Removes what is at the path: a file, a link (not what it leads to), an empty folder, or anything else that its folder lets
go, such as a program's folder in `/proc`, which ends the program.

### Return value

- `ERROR_FILE_NOT_FOUND`: nothing there, or a folder of the path is missing.
- `ERROR_FILE_NOT_FOLDER`: something in the middle of the path isn't a folder.
- `ERROR_FILE_NOT_EMPTY`: the folder has something in it.
- `ERROR_FILE_BAD_NAME`: also `/`, and a path that doesn't begin with `/`.
- Also what the folder refuses, such as `ERROR_FILE_READ_ONLY` or `ERROR_NOT_SUPPORTED`.

## res2h_info_at, res2h_exists

### Synopsis

```c fragment
Error res2h_info_at(const char *path, Res2hInfo *info);
bool  res2h_exists(const char *path);
```

### Description

The same as [`res2h_info`](#res2h_info), of what is at a path, and without opening it, since opening may do something, such
as connect. Links are followed. Set `info->path` and `info->path_size` before; the path given back is the one asked for.

They ask the folder of the path. So what no folder lists doesn't exist for them, though it can be opened, such as
`/net/tcp/example.com:80`. `/` is a database.

`res2h_exists` is whether `res2h_info_at` is `OK`.

### Return value

- `ERROR_FILE_NOT_FOUND`: nothing there, also at the end of a link.
- `ERROR_FILE_NOT_FOLDER`: something in the middle of the path isn't a folder.
- `ERROR_FILE_TOO_MANY_LINKS`: more than 8 links, one after the other, maybe in a circle.
- `ERROR_FILE_BAD_NAME`: the path doesn't begin with `/`, or is too long.
- `ERROR_BAD_REQUEST`: the path doesn't fit in `info->path`. The rest is filled in.

## res2h_create_stream

### Synopsis

```c fragment
typedef struct {
    bool to_everyone; /* each message goes to all readers, not to one */
    bool pipe;        /* ends with its last writer */
    bool keep;        /* a new reader starts with what is still kept */
    size_t message;   /* the largest; 0: plain bytes */
    size_t queue;     /* bytes that it holds; 0: 4096 */
} StreamOptions;

Error res2h_create_stream(const char *path, const StreamOptions *options);
```

### Description

Creates a stream in [`/shared`](../internals/ipc.md#creating), or in a program's [own
`shared`](../internals/process.md#shared). It doesn't open it. `options` can be NULL, which is all zeros. `pipe` can't go
with `to_everyone`, and `keep` only goes with it. `queue` is at most 1 MB, and holds at least one `message`.

### Return value

- `ERROR_FILE_EXISTS`: something has the name.
- `ERROR_NOT_SUPPORTED`: a folder of files, such as `/tmp`.
- `ERROR_BAD_REQUEST`: options that don't go together.

After an error nothing is created.

## res2h_create_block, res2h_create_database

### Synopsis

```c fragment
Error res2h_create_block(const char *path, uint64_t size);
Error res2h_create_database(const char *path);
```

### Description

Create, where [`res2h_create_stream`](#res2h_create_stream) does, a block of `size` bytes, all zeros, or an empty
database. A block of size 0 is only a lock between programs. Files aren't created with these: open them with
`OPEN_CREATE`.

### Return value

As in [`res2h_create_stream`](#res2h_create_stream).

## HANDLE

### Synopsis

```c fragment
#define HANDLE(x)
```

### Description

Turns a `Stream *`, `Block *` or `Database *` into the `Handle *` that the functions below take, and that is given to a
new program. Anything else doesn't compile.

## res2h_info

### Synopsis

```c fragment
typedef enum { RES2H_STREAM, RES2H_BLOCK, RES2H_DATABASE } Res2hType;

typedef struct {
    Res2hType type;   /* a file is a block, and a folder a database */
    uint64_t size;    /* bytes; 0 for what has none */
    char *path;       /* before: your memory for the path, or NULL */
    size_t path_size; /* before: how much fits; after: what it needs */
} Res2hInfo;

Error res2h_info(Handle *handle, Res2hInfo *info);
```

### Description

Says what is open, and the path that it was opened with, by this program or by its parent. Set `path` and `path_size`
before. A file is a block however it was opened, so this tells whether the program's input is a file.

### Return value

- `ERROR_BAD_REQUEST`: the path doesn't fit. The rest is filled in.
- After another error `type` says nothing, and `size` is 0.

More: [res_info](../internals/calls.md#call-40-res_info).

## res2h_wait

### Synopsis

```c fragment
typedef enum { WAIT_READ, WAIT_WRITE } WaitFor;

typedef struct {
    Handle *handle; /* HANDLE(x), of a Stream */
    WaitFor wanted;
    bool ready;     /* filled in */
} Wait;

Error res2h_wait(Wait *waits, int count, uint32_t limit_ms);
```

### Description

Waits until at least one of the streams, 64 at most, can be read or written, and marks all that can. It takes nothing from
them. With a `count` of 0 it only sleeps: `res2h_wait(NULL, 0, 500)`.

### Return value

- `ERROR_TIME_LIMIT`: none is ready; also the end of a sleep.
- `ERROR_WRONG_TYPE`: a block or a database.

More: [res_wait](../internals/calls.md#call-36-res_wait).

## res2h_flush

### Synopsis

```c fragment
Error res2h_flush(Handle *handle, int *bad_line);
```

### Description

Saves now: it returns when what was written would survive a power cut. `bad_line` can be NULL.

### Return value

- `ERROR_BAD_TEXT`: the text written to a database isn't valid. `bad_line` is where, from 1.
- Of a database, also what was refused. The changes are kept, for another try.

More: [res_flush](../internals/calls.md#call-37-res_flush).

## res2h_lock, res2h_unlock

### Synopsis

```c fragment
Error res2h_lock(Handle *handle, uint32_t limit_ms,
                 bool *last_holder_died);
Error res2h_unlock(Handle *handle);
```

### Description

Take the lock that every resource has, for this thread, and give it back. It only keeps out who asks for it too. If the
last one ended without giving it back, `last_holder_died` is true, and what it was changing may be half done. It can be
NULL. Closing the resource doesn't give the lock back. More: [Locks](../internals/process.md#locks).

### Return value

- `ERROR_TIME_LIMIT`: another thread has it.
- `ERROR_BAD_REQUEST`: this thread has it already; or, in `res2h_unlock`, doesn't have it.

## res2h_get_inherited_...

### Synopsis

```c fragment
Error res2h_get_inherited_stream(const char *label, Stream **stream);
Error res2h_get_inherited_block(const char *label, Block **block);
Error res2h_get_inherited_database(const char *label, Database **db);
```

### Description

Give what the program's parent handed over with this label. The usual ones are `input`, `output` and `error`, all streams. It
is the same each time, and to be closed once. More: [What a program inherits](../internals/process.md#what-a-program-inherits).

### Return value

- `ERROR_NOT_FOUND`: nothing was given with this label, or it is closed already.
- `ERROR_WRONG_TYPE`: it isn't a stream, block or database, whichever was asked.

## res2h_give

### Synopsis

```c fragment
Error res2h_give(Handle *handle, const char *path);
```

### Description

Gives a stream, block or database that is open to a program that already runs: puts it under a new name in a `shared`
folder, such as `/proc/20/shared/visitor1`. The first program that opens that path, with `res2h_stream_open` or its
sisters, takes it: the same open thing, with the same position in a file. The name then goes away. The handle stays, and
is closed as always. Tell the other program the path, for example in a message. A connection is taken with
[`b2h_network_take`](b2h-network.md#b2h_network_take). More:
[Giving something open](../internals/ipc.md#giving-something-open).

### Return value

- `ERROR_BAD_REQUEST`: a handle that isn't open.
- `ERROR_WRONG_TYPE`: a listing of keys.
- `ERROR_FILE_EXISTS`: the name is taken.
- `ERROR_NOT_SUPPORTED`: the folder isn't a `shared`.
- `ERROR_GONE`: the program or thread of that `shared` has ended.

## res2h_error_text

### Synopsis

```c fragment
const char *res2h_error_text(Error error);
```

### Description

The error in words, such as `not answering`. A program that is older than the kernel may get an error that its library
doesn't know: `unknown error`.

### Return value

The text, never NULL.

## Example

Copies a file to the program's output:

```c
#include <string.h>

#include "res2h/res2h.h"

int main(int count, char **args)
{
    static char data[4096];
    Stream *output, *file;
    size_t got;

    if (res2h_get_inherited_stream("output", &output) != OK)
        return 1;

    Error e = count < 2 ? ERROR_BAD_REQUEST
                        : res2h_stream_open(args[1], OPEN_READ, &file, 0);
    if (e != OK) {
        const char *text = res2h_error_text(e);

        res2h_stream_write(output, text, strlen(text), NULL, FOREVER);
        return 1;
    }
    while (e == OK) {
        e = res2h_stream_read(file, data, sizeof data, &got, FOREVER);
        if (e == OK)
            e = res2h_stream_write(output, data, got, NULL, FOREVER);
    }
    res2h_stream_close(file);
    return e == ERROR_STREAM_END ? 0 : 1;
}
```
