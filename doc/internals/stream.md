# stream.h

Reads and writes what is at a path as a stream, with time limits (`kernel/stream.h`). Programs
have [part of it](#from-a-program). What gives the bytes or messages is a [resource](resolver.md#resource) of some
module: a stream, a [stream in memory](memory-stream.md), such as a pipe, a [file](#files), or a database, whose
[text](database.md#as-text) is read and written as a file. To read any part of a file, there is also [block.h](block.md).

The streams of the OS are [`/dev/audio/data`](audio.md#devaudiodata), which plays samples,
[`/dev/audio/midi`](audio.md#devaudiomidi), which plays notes,
[`/dev/keyboard/events`](input.md#devkeyboardevents), the keys that are typed,
[`/dev/mouse/events`](input.md#devmouseevents), what the mouse does, the plain bytes of an
[I2C chip](i2c.md#plain-bytes), and those that somebody creates in [`/shared`](ipc.md).

- [Bytes and messages](#bytes-and-messages)
- [Files](#files)
- [Waiting](#waiting)
- [Turns](#turns)
- [Writing a module with a stream](#writing-a-module-with-a-stream)
- [Errors](#errors)
- [From a program](#from-a-program)
- [Functions](#functions)
- [Inside: waits.h](#inside-waitsh)

## Bytes and messages

The module decides which of the two its stream has.

- **Bytes**: a read gives what there is, up to the size asked, wherever it was cut when written.
- **Messages**: a read gives one, whole. One that is too long for the reader stays in the stream, and the
  read says how long it is. A message can be empty: that is `OK` with 0 bytes, and not the end.

The module also decides what several readers get: each message goes to one of them, or all go to everyone. For
the second kind, each open stream has a position of its own. A reader that falls behind gets
`ERROR_STREAM_LOST` once, and goes on from the oldest that is left.

## Files

A file gives bytes, from start to end. Each open stream has a position of its own, which every read and write
uses and moves in one step, so two threads that read one stream never get the same piece.
[`stream_move`](#stream_move) changes it.

There are three ways to write:

| `how` | |
|---|---|
| `OPEN_WRITE \| OPEN_EMPTY` | empties the file first |
| `OPEN_WRITE \| OPEN_END` | each write goes to the end, wherever that is by then; the position is then the end |
| `OPEN_WRITE` | from the start, over what is there; the rest stays |

`OPEN_CREATE` or `OPEN_NEW` can be added, to create the file. A file that somebody has open as a database is written
[in another way](database.md#a-file-as-text-and-as-a-database): the others see it only after a flush or the close.

- **The end** is `ERROR_STREAM_END`, each time. If the file has grown since, the read gives the new part.
- **A file is always ready**, so the time limits below do nothing, and `stream_wait` marks it at once. A write
  waits only for [others that change the same file](block.md#who-writes-at-the-same-time).
- **A write that fails halfway**, such as when the space ends, moves the position by what went in.

On the Nano, 1 MB in pieces of 4 KB is read at 83 MB/s from `/tmp`, where the module alone gives 102. From a
card in memory, where only the work of fs counts, it is 19 MB/s, and 20 alone.

## Waiting

Every call that can wait has `limit_ms`:

| `limit_ms` | |
|---|---|
| 0 | tries once, and never sleeps |
| a number | waits at least that long before `ERROR_TIME_LIMIT` |
| `FOREVER` | no limit |

Only threads of [`thread_create`](platform.md) can sleep: in any other, a limit that isn't 0 is a kernel
crash when it would have to wait.

A wait ends early when:

- the device goes away: `ERROR_GONE`;
- another thread closes the stream: `ERROR_GONE`;
- the program of the thread is being stopped: `ERROR_STOPPED`, which the program never sees;
- a message came to the program's `signals`, and its [function](process.md#being-interrupted) must run:
  `ERROR_INTERRUPTED`. Only in the main thread of a program, never with a limit of 0, and not for a file.

## Turns

This is about the streams of modules; for files, see [block.h](block.md#who-writes-at-the-same-time).

For each resource, however many times it is open, one thread reads at a time, and one writes.

- A write keeps its turn until all of it is in, also while it waits for room, so two writes never mix. The
  others wait in order of arrival, each within its own limit.
- A read has its turn only while it looks, not while it waits. With a limit of 0, if another thread is
  looking at that moment, the answer is `ERROR_TIME_LIMIT`, even if there is something.
- A read or write with a limit of 0 doesn't let a thread that is in `res_wait` go first, since that one only
  asks. So of several threads that wait with `res_wait` and then read, one always gets on.

A read and a write don't stop each other.

## Writing a module with a stream

A module never waits: it does what is possible now, or says `ERROR_NOTHING_NOW`. When that changes, it calls
[`resolver_ready`](resolver.md#resolver_ready). This one gives each key to one reader, and has no `write`:

```c fragment
static Lock keys_lock;
static char keys_memory[64];
static Queue keys; /* queue_init(&keys, keys_memory, 1, sizeof keys_memory) */

static Error read_keys(Resource *resource, uint64_t *position, void *to, size_t size,
                       size_t *got, char *sender)
{
    Error e = OK;

    lock(&keys_lock);
    if (keys.count == 0)
        e = ERROR_NOTHING_NOW;
    else if (to) /* or else it is only a question */
        while (*got < size && queue_take(&keys, (char *)to + *got))
            (*got)++;
    unlock(&keys_lock);
    return e;
}

static Resource keys_resource = { .type = RESOURCE_STREAM, .read = read_keys };

/* In the module's own thread. */
static void key_pressed(char key)
{
    lock(&keys_lock);
    queue_add(&keys, &key); /* if it is full, the key is lost */
    unlock(&keys_lock);
    resolver_ready(&keys_resource);
}
```

A module that forgets `resolver_ready` leaves its readers asleep until their limit.

### read

- `*got` is 0 and `sender` is `""` when it is called. `sender` has `SENDER_SIZE` (64) bytes, or is NULL if
  nobody asks.
- `position` starts at 0 when the stream is opened. The module says what it counts, and moves it; most
  ignore it.
- `to` NULL is a question, from [`stream_wait`](#stream_wait): `OK` if there is something, or else what a
  read would say. It takes nothing, and a change of the position is thrown away.
- `ERROR_STREAM_MESSAGE_TOO_LONG`: `*got` is the length, and the message stays.
- `ERROR_STREAM_LOST`: the position is now that of the oldest that is left.

### write

- Takes what fits, and says how much in `*written`. It is called again with the rest. `OK` with nothing
  taken is a kernel crash, since it would never end.
- A message is taken whole or not at all.
- Size 0 is an empty message. In a stream of bytes, `OK` is enough.
- `from` NULL is a question: `OK` if there is room, for the largest message.

## Errors

Besides those of [`resolver_open`](resolver.md#resolver_open) and the module's own:

| Error | |
|---|---|
| `ERROR_TIME_LIMIT` | the limit passed |
| `ERROR_STREAM_END` | nothing more will come. Each read says it again. In a file, until it grows; in a [pipe](memory-stream.md#pipes), until a new writer comes |
| `ERROR_STREAM_NO_READER` | a write to a [pipe](memory-stream.md#pipes) whose readers are gone |
| `ERROR_STREAM_LOST` | this reader fell behind. Only once each time |
| `ERROR_STREAM_MESSAGE_TOO_LONG` | for the memory given |
| `ERROR_BLOCK_MAPPED` | a write past the end of a file that somebody has [mapped](block.md#mapping), or `OPEN_EMPTY` |
| `ERROR_GONE` | the device went away, or the stream was closed |
| `ERROR_STOPPED` | the program is being stopped |
| `ERROR_INTERRUPTED` | the program's [function](process.md#being-interrupted) must run. A write with a part in is `OK`, and `*written` says how much; with `written` NULL, it is this error |
| `ERROR_FILE_READ_ONLY` | a write, and it was opened without `OPEN_WRITE` |
| `ERROR_NOT_SUPPORTED` | the module's stream can't be read, or written; or `stream_move`, and it isn't a file |
| `ERROR_BAD_REQUEST` | no memory given for a size that isn't 0; or a read of a pipe opened with `OPEN_WRITE` |

## From a program

Programs have `stream_open`, `stream_close`, `stream_read`, `stream_read_from`, `stream_write` and `stream_move`,
as they are [below](#functions). They are [calls 6 to 11](calls.md#call-6-stream_open). In place of `stream_wait` and
`stream_flush` they have [res_wait](calls.md#call-36-res_wait) and [res_flush](calls.md#call-37-res_flush), and in place
of `stream_info` [res_info](calls.md#call-40-res_info). What is different:

- A `Stream *` is only a number, a [handle](process.md#what-a-program-has-open). One that is wrong or already
  closed is `ERROR_BAD_REQUEST`, in every call.
- An address that isn't the program's ends it as a crash. The stream goes on for the others.
- A message that a program sends has the program's number as its sender, such as `12`.
- Closing a stream that another thread of the program is using returns at once, without waiting for that thread.
  What is behind it closes when that call has ended.
- The program never sees `ERROR_STOPPED`.

## Functions

### stream_open

```c fragment
Error stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms);
```

`how` is that of [`resolver_open`](resolver.md#resolver_open). `OPEN_EMPTY` and `OPEN_END` do nothing in a
stream of a module; for a file, see [Files](#files). A folder or block is `ERROR_WRONG_TYPE`. A database is opened
[as text](database.md#as-text), with errors of its own, and so is a file to write that somebody has open
[as a database](database.md#a-file-as-text-and-as-a-database). After an error `*stream` is NULL.

`limit_ms` is for what [takes long to open](resolver.md#an-open-that-takes-long), such as a connection; a file never
does. The errors are those of [Waiting](#waiting), and what the module says when the open fails.

### stream_close

```c fragment
Error stream_close(Stream *stream);
Error stream_abandon(Stream *stream);
```

Ends the calls that other threads have in progress on it, with `ERROR_GONE`, and waits for them. Those on a file
end by themselves. No call may begin on it from then on.

It always closes. An error says that the [text of a database](database.md#as-text) couldn't be saved.
`stream_abandon` is the same, but doesn't save that text: it is for a program that crashed.

### stream_read

```c fragment
Error stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms);
```

Waits for the first byte or message, and gives what there is: it doesn't wait for `size` bytes. `got` can be
NULL.

### stream_read_from

```c fragment
Error stream_read_from(Stream *stream, void *to, size_t size, size_t *got, char *sender,
                       size_t sender_size, uint32_t limit_ms);
```

The same, and says who sent the message, as a text such as `10.0.0.5:53`, or `""` if the module doesn't say.
With a `sender_size` under `SENDER_SIZE` it is `ERROR_BAD_REQUEST`, and nothing is taken.

### stream_write

```c fragment
Error stream_write(Stream *stream, const void *from, size_t size, size_t *written,
                   uint32_t limit_ms);
```

Returns when all is in. After an error `*written`, which can be NULL, says how much went in; that stays in the
stream.

### stream_write_as

```c fragment
Error stream_write_as(Stream *stream, const char *sender, const void *from, size_t size,
                      size_t *written, uint32_t limit_ms);
```

The same, and says who sends it, for `stream_read_from`. Only the messages of a
[stream in memory](memory-stream.md#senders) keep it; a file or a module's stream ignores it. In a stream in
memory, a `sender` of `SENDER_SIZE` characters or more is `ERROR_BAD_REQUEST`, and nothing goes in.
`stream_write` sends as `""`.

### stream_move

```c fragment
typedef enum { FROM_START, FROM_HERE, FROM_END } MoveFrom;

Error stream_move(Stream *stream, int64_t distance, MoveFrom from, uint64_t *position);
```

Moves the position of a file, and says where it is, unless `position` is NULL. With 0 and `FROM_HERE` it only
says it. Past the end is allowed: a write there fills the gap with zeros. Before 0 or beyond 64 bits is
`ERROR_BAD_REQUEST`. After an error the position stays where it was.

### stream_flush

```c fragment
Error stream_flush(Stream *stream, int *bad_line);
```

Returns when what was written would survive a power cut. `OK` if the module has nothing to do. It saves
a file that somebody has [mapped](block.md#mapping), if this stream has `OPEN_WRITE`, and the
[text of a database](database.md#as-text) that was written here. If that text isn't valid, it is `ERROR_BAD_TEXT` and
`*bad_line` is the line, from 1; otherwise `*bad_line` is 0. `bad_line` can be NULL.

### stream_info

```c fragment
Error stream_info(Stream *stream, Details *details);
```

What the stream has open, in [`Details`](resolver.md#names_add), without its path. [`block_info`](block.md#block_info)
and [`db_info`](database.md#db_info) do the same.

| What is open | |
|---|---|
| a file | all the fields, as [its folder](folder.md#a-folder-as-a-database) tells them, also after a rename. After it was removed, `id` is 0 |
| a folder | the same. After it was removed, only the type and `device` |
| the [text of a database](database.md#as-text) | the type `RESOURCE_DATABASE`, and the size of the text, with what was written here |
| anything else, and the folders `/`, `/dev` and `/dev/sd` | the type, and the size if it has one |

A file whose text is this stream's own, because it is open [as a database](database.md#a-file-as-text-and-as-a-database),
is a file with the size of that text. The rest is 0 or false. `ERROR_GONE` if the device went away; after an error all
is zeros.

### stream_resource

```c fragment
OpenResource *stream_resource(const Stream *stream);
```

What tells it apart from all else that is open. All who opened the same thing get the same, also with `block_resource`
and `database_resource`, but only while somebody has it open. The [locks](process.md#locks) of programs use it.

### stream_wait

```c fragment
typedef enum { WAIT_READ, WAIT_WRITE } WaitFor;
typedef struct {
    Stream *stream;
    WaitFor wanted;
    bool ready; /* filled in */
} StreamWait;

Error stream_wait(StreamWait *waits, int count, uint32_t limit_ms);
```

Waits until at least one of them has something to read, or room, and marks all that do. It takes nothing, so
another thread may still get there first.

- One whose read or write would give an error is ready too: that call then says which. This includes a device
  that went away.
- If one of the streams is closed meanwhile, the whole call is `ERROR_GONE`.
- With `count` 0 it only sleeps, until `ERROR_TIME_LIMIT`.

```c fragment
StreamWait waits[] = { { keyboard, WAIT_READ }, { network, WAIT_READ } };

if (stream_wait(waits, 2, 1000) == OK && waits[0].ready)
    stream_read(keyboard, text, sizeof text, &got, 0);
```

## Inside: waits.h

`kernel/resolver/waits.h` has one list of all the threads that wait, and the turns, under one lock. A thread
puts itself in the list before it tries, so what arrives between the try and the sleep marks it as woken, and
it tries again instead of sleeping.

It is woken by `resolver_ready`, the end of a turn that it was refused, `resolver_remove` and `stream_close`.
Then it looks again, since another thread may have been faster.

`waits_set_stopped` gives the function that says whether the program of a thread is being stopped, asked
before each sleep, and before each further piece of a long write. Whoever stops the program wakes the thread. The
[module `process`](process.md#what-a-program-has-open) gives it. It is also true for a thread whose handle was closed.

`waits_set_interrupted` does the same for a [function of the program](process.md#being-interrupted) that must run first.
It is asked at the same places, after the stop, and `waits_sleep` then answers `ERROR_INTERRUPTED`, also if something
else woke the thread: the message that interrupts may be what it waited for, and the function must find it. A wait that
sets `steady` in its `Waiter` is never interrupted: the turn of who changes a file.
