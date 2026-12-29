# The resolver's `opened`: opens that take long (7.15a)

Goal: a module can say "not yet" to an open, and `stream_open` and `db_open` wait for it, with the time limit that they take and ignore today. First of the series 7.15; needs nothing of `net`.

Decisions: `modules/kernel/resolver.md` "`opened` says if an open has finished (7.15)".

## Interface (`kernel/resolver/resource.h`)

```c
    /* Can be NULL: open at once. OK, ERROR_NOTHING_NOW (not yet: the module calls resolver_ready when
     * that changes), or why it failed. Never waits. Asked again for each open, also of one that is open. */
    Error (*opened)(Resource *resource);
```

## How

- One function for both, in `kernel/resolver/waits.c` or a small file of its own: `Error open_wait(OpenResource *open, uint32_t limit_ms)`. The loop at the top of `waits.h`, with a `WaitItem` of the resource. Each try is between `resolver_begin` and `resolver_end`. No turn is taken: two opens of one resource may ask together.
- `stream_open` (`kernel/resolver/stream.c`): after `resolver_open`, before `memory_stream_join` and `draft_open`, which reads the values. `db_open` (`database.c`): after `resolver_open`, before `open_values`.
- An error, the time limit, `ERROR_STOPPED` or `ERROR_GONE`: `resolver_close`, and that error. The module sees only its `close`.
- `limit_ms` 0 tries once: `ERROR_TIME_LIMIT`, as the other calls. Correct the comments of `stream.h` and `database.h` ("does nothing yet", "no effect yet").
- `resolver_open` itself doesn't wait: `block_open`, links and `do resolver find` don't use `opened`.
- **Kshell** opens with a limit of 0 (`kshell/commands-contents.c:174`, `:244`, `:403`): give 10 s, in the thread where the command already runs. If the thread isn't one of `thread_create`, only 0 is allowed: check which it is.

## Tests

`test/kernel/open-waits.c`, both platforms, with a module of the test:

- Ready at once; after 50 ms, from another thread; failed at once and later; never, with a limit: the time, and `close` called once. 0 with "not yet". Without `opened`: as today.
- The same for a stream, a database, and a database opened as text: `list` and `get` aren't called before it is ready.
- Two threads open the same resource: both wait, both get it; one gives up and the other goes on.
- `resolver_remove` during the wait: `ERROR_GONE`. A wake before the sleep isn't lost: 10,000 rounds with a thread that calls `resolver_ready` at once.
- `resolver_ready` without a change: it goes on waiting, and the limit is still the first one.

`make test-all`, `make test-threads`.

## Documents

`doc/internals/resolver.md` (`opened`, with an example), `stream.md` and `database.md` (the limit), `doc/user/api.md` if it says that the limit does nothing. Code map of `modules/kernel/resolver.md`, and "not built yet" there.
