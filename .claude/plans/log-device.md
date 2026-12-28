# `/dev/log`, reading (7.9c)

Goal: `/dev/log` as a stream that every reader gets whole, from the oldest line in memory on. After 7.9a (the log's thread), 7.9b (the module) and 7.5b (streams: `resolver_ready`, `ERROR_STREAM_LOST`, `ERROR_STREAM_MESSAGE_TOO_LONG`). Writing comes in 7.9d.

Decisions: `modules/kernel/system.md`.

## Steps

1. `kernel/log.h`:

```c
/* Copies whole lines from *position on, at most size bytes, and moves it forward. */
Error log_read_from(uint64_t *position, char *to, size_t size, size_t *got);

/* The log's thread calls it after new lines, with no lock held. NULL: nobody. It may not log. */
void log_set_listener(void (*new_lines)(void));
```

   - The position is a byte since the start, as `written`. Nothing new: `ERROR_NOTHING_NOW`.
   - 0 on the first read means the oldest whole line, without an error. Later, a position whose byte is gone gives `ERROR_STREAM_LOST` once and moves to the oldest whole line.
   - Not even one line fits: `ERROR_STREAM_MESSAGE_TOO_LONG`, with its length in `got`, and the position stays.
   - At most 4 KB for each call, so that whoever logs never waits long for `log_lock`.
   - The thread calls the listener also while the console is off.
2. `kernel/system.c`: the device `log`, with `read` over `log_read_from`. The listener calls `resolver_ready`. Set it while somebody has the device open (`open` and `close`), so that without readers it costs nothing. Opening with `OPEN_WRITE` is `ERROR_NOT_SUPPORTED` until 7.9d.

Check in 7.5b's code that `resolver_ready` doesn't log and that a position of 0 is what a new reader gets.

## Tests

`test/kernel/system-log.c`, for both, with the kernel's stream calls:
- the lines from before the open, then a new one, which wakes a reader that waits;
- two readers get every line, each at its own pace;
- a reader that falls behind: the error once, then whole lines;
- a buffer of 10 bytes; one that ends in the middle of a line gives only whole lines;
- a reader that logs a line for each line it reads doesn't freeze anything;
- closing while another reads.

`test/nano/log-speed.c` (7.9a) with a reader open: the same limits.

`make test-all`.

## Documents

`doc/internals/system.md` (`/dev/log`), `kernel-log.md` (the two functions). The Code map of `modules/kernel/system.md`.
