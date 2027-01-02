# Two of Hearts API calls

Everything that a program can ask of Two of Hearts, in one page: what exists, what is built but not open to
programs yet, and what is only planned. Each group links to the page with all the rules, where there is one.

**Programs can make only the calls marked *now*.** There is no SDK yet, so only the test programs of this repository
use them.

**Programs use the library [`res2h`](../developer/res2h.md)** for streams, blocks, databases and what works on any of them.
The names here are the kernel's, and only the kernel's own tests use them as they are. In the library:

| Here | In `res2h` |
|---|---|
| `stream_...`, `block_...`, `db_...` | the same with `res2h_` before, such as `res2h_stream_open` |
| `res_wait`, `res_flush`, `res_lock`, `res_unlock` | `res2h_wait`, `res2h_flush`, `res2h_lock`, `res2h_unlock` |
| `res_info` | `res2h_info`, with fewer fields: type, size and path |
| `get_inherited_...` | `res2h_get_inherited_...` |
| `res_give` | `res2h_give` |
| `file_copy`, `file_move` | `res2h_copy`, `res2h_move` |

The other calls have no library yet.

A program can also use [standard C](../internals/c-library.md), such as `printf`, `scanf`, `malloc` and `strlen`.

| Mark | |
|---|---|
| **now** | programs can call it |
| **built** | it works inside the kernel, but programs can't call it yet |
| **planned** | designed, not built. It may still change |

- [All the calls](#all-the-calls)
- [What is common to all](#what-is-common-to-all)
- [The program itself](#the-program-itself)
- [Streams](#streams)
- [Blocks](#blocks)
- [Databases and folders](#databases-and-folders)
- [Any open resource](#any-open-resource)
- [Copying and moving files](#copying-and-moving-files)
- [Starting programs](#starting-programs)
- [Inherited resources](#inherited-resources)
- [Threads](#threads)
- [Memory](#memory)
- [Debugging](#debugging)
- [Sound](#sound)
- [What has no call](#what-has-no-call)
- [Errors](#errors)

## All the calls

**[The program itself](#the-program-itself)**

| Call | | |
|---|---|---|
| [`program_exit`](#the-program-itself) | ends the program | now |

**[Streams](#streams)**

| Call | | |
|---|---|---|
| [`stream_open`](#streams) | opens a path as a stream | now |
| [`stream_close`](#streams) | closes it | now |
| [`stream_read`](#streams) | reads what there is | now |
| [`stream_read_from`](#streams) | the same, and says who sent it | now |
| [`stream_write`](#streams) | writes all of it | now |
| [`stream_move`](#streams) | changes the position in a file | now |

**[Blocks](#blocks)**

| Call | | |
|---|---|---|
| [`block_open`](#blocks) | opens a path as a block | now |
| [`block_close`](#blocks) | closes it | now |
| [`block_read`](#blocks) | reads at a position | now |
| [`block_write`](#blocks) | writes at a position | now |
| [`block_size`](#blocks) | says the size | now |
| [`block_resize`](#blocks) | changes the size | now |
| [`block_map`](#blocks) | gives the contents as memory | now |
| [`block_from_stream`](#blocks) | gives a block of a file that is open as a stream | now |

**[Databases and folders](#databases-and-folders)**

| Call | | |
|---|---|---|
| [`db_open`](#databases-and-folders) | opens a path as a database | now |
| [`db_close`](#databases-and-folders) | saves and closes it | now |
| [`db_undo`](#databases-and-folders) | forgets the changes not saved | now |
| [`db_get_...`](#reading-and-changing-values) | read a value (6 calls) | now |
| [`db_set_...`](#reading-and-changing-values) | change a value (7 calls) | now |
| [`db_remove`](#reading-and-changing-values) | removes a value | now |
| [`db_move`](#reading-and-changing-values) | renames or moves a value | now |
| [`db_subscribe`](#hearing-of-changes) | tells of changes | now |
| [`db_keys_start`](#going-through-the-values) | begins to go through the values | now |
| [`db_keys_next`](#going-through-the-values) | gives the next value | now |
| [`db_keys_enter`](#going-through-the-values) | goes into the last one given | now |
| [`db_keys_end`](#going-through-the-values) | ends the listing | now |

**[Any open resource](#any-open-resource)**

| Call | | |
|---|---|---|
| [`res_wait`](#any-open-resource) | waits for several streams, or only sleeps | now |
| [`res_flush`](#any-open-resource) | saves now | now |
| [`res_info`](#any-open-resource) | says what is open | now |
| [`res_lock`](#any-open-resource) | takes the lock of a resource | now |
| [`res_unlock`](#any-open-resource) | gives it back | now |
| [`res_give`](#any-open-resource) | gives it to a program that already runs | now |

**[Copying and moving files](#copying-and-moving-files)**

| Call | | |
|---|---|---|
| [`file_copy`](#copying-and-moving-files) | copies a file or folder | now |
| [`file_move`](#copying-and-moving-files) | moves a file or folder | now |

**[Starting programs](#starting-programs)**

| Call | | |
|---|---|---|
| [`process_start`](#starting-programs) | starts another program | now |
| [`process_replace`](#starting-programs) | turns into another program | now |
| [`process_register`](#starting-programs) | gives the program a name | now |
| [`process_on_signal`](#starting-programs) | runs a function when a message comes to `signals` | now |

**[Inherited resources](#inherited-resources)**

| Call | | |
|---|---|---|
| [`get_inherited_...`](#inherited-resources) | get what the parent gave (3 calls) | now |

**[Threads](#threads)**

| Call | | |
|---|---|---|
| [`thread_start`](#threads) | starts a thread | now |
| [`thread_start_on`](#threads) | the same, on a stack that the program gives | now |
| [`thread_number`](#threads) | says which thread this is | now |

**[Memory](#memory)**

| Call | | |
|---|---|---|
| [`memory_more`](#memory) | gives more memory | now |

**[Debugging](#debugging)**

| Call | | |
|---|---|---|
| [`introspect`](#debugging) | looks into a driver or module | now |

**[Sound](#sound)**

| Call | | |
|---|---|---|
| [`b2h_sound_...`](#sound) | plays samples and notes, the volume and a beep | now |
| [`instrument_to_midi`](#sound) | makes the message of a program's own instrument | now |

## What is common to all

**Paths.** Files, devices and settings are all reached by a path, such as `/sd/song.mp3` or `/dev/audio`. It
begins with `/`. How it is read is in [resolver.h](../internals/resolver.md#how-a-path-is-read).

**Three ways to open.** A *stream* is read and written in order, a *block* at any position, and a *database*
has values with names. A file can be opened in any of the three. A folder is a database of what is in it.

**`how`**, in every open, is `OPEN_READ`, or `OPEN_WRITE`, which can read too. With `OPEN_WRITE` it may also
have, joined by `|`:

| | |
|---|---|
| `OPEN_CREATE` | creates the file if it is missing |
| `OPEN_NEW` | creates it, and it is an error if anything is there |
| `OPEN_EMPTY` | begins with nothing in it |
| `OPEN_END` | each write goes to the end. Only for streams |

**`limit_ms`** is how long a call may wait, in milliseconds. 0 only tries, and `FOREVER` has no limit. When it
passes, the error is `ERROR_TIME_LIMIT`. In `stream_open` and `db_open` it is for
what takes long to open, such as a connection. Files and devices open at once.

**Results.** Nearly every call returns an [`Error`](#errors), which is `OK` if it worked. The rest comes in the
variables whose addresses it takes. Those named here as "can be NULL" may be left out.

**A wrong address** given to a call ends the program as a crash. The log says which call it was.

**Threads.** Any thread can use what the program has open. Closing something that another thread is waiting on
ends that call with `ERROR_GONE`.

## The program itself

Status: **now**. The numbers of these calls are in [Kernel calls](../internals/calls.md).

```c fragment
_Noreturn void program_exit(int result);
```

- `program_exit` ends the program, from any function. Returning from `main` does the same.
- To sleep, call [`res_wait`](#any-open-resource) with no streams: `res_wait(NULL, 0, 500)`.
- To write a line in the log, write to [`/dev/log`](../internals/system.md#writing).

The program's number, arguments, environment and folder need no call: they are
[in its memory when it starts](../internals/process.md#what-a-program-finds-when-it-starts).

## Streams

Status: **now**. All the rules: [stream.h](../internals/stream.md).

```c fragment
Error stream_open(const char *path, unsigned how, Stream **stream,
                  uint32_t limit_ms);
Error stream_close(Stream *stream);
Error stream_read(Stream *stream, void *to, size_t size, size_t *got,
                  uint32_t limit_ms);
Error stream_read_from(Stream *stream, void *to, size_t size, size_t *got,
                       char *sender, size_t sender_size, uint32_t limit_ms);
Error stream_write(Stream *stream, const void *from, size_t size,
                   size_t *written, uint32_t limit_ms);

typedef enum { FROM_START, FROM_HERE, FROM_END } MoveFrom;

Error stream_move(Stream *stream, int64_t distance, MoveFrom from,
                  uint64_t *position);
```

- `stream_open`: a database is opened as its text, in TOML. A folder or block is `ERROR_WRONG_TYPE`.
- `stream_close` always closes. An error means that the text of a database couldn't be saved.
- `stream_read` waits for the first byte, or for a message, and gives what there is, up to `size`. The end is
  `ERROR_STREAM_END`. `got` can be NULL.
- `stream_read_from` also says who sent the message, or `""`. If it was a program, that is its number, such as `12`. `sender` needs `SENDER_SIZE` (64) bytes.
- `stream_write` returns when all is in. After an error, `written` says how much went in. It can be NULL.
- `stream_move` works only on files. With a distance of 0 and `FROM_HERE` it only says the position. `position`
  can be NULL.

```c fragment
Stream *file;
char text[512];
size_t got;

if (stream_open("/sd/notes.txt", OPEN_READ, &file, 0) == OK) {
    while (stream_read(file, text, sizeof text, &got, FOREVER) == OK)
        show(text, got);
    stream_close(file);
}
```

## Blocks

Status: **now**. All the rules: [block.h](../internals/block.md), and
what is [different for a program](../internals/block.md#from-a-program).

```c fragment
Error block_open(const char *path, unsigned how, Block **block);
Error block_close(Block *block);
Error block_read(Block *block, uint64_t position, void *to, size_t size,
                 size_t *got);
Error block_write(Block *block, uint64_t position, const void *from,
                  size_t size, size_t *written);
Error block_size(Block *block, uint64_t *size);
Error block_resize(Block *block, uint64_t size);
Error block_map(Block *block, void **memory);
Error block_from_stream(Stream *stream, Block **block);
```

- `block_open`: a folder or stream is `ERROR_WRONG_TYPE`.
- `block_close` always closes. An error means that something couldn't be saved.
- `block_read` gives fewer bytes than asked at the end, or 0, and that is `OK`. `got` can be NULL.
- `block_write`: past the end, the gap is filled with zeros. The position `AT_END` always writes at the end.
  `written` can be NULL.
- `block_resize` cuts it, or adds zeros.
- `block_map` gives a pointer to all the contents, until `block_close`. All who map the same file or block share
  that memory, and meanwhile its size can't change (`ERROR_BLOCK_MAPPED`). A changed file is saved when the last
  one closes it. Without `OPEN_WRITE` the memory is only for reading. On the board a program can have 8 mapped at once.
- `block_from_stream` is for a file that the program has only as a stream, such as its input. It may write if the
  stream may, and doesn't move the stream's position. What isn't a file is `ERROR_WRONG_TYPE`.

```c fragment
Block *block;

if (block_open("/sd/log.txt", OPEN_WRITE | OPEN_CREATE, &block) == OK) {
    block_write(block, AT_END, "started\n", 8, NULL);
    block_close(block);
}
```

## Databases and folders

Status: **now**. All the rules: [Databases](../internals/database.md). What a folder has for each file:
[A folder as a database](../internals/folder.md#a-folder-as-a-database).

```c fragment
Error db_open(const char *path, unsigned how, Database **db, int *bad_line,
              uint32_t limit_ms);
Error db_close(Database *db);
void db_undo(Database *db);
```

- `db_open` opens the settings of a device, a folder, or a file: JSON if its name ends in `.json`, or else TOML.
  If the text of the file isn't valid, it is `ERROR_BAD_TEXT` and `bad_line` is the line. It can be NULL.
- Changes are seen by others, and saved, only at `db_close` and [`res_flush`](#any-open-resource): all of them or none.
  In a folder, a failure in the middle, such as a full card, can leave the earlier ones made.
- `db_close` always closes. An error means that the changes are lost.
- `db_undo` forgets the changes that weren't saved.

### Reading and changing values

A key is names with `/` between them, such as `players/1/name`. The positions of a list begin at 0, and `-` is a
new item at its end. In a name, `~` is written `~0` and `/` is `~1` ([more](../internals/database.md#keys)).

```c fragment
Error db_get_type(Database *db, const char *key, DbType *type);
Error db_get_bool(Database *db, const char *key, bool *value);
Error db_get_int(Database *db, const char *key, int64_t *value);
Error db_get_decimal(Database *db, const char *key, double *value);
Error db_get_text(Database *db, const char *key, char *text, size_t size,
                  size_t *needed);
Error db_get_comment(Database *db, const char *key, char *text, size_t size,
                     size_t *needed);

Error db_set_null(Database *db, const char *key);
Error db_set_bool(Database *db, const char *key, bool value);
Error db_set_int(Database *db, const char *key, int64_t value);
Error db_set_decimal(Database *db, const char *key, double value);
Error db_set_text(Database *db, const char *key, const char *value);
Error db_set_empty(Database *db, const char *key, DbType type);
Error db_set_comment(Database *db, const char *key, const char *text);

Error db_remove(Database *db, const char *key);
Error db_move(Database *from, const char *key, Database *to,
              const char *new_key, bool replace);
```

- **Reading**: a missing key is `ERROR_NOT_FOUND`, and another type `ERROR_WRONG_TYPE`. The variable then stays as
  it was, so it can hold the value to use by default. `db_get_decimal` also reads a whole number.
- **Texts**: one that doesn't fit is `ERROR_BAD_REQUEST`, and `needed` says how many bytes it takes. It can be
  NULL.
- **Changing**: a new key is created, but what it is inside of must exist. `db_set_empty` makes an empty `DB_LIST`
  or `DB_OBJECT`. A NULL comment removes it.
- **`db_set_null`** works only in JSON files, and comments in TOML files and where the module keeps them.
- **`db_remove`** takes out all that is inside too. In a folder, it removes the file, the link or the empty
  folder.
- **`db_move`** gives a value another key, in the same database or in another one. In a folder, it renames the
  file. It happens when `from` is saved. Without `replace`, a key that exists is `ERROR_FILE_EXISTS`. Between two
  devices it is `ERROR_NOT_SUPPORTED`: that is for [`file_move`](#copying-and-moving-files).

```c fragment
Database *game;
int64_t score = 0; /* if there is none yet */

if (db_open("/sd/game.toml", OPEN_WRITE | OPEN_CREATE, &game, NULL, 0) == OK) {
    db_get_int(game, "score", &score);
    db_set_int(game, "score", score + 100);
    db_close(game); /* saves it */
}
```

To create a folder or a link, set its name as an empty object, and then what it is:

```c fragment
db_set_empty(card, "music", DB_OBJECT); /* a folder */
db_set_text(card, "music/type", "folder");

db_set_empty(card, "songs", DB_OBJECT); /* a link */
db_set_text(card, "songs/type", "link");
db_set_text(card, "songs/to", "/sd2/songs");
```

### Going through the values

```c fragment
Error db_keys_start(Database *db, const char *inside, Keys **keys);
Error db_keys_next(Keys *keys, char *name, size_t size, DbValue *value);
Error db_keys_enter(Keys *keys, Keys **inside);
void db_keys_end(Keys *keys);
```

- `inside` is the key of a list or object, or `""` for all.
- `db_keys_next` gives the next value and its name, until `ERROR_KEYS_END`. `name` can be NULL; `NAME_SIZE` bytes
  are enough for any file. Before the first call, `value->text` and `value->text_size` say where a text may go.
- `db_keys_enter` goes into the list or object just given, with a listing of its own, to be ended too.
- In a folder, `inside` can be the name of a file: all its values for the time of one, as they are at that moment.

```c fragment
Keys *files;
char name[NAME_SIZE];
DbValue value = { 0 };

if (db_keys_start(folder, "", &files) == OK) {
    while (db_keys_next(files, name, sizeof name, &value) == OK)
        show_name(name);
    db_keys_end(files);
}
```

### Hearing of changes

```c fragment
Error db_subscribe(Database *db, const char *key, Stream **changes);
```

Gives a stream with an empty message each time that this key, or anything inside it, was changed; `""` is
everything. Several changes give one message. Subscribe first and read the values after, so that nothing is
missed. `stream_close` ends it.

## Any open resource

Status: **now**. The numbers are 36 to 40, and 49, in
[Kernel calls](../internals/calls.md#call-36-res_wait).

```c fragment
typedef enum { WAIT_READ, WAIT_WRITE } WaitFor;

typedef struct {
    Handle *handle; /* HANDLE(x), of a Stream */
    WaitFor wanted;
    bool ready;     /* filled in */
} Wait;

typedef struct {
    ResourceType type;    /* RESOURCE_FILE and the others */
    uint64_t size;        /* bytes; 0 for what has none */
    int64_t changed;      /* microseconds since 1970, UTC */
    bool executable, read_only;
    uint64_t id, device;  /* together: which file or folder; 0: none */
    char *path;           /* yours, for the path; or NULL */
    size_t path_size;     /* how much fits; then what it needs */
} ResourceInfo;

Error res_wait(Wait *waits, int count, uint32_t limit_ms);
Error res_flush(Handle *handle, int *bad_line);
Error res_lock(Handle *handle, uint32_t limit_ms, bool *last_holder_died);
Error res_unlock(Handle *handle);
Error res_info(Handle *handle, ResourceInfo *info);
Error res_give(Handle *handle, const char *path);
```

`HANDLE(x)` turns a `Stream`, `Block` or `Database` into the `Handle` that these calls take.

- `res_wait` waits until at least one of the streams, 64 at most, can be read or written, and marks all that can.
  It takes nothing from them. With `count` 0 it only sleeps, `FOREVER` until the program is stopped, and then it is
  `ERROR_TIME_LIMIT`.
- `res_flush` saves now: it returns when what was written would survive a power cut. If the text of a database
  isn't valid, it is `ERROR_BAD_TEXT` and `bad_line` is the line. It can be NULL.
- `res_lock` takes the lock that every resource has, for this thread. It only keeps out others who ask for it:
  reading and writing never need it. If the last holder ended without giving it back, `last_holder_died` is true,
  and what it was changing may be half done. It can be NULL. Closing the resource doesn't give the lock back. More in
  [Locks](../internals/process.md#locks).
- `res_info` says what is open: its type, size and date, the path it was opened with, and, of a file or folder, which
  one it is. Set `path` and `path_size` before: where the path goes, or NULL, and how much fits. If it doesn't fit, it
  is `ERROR_BAD_REQUEST`, and `path_size` says what it needs.
- `res_give` gives what is open to a program that already runs: it puts it under a new name in a `shared` folder, such as
  `/proc/20/shared/visitor1`, and the first program that opens that path has the same open thing. This handle stays, to be
  closed as any other. More in [Giving something open](../internals/ipc.md#giving-something-open).

```c fragment
Wait waits[] = {
    { HANDLE(keyboard), WAIT_READ },
    { HANDLE(network), WAIT_READ },
};

if (res_wait(waits, 2, 1000) == OK && waits[0].ready)
    stream_read(keyboard, &key, sizeof key, NULL, 0);
```

## Copying and moving files

Status: **now**. All the rules: [copy.h](../internals/copy.md), and for the jobs [process.h](../internals/process.md#jobs).

```c fragment
Error file_copy(const char *from, const char *to, bool replace);
Error file_move(const char *from, const char *to, bool replace);
```

They take files, links and whole folders, between any two places, and return when it is done.

- `to` is the full new path, never the folder to put it in.
- Without `replace`, something at `to` is `ERROR_FILE_EXISTS`. A folder with something in it is never replaced nor
  joined.
- After an error, what was copied is removed, and the original stays.
- `file_move` within one device only changes the name. Between two, it copies and then removes the original.
- While it runs, `/proc/12/jobs/1` shows how far it is, with `done` and `total`. Removing that cancels it, with
  `ERROR_CANCELLED`, and so do the end of the program and `process_replace`.
- It waits until the end, so a program with a window makes the call in a thread of its own.

## Starting programs

Status: **now**. All the rules: [process.h](../internals/process.md#process_start_from), and for
[replacing](../internals/process.md#turning-into-another-program) and [names](../internals/process.md#registered-names).

```c fragment
typedef struct {
    const char *path;   /* the program's file */
    const char **args;  /* ends with NULL; the first is the program's name */
    const char **env;   /* "NAME=value"; ends with NULL. NULL: none */
    const char *folder; /* NULL: "/" */
    const InheritedResource *resources;
    int resource_count;
    bool ends_with_parent;
} ProcessDescription;

Error process_start(const ProcessDescription *description, int *number);
Error process_replace(const ProcessDescription *description);
Error process_register(const char *name);
Error process_on_signal(void (*function)(void)); /* NULL: no more */
```

- `process_start` starts the program in a file, and gives its number. The new program gets only what is in the
  description. It goes on when its parent ends, unless `ends_with_parent` is true: then it gets `stop`, and 2 seconds to
  finish.
- `process_replace` turns this program into another, with the same number and parent. It returns only with an
  error, and then nothing has changed. What the program had open is saved and closed, but for the resources in the
  description; its names, settings and children stay.
- `process_register` gives this program a name, such as `player/1`: `/proc/player/1` then leads to its folder. One
  that is taken is `ERROR_FILE_EXISTS`. It goes away when the program ends.
- `process_on_signal` gives a function that runs in the main thread at each message in the program's `signals`, even in
  the middle of a calculation. It must read them all ([an example](../internals/process.md#being-interrupted)). A call
  that waits then returns `ERROR_INTERRUPTED`, but for files; a copy only when the message is `stop`. The program must
  have opened its `signals`, and only its main thread may call this: otherwise it is `ERROR_BAD_REQUEST`.

The errors, besides those of opening a file: `ERROR_NOT_A_PROGRAM`, `ERROR_OTHER_PLATFORM` (it was compiled for
the PC, or for the board), `ERROR_NO_LIBRARY`, `ERROR_NO_MEMORY`, and `ERROR_PROCESS_TOO_MANY_ARGS` if arguments, environment and
folder take more than 16 KB.

A program's libraries are looked for in `/rom/lib`, and then in `/sd/lib`. If one is missing or isn't good, the program
doesn't start: that is `ERROR_NO_LIBRARY`, and the log says which. All the rules:
[Libraries](../internals/process.md#libraries).

```c fragment
const char *args[] = { "hello", NULL };
ProcessDescription hello = { .path = "/sd/hello.prog", .args = args };

e = process_start(&hello, &number);
```

## Inherited resources

Status: **now**. All the rules:
[what a program inherits](../internals/process.md#what-a-program-inherits).

```c fragment
typedef struct {
    const char *label; /* such as "output" */
    Handle *open;      /* HANDLE(x), of what the parent has open */
} InheritedResource;

Error get_inherited_stream(const char *label, Stream **stream);
Error get_inherited_block(const char *label, Block **block);
Error get_inherited_database(const char *label, Database **db);
```

A parent gives a new program things that it has open, each with a label of up to 31 bytes. `input`, `output` and
`error` are the usual ones. The two then share it, the position in a file included, and each closes its own.

A label that wasn't given is `ERROR_NOT_FOUND`, and so is one that the program has closed; one of another type is
`ERROR_WRONG_TYPE`. A parent that gives a program one end of a pipe must close its own, or the reader waits forever.

```c fragment
/* As "ls > list.txt" in a shell. */
const char *args[] = { "ls", NULL };
InheritedResource resources[] = { { "output", HANDLE(list) } };
ProcessDescription ls = {
    .path = "/rom/bin/ls",
    .args = args,
    .resources = resources,
    .resource_count = 1,
};

e = process_start(&ls, &number);
stream_close(list); /* ls has its own */
```

## Threads

Status: **now**. That `thread_start` takes a pointer isn't certain yet. All the rules:
[threads](../internals/process.md#threads).

```c fragment
Error thread_start(const char *name, void (*run)(void *), void *data,
                   size_t stack, int *number);
Error thread_start_on(const char *name, void (*run)(void *), void *data,
                      void *memory, size_t size, int *number);
int thread_number(void);
```

- `thread_start` calls `run(data)` in a new thread, which ends when `run` returns. `name` has up to 31 bytes, and can be
  NULL, as `number` can. `stack` is in bytes, from 4 KB to 1 MB, or 0 for 64 KB.
- `thread_start_on` is the same, with the stack in
  [memory that the program gives](../internals/process.md#a-stack-of-the-programs-own).
- What `data` points to must exist for as long as the thread uses it.
- `thread_number` is 1 in the main thread. The others follow, and no number is used again.

When `main` returns, or any thread calls `program_exit` or crashes, the whole program ends.

Errors: `ERROR_BAD_REQUEST` for a wrong name or stack, and `ERROR_NO_MEMORY`, also with too many threads: 64 on the PC,
and on the board 8 besides the main one, less one for each block that the program has mapped. Those of `thread_start_on` don't count among the 8.

## Memory

Status: **now**. All the rules: [process.h](../internals/process.md#more-memory).

```c fragment
Error memory_more(void **address, size_t *size);
```

Gives the next piece of memory, full of zeros, and says its size. The first has 64 KB, and each one is twice the last,
or less if there isn't that much: `ERROR_NO_MEMORY` if there is none, and then both are 0. A piece goes back only when
the program ends. It is what a `malloc` is built on; programs normally use that.

## Debugging

Status: **now**. All the rules: [introspection.h](../internals/introspection.md).

```c fragment
Error introspect(uint32_t version, uint32_t operation, const void *request,
                 size_t request_size, void *answer, size_t answer_size);
```

Describes a driver or module of the kernel, changes one of its values, or runs one of its actions. It is only to
look for what is wrong: what a program needs from the computer has a path.

## Sound

Status: **now**. All the rules: [b2h-sound.h](../developer/b2h-sound.md) and
[instrument.h](../internals/audio.md#instrumenth).

These aren't calls of the kernel: they are code that runs in the program.

```c fragment
Error b2h_sound_open(int rate, int channels, int bits, B2hSound **sound);
Error b2h_sound_write(B2hSound *sound, const void *samples, size_t size,
                      uint32_t limit_ms);
Error b2h_sound_notes_open(B2hNotes **notes);
Error b2h_sound_notes_play(B2hNotes *notes, int note, int strength);
Error b2h_sound_set_volume(int volume);
Error b2h_sound_beep(void);
void instrument_to_midi(uint8_t kind, uint8_t number,
                        const Instrument *instrument,
                        uint8_t to[MIDI_INSTRUMENT_SIZE]);
```

- The `b2h_sound_` functions, of [`base2h`](../developer/b2h-sound.md), play samples and notes, read and change the
  volume, and beep.
- `instrument_to_midi` fills in the message that gives a stream of
  [`/dev/audio/midi`](../internals/audio.md#devaudiomidi) an instrument of the program's. The program writes it.
  `kind` is `MIDI_INSTRUMENT` or `MIDI_DRUM`.

Programs may also use [`/dev/audio`](../internals/audio.md) by itself, with the streams.

## What has no call

Much is done through a path, with the calls above, and so has no call of its own. All of these work
**now**:

| To | Do this |
|---|---|
| list the programs | go through `/proc` |
| know about program 12 | read `/proc/12/info` |
| ask it to stop | write `stop` to [`/proc/12/signals`](../internals/process.md#signals). One that never opened it ends at once |
| end it by force | remove `12` from `/proc` |
| see how far its copies are, or cancel one | read `/proc/12/jobs/1`, or remove `1` from [`/proc/12/jobs`](../internals/process.md#jobs) |
| pause it | create an empty [`pause`](../internals/process.md#pausing-one) in `/proc/12`; removing it continues |
| hear that a child was paused | read the program's own `/proc/12/signals`: `paused 14`, `continued 14` |
| hear how a child ended | read the program's own `/proc/12/signals`: `ended 14 0`, `ended 14 crash` or `ended 14 stopped` |
| keep what the user chose | a database in [`/settings`](../internals/settings.md), such as `/settings/editor` |
| share something with others | create a stream, block or database in `/shared` |
| the same, but only while this program runs | create it in the program's own [`/proc/12/shared`](../internals/process.md#shared), or in that of a thread, `/proc/12/threads/2/shared` |
| give a connection, or anything open, to a program that already runs | [`res_give`](#any-open-resource), with a path in that program's `shared` |
| run programs in a terminal of its own | create a [pty](../internals/pty.md) in `/proc/12/shared` |
| connect to another computer | open [`/net/tcp/example.com:80`](../internals/net.md) as a stream |
| receive connections | open [`/net/tcp/server/80`](../internals/net.md#serving) as a stream: one message for each visitor |
| choose the settings of a connection or the port it comes from, serve any free port, or serve only this computer | [create it](../internals/net.md#creating-a-connection-or-server) in `/net/tcp/connections` |
| send messages by UDP, and hear the answers | open [`/net/udp/example.com:53`](../internals/net.md#udp) as a stream |
| receive messages by UDP, and answer | open `/net/udp/server/5000` as a stream, and `/net/udp/server/5000/<sender>` for each answer |
| find the addresses of a name | open [`/net/names/example.com`](../internals/net.md#names) as a database, and read `addresses` |
| ping another computer | open [`/net/ping/example.com`](../internals/net.md#ping) as a stream: write some bytes, and read the time |
| know the computer's addresses, and hear when the network comes and goes | read [`/net/interfaces/ethernet`](../internals/net.md#the-computers-addresses) and `/net/interfaces/wifi` as databases, and subscribe |
| know or change the computer's name | `name` in [`/net/settings`](../internals/net.md#the-computers-name-and-clock) |
| join a Wi-Fi network | add it to [`/net/wifi/known`](../internals/net.md#wi-fi), and follow its `state` |
| see the Wi-Fi networks in range | open [`/net/wifi/nearby`](../internals/net.md#nearby-networks) as a database |
| see the connections that there are | go through `/net/tcp/connections` and `/net/udp/connections` |
| read the log | read [`/dev/log`](../internals/system.md#devlog): the lines in memory, then the new ones |
| write in the log | write to [`/dev/log`](../internals/system.md#writing); the kernel adds the program's name |

## Errors

Those that a program meets most. The [internals](../internals/drivers.md#errors) say how the kernel uses them,
and the whole list is in `kernel/error.h`.

| Error | |
|---|---|
| `OK` | it worked |
| `ERROR_BAD_REQUEST` | a mistake of the caller, such as a value out of range |
| `ERROR_NOT_SUPPORTED` | this thing can't do it |
| `ERROR_NO_MEMORY` | |
| `ERROR_GONE` | the device went away, or another thread closed it |
| `ERROR_TIME_LIMIT` | the limit passed |
| `ERROR_INTERRUPTED` | a message came while it waited, and the function of `process_on_signal` ran; call again |
| `ERROR_WRONG_TYPE` | it is of another type |
| `ERROR_NOT_FOUND` | no such key or label |
| `ERROR_KEYS_END` | there are no more values |
| `ERROR_BAD_TEXT` | it isn't valid TOML or JSON |
| `ERROR_STREAM_END` | nothing more will come |
| `ERROR_STREAM_LOST` | this reader fell behind, and missed something |
| `ERROR_STREAM_MESSAGE_TOO_LONG` | for the memory given; it stays in the stream |
| `ERROR_STREAM_NO_READER` | nobody reads this pipe any more |
| `ERROR_BLOCK_MAPPED` | its size can't change while it is mapped |
| `ERROR_FILE_BEING_WRITTEN` | a program writes to it as text, so it can't be opened as a database now |
| `ERROR_FILE_OPEN` | it is open in another way: mapped, or as a database |
| `ERROR_FILE_NOT_FOUND` | nothing has that path |
| `ERROR_FILE_EXISTS` | something is already there |
| `ERROR_FILE_NOT_FOLDER` | the path goes through something that isn't a folder |
| `ERROR_FILE_NOT_EMPTY` | the folder has something in it |
| `ERROR_FILE_BAD_NAME` | the path or name isn't allowed |
| `ERROR_FILE_READ_ONLY` | the file, its card, or how it was opened |
| `ERROR_FILE_NO_SPACE` | the card is full |
| `ERROR_FILE_TOO_BIG` | |
| `ERROR_NOT_A_PROGRAM` | what is at the path isn't a program of Two of Hearts |
| `ERROR_OTHER_PLATFORM` | the program was compiled for the PC, or for the board |
| `ERROR_NO_LIBRARY` | a library of the program is missing or isn't good; the log says which |
| `ERROR_CANCELLED` | somebody cancelled this copy or move |
| `ERROR_TOO_MANY_OPEN` | the device has no room for one more |
| `ERROR_SOUND_FORMAT` | it isn't a WAV, or not one that can be played |
| `ERROR_SETTINGS_NO_CARD` | there is no card to save the settings on |
| `ERROR_NETWORK_NONE` | no network is connected |
| `ERROR_NETWORK_REFUSED` | the other computer is there, but nobody has that port |
| `ERROR_IN_USE` | it opens only once, and another program has it |
| `ERROR_PROCESS_TOO_MANY_ARGS` | arguments, environment and folder take more than 16 KB |
