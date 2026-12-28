# Streams of modules, and waiting (7.5b1)

Goal: programs' calls for streams, on what modules give as `RESOURCE_STREAM`, and the waiting that all of 7.5b uses. Needs nothing of 7.5a; both touch `places.c` and `error.h`.

Decisions: `modules/kernel/resolver.md` "Streams", "The calls of programs", "Modules never wait", "The resolver makes threads take turns", "The resolver keeps the position of each reader", "The plan of streams and blocks (7.5b)".

## Interface

`kernel/stream.h`, `kernel/resolver/stream.c`. For the kernel; `process` (7.8) checks what comes from programs, keeps the handles, and builds `res_wait` and `res_flush` on these.

```c
#define SENDER_SIZE 64 /* with the zero */

Error stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms);
Error stream_close(Stream *stream);
Error stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms);
Error stream_read_from(Stream *stream, void *to, size_t size, size_t *got,
                       char *sender, size_t sender_size, uint32_t limit_ms);
Error stream_write(Stream *stream, const void *from, size_t size, size_t *written, uint32_t limit_ms);

typedef enum { WAIT_READ, WAIT_WRITE } WaitFor;
typedef struct { Stream *stream; WaitFor wanted; bool ready; } StreamWait;
Error stream_wait(StreamWait *waits, int count, uint32_t limit_ms);
```

For modules, in `resource.h` and `resolver.h`. No module has a `read` yet, so its new parameter breaks nothing:

```c
/* to NULL: takes nothing, and says OK if there is something, or what a read would say.
 * sender: SENDER_SIZE bytes, "" when it is called; NULL if nobody asks. */
Error (*read)(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got, char *sender);
/* from NULL: writes nothing, and says OK if there is room (for the largest message). */
Error (*write)(Resource *resource, const void *from, size_t size, size_t *written);

/* Something to read, or room to write. May be called with the module's lock held; not from interrupts. */
void resolver_ready(Resource *resource);
```

The question with NULL is what lets `stream_wait` ask without taking a message. With it, `ERROR_STREAM_LOST` is given but the position doesn't move.

New errors, at the end of `error.h`, with texts, and in `scripts/pc_link/library.c`: `ERROR_NOTHING_NOW`, `ERROR_TIME_LIMIT`, `ERROR_STREAM_END`, `ERROR_STREAM_LOST`, `ERROR_STREAM_MESSAGE_TOO_LONG`, `ERROR_STOPPED`. `ERROR_WRONG_TYPE` too, unless 7.5a1 has added it.

## Waiting (`kernel/resolver/waits.h`, `.c`)

One list of the threads that wait, with a lock of its own, under which nothing else is locked. A waiter is on the stack of its thread: the `Thread`, a flag `woken`, and the resources it waits for (an array of pointers, only compared).

The order that loses no wake: put the waiter in the list, clear `woken`, try, and only then sleep until `woken` or the limit; then try again. A wake between the try and the sleep has set `woken`. This replaces the count of calls to `resolver_ready` in the design. `thread_sleep` may return early (`platform.h`), so always look at `woken` and at the clock.

- Woken by: `resolver_ready`, the end of somebody's turn, `resolver_remove` (all waiters of that device, after `gone` is set), `stream_close`.
- Nobody sleeps inside `resolver_begin`/`resolver_end`, or `resolver_remove` would never end. Each try has its own pair, and `ERROR_GONE` from `resolver_begin` ends the wait.
- A limit of 0 tries once, and works in any thread. Sleeping needs a thread of `thread_create`: without `thread_self()` it is a kernel crash.
- A program that is stopped: `code_stop` wakes the thread (`kernel/program.c:38`), but the wait must learn why. `waits_set_stopped(bool (*stopped)(void))`: a function that is asked before each sleep, NULL until `process` gives one. True: `ERROR_STOPPED`, which the program never sees.

## Turns

`OpenResource` gets `reading` and `writing`, two flags, not `Lock`s, since waiting for a turn has a time limit. `places.h` gives `stream.c` what it needs of `OpenResource`.

- `read` holds its turn only during each try, never while it sleeps, so readers of an "everyone" stream don't stop each other.
- `write` holds its turn until its whole piece is in, also while it sleeps. A second writer waits, within its limit, and then has written 0.
- Both turns end on every way out, `ERROR_GONE` too.

## Rules

- `stream_open`: a database, folder or block is `ERROR_WRONG_TYPE`; a file is `ERROR_NOT_SUPPORTED` until 7.5b2. `OPEN_EMPTY` and `OPEN_END` do nothing here; `OPEN_CREATE` and `OPEN_NEW` go to the module. `limit_ms` does nothing yet (OPEN_QUESTIONS).
- A `Stream`: its `OpenResource`, `how`, the position, a count of the calls inside it, `closed`. Two threads that share one use one position, under the reading turn.
- Read: waits for the first byte or message, then returns what there is. `ERROR_STREAM_MESSAGE_TOO_LONG`: `*got` is the length and the message stays. `ERROR_STREAM_END` each time. No `read` in the resource: `ERROR_NOT_SUPPORTED`.
- `stream_read_from`: a sender that doesn't fit in `sender_size` would be lost with its message, so less than `SENDER_SIZE` is `ERROR_BAD_REQUEST` before anything is taken.
- Write: `ERROR_FILE_READ_ONLY` without `OPEN_WRITE`; no `write`: `ERROR_NOT_SUPPORTED`. Calls the module again with the rest until all is in; a module with messages takes one whole or says `ERROR_NOTHING_NOW`. After any error `*written` says what went in. `OK` with 0 bytes of more than 0 is a kernel crash: it would turn for ever. Size 0 calls once, since it may be an empty message.
- `got`, `written` and `sender` can be NULL.
- `stream_wait`: with count 0 it only sleeps. Marks all that are ready, at least one, or `ERROR_TIME_LIMIT`. An end or an error counts as ready: the read then gives it.
- `stream_close`: sets `closed`, wakes, waits until no call is inside, frees. The calls in progress end with `ERROR_GONE`. Nobody may start a call on it afterwards; `process` guarantees that with its handles.

## In kshell

`do resolver read PATH`: one read with limit 0, up to the size of the answer, with bytes that aren't text as `\x1b`. Nothing there: "nothing now". It takes the message, as DECISIONS "Kshell doesn't show a stream live" says.

## Tests

`test/kernel/streams.c`, on both, with a module of its own (one stream of bytes, one of messages with a `Queue`, one for everyone with positions, which can lose the oldest); waiting is done in threads of `thread_create`:

- What is there at once; what comes later; limits 0, 50 ms (not before it) and `FOREVER`.
- `resolver_ready` called between the try and the sleep: the module's `read` calls it itself just before it says `ERROR_NOTHING_NOW`, 1,000 times, with `FOREVER`.
- A message too long, then a larger buffer; an empty message; the sender, and a `sender_size` too small, which takes nothing.
- A write bigger than the room, with a slow reader; two writers whose pieces don't mix; the second's limit ends during the first's; a limit that ends halfway says how much went in.
- Two readers of the stream for everyone get all; `ERROR_STREAM_LOST` once, then the oldest that is left.
- `stream_wait` on three streams, on reading and on room, takes nothing; count 0.
- The device removed, and the stream closed, during a read, a write, a wait for a turn and a `stream_wait`: `ERROR_GONE`, and nothing leaks.
- `waits_set_stopped`: a stopped thread leaves, and its turn is free.
- 4 writers and 4 readers, 10,000 messages, each arrives once; also in `make test-threads`.
- `test/pc/misuse.c`: `OK` with 0 bytes. `test/pc/pc-link-tool.sh`: `do resolver read`.

## Documents

`doc/internals/stream.md`, new: the calls, waiting, errors. `doc/internals/resolver.md`: `read`, `write`, `resolver_ready`, the action, "The resolver calls only...", an example of a module with a stream. Code map.
