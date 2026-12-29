# Programs use the five devices (7.9d)

Goal: a program uses `/dev/clock`, `power`, `random`, `null` and `log`, the first to go the whole way from a program to a device; writing to `/dev/log` replaces the call `log`. After 7.9c, 7.8b1 (streams) and 7.8b4 (databases). It needs no other part of 7.8.

Decisions: `modules/kernel/system.md`, "The kernel puts the program's name on what it writes to `/dev/log`", "The small choices (7.9)" and "The small choices of writing to `/dev/log` (7.9d)".

## Steps

1. **Who writes.** Two small functions:

```c
/* kernel/process.h: the name of the program that the current thread runs. False if none. */
bool process_own_name(char *name, size_t size);

/* kernel/platform.h: the current thread's name, also of one that thread_create didn't make. */
const char *thread_own_name(void);
```

   - The first copies the name with the lock of the list held, over what `process_self` does (`kernel/process/process.c`). If 7.8d2 is done, `process_self` no longer searches; the copy stays the same.
   - The second: the name in `Thread` on the PC, `pcTaskGetName(NULL)` on the Nano. The Nano already has `running_thread_name` (`platform/nano/thread.c`), for itself only: if it fits, it becomes this one, so that there aren't two. A thread without a name: `"?"`.
2. **`write` of the device `log`** (`kernel/system.c`), and opening with `OPEN_WRITE` is allowed.
   - One call takes at most 4 KB, and whole lines: up to the last newline within them. If the first line alone is longer, it takes that whole line, whatever its length. The last line may have no newline. `stream_write` calls again with the rest (`wait_and_write` in `kernel/resolver/stream.c`), and other writers' turn comes only after the whole text; lines from `log_info` may come in between.
   - `wait_and_write` doesn't look at a stop between two calls that both work. Add that: before each further call, the function of `waits_set_stopped`; `ERROR_STOPPED`, with `*written` as far as it went. Check first whether 7.8b1 already did it.
   - Each line goes through `log_info(name, "%.*s", ...)`, with the length cut to `LOG_LINE_MAX + 1`, as `call_log` does now. `%.*s` ends at a zero, so zeros must become `?` before: a small copy on the stack (`LOG_LINE_MAX + 1` bytes). The log itself changes the other control characters.
   - Empty lines are ignored, and size 0 is `OK`. `from` NULL (the question whether there is room): always `OK`.
   - `system.c` holds no lock of its own around `log_info`. Check that nobody calls the resolver with the lock of the processes' list held, since here the order is resolver, then list.
   - The listener of 7.9c is needed only for readers: who opens only to write shares the same `Resource`, so it may be set for them too; that is fine.
3. **The call `log` goes away**: `CALL_LOG` in `kernel/calls.h` becomes a comment, "3 was log"; `call_log` and its line in `kernel/process/calls.c` go. A program that still uses 3 crashes with `unknown call 3`.
4. **The test programs** keep `LOG` and `log_text`: a function in `test/programs/resources.c` that opens `/dev/log` with `OPEN_WRITE` the first time and keeps the handle. If the open or a write fails, `program_exit(99)`, so that a test sees it. In a program with several threads, `main` must log once before it starts them; say so in the comment.
   - `log_text(p, 0)` still makes the call, with size 0.
5. **Tests that start programs which log** need the resolver and the module, or those programs end with 99. They call only `processes_init` today: `test/kernel/processes.c`, `introspection-programs.c`, `test/platform/stuck.c`, `test/pc/kshell.c`, `kshell-crash.c`, `kshell-system.c`, `test/nano/kshell-program.c`. There, `resolver_init(); modules_init();` instead, since `modules_init` calls `processes_init` (`MODULE(processes_init)`). Those that 7.8 has already changed need nothing.
   - `test/small`: `hello` now opens a stream. Adjust `budget.txt` only if it is needed, and say by how much in the commit.

## Tests

`test/kernel/processes.c`:
- `log-texts`: `two\nlines` is now two lines, `LOG("")` gives none (today it is counted), a zero in the middle is `?`; 200, 256 and 257 letters as today.
- `log-bad-address` and `log-too-long`: still a crash, now in the call `stream_write`, with its number and name.
- A new program with call 3: `unknown call 3`.

`test/kernel/system-log.c` (of 7.9c), from the kernel:
- A write from a kernel thread has that thread's name.
- One line of 10,000 letters: one line, cut. 100 KB in lines of 80: all there and in order, read by a reader at the same time. Texts of only newlines; `\r`; no newline at the end; size 0.
- A line that ends exactly at 4 KB, and one byte before and after it.

New `test/programs/devices.c` and `test/kernel/system-programs.c`, on both. The program does each step and returns the number of the first that failed, 0 if none:
- clock: reads the four keys; sets `time`, reads `time_us`; puts the time back, plus what went by in `uptime`; setting `uptime` is refused. The test compares with the kernel's clock afterwards.
- random: two reads of 32 bytes differ; opening it to write is refused.
- null: a write of 10,000 bytes, and a read that says the end.
- log: opens it to read and write, writes a line, and reads until it finds that line, with its own name in it.
- power: a wrong word is refused.
- Two programs with other names write 1,000 lines each at once: none lost or mixed, each with the right name. In parts, so that the log's 64 KB are enough.
- A program is stopped in the middle of a write of 1 MB: it ends soon, and another can then write.

New `test/programs/restart.c`, which writes `restart` to `/dev/power`: started where 7.9b tests its restart, in the emulator (`test/pc/restart.c` or the one beside it) and on the Nano (`rtc.c`'s way). The computer comes back.

`make test-all`, `make test-threads`, `make test-memory`. On the Nano, measure the kernel's stack in the write (`code_kernel_stack_used`): the resolver and `log_info`'s 740 bytes are together there for the first time. If it changes the picture, update `modules/kernel/process.md` "Small choices of the handles", which has what was measured.

## Documents

- `doc/internals/calls.md`: the row and the section of call 3 go; the drawing of the gate, the example of a bad address and that of `log_text` use another call.
- `system.md`: writing to `/dev/log`, whose name a line gets, and an example of a program for each device. `process.md`, `platform.md`: the two functions. `kernel-log.md`: where the lines of programs come from.
- Code map of `modules/kernel/system.md`.
