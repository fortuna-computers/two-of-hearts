# Streams in memory (7.5b3)

Goal: the streams that programs will create, pipes included: a queue in memory that the resolver manages. `ipc` (7.6a) and `process` (`signals`, 7.8) will create them. After 7.5b1.

Decisions: DECISIONS "Two kinds of stream: one reader each, or everyone", "A stream ends with its writers only if it was created so", "Messages are streams that keep boundaries", "The kernel says who sent a message"; `modules/kernel/resolver.md` "Streams", "A write to a stream is one piece", "The plan of streams and blocks (7.5b)".

## Interface

`kernel/memory-stream.h`, `kernel/resolver/memory-stream.c`. A `Resource` with `read` and `write`, as any module's:

```c
typedef struct {
    bool everyone; /* each reader gets everything; otherwise each message goes to one */
    bool pipe;     /* ends with its last writer. Not with everyone */
    bool keep;     /* everyone: a new reader starts with what is still kept */
    size_t message; /* the largest; 0: plain bytes */
    size_t queue;   /* bytes; 0: STREAM_QUEUE_SIZE. At most 1 MB */
} MemoryStreamOptions;

Error memory_stream_create(const MemoryStreamOptions *options, Resource **resource);
void memory_stream_use(Resource *resource);    /* the owner's open is about to give it */
void memory_stream_remove(Resource *resource); /* nobody finds it any more; freed with its last user */
```

`memory_stream_use` is called inside the owner's `open`, which takes turns with `close` (`resolver.md` "Threads"), so a remove at the same time can't free it between.

`stream_write` gets the sender: `Error stream_write_as(Stream *stream, const char *sender, ...)`, for `process`, which gives the program's number as text; `stream_write` is the same with `""`. The text reaches only memory streams, through a function of `memory-stream.h`; the `write` of modules doesn't change.

New error: `ERROR_STREAM_NO_READER` ("nobody reads it any more").

## How

- A ring of bytes. With messages, each has a header: length, and the sender's (also stored). The header and sender don't count in the size that the creator asked for: the ring is allocated larger, by the header and `SENDER_SIZE`, once. So a largest message always fits in an empty queue, but many tiny ones may fill it earlier: say so in `doc/`.
- Everyone: a position is the count of bytes put in since the creation. The oldest messages are thrown away, whole, to make room. A position older than the oldest: `ERROR_STREAM_LOST`, and it moves there. In plain bytes, a write bigger than the queue is `ERROR_BAD_REQUEST`.
- Readers and writers are counted by `stream_open` and `stream_close`, which know `how`: two functions of `memory-stream.h`, called when the resource is one of these (its `read` is ours). The first also gives the position to start from. `resolver_open` alone, as in `find`, counts as neither.
- Each read that frees room, each write, and each reader or writer that leaves calls `resolver_ready`.

## Rules

- Options that make no sense (`everyone` with `pipe`, `keep` without `everyone`, `message` larger than the queue, a queue over 1 MB): `ERROR_BAD_REQUEST`. No memory: `ERROR_NO_MEMORY`; `MEMORY_KEPT_FREE` (`platform_limits.h`, 7.27a) stays free, as in `ramdisk`. `STREAM_QUEUE_SIZE` is new in the `platform_limits.h` of each platform: 4 KB, and 512 bytes in `test/small`, if 7.27b is done.
- A message over the largest: `ERROR_BAD_REQUEST`, nothing goes in. Empty messages are allowed. In plain bytes a write of 0 is `OK`.
- A pipe opened with `OPEN_WRITE` is a writer only: reading it is `ERROR_BAD_REQUEST`. The other streams can do both.
- A pipe after its last writer closed: first what is left, then `ERROR_STREAM_END`. Before the first writer came, reading waits. If a new writer comes, it goes on.
- A pipe after its last reader closed: writing is `ERROR_STREAM_NO_READER`, also for who is waiting for room. Before the first reader came, the queue fills, and then writing waits.
- Not a pipe: messages wait for a reader, and reading waits, whoever is there.
- Plain bytes have no sender: `""`.
- Removed while open: goes on for those who have it.

## Tests

`test/kernel/memory-streams.c`, on both, with a small module that gives what the test creates:

- Each option, and each wrong one. Bytes and messages around the end of the ring, with every size from 0 to the largest.
- One reader each: 3 readers share 3,000 messages, each once. Everyone: all get all; a slow one loses the oldest and is told once; `keep` or not.
- A pipe: every order of coming and leaving of writer and reader; a writer waiting for room when the reader leaves; two writers, one leaves; 1 MB through 4 KB.
- The sender, with `stream_write_as`, of each message, also after others were lost; a message that is too long keeps it.
- Two writers of 10 KB through a 4 KB queue don't mix. `stream_wait` for room of the largest message.
- Removed while open and while somebody waits; not open: freed at once. Create, open and remove in 3 threads, 1,000 times. No leaks. Also in `make test-threads`.

On the Nano, for `doc/`: MB/s of a pipe between two threads, in pieces of 4 KB, and messages of 16 bytes per second.

## Documents

`doc/internals/memory-stream.md`, new; `stream.md`: pipes, the sender, the new error. Code map.
