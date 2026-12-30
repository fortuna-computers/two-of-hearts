# memory-stream.h

Streams that are a queue in memory, [pipes](#pipes) included (`kernel/memory-stream.h`): a module creates
one when somebody asks, and gives it a path. Reading, writing and waiting are those of any
[stream](stream.md).

[ipc](ipc.md) creates those of `/shared` and of the `shared` of each program and thread, and `process` the [`signals`](process.md#signals) of each program.

- [The kinds](#the-kinds)
- [Pipes](#pipes)
- [The queue](#the-queue)
- [Senders](#senders)
- [Looking at messages](#looking-at-messages)
- [In a module](#in-a-module)
- [Functions](#functions)
- [Inside](#inside)

## The kinds

| Option | |
|---|---|
| `message` | the largest message, in bytes; 0 is a stream of plain bytes |
| `everyone` | every reader gets everything. Without it, each message or byte goes to one reader |
| `keep` | with `everyone`: a new reader starts with what is still kept. Without it, with what comes next |
| `pipe` | it [ends](#pipes) with its last writer |
| `queue` | how many bytes it holds, up to 1 MB; 0 is `STREAM_QUEUE_SIZE` ([4 KB](platform.md#platform_limitsh)) |
| `check` | only with `message`: a function of the module that [sees each message](#looking-at-messages) before it goes in |
| `arrived` | only with `message`: a function of the module that is [told of each message](#looking-at-messages) once it is in |

- **One reader each**: what was written waits for a reader, even if nobody has the stream open, and a writer
  waits for room.
- **Everyone**: the writer never waits for room. The oldest messages are thrown away, whole, to make it, and a
  reader that hadn't read them gets `ERROR_STREAM_LOST` once.

## Pipes

A pipe has two sides: who opens it with `OPEN_WRITE` is a writer, and can't read it (`ERROR_BAD_REQUEST`); who
opens it without is a reader. In the other streams, who writes can read too.

| | A read of an empty pipe | A write |
|---|---|---|
| the other side never came | waits | goes to the queue, and waits when it is full |
| the other side is there | waits | the same |
| all of the other side left | `ERROR_STREAM_END` | `ERROR_STREAM_NO_READER` |

- What is still in the queue is read before the end.
- Who is waiting when the last one leaves gets the error at once.
- If a new writer or reader comes, the pipe goes on.
- Only [`stream_open`](stream.md#stream_open) counts: looking at the path with `do resolver find` doesn't.

## The queue

A message also takes 8 bytes and the text of its sender. The queue has room for those once, beyond the size
asked, so the largest message always fits in an empty one. Many tiny messages fill it earlier than their
bytes alone would.

- A message larger than `message` is `ERROR_BAD_REQUEST`, and nothing goes in. It can be empty.
- Plain bytes can be written in pieces larger than the queue, which go in as they are read, except with
  `everyone`: `ERROR_BAD_REQUEST`.
- A write of 0 plain bytes is always `OK`.
- `stream_wait` says that there is room when the largest message fits, from the longest sender. A smaller one
  may fit before that.

On the Nano, a pipe between two threads carries 27 MB/s in pieces of 4 KB, or 16,000 messages of 16 bytes
per second.

## Senders

[`stream_write_as`](stream.md#stream_write_as) says who sends a message, and
[`stream_read_from`](stream.md#stream_read_from) gives it to the reader. Without it, and in plain bytes, where
one read can mix several writers, it is `""`.

## Looking at messages

With `check`, the module decides about each message before it goes in:

```c fragment
Error (*check)(void *owner, const void *message, size_t size, bool *keep);
```

- `owner` is the one in the options. `*keep` is true at the start.
- With an error, the message doesn't go in, and its writer gets the error.
- With `*keep` false, it doesn't go in either, but its writer gets `OK`: the module has already done what it asks.
- It runs in the writer's thread, before the stream looks for room, and again each time that a writer who waits for
  room tries. So it must bear being asked twice about one message.
- The stream's lock isn't held, so it may take the module's own. It may still run while the module calls
  `memory_stream_remove` or `memory_stream_end`, so `owner` must be good until then: `process` gives a number, not an
  address.

With `arrived`, the module is told of each message after it is in:

```c fragment
void (*arrived)(void *owner, const void *message, size_t size);
```

- It also runs in the writer's thread, without the stream's lock, and with the same `owner`.
- Not for a message that didn't go in. A reader may have taken it by then.

## In a module

The module keeps the resource with its name, and its `open` gives it. `memory_stream_use` and the search are
under one lock, so that `memory_stream_remove` can't free it in between:

```c fragment
static Lock shared_lock;
static Resource *shared; /* memory_stream_create(&(MemoryStreamOptions){ .pipe = true }, &shared) */

static Error open_shared(void *instance, const char *inside, unsigned how, Resource **resource)
{
    lock(&shared_lock);
    *resource = strcmp(inside, "pipe") == 0 ? shared : NULL;
    if (*resource)
        memory_stream_use(*resource);
    unlock(&shared_lock);
    return *resource ? OK : ERROR_FILE_NOT_FOUND;
}

static void remove_shared(void)
{
    lock(&shared_lock);
    Resource *old = shared;
    shared = NULL;
    unlock(&shared_lock);
    memory_stream_remove(old);
}
```

One resource belongs to one [`Place`](resolver.md#resolver_add).

## Functions

### memory_stream_check

```c fragment
Error memory_stream_check(const MemoryStreamOptions *options);
```

Whether `memory_stream_create` would take these options: `OK`, or its `ERROR_BAD_REQUEST`. For a module that must
know it before it changes anything.

### memory_stream_create

```c fragment
typedef struct {
    bool everyone;
    bool pipe;
    bool keep;
    size_t message;
    size_t queue;
    Error (*check)(void *owner, const void *message, size_t size, bool *keep);
    void (*arrived)(void *owner, const void *message, size_t size);
    void *owner;
} MemoryStreamOptions;

Error memory_stream_create(const MemoryStreamOptions *options, Resource **resource);
```

All the memory is taken here. After an error `*resource` is NULL.

- `ERROR_BAD_REQUEST`: `everyone` with `pipe`, `keep` without `everyone`, `check` or `arrived` without `message`,
  `message` larger than the queue, or a queue over 1 MB.
- `ERROR_NO_MEMORY`: less than [`MEMORY_KEPT_FREE`](platform.md#platform_limitsh) would be left.

### memory_stream_use

```c fragment
void memory_stream_use(Resource *resource);
```

The module's `open` calls it for the resource that it is about to give. After it, `open` must succeed.

### memory_stream_remove

```c fragment
void memory_stream_remove(Resource *resource);
```

Nobody finds the stream any more. Whoever has it open goes on, and the memory is freed when the last one
closes it; if nobody has, at once. Every stream that was created needs it, also after its device went away.

### memory_stream_end

```c fragment
void memory_stream_end(Resource *resource);
```

In place of `memory_stream_remove`, when who created the stream is gone. A pipe goes on until its last writer. In
any other, each read and write is `ERROR_GONE` from now on, also those that are waiting, and what wasn't read is
lost.

### memory_stream_has

```c fragment
bool memory_stream_has(Resource *resource, const void *message, size_t size);
```

Whether a message with exactly these bytes, at most 64, waits to be read. It takes nothing. Only for a stream of
messages without `everyone`.

### memory_stream_is_empty

```c fragment
bool memory_stream_is_empty(Resource *resource);
```

Whether nothing waits to be read. Not with `everyone`.

### For stream.c

`is_memory_stream`, `memory_stream_join`, `memory_stream_leave` and `memory_stream_write` are only for
`kernel/resolver/stream.c`: a module's `read` and `write` don't know who opened the stream, nor who sends.

## Inside

`kernel/resolver/memory-stream.c` has one ring of bytes for each stream, with a lock of its own. A place in
the ring is the count of all bytes put in before it since the creation. The position of a reader is such a
place, so one that is before the oldest place kept has lost something.

If the device goes away, those that had a pipe open don't leave it one by one: when the resolver closes the
resource, all of them have left.
