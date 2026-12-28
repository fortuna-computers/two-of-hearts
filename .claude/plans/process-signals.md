# `signals` (7.8c1)

Goal: `/proc/12/signals`: "stop", and a parent that hears how its children ended. After 7.8b2 and 7.5b3.

Decisions: DECISIONS "Every program has `signals` from the start", ""stop" is only a request", "`signals` is one for the program, and the C library reads it", "Programs go on when their parent ends...", "The small choices of `process` (7.8)" (the forms of `ended`); `modules/kernel/process.md` "The plan of `process` (7.8)".

## The stream

A stream in memory (7.5b3) in each `Process`: messages, the largest 64 bytes, a queue of 4 KB, taken at the first message or open. In the folder of 7.8a4, as `signals`.

- Messages are texts without a zero: `stop`, `ended 14 0`, `ended 14 crash`, `ended 14 stopped`. The sender is `""` for the kernel's own, and the number for a program's, so nobody can pretend that a child has ended.
- **Opened**: from the first time that a thread of the process itself opens it to read (`process_self` in the folder's `open`). Someone else's open doesn't count. It stays so after the close.
- **"stop" before that** ends the program, as `ended 14 stopped`, and isn't kept. This needs a look at each message before it goes in, so `MemoryStreamOptions` gets `Error (*check)(void *owner, const void *message, size_t size, bool *keep)` with its `owner`, called without the stream's lock; NULL for other streams.
- Any other message is kept, whoever sends it.
- Full: a program that writes waits, as in any stream. The kernel never does: the message is lost, with a warning in the log that names the program.
- `Error process_tell(int number, const char *message)`, the kernel's own way in, which also goes through `check`.
- `process_replace` (7.8e2) makes it "not opened" again.

## The end of a process

In this order: its locks and handles; `ended` to its parent, if it is there; its children.
- Children without `ends_with_parent`: `parent` 0.
- With it: `stop`, and by force 2 seconds later if they are still there. One thread of the module, `process`, does what waits: a list of number and time. The number may be of another program by then: compare the `Process`, held by a user. Where the module starts the thread: after the drivers, as `fs_start` (OPEN_QUESTIONS "Where the threads of modules start").
- Ctrl-C isn't here: kshell and the shell write "stop".

**The computer stops**: `processes_end` first sends `stop` to all, waits at most 2 seconds for them to end, then ends the rest by force. `kernel_stop` and `kernel_restart` call it already, and `/dev/power` through them. With only simple programs it takes no longer than now. Not after a crash.

## Tests

`test/kernel/process-signals.c`, on both:

- "stop" to a program that never opens it; to one that did, and reads it; sent before it opens, then opened; opened by another program only.
- The three forms of `ended`; a crash while "stop" is on its way; a parent that opens `signals` only after the child ended.
- `ended 14 0` written by another program: the sender shows it.
- A full queue: 200 children of a parent that doesn't read; the warning, and nothing hangs.
- The parent finishes, crashes, is stopped: children of both kinds, grandchildren too; one that ignores "stop" ends after 2 s, not before.
- The computer stops with one program that answers "stop" in 100 ms (it gets to save) and one that doesn't.
- 50 programs that start and stop each other for 10 s; no leaks; `make test-threads`.

## Documents

`process.md`: "`signals`", with the table of messages; `calls.md`; `memory-stream.md`: `check`. Code map.
