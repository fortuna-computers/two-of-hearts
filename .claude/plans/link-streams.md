# `pc-link`: the format of the calls, streams and blocks (3.5c1)

Goal: the PC makes the calls for streams and blocks, and what it opened ends with the link. After 7.8e5.

Decisions: `modules/kernel/pc-link.md` "The PC's calls go as a list of values (3.5c)", "Small choices of the calls for resources (3.5c)". What there is today: `doc/internals/pc-link.md` "Requests", `kernel/pc-link/requests.c`.

## The format

A request is `number` and `call` (32 bits each, as now), then the arguments with nothing between them. An answer is `number` and `error`, then the results. `introspect` (call 4) stays as it is.

| Letter | On the line |
|---|---|
| `n` | a whole number, 64 bits. Smaller types and `bool` too; a value that doesn't fit its C type is `ERROR_BAD_REQUEST` |
| `d` | a decimal, 64 bits |
| `t` | a text: its size in 32 bits, then the bytes, without a zero. A zero inside is `ERROR_BAD_REQUEST` |
| `b` | data: the same, with any bytes |
| `N`, `T` | a list of `n` or of `t`: how many in 32 bits, then each |

- Arguments that end early, are left over or are too long: `ERROR_BAD_REQUEST`, and nothing is carried out.
- After the call was made, the answer has all its results, also with an error, since `written`, `needed` and others count then. What wasn't filled in is 0 or empty. When the call wasn't made there are no results: bad arguments, 32 open, no memory, or a call that the PC doesn't have (`ERROR_NOT_SUPPORTED`).
- The shortest message is now 8 bytes. `pc-link.c` drops those under `sizeof(RequestStart)`, 16: that check becomes `introspect`'s own.
- The version in HELLO becomes 2. Update the examples of bytes that have it, in the page and in `test/kernel/pc-link-packet.c`.

## Files

- `kernel/pc-link/signatures.h`, `signatures.c`: only data, also built into `libpc-link.so`: `{ CALL_STREAM_OPEN, "stream_open", "tnn", "n" }`: number, name, arguments, results.
- `kernel/pc-link/values.h`, `values.c`: reads the arguments and writes the results. Only calculates. A text is copied to get its zero.
- `kernel/pc-link/resource-calls.h`, `resource-calls.c`: one function for each call, and the table from number to function. A `static_assert` or a test says that both tables have the same calls.
- `requests.c`: threads, and what happens at the end.

## The calls

With `pc-link`'s `Process` (7.8e5), through the functions with the kernel's memory that 7.8e5 separated in `calls-*.c`. A handle is the number that a program would have.

`stream_open` `tnn`>`n`, `stream_close` `n`>, `stream_read` `nnn`>`b` (handle, size, limit), `stream_read_from` `nnn`>`bnt` (data, got, sender), `stream_write` `nbn`>`n`, `stream_move` `nnn`>`n`; `block_open` `tn`>`n`, `block_close`, `block_read` `nnn`>`b`, `block_write` `nnb`>`n`, `block_size` `n`>`n`, `block_resize` `nn`>.

- `PC_DATA_MAX`, 4,096: the most in one piece. A larger size asked to read is cut to it; a larger write doesn't fit in a message anyway.
- `ERROR_STREAM_MESSAGE_TOO_LONG` gives the length in `got`. A message over 4,096 bytes can't be read by the PC: OPEN_QUESTIONS.
- Not for the PC: `block_map` and the others of the decision.

## Threads

`PC_LINK_WORK_THREADS` are created at the start, as now. `requests_add` creates one more when none is free for the new request, up to `PC_LINK_WORK_THREADS_MAX` (new in each `platform_limits.h`: 32; 4 in `test/small`). They stay. If one can't be created, the request waits for a free one. Idle ones are counted under `requests_lock`: a request that waits takes one of them.

The part gets the value `threads`.

## The end of the link

When the connection ends, or another takes its place (`requests_forget` in `pc-link.c`), a call in progress must not leave anything behind, and the link's own thread must not wait. So one of the work threads does this, before any resource call of the new connection; `introspect` doesn't wait for it:

1. `process_forget_all(number)`: closes the handles, which ends the calls that wait on them, and ends the children.
2. Waits until the old connection's resource calls have returned.
3. `process_forget_all(number)` again, for what those opened or started meanwhile.

Calls that wait on no handle (`db_open`, `res_wait` with 0, 3.5c2) must end too: for a work thread, the function of `waits_set_stopped` (`kernel/resolver/waits.h`) answers true when its request is of a connection that has ended. That function belongs to `process`: look at how 7.8b1 marks the thread of a handle that closes, and let a work thread have the same record, as a thread of `pc-link`'s `Process`. If 7.8e5 didn't prepare it, it is done here. Then wake those threads.

- Also at the end of the link: what is in `pc-link`'s `shared` (7.6b) and its jobs (7.7c), if they are built. Look at what those tasks did, and call it from `process_forget_all`.
- A database not flushed is lost, as in a crash. A PC that ends normally closes its own.

## Tests

`test/kernel/pc-link-values.c`, on both: each letter; the largest and smallest; cut at every byte; left over; a zero in a text; a size of 4 GB; random bytes, 100,000 rounds, only on the PC.

`test/pc/pc-link.c`, which has a PC in the same program:
- Each call, on a file in `/tmp` and a stream of the test's module. Each error. Results together with an error.
- 32 reads that wait for ever, and `introspect` and a write still work once one of them has ended; the 33rd is refused. All get their data.
- The link ends with 31 reads waiting, a write that waits for room, and streams open: all is closed, a new connection works at once, no leaks. The same with a new HELLO in place of the end. 200 rounds; `make test-threads`.
- Kshell opens while a read waits: the answer comes after it closes.

On the Nano: `make nano-test TESTS="pc-link"`. `make test-small`: the budget must hold.

## Documents

`doc/internals/pc-link.md`: "Requests" with the letters, the table of calls and an example in bytes; "The module". `design.md` "PC link", "For the plans": nothing is left. Remove what this settles in OPEN_QUESTIONS, if it is still there. Code map of `pc-link.md`.
