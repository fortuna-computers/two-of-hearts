# resolver

The heart of the kernel: programs reach everything by a path, as a stream, a block or a database, and the resolver finds the module that has it and calls it. The common work is here, so that modules stay small. It joins the old `resolver` and `view` (DECISIONS "`resolver` and `view` are one module"). Tasks 7.4, 7.23 and 7.24 (finding, registering, files), 7.5.1.1 to 7.5.1.6 (databases), 7.5.2.1 to 7.5.2.4 (streams and blocks), 7.5.3.1 to 7.5.3.4 (what databases need of streams). Design finished on 2026-12-28 (Andre).

The choices without a reference are in Decisions, "The small choices".

## Code map

| File | What it has |
|---|---|
| `kernel/resolver.h`, `kernel/resolver/resource.h` | What modules and the kernel use |
| `kernel/resolver/places.c`, `places.h` | What is registered, the path each one gets, what is open and how many times, removing; its own folders, with the links of `/`; the part |
| `kernel/resolver/paths.c` | Cleaning a path, the walk, links; the action `find` |
| `kernel/stream.h`, `kernel/resolver/stream.c` | The calls for streams, files included; the action `read` |
| `kernel/memory-stream.h`, `kernel/resolver/memory-stream.c` | Streams in memory, pipes included |
| `kernel/block.h`, `kernel/resolver/block.c` | The calls for blocks |
| `kernel/resolver/stream-share.h` | What `block_from_stream` needs of a `Stream`; in `stream.c` |
| `kernel/resolver/bytes.h`, `bytes.c` | What those two share: who may open a file as what, and the bytes of what is open, at a position, with the turn to write; `resource_info`, behind `stream_info`, `block_info` and `db_info` |
| `kernel/resolver/mapping.h`, `mapping.c` | What is mapped of something open: reading a file into memory, the calls on it, saving it |
| `kernel/memory-block.h`, `kernel/resolver/memory-block.c` | Blocks in memory, for the modules that create them |
| `kernel/resolver/waits.h`, `waits.c` | Who waits for a stream, and the turns |
| `kernel/resolver/open-wait.h`, `open-wait.c` | Waiting for `opened`, for `stream_open` and `db_open` |
| `kernel/resolver/folder.h`, `folder.c` | What modules with files share: the values of a folder, reading the changes of `update`, dates as text |
| `kernel/resolver/named.h`, `named.c` | What modules with folders in memory share (`ramdisk`, `ipc`): names, the walk of a path, moving |
| `kernel/resolver/db-value.h` | The values and changes of a database |
| `kernel/resolver/db-key.h`, `db-key.c` | The names of a key |
| `kernel/resolver/db-node.h`, `db-node.c` | `Node`: one value with what is inside it; its limit of memory |
| `kernel/resolver/db-memory.h`, `db-memory.c` | `MemoryDatabase`: reading, and changes all at once |
| `kernel/resolver/json.h`, `json.c` | JSON text |
| `kernel/resolver/toml.h`, `toml-read.c`, `toml-write.c` | TOML text, with the comments |
| `kernel/resolver/text-value.h`, `text-value.c` | What JSON and TOML have in common: digits, escapes, `TextWriter` |
| `kernel/database.h`, `kernel/resolver/database.c` | The `db_` calls: types, rules, locks; the action `get` |
| `kernel/resolver/db-overlay.h`, `db-overlay.c` | What was changed and not flushed: the list for `update`, and the values copied from the module |
| `kernel/resolver/db-file.h`, `db-file.c` | `FileDatabase`: a TOML or JSON file as a database, shared by its users and saved whole; saving a text of it over what others changed |
| `kernel/resolver/db-open.h` | `struct Database`, for `database.c` and the two below |
| `kernel/resolver/db-keys.c` | `Keys`: going through the values |
| `kernel/resolver/db-move.c` | `db_move`; at a flush, the locks of all the resources, and the values that go to another database |
| `kernel/resolver/db-compare.h`, `db-compare.c` | What differs between two trees of values, as changes |
| `kernel/resolver/draft.h`, `draft.c` | `Draft`: the text of a database, for one `Stream` or `Block`, and saving it |
| `kernel/resolver/subscriptions.h`, `subscriptions.c` | `db_subscribe` and `resolver_changed`: who wants to hear of which key, and telling them |
| `kernel/clock.h`, `clock.c` | The date and time, and the time zone |
| `kernel/module.h`, `module.c`, `platform/nano/linker.lf`, `scripts/check-modules.sh` | `MODULE`: the list, how the Nano's linker keeps it, and the check that it is whole |
| `kernel/utilities/queue.h`, `queue.c` | `Queue` |
| `test/kernel/resolver.c` | A module of the test's own and links in `ramdisk`; several threads |
| `test/kernel/streams.c` | Streams of a module of the test's own: limits, turns, waiting, ending while somebody waits, many threads |
| `test/kernel/open-waits.c` | Opens that take long, as a stream, a database and its text: limits, errors, several threads, removing |
| `test/kernel/memory-streams.c` | Streams in memory: each option, the ring, pipes, removing, threads; the speed |
| `test/kernel/file-streams.c` | Files as streams and blocks, in `/tmp`, `/rom` and a card; threads; the speed |
| `test/kernel/memory-blocks.c` | Blocks in memory, mapped or not, and when they are freed; threads |
| `test/kernel/mapped-files.c` | Mapped files, in `/tmp`, a card and a module that counts the writes; a card that goes away; threads; the speed |
| `test/kernel/resource-info.c`, `many-ids.h` | What is open, described, and blocks from streams: `/tmp`, `/rom`, cards, and what isn't a file; threads. The ids of 1,000 files, also in `test/pc/fs.c` (FAT32, exFAT) and `card-folder.c` |
| `test/kernel/resource-files.h`, `test/resource-files.c` | The files of a module, through its resources, for the shared tests of `test/kernel/file-tests.h` |
| `test/kernel/resolver-cards.c`, `queue.c` | The paths of the cards; `Queue` |
| `test/kernel/database.c` | The `db_` calls, on modules of the test's own and `/tmp`; a device that goes away; threads |
| `test/kernel/database-keys.c` | Going through values and folders, and moves; threads |
| `test/kernel/database-files.c` | Files as databases, in `/tmp`, `/rom` and a card; threads; the speed |
| `test/kernel/subscriptions.c` | Hearing of changes: which keys, when, files, folders and what they tell of their files (`/tmp` and a card), moves; a device that goes away; threads |
| `test/kernel/database-text.c` | Databases of modules as text: reading, saving only what was edited, errors; a device that goes away; threads; the speed |
| `test/kernel/database-files-text.c` | One file as text, as a database and mapped at once, in `/tmp` and a card; threads |
| `test/kernel/db-compare.c` | What differs between two versions; random trees |
| `test/kernel/database-values.h` | The module with any values that these use |
| `test/kernel/db-memory.c`, `json.c`, `toml.c` | Databases in memory; JSON; TOML |
| `test/pc/database-text.py`, `database-text.c` | Random JSON and TOML documents, compared with Python's `json` and `tomllib` |
| `test/pc/misuse.c`, `crashes.sh` | Each mistake that is a kernel crash |

What it does: `doc/internals/resolver.md`, `stream.md`, `memory-stream.md`, `block.md`, `database.md`.

## How a module gives what it has

- **Which thing a call is about**: the module's `open` callback gets the path inside the module (`settings` for `/dev/audio/settings`) and gives back a pointer to the resource that is there (Decisions, "`open` gives a pointer").
- **Each resource has its own callbacks**: `/dev/audio` and `/dev/audio/settings` are two resources of `audio`, each a struct with its type and its functions, so a function never asks which one it is about. What a program opened (`db`) points to the resource; two programs that open the same one have a `db` each, with their own changes not flushed, and both point to the same resource (Decisions, "Each resource has its own callbacks").
- **A database of a module has three callbacks** (Decisions, "A database has `list`, `get` and `update`"). The resolver makes every call of programs, and the TOML text, from them. Without `update` it is read-only; a folder can have only `list`:

```c
Error (*list)(Resource *resource, const char *inside, Names *names);   /* names_add for each key; "": the whole database */
Error (*get)(Resource *resource, const char *key, DbValue *value);
Error (*update)(Resource *resource, const DbChange *changes);          /* at a flush: takes all or refuses all; ends with { 0 } */
```
- **A stream of a module has `read` and `write`, which never wait** (Decisions, "Modules never wait"). They do what is possible now; the resolver puts the program to sleep, with its time limit, and tries again when the module calls `resolver_ready`:

```c
Error (*read)(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got, char *sender);
Error (*write)(Resource *resource, const void *from, size_t size, size_t *written);
void resolver_ready(Resource *resource);     /* the module calls it: something to read, or room to write */
```
- **Threads take turns in the resolver** (Decisions, "The resolver makes threads take turns"): for each resource, one `read` at a time, one `write` at a time and one `update` at a time. A `read` and a `write` can run together, and the callbacks run in the thread of whoever called. A module still needs its own lock for what its own threads use too.
- **An open that takes long, such as a connection or a name** (Decisions, "`opened` says if an open has finished"): `open` gives the resource at once, and the optional callback `opened` tells the resolver when it is ready:

```c
Error (*opened)(Resource *resource);   /* OK, ERROR_NOTHING_NOW (not yet), or why it failed. Never waits */
```
- **Events, such as keys, are kept by the module** (Decisions, "A module keeps its own events"), in memory of its own with its own limit, and its `read` gives them. A `Queue`, from the kernel utilities (DECISIONS "Kernel utilities"), does it for the modules that want it; it knows nothing of the resolver. So all streams of modules are of one kind.
- **The resolver keeps a position for each open stream** and gives it to `read`, which moves it forward (Decisions, "The resolver keeps the position of each reader"). It starts at 0 and the module says what it counts, such as bytes in a file and in `/dev/log`. A keyboard or a connection ignores it.
- **A file gives only the callbacks of a block** (Decisions, "A file is a block, and the resolver makes the rest"). The resolver makes the stream from them, with the position it keeps, and the database, by reading the whole file and, at a flush, giving the module the new contents with `replace` (Decisions, "A module replaces the contents of a file"):

```c
Error (*read_at)(Resource *resource, uint64_t position, void *to, size_t size, size_t *got);
Error (*write_at)(Resource *resource, uint64_t position, const void *from, size_t size, size_t *written);
Error (*size)(Resource *resource, uint64_t *size);
Error (*resize)(Resource *resource, uint64_t size);
Error (*flush)(Resource *resource);
Error (*replace)(Resource *resource, const void *from, size_t size);   /* all the contents, or nothing; on the disk when it returns */
Error (*name)(Resource *resource, char *name);                         /* its name now; ERROR_NOT_FOUND after it was removed */
```
- **There are no volumes** (Decisions, "No volumes: each card is an instance of fs"). Each card is one instance of fs, attached to a path of its own (`/sd`, `/sd2`), and gives the resolver's callbacks directly. So do `ramdisk` for `/tmp` and `rom` for `/rom`.
- **`list` can give the details of each name** (Decisions, "`list` gives the details too"): fs has them from the same pass over the folder; a database such as the settings of `audio` passes `NULL`, and the resolver uses `get` for the values:

```c
typedef struct {
    ResourceType type;              /* folder, file, link, stream... */
    uint64_t size;
    int64_t changed;                /* date and time */
    bool executable, read_only;
} Details;

Error names_add(Names *names, const char *name, const Details *details);
```
- **A value that changes by itself**, such as the volume with its key on the keyboard: the module calls `resolver_changed`, and the resolver tells those who subscribed (`db_subscribe`, below; Decisions, "Programs subscribe to changes"). It isn't needed after an `update`:

```c
void resolver_changed(Resource *resource, const char *key);
```
- **The type is a text** (DECISIONS "A new device needs no change in the resolver"). A few known types have a place of their own, such as `process` in `/proc`; any other goes under `/dev` with its own name, so `audio` is `/dev/audio`. Everything registers this way, also what isn't a device:

```c
/* inside: the path after that of the module; "" is its own folder. */
typedef Error OpenCall(void *instance, const char *inside, unsigned how, Resource **resource);

Place *resolver_add(const char *type, OpenCall *open, void *instance);
void resolver_mount(Place *device, OpenCall *open, void *instance);
void resolver_remove(Place *place);        /* the device, and what is mounted from it */
```
- **A module registers with only its `open`** (Decisions, "Only `open` is registered"); all other callbacks, with an optional `close`, are in each resource.
- **The files of a device** (Decisions, "`resolver_mount` puts the files of a device beside `/dev`"): `resolver_mount` puts those of `/dev/sd2` in `/sd2`, and those of `/dev/usb` in `/usb`, so no module sees a path or a number.
- **A second device of a type gets the next number**: `/dev/thermometer`, then `/dev/thermometer2`. The resolver chooses it, and the module doesn't know its own path (Andre).
- **Modules start by themselves**, with `MODULE(thermometer_init)` in their own file (DECISIONS "A module announces itself with `MODULE`"). An `init` only registers.
- **A device that goes away while in use** (Decisions, "`resolver_remove` waits until nobody uses the device"): `resolver_remove` takes its paths out of the tree, makes new calls give `ERROR_GONE`, wakes those waiting with the same error, waits for the callbacks still running, and calls the `close` of each open resource. After it returns, no function of the module is called for that device, and its memory can be freed. Programs keep what they opened, which gives `ERROR_GONE` until they close it. Never called with a lock held that a callback takes.
- **For whoever writes a module** (Decisions, "The small choices of the new design"):
  - The same thing gives the same pointer: two programs that open `song.mp3` get the same `Resource`. The resolver counts them and calls `close` when the last one closes. Turns depend on it.
  - `read` with nothing to give now, and `write` without room, return `ERROR_NOTHING_NOW`, and the resolver waits.
  - A reader of `/dev/log` that fell behind gets `ERROR_STREAM_LOST` once, and its position moves to the oldest line that still exists.
  - A link is a resource of type `RESOURCE_LINK`, and `target` says where it leads. `map` is for what is already in memory, such as the screen; a file is read into memory by the resolver.
  - The resolver holds none of its own locks during a callback. `resolver_ready` and `resolver_changed` only take note and wake, so a module may call them with its lock held. What arrives between a `read` and the sleep isn't lost: the thread is in the list of those waiting before it reads, and `resolver_ready` marks it (7.5.2.1).
  - Any number of `list` and `get` can run at the same time.

```c
Error (*target)(Resource *resource, char *path, size_t size);
Error (*map)(Resource *resource, void **memory);
void (*close)(Resource *resource);
```
- **Inside the resolver**: the known types are `process`, `settings`, `mounts` (added on 2026-12-28, not built yet), `net`, `shared` (in the code `share` until 7.6.1), `tmp` and `rom`, each directly under `/` (`process` as `/proc`). A new device gets the lowest free number. `OPEN_END` asks for the size and writes there, in the same turn. The code is in `kernel/resolver/`, one file each for paths, streams, blocks, databases, TOML and JSON; the last two don't know that resources exist.
- **Around it**: what each program has open stays in `process`; the resolver doesn't know what a program is. The order of the drivers comes from what each one `uses`, not from the order of the list; today `sd` must come before `c6`, because of the SDMMC controller, and only the list says so. `Resource` is what is at a path; what a program has open, in `res_wait` and `res_lock`, is a `Handle`.
- **What `update` gets** (Decisions, "`DbChange`"), in the order in which the program made the changes:

```c
typedef enum { DB_SET = 1, DB_REMOVE, DB_MOVE } DbAction;

typedef struct {
    DbAction action;          /* 0 ends the list */
    const char *key;
    DbValue value;            /* DB_SET: the new value; DB_LIST or DB_OBJECT: an empty one */
    Resource *to;             /* DB_MOVE: the folder it goes to, maybe the same one */
    const char *new_key;      /* DB_MOVE: its new name */
    bool replace;             /* DB_MOVE: may take the place of another */
} DbChange;
```

  A module gets a `DB_MOVE` only when both folders are its own and of the same instance, such as one card. Between two devices `db_move` is "not supported"; `file_move` does it (`copy.md`).

## Databases

**The requirements** (Andre, 2026-12-27):
1. A database supports what JSON and TOML support. What only TOML has, such as comments, is a special property of a key, and isn't visible in JSON. Dates and `null` stay as already decided (text; only in JSON files).
2. The calls: open and close the database, read the value of a key, set the value of a key, go through the values.

- **A file open as a database and as text at once**: the text is the database as last flushed (Decisions, "Changes are seen by others after the flush"). If the text saved isn't valid, the save fails with the line, and nothing changes (DECISIONS "Invalid text saved over an open database is refused").
- **Saving the text of a database** changes only what was edited since the text was opened (Decisions, "A saved text is compared with the text that was opened"). Each program that writes it has a draft of its own until the save.
- **A file being written as text can't be opened as a database**: an error, "being written"; if it is only being read, it opens (DECISIONS "A file being written as text can't be opened as a database").
- **Values inside values**: a key is a path with slashes, `players/1/name`, in every database, folders too (`song.mp3/size`) (DECISIONS "A key is a path with slashes").
- **Types**: one call per type to read and one to change, such as `db_get_int(db, "score", &score)`; another type there is an error, and a call tells the type of a value (DECISIONS "One call per type of value").
- **Waiting for a change**: on the whole database or on one key with all that is inside it, with `db_subscribe`; the program hears only that something changed, and reads again (DECISIONS "Waiting for a change in a database").
- **TOML or JSON**: a file whose name ends in `.json` is JSON, any other is TOML, on the card and for every program that opens it as text (DECISIONS "The name of a file says if it is TOML or JSON"). A database that isn't a file, such as `/proc/12/info`, is TOML too (DECISIONS "A database that isn't a file is TOML when opened as text"). All of TOML is accepted; its dates are read as text (DECISIONS "All of TOML, with dates read as text"). `null` exists only in JSON files; storing one anywhere else is an error (DECISIONS "`null` exists only in JSON files").
- **Comments**: a property of the key they explain, written as ordinary `#` lines in TOML and not visible in JSON (requirement 1, above). `db_get_comment` and `db_set_comment` read and change it ("The calls of programs").
- **A program that crashes**: its changes that weren't flushed disappear (DECISIONS "A crash doesn't save a database").
- **Saving**: the module replaces the contents of the file, all or nothing (Decisions, "A module replaces the contents of a file"). After a power cut there is the old version or the new one, never half. A database that nobody changed isn't written.
- **A file renamed or moved while open as a database**: the save goes to its new name, in the format of that name; the same when a folder above it is renamed (Decisions, "A save follows a renamed file"). If the file was removed, a save doesn't bring it back (DECISIONS "Removing something that is open").
- **Layout**: a save keeps the order of the keys and the comments, not blank lines and spacing. New keys go at the end of their part.
- **Comments in odd places** (TOML): one at the end of a line moves above it, one inside a list joins the list's comment, one at the end of the file stays there.
- **Refused files**, with the line: a key that appears twice, a whole number too big for 64 bits.
- **Limits**: 1 MB of text, 32 levels deep; opening fails if it would leave less than 2 MB of memory free, as in `ramdisk`.
- **Special keys**: `players/-` adds at the end of a list. `~` in a key is written `~0`, as in JSON Pointer.
- **A program stopped by force** counts as a crash: nothing is saved. One asked to stop can save first.

## Streams

- **A file as a stream**: read or written from start to end; the kernel keeps the position, and each call uses and moves it in one step, so two threads never get the same piece (Decisions, "Only streams have a position").
- **Writing a file as a stream**: `OPEN_WRITE | OPEN_EMPTY` empties it first, `OPEN_WRITE | OPEN_END` always writes at the end, finding it and writing in one step, and `OPEN_WRITE` alone writes from the start over what is there. On a pipe or a device the two flags do nothing (Decisions, "Three ways to write a file as a stream").
- **Creating a file**: `stream_open` and `block_open` take `OPEN_CREATE` (creates it if missing) and `OPEN_NEW` (an error if it exists), in one step. Only files: a stream, a block in memory or a link is added to its folder, then opened (Decisions, "Opening can create a file").
- **Several readers of a stream**: each message to one of them (the default), or all messages to everyone, as chosen by whoever creates it (DECISIONS "Two kinds of stream: one reader each, or everyone").
- **Reading at the end** gives `ERROR_STREAM_END`, to every thread that reads, and again each time; if a file has grown since, the read gives the new part (Decisions, "The end of a stream is a result of its own").
- **When a stream ends**: it stays open without writers, unless it was created as a pipe, which ends with its last writer (DECISIONS "A stream ends with its writers only if it was created so").
- **A write is one piece**: it returns when everything is in, and no other write gets in the middle; writers take turns, each within its time limit. If it fails partway, it says how much went in, which stays there; a message goes in whole or not at all (Decisions, "A write to a stream is one piece").
- **The queue**: 4 KB, unless the creator asks for another size, up to 1 MB.
- **Nobody reading**: writing to a pipe whose readers are gone is an error. In other streams of the "one reader each" kind, messages wait for a reader.
- **A new reader of an "everyone" stream** gets only new messages, unless the creator chose to start with those still kept, as `/dev/log` does.

## Blocks

- **No position**: each read or write says where (Decisions, "Only streams have a position").
- **Size**: a block in memory can grow or shrink, but not while a program has it mapped.
- **Mapping**: `block_map` gives a pointer to the contents, valid until the block is closed; there is no `block_unmap`. Programs that map the same block see the same memory, freed when the last of them closes it (Decisions, "A mapping lasts until the block is closed").
- **A mapped file**: programs that read or write it with calls see the same data as those that mapped it.

## The calls of programs

To move to the plan when it is written, and from there to `doc/`.

- **Going through the values** of any database, folders included (Andre, 2026-12-27; Decisions, "Going through a database gives the values"). Each listing is a thing of its own, so two loops, or two threads, don't take values from each other:

```c
typedef struct {
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;
    char *text;            /* the program's memory, for texts */
    size_t text_size;
} DbValue;

Error db_keys_start(Database *db, const char *inside, Keys **keys);     /* "" for the whole database */
Error db_keys_next(Keys *keys, char *name, size_t size, DbValue *value);  /* name can be NULL */
Error db_keys_enter(Keys *keys, Keys **inside);                         /* into the list or object just given */
void  db_keys_end(Keys *keys);
```

  - The items of a list come in order; their names are their positions, from `0`. After the last one, `db_keys_next` gives `ERROR_KEYS_END`.
  - A name or text that doesn't fit is an error, and the place doesn't move. The kernel never gives back a pointer to its own memory.
  - The listing holds the database by itself: it goes on after `db_close(db)`, and the kernel ends it when the program ends. Two threads may share one `Keys`: each value goes to one of them. What is removed meanwhile is skipped in a module's folder; in a folder of files it may or may not appear.
  - In a folder each value is an object (`type`, `size`...), which `ls -l` reads with `db_keys_enter`, without searching the folder again.
- **Creating lists and objects, and removing** (Andre, 2026-12-27; Decisions, "`db_set_empty` and `db_remove`"):

```c
Error db_set_empty(Database *db, const char *key, DbType type);  /* DB_LIST or DB_OBJECT */
Error db_remove(Database *db, const char *key);                    /* with all that is inside it */
```

  - Setting a value inside a list or object that doesn't exist is an error. After a removal from a list, the later items move down. In a folder, removing a key removes the file.
- **Comments** (Andre, 2026-12-27; Decisions, "Programs read and change comments"):

```c
Error db_get_comment(Database *db, const char *key, char *text, size_t size, size_t *needed);
Error db_set_comment(Database *db, const char *key, const char *text);   /* NULL removes it */
```

  - Several lines are several `#` lines. Going through the values never shows a comment. A new value keeps the comment of its key; removing the key removes it.
  - In a `.json` file `db_set_comment` is an error, and `db_get_comment` gives an empty text.
- **Opening, closing, reading and setting** (Andre, 2026-12-27):

```c
Error db_open(const char *path, unsigned how, Database **db, int *bad_line, uint32_t limit_ms);
Error db_close(Database *db);

Error db_get_type(Database *db, const char *key, DbType *type);
Error db_get_bool(Database *db, const char *key, bool *value);
Error db_get_int(Database *db, const char *key, int64_t *value);
Error db_get_decimal(Database *db, const char *key, double *value);
Error db_get_text(Database *db, const char *key, char *text, size_t size, size_t *needed);

Error db_set_null(Database *db, const char *key);
Error db_set_bool(Database *db, const char *key, bool value);
Error db_set_int(Database *db, const char *key, int64_t value);
Error db_set_decimal(Database *db, const char *key, double value);
Error db_set_text(Database *db, const char *key, const char *value);
```

  - `how` is as for streams; `OPEN_CREATE` makes a new, empty database. If the file isn't valid, the open fails and `bad_line` says where. An open that waits, such as that of `/net/names/example.com`, ends with `ERROR_TIME_LIMIT`; the get calls then don't wait (Decisions, "Opening takes a time limit").
  - Reading a key that doesn't exist gives `ERROR_NOT_FOUND` and leaves the variable as it was, so it can hold the default. Setting a key creates it, and may change its type.
  - `db_get_decimal` also reads a whole number; `db_get_int` refuses a decimal.
  - A text is copied to the program's memory; one that doesn't fit is an error, and `needed` says its size.
  - Closing saves what changed. It always closes; an error means that the save failed.
- **Changing several keys at once** (Andre, 2026-12-27; Decisions, "A flush is a commit"): one at a time, then `res_flush`, which gives them all to the module that owns the database and says whether it took them, or refused. There is no `db_update`.
- **Who sees a change** (Andre, 2026-12-27; Decisions, "Changes are seen by others after the flush"): before the flush, only who reads through the same open database; after it, everyone. If two flushes change the same key, the last wins; different keys are both kept. Two threads that share one open database share its changes, so each opens its own.
- **Creating a folder, link, stream or block in memory** (Andre, 2026-12-27; Decisions, "Things in a folder are created as objects"): `db_set_empty(folder, "music", DB_OBJECT)`, then its keys, such as `music/type = "link"` and `music/to = "/sd2/music"`, then `res_flush`. The owner of the folder reads `type`, and creates it or refuses; a name that exists is `ERROR_FILE_EXISTS` there, while an ordinary database replaces the value. Files are created by opening them.
- **Renaming and moving** (Andre, 2026-12-27; Decisions, "`db_move` renames and moves"):

```c
Error db_move(Database *from, const char *key, Database *to, const char *new_key, bool replace);
```

  - Renaming is moving to a new name in the same database. Without `replace`, a name that exists is an error; with it, the moved one takes its place. Either way in one step.
  - It happens at the flush of `from`, for both sides, and an error comes from there (Decisions, "A move happens at the flush of the database it leaves"). `to` needs no flush, and may be closed before. Between two files, the one that receives is saved first.
  - Between two devices it is "not supported": `file_move` does that (`copy.md`).
- **Streams and blocks** (Andre, 2026-12-27; what each does: "Streams", "Blocks" and, in Decisions, "The small choices of streams and blocks"):

```c
Error stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms);
Error stream_close(Stream *stream);
Error stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms);
Error stream_read_from(Stream *stream, void *to, size_t size, size_t *got, char *sender, size_t sender_size, uint32_t limit_ms);
Error stream_write(Stream *stream, const void *from, size_t size, size_t *written, uint32_t limit_ms);
Error stream_move(Stream *stream, int64_t distance, MoveFrom from, uint64_t *position);

Error block_open(const char *path, unsigned how, Block **block);
Error block_close(Block *block);
Error block_read(Block *block, uint64_t position, void *to, size_t size, size_t *got);
Error block_write(Block *block, uint64_t position, const void *from, size_t size, size_t *written);
Error block_size(Block *block, uint64_t *size);
Error block_resize(Block *block, uint64_t size);
Error block_map(Block *block, void **memory);
```

  `how` is made of `OPEN_READ`, `OPEN_WRITE`, `OPEN_CREATE`, `OPEN_NEW`, `OPEN_EMPTY` and `OPEN_END`. `block_write` takes `AT_END` as a position.
- **Waiting** for several streams (Andre, 2026-12-27; without changes in databases since 2026-12-28):

```c
typedef struct {
    Handle *handle;        /* HANDLE(x): a Stream */
    WaitFor wanted;        /* WAIT_READ or WAIT_WRITE */
    bool ready;            /* filled in */
} Wait;

Error res_wait(Wait *waits, int count, uint32_t limit_ms);
```

- **Hearing of changes in a database** (Andre, 2026-12-28; Decisions, "Programs subscribe to changes"):

```c
Error db_subscribe(Database *db, const char *key, Stream **changes);   /* this key and all inside it; "" = everything */
```

  - The stream holds one message at most, "something changed", also if there were several changes. The program subscribes first and reads the values after, so it misses nothing. It closes the stream to end the subscription.
- **Saving now**, for any resource (Andre, 2026-12-27; Decisions, "Only `res_flush` gives the bad line of a save"):

```c
Error res_flush(Handle *handle, int *bad_line);    /* bad_line can be NULL */
```

  - Text that isn't valid, saved over an open database, gives `ERROR_BAD_TEXT` and its line. Closing refuses it too, without the line.
- **Locking** (Andre, 2026-12-27), by a thread, for any resource:

```c
Error res_lock(Handle *handle, uint32_t limit_ms, bool *last_holder_died);
Error res_unlock(Handle *handle);
```

- **What is open** (Andre, 2026-12-28; Decisions, "What is open can be described, and gives a block"): `res_info` and `block_from_stream`, as in `.claude/plans/process-info.md`.

## Decisions

- **2026-12-28, `opened` says if an open has finished (7.15).** (Andre.) An optional callback of a resource. The resolver calls it after `open`; at "not yet" the program sleeps, and it is called again at each `resolver_ready`. At an error, or when the time limit of `stream_open` or `db_open` passes, the resolver closes the resource, and the module gives up. Why: modules never wait, and this repeats what reading and writing do; those that open at once leave it out. `data` of an entry in `/net/tcp/connections` leaves it out too, so opening it never waits. The cost: one more callback. Rejected: `open` itself answering "not yet" and being called again, when `net` would have to recognize the connection that it had already started.
- **2026-12-30, `opened`, as built (7.15.1).** A wrong type is an error before waiting. Why: a connection opened as a database would otherwise connect first, only to fail.
Those about what programs see are in DECISIONS, marked (7.5).

- **2026-12-27, The small choices (7.5).** (Claude's picks, Andre agreed.) Everything above without a reference. `block_open_as` goes away: the name of a file decides its format. 
- **2026-12-27, A save follows a renamed file (7.5).** (Andre.) `game.toml` renamed to `old.toml` while a program has it as a database is saved as `old.toml`; renamed to `game.json`, the next save writes JSON. Why: open files already behave so, and every rename passes through `view`, as a change of a key in a folder. The cost: `view` updates its open databases on every rename, of the folders above too. Rejected: saving to the old name, which would bring the file back; refusing the rename.
- **2026-12-27, Only streams have a position (7.5.2).** (Andre.) A file open as a stream has the position that is shared with the programs it is handed to; one open as a block has none, and each call says where. Why: `cat` uses the same loop for a file, a pipe or a connection, and threads that read parts of a block have nothing to share. The cost: a program that wants both opens the file twice, and POSIX's `lseek` needs a call that moves the position of a stream, an error on a pipe. Rejected: blocks with a position too, as in POSIX (two ways to read a block).
- **2026-12-27, Three ways to write a file as a stream (7.5.2).** (Andre.) The program says when opening whether to empty the file, to write at the end, or, with neither, to write from the start and keep the rest. Why: they are the three of POSIX, and the shell's `>` and `>>` work with any path. The cost: a program that forgets `OPEN_EMPTY` can leave the end of the old file after the new text. Rejected: `OPEN_WRITE` alone empties, with a flag to keep (forgetting it loses the whole file).
- **2026-12-27, The end of a stream is a result of its own (7.5.2).** (Andre.) `stream_read` returns `ERROR_STREAM_END` at the end of a file, or of a pipe whose last writer closed it. Why: it can't be mistaken for an empty message, which UDP allows, and a loop has one condition. The cost: something normal comes as an `Error`, and the POSIX library turns it into 0. Rejected: `OK` with 0 bytes, as in POSIX.
- **2026-12-27, A write to a stream is one piece (7.5.2).** (Andre.) Of any size, also bigger than the queue. Why: the program needs no loop to send the rest, and what two threads write never mixes. The cost: a short write can wait long behind a big one with a slow reader. Rejected: as in POSIX, only short writes kept whole, and a long one that takes a part and returns `OK`.
- **2026-12-27, Opening can create a file (7.5.2).** (Andre.) `stream_open` and `block_open`, with `OPEN_CREATE` or `OPEN_NEW`. Why: saving a file is one line instead of four, and nobody can remove it between the two steps; a file needs nothing but its name, while a stream or a link needs more. The cost: two ways to create a file, since adding it to the folder still works. Changes "A resource is created in its parent, then opened" for files only. Rejected: a helper in the C library that does both steps (the gap stays).
- **2026-12-27, A mapping lasts until the block is closed (7.5.2).** (Andre.) Why: one thing to remember, and one part of a program can't take the memory from another without closing the block itself. The kernel doesn't see the uses of the pointer, so a program must be done with it in all its threads before closing. In the POSIX library `mmap` opens a block of its own and `munmap` closes it. The cost: to free the memory of a mapped file, a program closes it and opens it again. Rejected: `block_unmap`, with the maps counted.
- **2026-12-27, The small choices of streams and blocks (7.5.2).** (Claude's picks, Andre agreed.)
  - `stream_move` moves the position of a file, from `FROM_START`, `FROM_HERE` or `FROM_END`, and says where it is; on anything else it is an error.
  - `stream_read` waits for the first byte or message, not for `size` bytes.
  - A message too long for the reader: `ERROR_STREAM_MESSAGE_TOO_LONG`, `got` has its length, and it stays in the stream.
  - Time limits are in milliseconds, 0 or `FOREVER`; the error is `ERROR_TIME_LIMIT`. The block calls have none.
  - `block_read` past the end is `OK` with fewer bytes, or 0. `block_write` past the end makes the block bigger, with zeros in the gap; an error if it is mapped.
  - Closing always closes, even if the save fails, and says so. To try again, a program calls `res_flush` before closing.
  - `got`, `written` and `position` can be `NULL`.
  - The entry that creates a stream: `type = "stream"`, `readers` (`"one"` or `"everyone"`), `pipe`, `message` (the largest, 0 for plain bytes), `queue`, `keep` (new readers of an "everyone" stream start with the messages still kept). Only `type` is required. For a block in memory: `type = "block"` and `size`.
- **2026-12-27, Going through a database gives the values (7.5.1).** (Andre.) `db_keys_next` gives each value with its name, and `db_keys_enter` goes into a list or object just given. Why: a loop over an array needs no position made as text and no search from the top for each item. Jumping to one item still uses a path, `scores/17`, and a list is kept as a table, so any item is found as fast as the first. Still one kernel call per item: many numbers belong in a block. Replaces the list of wanted keys in `db_keys_next`. Rejected, unless measured to be needed: calls that take the position as a number (twice as many calls).
- **2026-12-27, `db_set_empty` and `db_remove` (7.5.1).** (Andre.) Why: without the first no program can write `[]` or `{}`, and lists and objects are always created on purpose, so `a/0` is never guessed to be one or the other; without the second a key can't be taken out, since TOML has no `null`. The cost: a call for each new level of a nested value.
- **2026-12-27, Programs read and change comments (7.5.1).** (Andre.) With two calls, by the key the comment explains. Why: a comment is a property of its key, and a program that doesn't care never meets one. The cost: a TOML file renamed to `.json` loses its comments at the next save. Rejected: no calls, with comments only for who edits the text.
- **2026-12-27, Things in a folder are created as objects (7.5.1).** (Andre.) With the ordinary calls, then a flush. Why: a folder is a database, and nobody sees a link without its target before the flush. The cost: long to write, and a misspelled key is noticed only when the program runs; the C library can have helpers such as `create_link`, unknown to the kernel. Rejected: `db_add`, a call only for this.
- **2026-12-27, A flush is a commit (7.5.1).** (Andre.) In a database of a module, changes are made one value at a time, and the module gets them all, and accepts or refuses, at `res_flush` (or at the close). Why: keys that only make sense together, such as the width and height of the screen, need no call of their own, and it works like a file, where the flush is what saves. The cost: nothing happens until the flush, and an error comes from it, not from the call that set the value. Replaces `db_update`, agreed earlier the same day. Rejected: each change going to the module at once (Claude's pick).
- **2026-12-27, `db_move` renames and moves (7.5.1).** (Andre.) One call, with `replace`. Why: one behaviour to write and test, and it is POSIX's `rename`; checking and moving are one step, so a file another thread has just created is never overwritten by accident. The cost: a plain rename names the folder twice. Rejected: `db_rename` beside it.
- **2026-12-27, The program keeps the last change it saw (7.5.1).** (Andre. Replaced on 2026-12-28: "Programs subscribe to changes".) In `Wait`, as a number the kernel updates. Why: a change between reading and waiting isn't missed, and one thread's wait doesn't hide it from another. The cost: a counter in the kernel, and a wake now and then for a change elsewhere in the database. Rejected: the open database remembers it (two threads that share it take changes from each other).
- **2026-12-27, Only `res_flush` gives the bad line of a save (7.5.1).** (Andre.) Why: a program that wants to fix the text and try again saves before closing anyway, since closing always closes; the close calls stay simple. The cost: every other `res_flush` passes a `NULL`. Rejected: `bad_line` in `stream_close` and `block_close` too.
- **2026-12-27, Changes are seen by others after the flush (7.5.1).** (Andre.) In every database: files, modules, folders, `/shared`. Why: one rule; nobody sees or saves another's half-made change, and those of a program that crashes simply disappear. The cost: a list of changes for each open database until its flush, and programs that share data through a database must flush. Rejected: files showing each change at once, as decided on 2026-12-22, and modules only at the flush (two rules).
- **2026-12-27, One `change` callback for each table (7.5.1).** (Andre. Since 2026-12-28 it is `update`, one for each resource: "A database has `list`, `get` and `update`".) It gets all the changes of a flush. Why: one flush, one call, one answer. The cost: the module looks for its keys in a list. Rejected: a `set` callback in each row, which could accept one key and refuse the next.
- **2026-12-27, A move happens at the flush of the database it leaves (7.5.1).** (Andre.) Why: one rule for every change, and one flush does both sides, so the value is never left out of both; after a power cut between two files it may be in both. The cost: the program must remember which of the two to flush. Rejected: `db_move` acting at once (the only change that couldn't wait, and unclear for a key with changes not flushed).
- **2026-12-27, The small choices of the database calls (7.5.1).** (Claude's picks, Andre agreed.)
  - `DbValue`, `DbType` and `DB_INT`..., since `Value` is taken by `kernel/value.h`.
  - `ERROR_WRONG_TYPE` for a get of another type, `ERROR_KEYS_END` after the last value of a listing, `ERROR_BAD_TEXT` for invalid TOML or JSON.
  - An empty key is `~2` in a path, beside `~0` for `~` and `~1` for `/`. A text with a zero character makes the file refused, with its line.
  - No call for the length of a list: a program counts the items.
  - A listing shows the database as whoever opened it sees it, with their changes not flushed yet.
  - Removing a folder that isn't empty is refused at the flush, with `ERROR_FILE_NOT_EMPTY`; in a file, an object goes with all that is inside it.
  - Each `DbChange` says whether the key is set, removed or moved.
  - A lock belongs to the thread that took it, so two threads with the same open resource also keep each other out.
  - To read a value and then change it, or to use positions of a shared list, the lock covers the flush too.
- **2026-12-27, Opening takes a time limit (7.5.1, 7.5.2).** (Andre.) `db_open` and `stream_open` have `limit_ms`. Why: every call that can wait takes one (DECISIONS): opening `/net/names/example.com` asks the network, and opening `/net/tcp/example.com:80` connects. The lookup is done by the open, so the calls that read values have no limit. The cost: one more parameter in every open. `block_open` has none, since files and memory don't wait. Rejected: a limit chosen by the module (Claude's pick).
- **2026-12-27, A flush waits for a long move, and a job shows it (7.5.1).** (Andre. Replaced on 2026-12-28: `copy.md` "`file_move` moves files, wherever they are".) `res_flush` returns when the file is on the other card. Meanwhile `/proc/12/jobs/1` has its progress, for another thread or any other program; removing that entry cancels, the flush returns an error, and the original stays. Why: a simple program needs nothing special, and no call gets a parameter. The cost: a program that must stay responsive flushes in a thread of its own. Replaces, for moves, the option of "Copies and moves can run as jobs" that returns at once with a number. Rejected: that option as a flag of `res_flush` (it would return before the changes are done).
- **2026-12-27, The interface of `resolver`, and what it needs of `view` (7.4).** (Andre approved each call.)
  - `resolver_add(path, row)`, `resolver_remove(path)` for the modules; `resolver_find(path, &found)` for `process`, `pc-link` and kshell. A mistake in `resolver_add` is a kernel crash, so it returns nothing.
  - What is registered stays in memory for ever. Why: a card can be pulled out just after its path was found, and nobody then uses freed memory. The cost: what comes and goes, such as programs, is inside a folder with `find`, not registered one by one.
  - Links are always followed, also as the last name. Why: removing or renaming a link is done in the folder that has it.
  - The answer is in memory of the caller, about 1 KB, and no lock is held while a module or a card is asked. Why: threads; a slow card doesn't stop the others. Rejected: asking for that memory on each call, which is slower and can fail.
  - `find`, the callback of a folder that changes, gets the folder's number and one name. A link is a row of type `ROW_LINK`, with its target in `found->inside`.
- **2026-12-27, The small choices (7.4).** (Claude's picks, Andre agreed.)
  - The rows are called `Row`, not `Key`: kshell has `KEY_ENTER` and the others for the keyboard.
  - `fs.h` gets `fs_name` (gone since 7.24: fs uses names everywhere). Why: `volume_info` also gives the name, but may first count the free space of the card, and `/sd` would appear late.
  - `show resolver` shows each path with the type of what is there, not with its module: `resolver_add` doesn't receive it, and the path nearly always tells.
  - An action, `do resolver find PATH`. Why: until `process` exists nothing else can try the resolver from outside.
  - A path that doesn't begin with `/` is "bad name": the current folder belongs to the POSIX library.
  - At most 64 registered paths; about 20 are planned.
  - A path that leads to a value, such as `/dev/keyboard/settings/repeat_ms`, is found as anything else, and opening it is refused by who opens.
  - `/` and `/dev` can't be listed until 7.5.1, which defines the callback that lists.

- **2026-12-28, Choices made while building it (7.4).** (Claude's.)
  - A path registered where a folder of the resolver was left hides that folder. Why: the folders stay for ever, so the alternative was a crash for a path that is free.
  - At most 64 folders of its own, as with the paths.
  - A path is too long as soon as it passes 1,023 bytes while it is cleaned, also if a later `..` would shorten it. Why: one buffer, and the same rule for the path given and for one that a link makes.
  - A link in a table, and a `find` that says `OK` and gives nothing, crash the kernel with the path. Why: both are mistakes of a module.
  - The action `find` doesn't show an item that is 0, nor the numbers of the resolver's own folders.

- **2026-12-28, `open` gives a pointer (7.4, 7.5).** (Andre.) The other callbacks get it back. Why: the path is understood once, in one function, and a file isn't searched on the card again at each read. What it points to must stay valid until the module's `close`, also if the thing itself is gone, such as a program that ended: the callbacks then answer with an error. Replaces "A callback is told which item by a number, never a pointer" (DECISIONS "A module registers a table of its keys, with callbacks"), from when modules weren't told of opens and closes. Rejected: a number chosen by the module (Claude's pick); the path in every call.

- **2026-12-28, Each resource has its own callbacks (7.4, 7.5).** (Andre: a path is a resource, and what is open already points to it.) Why: no number or name to say which one, and each function knows only its own resource. The cost: a struct for each resource. Rejected: one set of callbacks for the whole module, which looks at each call for the resource it is about (Claude's first proposal).

- **2026-12-28, A database has `list`, `get` and `update` (7.4, 7.5).** (Andre; he chose the name `update`, which replaces `change`.) Why: a module writes three functions, and the resolver makes the rest from them. The cost: values read one after the other can be from slightly different moments, and without a table of rows only the module knows which keys are read-only and of what type, so that error comes from the flush, not from the call that sets the value. Rejected: one function that gives all the values at once (reading one key would work out all of them).

- **2026-12-28, Modules never wait (7.4, 7.5).** (Andre.) The resolver does the sleeping, for every stream. Why: time limits, `res_wait` on several resources and a program stopped while it waits are written once. The cost: a module that forgets `resolver_ready` leaves programs asleep until their time limit. Rejected: a `read` that waits inside the module, with a time limit (no good way to wait for two modules at once).

- **2026-12-28, The resolver makes threads take turns (7.4, 7.5).** (Andre.) The second thread that writes to a resource waits until the first one's piece is all in; the same for two reads and two flushes. Why: "A write to a stream is one piece" needs it, and it is written once, so a new module can't forget it. The cost: a slow write holds up the others on that resource, each until its time limit. Rejected: each module doing it.

- **2026-12-28, A module keeps its own events (7.4, 7.5).** (Andre.) Why: only the module knows what to do when there are too many: drop the oldest, refuse, join two mouse movements into one; and the memory of the resolver can't grow because of a module. It also leaves one kind of stream. The cost: a few more lines in each module with events. Replaces, in DECISIONS "Whoever owns the data answers for it", the events kept in `view`. Rejected: `resolver_send`, with a queue of fixed size in the resolver (Claude's pick).

- **2026-12-28, The resolver keeps the position of each reader (7.4, 7.5).** (Andre.) Why: in `/dev/log` every reader gets every line, and in a file each program is at its own place; the resolver already knows who has the stream open, so it is written once, and `resolver_ready` is called once for all the readers. The cost: a parameter that many modules ignore. Rejected: the module keeps a list of its readers, or gives each one a resource of its own.

- **2026-12-28, A file is a block, and the resolver makes the rest (7.4, 7.5).** (Andre.) Why: whoever can read and write any part of a file has all that a stream and a database need, so fs, `ramdisk` and `rom` know nothing of those, and TOML and JSON are in one place. The functions of `kernel/volume.h` are already almost these. The cost: none of the three can do a stream faster in its own way. Rejected: stream callbacks for files too, the same code three times.

- **2026-12-28, No volumes: each card is an instance of fs (7.1-7.4).** (Andre.) `Volume`, the interface of all file systems, goes away, and a card registers with the resolver like any device. Why: a volume was the same idea as the resolver, a list of functions that each module fills in, so there were two languages for one job. The cost: fs, `ramdisk`, `rom`, the emulator's PC folder and their tests, all built, change. Replaces "The interface of all file systems is `Volume`" (`fs.md`). Rejected: a module `files` between the resolver and the three (Claude's first pick); one shared list of callbacks above the volumes (his second).

- **2026-12-28, `list` gives the details too (7.4, 7.5).** (Andre.) Why: on a FAT card the name, size and date of a file are together, so one pass gives everything; asking for each file would search the folder again each time, and `ls -l` or a file manager would be very slow in a big folder. The cost: a parameter that settings don't use, and about 1 MB while a folder of 10,000 files is listed (estimated). Replaces, in DECISIONS "A module registers a table of its keys, with callbacks", the listing of files one name at a time. Rejected: only names.

- **2026-12-28, Programs subscribe to changes (7.4, 7.5.1).** (Andre asked for a subscription; the stream is Claude's proposal, which he agreed to.) `db_subscribe` gives a stream, which holds one message at most: "something changed". Why: a program waits only for streams, so `res_wait` needs no kind of wait for changes, no key and no number of the last change seen; a change before the program looks isn't lost, since the message stays there; and several quick changes wake it once. The cost: a call that a module can forget. Replaces `WAIT_CHANGE` and "The program keeps the last change it saw". Rejected: programs polling (Claude's pick just before); a function of the program that the kernel calls, as Unix's signals (it would run while the program is in the middle of something else).

- **2026-12-28, `resolver_mount` puts the files of a device beside `/dev` (7.4).** (Andre: `/sd` is the mountpoint of `/dev/sd`; the call is Claude's proposal, which he agreed to.) The path is the device's, without `/dev`. Why: the files of a card always have its number, and a new kind of storage needs no change in the resolver. The cost: a function only for what has files. Rejected: a module asking for a number (Claude's proposal; a module doesn't know its own path).

- **2026-12-28, Only `open` is registered (7.4).** (Andre.) Why: each resource brings its own functions, so saying which resource is at a path is all that is left for the module. The cost: a second function that isn't about a resource would change `resolver_add` for all. Rejected: a struct of callbacks with a single member.

- **2026-12-28, `resolver_remove` waits until nobody uses the device (7.4).** (Andre.) Why: a module can free its memory right after, with no state of "half gone". It is short because modules never wait. The cost: a module that calls it holding a lock that its callbacks take freezes. Rejected: returning at once and telling the module later.

- **2026-12-28, The small choices of the new design (7.4, 7.5).** (Claude's picks, Andre agreed.) In "How a module gives what it has": from "For whoever writes a module" to "Around it".

- **2026-12-28, `DbChange` (7.4, 7.5.1).** (Andre.) One struct for the three kinds of change. Why: the list keeps the order in which the program made them, and no module deals with a folder that isn't its own. The cost: three fields only for moves. Rejected: a list for each kind.

- **2026-12-28, A module replaces the contents of a file (7.5.1).** (Andre.) A file has a function `replace`, which gives it all its new contents or changes nothing, also in a power cut. The resolver uses it to save a database. Why: the file stays the same `Resource`, with its name and marks, so nothing has to be opened again nor followed; and FAT needs no second file: the new contents go to free space, one write of the file's entry leads to them, and the old space is then freed. A cut leaves at most lost space, as elsewhere in fs. The cost: one more function in fs, the FAT code, the PC folder and `ramdisk`; on exFAT, an entry that takes two sectors keeps the risk that it has today. Replaces the second file beside the old one, moved over it. Rejected: that, done by the resolver with the functions that exist (the move leaves another `Resource`, while others have the old one open, and a cut leaves a file behind).

- **2026-12-28, The plan of the databases (7.5.1).** (Claude's picks, Andre agreed.)
  - Our own code for JSON and TOML. Why: the usual libraries lose the comments, and cJSON turns big whole numbers into decimals.
  - A file has a function `name`, its name now. Why: after a rename the format may be another.
  - Of what isn't flushed, the resolver keeps a copy of only the first-level keys that were changed. Why: creating a link in a folder of 10,000 files doesn't copy the folder.
  - A refused flush keeps the changes, and setting the same key again replaces the earlier value. `db_undo` forgets them all. Why: a full card or a wrong value can be put right without doing all again.
  - `db_abandon`, only for the kernel, closes without saving, for a program that crashed.
  - Comments are only in files, through an optional function `get_comment` and the change `DB_COMMENT`, which no module gets unless it has that function. `settings` (7.10) may want it.
  - An empty file is an empty database, in both formats.
  - TOML 1.0. In each part the simple values are written before the parts inside it, since TOML can't do otherwise; the rest keeps its order. Tests compare with Python's `json` and `tomllib`.
  - Moving files between two devices is "not supported" by `db_move`.
  - An action of the resolver, `do resolver get PATH KEY`. Why: no program can try the calls before `process`.
  - What needs streams became 7.5.3.

- **2026-12-28, Emptying a file opened as a database is one change (7.5.1.6).** (Claude's pick.) `OPEN_EMPTY` begins with "the root becomes an empty object without comments", not with a removal of each first-level key as planned. Why: it needs nothing of the old text, which may not be valid; it doesn't matter who reads the file before the flush; and a removal fails if somebody else already removed that key. The cost: OPEN_QUESTIONS "`OPEN_EMPTY` of a database". `db_undo` takes it back too, and then a file that isn't valid says so at each call.

- **2026-12-28, A file that became JSON keeps its comments in memory (7.5.1.6).** (Claude's pick.) They aren't visible nor saved, and come back if it gets a TOML name while still open. Why: nothing is lost by a rename that is undone.

- **2026-12-28, `stream_read_from` says who sent a message (7.5.2).** (Andre.) A second call, which also gives the sender as text: `"12"` for a program, `"10.0.0.5:53"` in UDP. Why: nearly every read is of something without a sender, so `stream_read` stays short; one text serves programs and the network; POSIX has `read` and `recvfrom` in the same way. The cost: one more call, and a program that wants the number converts it. Rejected: more parameters in `stream_read`.

- **2026-12-28, The plan of streams and blocks (7.5.2).** (Claude's picks, Andre agreed, except where it says otherwise.)
  - A pipe opened with `OPEN_WRITE` can only be written. Why: `OPEN_WRITE` also reads elsewhere, and the writer would count as a reader and never learn that the real one is gone.
  - A pipe ends, or says that nobody reads, only after it had a first writer or reader. Why: otherwise whichever program starts first gets an error.
  - Only messages have a sender. Why: one read of plain bytes can mix several writers.
  - A message over the stream's maximum, or a maximum over the queue, is a bad request.
  - A module's `read` gets a place for the sender, 64 bytes. For UDP.
  - The time limit of a slow open: "`opened` says if an open has finished". Answering a UDP sender: `net.md` "What concerns only the network is in the tree, not in calls".
  - A mapped file is read into memory once, and written back at a flush and when the last program that mapped it closes it, also after a crash. Why: unlike a database, there is no half-made change to throw away. It must leave 2 MB free, and can't change size meanwhile.
  - Closing a stream ends the calls that wait on it, with `ERROR_GONE`.
  - `res_lock` goes to `process` (7.8), which knows who holds what; `res_wait` and `res_flush` are built there over `stream_wait` and the flush of each type.
  - An action, `do resolver read PATH`. Why: no program can try the calls before `process`.
  - Not in what Andre saw, chosen while writing the plan: a module's `read` or `write` with NULL instead of memory only says whether it could, and takes nothing. Why: `res_wait` must ask without taking a message.
  - The same: a save of a mapped file writes only the pieces that differ. Why: the kernel can't see writes through a pointer, and an unchanged file should keep its date.

- **2026-12-28, A saved text is compared with the text that was opened (7.5.3).** (Andre.) When the text of an open database is saved, the kernel changes only the keys that differ from the text as it was when it was opened. Why: a value that changes by itself, such as `time` in `/dev/clock`, isn't put back to what it was, and what others changed meanwhile stays. The cost: a copy of the original while the text is open for writing, and a program must keep it open from reading to saving, as our editor (4.3) will. One that closes it and opens it again to save, such as vi, is compared with the text of the second open, so it does put those values back. Rejected: comparing with the database as it is at the save.

- **2026-12-28, A folder tells of new files, and of sizes at the close (7.5.3).** (Andre.) fs and `ramdisk` call `resolver_changed` when an open creates a file, and when a file that was written or emptied is closed. Why: a file manager can trust the notice, and a long recording doesn't wake it at each write. The cost: a little code in both. Rejected: only what goes through the folder (new files would be missed); no subscribing to folders.

- **2026-12-28, The plan of databases with streams (7.5.3).** (Claude's picks, Andre agreed.)
  - Who flushed a change hears of it too. Why: telling them apart needs more state, and reading again does no harm.
  - A key that doesn't exist can be subscribed to.
  - A folder tells only of what is directly in it. What the PC changes in the emulator's folder isn't noticed.
  - A subscription goes on after `db_close`, until its stream is closed.
  - Who opens the text of a database to write gets a draft of their own, seen by others after the save, and thrown away after a crash. Why: the same rule as for the changes of a database.
  - If nobody changed the database since the text was opened, a file gets the text exactly as it was written. Otherwise only the edits are applied, and the layout is made again. Why: an edit by hand keeps its blank lines. Refines DECISIONS "When database changes are saved", where the changes were always made one by one.
  - The same key changed by the text and by another program: the last save wins.
  - The text of a module's database is that of the moment of the open. A folder can't be opened as text.
  - A mapped file can't be opened as a database, nor the reverse: "file open". Why: the two would share memory while the text changes size.

- **2026-12-28, Small choices while building the databases in memory (7.5.1.1).** (Claude's.)
  - In an object, a moved or renamed value goes at the end, or takes the place of the one it replaces. Why: a new key goes at the end too, so there is one rule.
  - The UTF-8 code of kshell moved to `kernel/utilities/utf8.h`. Why: `ramdisk` had its own check, and JSON needs both directions.
  - A folder answers `DB_COMMENT` with "not supported". Why: its code took any action it didn't know for a move.
  - `list` works on a copy of the names. Why: `names_add` is the caller's and may be slow, so no lock is held meanwhile.
  - Decimals: the Nano's C library is exact in both directions (tested with the hard cases), so we have no code of our own for them. The smallest ones, below 2.2e-308, may be written with other digits than on the PC.

- **2026-12-28, Small choices while building TOML (7.5.1.2).** (Claude's.)
  - The comment of a list written as `[[a]]` goes to its first item. Why: the list has no line of its own, and otherwise the comment would be lost.
  - A list in one line stays in one line, also with a long text in it, which gets `\n`. Why: the plan's two rules meet there, and one line is the simpler result.
  - Control characters that have a short form, such as `\t`, are written in it, and the others as `\u`. Why: it is easier to read, and JSON does the same with the same code.
  - The year 0 is accepted in dates. Why: RFC 3339 has it; Python's library refuses it, so `database-text.py` checks such a date with the year 2000.
  - Once a dotted key has used a table that only the way to a header had made, no header can define it. Why: the specification isn't clear, and Python's `tomllib` does the same.
  - How each table was defined is in a table of hashes of the reader. Why: a `Node` stays small, and this matters only during the reading.

- **2026-12-28, Small choices while building the database calls (7.5.1.3).** (Claude's.)
  - The values copied from a module are made with the changes that would create them, in one update with the change itself. Why: a call that fails leaves nothing behind, and nothing is recursive.
  - Copying them doesn't hold `updating`; what goes away in the middle is left out. Why: a call that only sets never waits for another's flush to a slow card.
  - `get` of `""` may answer `ERROR_NOT_FOUND` for an object. Why: a module with fixed keys needs no case for it.
  - A folder with only `list`, such as `/` and `/dev`, answers the get calls from the details of `list`.
  - The key `""` of a folder can't be changed, an error of the call. Why: a folder is changed in the one that it is in.
  - An item added with `-` isn't replaced by setting its position; if the module refuses it, only `db_undo` takes it back. Why: another flush may have moved the positions.
  - After the device went away, `db_flush` is `ERROR_GONE` also without changes.

- **2026-12-28, Small choices while building the streams (7.5.2.1).** (Claude's.)
  - Turns are given in order of arrival. Why: a thread that writes all the time would take the turn again before the others wake.
  - The end of a turn wakes only those that were refused it. Why: if it woke all that wait for the resource, two readers with nothing to read would wake each other for ever.
  - Waiters are marked as woken, under one lock with the turns, instead of counting the calls to `resolver_ready`.
  - With limit 0 the error is `ERROR_TIME_LIMIT`; `ERROR_NOTHING_NOW` comes only from modules. Another thread that is looking at that moment counts as nothing there.
  - A wake after the limit gives one last try. Why: wakes that bring nothing would otherwise go beyond the limit.
  - `stream_wait`: a device that went away makes its stream ready, and the read says why; a stream closed meanwhile ends the whole call with `ERROR_GONE`. Why: nobody may use a closed stream to learn it.
  - `stream_wait` with count 0 ends with `ERROR_TIME_LIMIT`.
  - `do resolver read` with nothing there answers "nothing now", without an error.

- **2026-12-28, Small choices while building files as streams and blocks (7.5.2.2).** (Claude's.)
  - `UINT64_MAX` is no position of a stream: moving there is refused, and so is a write that would reach it. Why: it is `AT_END`.
  - Reading 0 bytes at the end of a file is `OK`. Why: nothing was asked, so it doesn't say that the file ended.
  - `stream_move` always asks the module for the size, also from the start. Why: it then says `ERROR_GONE` like every other call.
  - Closing a file's stream, or a block, waits for the calls in progress and doesn't end them. Why: they never wait for an event.
  - A `write_at` that says `OK` without taking all is a kernel crash, as for `write`. Why: a file always has room or an error to give.
  - `stream_flush` works on any stream, and is `OK` if the module has no `flush`. Why: whoever writes needn't know what is at the path.

- **2026-12-28, Small choices while building streams in memory (7.5.2.3).** (Claude's.)
  - Who opened a pipe to write gets a position that no reader has. Why: the stream itself then refuses its read, and `stream.c` needs no case for it.
  - A write of 0 plain bytes is `OK` also in a full queue, or in a pipe that nobody reads any more. Why: nothing was asked.
  - `stream_wait` says that there is room when the largest message fits from the longest sender. Why: it doesn't know who will send.
  - A sender of `SENDER_SIZE` characters or more is an error, not cut. Why: two senders could look the same.
  - When the device goes away, all who had a pipe open count as gone at its close. Why: they can't leave one by one, since no function of the resource may run any more.
  - One resource belongs to one `Place`. Why: its close means that nobody has it open.

- **2026-12-28, Small choices while building the listings and moves (7.5.1.4).** (Claude's.)
  - `db_keys_next` leaves `text` and `text_size` as they were, except when something doesn't fit; the type then says what: `DB_TEXT` the text, `DB_NULL` the name. Why: one `DbValue` serves for a whole loop.
  - A listing that reached its end stays there, also if the list grows. Why: a loop must end.
  - In a folder, a new name that exists is an error of the flush, never of `db_move`. Why: on a card `a.txt` and `A.txt` are one file, and only the module knows; changing only the capitals must work.
  - Between two databases, a position of a list that exists is a key that exists, replaced or refused; a move inside one database inserts. Why: the other database gets a `DB_SET`, which can't insert.
  - A final `-` becomes a position at the flush. Why: the changes for what is inside the value need a key, and each `-` is another item.
  - A moved value that replaces another in a second database also removes its comment. Why: the same as inside one database.
  - Each value for another database is an update of its own, so an earlier one stays if a later one is refused. Why: each move remembers by itself that it was sent.
  - A flush holds `updating` of all the resources that it touches, from the start to the end. Why: nobody then changes one of them between its two halves.

- **2026-12-28, Small choices while building the subscriptions (7.5.3.1).** (Claude's.)
  - Whether the later positions of a list changed is asked of the resource, after the update. Why: the change doesn't say what the key is in, and removing the name `1` from an object must not tell who subscribed to `10`. Without memory to ask, all are told: a message too many does no harm.
  - A new item at the position after the last one tells only its key and those above; one added with `-` tells all of the list. Why: its position isn't known.
  - The stream is opened to read, so a write is `ERROR_FILE_READ_ONLY`. Why: there is nobody to write to.
  - A key is checked without taking memory. Why: a module calls `resolver_changed` with its lock held, and a mistake there is a kernel crash.

- **2026-12-28, Small choices while building what folders tell (7.5.3.2).** (Claude's.)
  - `files.h` gives the id of the folder that an open file is in (`files_folder_id`), not its path. Why: the id is what is compared, since a folder may be written with other capitals, and it needs no memory.
  - Without memory for the key, or when the card can't tell the name or has one that can't be a key, all who subscribed to the folder are told. Why: a message too many does no harm, and a damaged card must not stop the kernel.
  - Each call to write, resize or replace counts, also one that failed or changed nothing. Why: the simplest, and the same in both modules.
  - The card is asked for the folder and the name only while some folder of it is open. Why: creating files costs nothing more when nobody listens. With a subscription, creating 1,000 files on a card in memory took about twice as long (on the PC).

- **2026-12-28, Small choices while building blocks in memory and mapping (7.5.2.4).** (Claude's.)
  - A mapped file has 4 KB more memory, where a save reads each piece. Why: a save must not fail for lack of memory, since a close can't be tried again.
  - A stream with `OPEN_END` opens on a mapped file, and its writes are refused. Why: opening it changes no size.
  - `OPEN_EMPTY` on a mapped file that is empty already is allowed. Why: its size doesn't change.
  - A file that ends before its size says can't be mapped ("damaged"). Why: zeros in place of the rest would be saved.
  - The last close of a mapped file whose device went away is `ERROR_GONE` only if somebody could have changed it. Why: otherwise nothing was lost.
  - A module with `map` needs `size` too. Why: the resolver has to know which writes would change the size.
  - A block in memory is one piece of exactly its size, copied at each change. Why: the simplest, and its creator knows the size.
  - To find out whether `OPEN_EMPTY` would empty a mapped file, the resolver first opens it to read. Why: only the module knows which resource a path is. Replaced in 7.5.3.4 by `resize`, below.

- **2026-12-28, Small choices while building databases as text (7.5.3.3).** (Claude's.)
  - An edit to a decimal that is infinite or not a number is refused at the save, for a module's database. Why: `db_set_decimal` refuses it too, so no module has to deal with one.
  - What was removed from an object or list comes before what was changed in it. Why: one rule for both, and the result is the same.
  - An empty comment is the same as none. Why: reading a comment can't tell them apart either.
  - A database with a null, or whose root isn't an object, can't be opened as text ("not supported"). Why: TOML can't have them.
  - The text is made while no update runs. Why: it has the values of one moment.
  - All that needs memory comes before the module's `update`. Why: an update can't be taken back.
  - After the device went away, the close is `ERROR_GONE` only if something was written. Why: as `db_close`.
  - `block_abandon` still saves a mapped file. Why: others share that memory.

- **2026-12-28, What is open can be described, and gives a block (7.5.4).** (Andre.) Found by comparing the calls with POSIX again (`posix.md` "Second check"). Two calls for programs, `res_info(handle, &info)` and `block_from_stream(stream, &block)`. Why: a program that inherits a stream, as `sort < list.txt` does, has no path, so it couldn't learn the size of the file, nor read it at any place, resize it or map it; and the folder no longer describes a file that was removed. The cost: two more calls, and a second way to open a block. Rejected: only opening by path, with ported programs changed where they need more.
  - The small choices (Claude's picks, Andre agreed): `info` has type, size, date, `executable`, `read_only`, `id` and `device`; what isn't a file or folder has only its type, and its size if there is one. `id` and `device` together say which file or folder it is, and are also keys of a folder's entry, but not in listings. Why: on a card, finding the `id` means opening each file. On a card a rename may change it.
  - `res_info` also gives the path with which the thing was opened. (Andre.) Why: a program that inherits a terminal finds its settings from it, for POSIX's `isatty` and `tcsetattr`. The cost: the kernel keeps the path of each thing that programs open, and after a rename it is the old one.
  - `block_from_stream` is only for files. Why: the text of a database has changes not saved that belong to the stream.

- **2026-12-29, Small choices while building a file as text and as a database at once (7.5.3.4).** (Claude's.)
  - Streams and blocks do `OPEN_EMPTY` with `resize`, and never pass it to a module. Why: a module's `open` would empty the file under a database or a mapping. The cost: a module with files must have `resize`.
  - Emptying a file that is empty already keeps its date, and a file created with `OPEN_EMPTY` is told to its folder at the close too. Why: that is what `resize` does in both modules, and a message too many does no harm.
  - Every stream and block that may write and has no draft is counted, of any type. Why: one rule for opening and closing; only files ask for the count.
  - A JSON text whose root has another type is saved only if nobody else saved since the open, and all subscribers are told. Why: no list of changes can do it, but the exact text can.
  - A `db_open` of a file that isn't valid makes it a database for a moment, so who opens it to write just then gets a draft, whose text must be valid. Why: it is rare, and avoiding it needs one more state.

- **2026-12-29, Small choices while building what describes something open (7.5.4).** (Claude's.)
  - `block_from_stream` of a stream with a text of its own, whose file was open as a database when it was opened to write, is `ERROR_FILE_OPEN`. Why: the changes in that text belong to the stream, and the block would be another text that could overwrite it. A stream that only reads such a file gives a block. The cost: 7.8.2.6 has one more error to tell programs.
  - `id` and `device` of a name with changes not flushed are `ERROR_NOT_FOUND` until the flush. Why: what isn't flushed is a copy of the values in the listing, which has neither. So are those of the names in `/` and `/dev`. Why: with 0, two of them would look like the same file.
  - Of a removed folder `/tmp` tells only the type and `device`, as a card. Why: programs see one rule.
- **2027-01-01, Small choices while building the links in `/` (7.35).** (Claude's.) Which ones, and why: `posix.md`.
  - They are a constant table in `places.c`, not registered by a module. Why: they take no memory, and can't go away.
  - `/` has a `get` of its own. Why: a listing doesn't tell where a link leads (`bin/to`).
  - `OPEN_NEW` at one of them is `ERROR_FILE_EXISTS`, also if its target is missing. Why: as the links in `/tmp` and on cards.
- **2027-01-01, One search for the values of one name, as built (8.3.2.1).** (Claude's.) Why it was wanted: `posix.md` "One search gives all the values of a name". Times: `reports/8.3.2.1.md`.
  - `folder_list_fields` passes the details on with `names_tell`, a second function of `Names`. Why: no module had to change. A module that lists its values by itself (the streams of `ipc`) tells nothing, and each value is asked for.
  - What isn't flushed is copied from the same list without `id` and `device`. Why: nobody can set them, and until the flush the name has none.

## Open design questions

None now.
