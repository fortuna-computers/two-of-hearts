# view

Streams, blocks and databases: the three ways to read and change what is there, in a file or in memory, and the TOML and JSON text of databases. Between `resolver` and the other modules (DECISIONS "One module for streams, blocks and databases"). Tasks 7.5a (databases) and 7.5b (streams and blocks). Built: only the rows and what registers the volumes (7.4). The calls were designed again on 2026-12-27.

**Since 2026-12-28 this module is part of `resolver`** (DECISIONS "`resolver` and `view` are one module"), whose new design is in progress in `resolver.md`. The calls of programs and their rules, below, stay; what is said of tables and rows is being replaced.

The choices without a reference are in "The small choices", below.

## Code map

| File | What it has |
|---|---|
| `kernel/view.h` | `Row`, how a module describes what it has, and `Found` |
| `kernel/view.c` | Registers `/tmp`, `/rom`, and the cards as fs mounts them |
| `test/kernel/view.c` | Those paths, with cards in memory that come and go |

What is built: `doc/internals/view.md`.

## Databases

**The requirements** (Andre, 2026-12-27):
1. A database supports what JSON and TOML support. What only TOML has, such as comments, is a special property of a key, and isn't visible in JSON. Dates and `null` stay as already decided (text; only in JSON files).
2. The calls: open and close the database, read the value of a key, set the value of a key, go through the values.

- **A file open as a database and as text at once**: the text is the database as last flushed (Decisions, "Changes are seen by others after the flush"). If the text saved isn't valid, the save fails with the line, and nothing changes (DECISIONS "Invalid text saved over an open database is refused").
- **A file being written as text can't be opened as a database**: an error, "being written"; if it is only being read, it opens (DECISIONS "A file being written as text can't be opened as a database").
- **Values inside values**: a key is a path with slashes, `players/1/name`, in every database, folders too (`song.mp3/size`) (DECISIONS "A key is a path with slashes").
- **Types**: one call per type to read and one to change, such as `db_get_int(db, "score", &score)`; another type there is an error, and a call tells the type of a value (DECISIONS "One call per type of value").
- **Waiting for a change**: on the whole database or on one key with all that is inside it, with `db_subscribe`; the program hears only that something changed, and reads again (DECISIONS "Waiting for a change in a database").
- **TOML or JSON**: a file whose name ends in `.json` is JSON, any other is TOML, on the card and for every program that opens it as text (DECISIONS "The name of a file says if it is TOML or JSON"). A database that isn't a file, such as `/proc/12/info`, is TOML too (DECISIONS "A database that isn't a file is TOML when opened as text"). All of TOML is accepted; its dates are read as text (DECISIONS "All of TOML, with dates read as text"). `null` exists only in JSON files; storing one anywhere else is an error (DECISIONS "`null` exists only in JSON files").
- **Comments**: a property of the key they explain, written as ordinary `#` lines in TOML and not visible in JSON (requirement 1, above). `db_get_comment` and `db_set_comment` read and change it ("The calls of programs").
- **A program that crashes**: its changes that weren't flushed disappear (DECISIONS "A crash doesn't save a database").
- **Saving**: the new text goes to a file beside the old one, then takes its place. After a power cut there is the old version or the new one, never half; opening the database puts right a cut between the two steps. A database that nobody changed isn't written.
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

## What modules give

- **Files**: fs, `ramdisk` and `rom` give the callbacks themselves (since 2026-12-28: `resolver.md` "No volumes: each card is an instance of fs").
- **Events**: the module keeps them and gives them in its `read` (since 2026-12-28: `resolver.md` "A module keeps its own events").
- **Databases of the modules**, such as `/proc/12/info`: the module has the values and answers for them; `view` asks it on each read, and gives it the changes of each flush (DECISIONS "Whoever owns the data answers for it"; Decisions, "A flush is a commit"). How: DECISIONS "A module registers a table of its keys, with callbacks".
- **Changes**: the module tells `view` when its values change, and `view` wakes those waiting.
- **Links**: any module can answer "this is a link to that path", and the resolver follows it.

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
  - Between two cards it is the same call (DECISIONS "`db_move` works the same between storage devices"; Andre confirmed it on 2026-12-27, instead of a separate call in the module `copy`). The data is copied, then the original removed. The flush waits for the copy; meanwhile a job in the program's folder shows it, and removing the job cancels the move (Decisions, "A flush waits for a long move, and a job shows it"). `db_copy` is for the design of `copy`.
- **Streams and blocks** (Andre, 2026-12-27; what each does: "Streams", "Blocks" and, in Decisions, "The small choices of streams and blocks"):

```c
Error stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms);
Error stream_close(Stream *stream);
Error stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms);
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
    Resource *resource;    /* RES(x): a Stream */
    WaitFor wanted;        /* WAIT_READ or WAIT_WRITE */
    bool ready;            /* filled in */
} Wait;

Error res_wait(Wait *waits, int count, uint32_t limit_ms);
```

- **Hearing of changes in a database** (Andre, 2026-12-28; `resolver.md` "Programs subscribe to changes"):

```c
Error db_subscribe(Database *db, const char *key, Stream **changes);   /* this key and all inside it; "" = everything */
```

  - The stream holds one message at most, "something changed", also if there were several changes. The program subscribes first and reads the values after, so it misses nothing. It closes the stream to end the subscription.
- **Saving now**, for any resource (Andre, 2026-12-27; Decisions, "Only `res_flush` gives the bad line of a save"):

```c
Error res_flush(Resource *resource, int *bad_line);    /* bad_line can be NULL */
```

  - Text that isn't valid, saved over an open database, gives `ERROR_BAD_TEXT` and its line. Closing refuses it too, without the line.
- **How a module gets the changes** (Andre, 2026-12-27; Decisions, "One `change` callback for each table"). Replaced on 2026-12-28 by the callback `update` of each resource: `resolver.md` "The new design".

```c
Error (*change)(int item, const DbChange *changes);    /* takes all or refuses all; ends with { 0 } */
```

  - `view` checks first: a read-only key or a wrong type is refused by the call that sets it. Without `change`, `view` writes the variables of the table itself, all together, with the module's lock.
  - If the module refuses, the changes stay in the open database, to be corrected and flushed again; closing throws them away.
- **Locking** (Andre, 2026-12-27), by a thread, for any resource:

```c
Error res_lock(Resource *resource, uint32_t limit_ms, bool *last_holder_died);
Error res_unlock(Resource *resource);
```

## Decisions

Those about what programs see are in DECISIONS, marked (7.5).

- **2026-12-27, The small choices (7.5).** (Claude's picks, Andre agreed.) Everything above without a reference. `block_open_as` goes away: the name of a file decides its format. This file is `view`'s own.
- **2026-12-27, A save follows a renamed file (7.5).** (Andre.) `game.toml` renamed to `old.toml` while a program has it as a database is saved as `old.toml`; renamed to `game.json`, the next save writes JSON. Why: open files already behave so, and every rename passes through `view`, as a change of a key in a folder. The cost: `view` updates its open databases on every rename, of the folders above too. Rejected: saving to the old name, which would bring the file back; refusing the rename.
- **2026-12-27, Only streams have a position (7.5b).** (Andre.) A file open as a stream has the position that is shared with the programs it is handed to; one open as a block has none, and each call says where. Why: `cat` uses the same loop for a file, a pipe or a connection, and threads that read parts of a block have nothing to share. The cost: a program that wants both opens the file twice, and POSIX's `lseek` needs a call that moves the position of a stream, an error on a pipe. Rejected: blocks with a position too, as in POSIX (two ways to read a block).
- **2026-12-27, Three ways to write a file as a stream (7.5b).** (Andre.) The program says when opening whether to empty the file, to write at the end, or, with neither, to write from the start and keep the rest. Why: they are the three of POSIX, and the shell's `>` and `>>` work with any path. The cost: a program that forgets `OPEN_EMPTY` can leave the end of the old file after the new text. Rejected: `OPEN_WRITE` alone empties, with a flag to keep (forgetting it loses the whole file).
- **2026-12-27, The end of a stream is a result of its own (7.5b).** (Andre.) `stream_read` returns `ERROR_STREAM_END` at the end of a file, or of a pipe whose last writer closed it. Why: it can't be mistaken for an empty message, which UDP allows, and a loop has one condition. The cost: something normal comes as an `Error`, and the POSIX library turns it into 0. Rejected: `OK` with 0 bytes, as in POSIX.
- **2026-12-27, A write to a stream is one piece (7.5b).** (Andre.) Of any size, also bigger than the queue. Why: the program needs no loop to send the rest, and what two threads write never mixes. The cost: a short write can wait long behind a big one with a slow reader. Rejected: as in POSIX, only short writes kept whole, and a long one that takes a part and returns `OK`.
- **2026-12-27, Opening can create a file (7.5b).** (Andre.) `stream_open` and `block_open`, with `OPEN_CREATE` or `OPEN_NEW`. Why: saving a file is one line instead of four, and nobody can remove it between the two steps; a file needs nothing but its name, while a stream or a link needs more. The cost: two ways to create a file, since adding it to the folder still works. Changes "A resource is created in its parent, then opened" for files only. Rejected: a helper in the C library that does both steps (the gap stays).
- **2026-12-27, A mapping lasts until the block is closed (7.5b).** (Andre.) Why: one thing to remember, and one part of a program can't take the memory from another without closing the block itself. The kernel doesn't see the uses of the pointer, so a program must be done with it in all its threads before closing. In the POSIX library `mmap` opens a block of its own and `munmap` closes it. The cost: to free the memory of a mapped file, a program closes it and opens it again. Rejected: `block_unmap`, with the maps counted.
- **2026-12-27, The small choices of streams and blocks (7.5b).** (Claude's picks, Andre agreed.)
  - `stream_move` moves the position of a file, from `FROM_START`, `FROM_HERE` or `FROM_END`, and says where it is; on anything else it is an error.
  - `stream_read` waits for the first byte or message, not for `size` bytes.
  - A message too long for the reader: `ERROR_STREAM_MESSAGE_TOO_LONG`, `got` has its length, and it stays in the stream.
  - Time limits are in milliseconds, 0 or `FOREVER`; the error is `ERROR_TIME_LIMIT`. The block calls have none.
  - `block_read` past the end is `OK` with fewer bytes, or 0. `block_write` past the end makes the block bigger, with zeros in the gap; an error if it is mapped.
  - Closing always closes, even if the save fails, and says so. To try again, a program calls `res_flush` before closing.
  - `got`, `written` and `position` can be `NULL`.
  - The entry that creates a stream: `type = "stream"`, `readers` (`"one"` or `"everyone"`), `pipe`, `message` (the largest, 0 for plain bytes), `queue`, `keep` (new readers of an "everyone" stream start with the messages still kept). Only `type` is required. For a block in memory: `type = "block"` and `size`.
- **2026-12-27, Going through a database gives the values (7.5a).** (Andre.) `db_keys_next` gives each value with its name, and `db_keys_enter` goes into a list or object just given. Why: a loop over an array needs no position made as text and no search from the top for each item. Jumping to one item still uses a path, `scores/17`, and a list is kept as a table, so any item is found as fast as the first. Still one kernel call per item: many numbers belong in a block. Replaces the list of wanted keys in `db_keys_next`. Rejected, unless measured to be needed: calls that take the position as a number (twice as many calls).
- **2026-12-27, `db_set_empty` and `db_remove` (7.5a).** (Andre.) Why: without the first no program can write `[]` or `{}`, and lists and objects are always created on purpose, so `a/0` is never guessed to be one or the other; without the second a key can't be taken out, since TOML has no `null`. The cost: a call for each new level of a nested value.
- **2026-12-27, Programs read and change comments (7.5a).** (Andre.) With two calls, by the key the comment explains. Why: a comment is a property of its key, and a program that doesn't care never meets one. The cost: a TOML file renamed to `.json` loses its comments at the next save. Rejected: no calls, with comments only for who edits the text.
- **2026-12-27, Things in a folder are created as objects (7.5a).** (Andre.) With the ordinary calls, then a flush. Why: a folder is a database, and nobody sees a link without its target before the flush. The cost: long to write, and a misspelled key is noticed only when the program runs; the C library can have helpers such as `create_link`, unknown to the kernel. Rejected: `db_add`, a call only for this.
- **2026-12-27, A flush is a commit (7.5a).** (Andre.) In a database of a module, changes are made one value at a time, and the module gets them all, and accepts or refuses, at `res_flush` (or at the close). Why: keys that only make sense together, such as the width and height of the screen, need no call of their own, and it works like a file, where the flush is what saves. The cost: nothing happens until the flush, and an error comes from it, not from the call that set the value. Replaces `db_update`, agreed earlier the same day. Rejected: each change going to the module at once (Claude's pick).
- **2026-12-27, `db_move` renames and moves (7.5a).** (Andre.) One call, with `replace`. Why: one behaviour to write and test, and it is POSIX's `rename`; checking and moving are one step, so a file another thread has just created is never overwritten by accident. The cost: a plain rename names the folder twice. Rejected: `db_rename` beside it.
- **2026-12-27, The program keeps the last change it saw (7.5a).** (Andre. Replaced on 2026-12-28: `resolver.md` "Programs subscribe to changes".) In `Wait`, as a number the kernel updates. Why: a change between reading and waiting isn't missed, and one thread's wait doesn't hide it from another. The cost: a counter in the kernel, and a wake now and then for a change elsewhere in the database. Rejected: the open database remembers it (two threads that share it take changes from each other).
- **2026-12-27, Only `res_flush` gives the bad line of a save (7.5a).** (Andre.) Why: a program that wants to fix the text and try again saves before closing anyway, since closing always closes; the close calls stay simple. The cost: every other `res_flush` passes a `NULL`. Rejected: `bad_line` in `stream_close` and `block_close` too.
- **2026-12-27, Changes are seen by others after the flush (7.5a).** (Andre.) In every database: files, modules, folders, `/share`. Why: one rule; nobody sees or saves another's half-made change, and those of a program that crashes simply disappear. The cost: a list of changes for each open database until its flush, and programs that share data through a database must flush. Rejected: files showing each change at once, as decided on 2026-12-22, and modules only at the flush (two rules).
- **2026-12-27, One `change` callback for each table (7.5a).** (Andre. Since 2026-12-28 it is `update`, one for each resource: `resolver.md`.) It gets all the changes of a flush. Why: one flush, one call, one answer. The cost: the module looks for its keys in a list. Rejected: a `set` callback in each row, which could accept one key and refuse the next.
- **2026-12-27, A move happens at the flush of the database it leaves (7.5a).** (Andre.) Why: one rule for every change, and one flush does both sides, so the value is never left out of both; after a power cut between two files it may be in both. The cost: the program must remember which of the two to flush. Rejected: `db_move` acting at once (the only change that couldn't wait, and unclear for a key with changes not flushed).
- **2026-12-27, The small choices of the database calls (7.5a).** (Claude's picks, Andre agreed.)
  - `DbValue`, `DbType` and `DB_INT`..., since `Value` is taken by `kernel/value.h`.
  - `ERROR_WRONG_TYPE` for a get of another type, `ERROR_KEYS_END` after the last value of a listing, `ERROR_BAD_TEXT` for invalid TOML or JSON.
  - An empty key is `~2` in a path, beside `~0` for `~` and `~1` for `/`. A text with a zero character makes the file refused, with its line.
  - No call for the length of a list: a program counts the items.
  - A listing shows the database as whoever opened it sees it, with their changes not flushed yet.
  - Removing a folder that isn't empty is refused at the flush, with `ERROR_FILE_NOT_EMPTY`; in a file, an object goes with all that is inside it.
  - Each `DbChange` says whether the key is set, removed or moved.
  - A lock belongs to the thread that took it, so two threads with the same open resource also keep each other out.
  - To read a value and then change it, or to use positions of a shared list, the lock covers the flush too.
- **2026-12-27, Opening takes a time limit (7.5a, 7.5b).** (Andre.) `db_open` and `stream_open` have `limit_ms`. Why: every call that can wait takes one (DECISIONS): opening `/net/names/example.com` asks the network, and opening `/net/tcp/example.com:80` connects. The lookup is done by the open, so the calls that read values have no limit. The cost: one more parameter in every open. `block_open` has none, since files and memory don't wait. Rejected: a limit chosen by the module (Claude's pick).
- **2026-12-27, A flush waits for a long move, and a job shows it (7.5a).** (Andre.) `res_flush` returns when the file is on the other card. Meanwhile `/proc/12/jobs/1` has its progress, for another thread or any other program; removing that entry cancels, the flush returns an error, and the original stays. Why: a simple program needs nothing special, and no call gets a parameter. The cost: a program that must stay responsive flushes in a thread of its own. Replaces, for moves, the option of "Copies and moves can run as jobs" that returns at once with a number. Rejected: that option as a flag of `res_flush` (it would return before the changes are done).

## Open design questions

- **The modules' side** (now designed in `resolver.md` "The new design"): the exact callbacks that give a value (`get`) and list the names of a folder (`list`), and the call with which a module says that its values changed. They are interfaces between modules, so Andre decides them. `/` and `/dev` can't be listed before (`modules/kernel/resolver.md`).
- When a save swaps the files, the new one needs the marks (executable, read-only) of the old one.
