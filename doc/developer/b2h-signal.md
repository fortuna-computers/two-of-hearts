# b2h-signal.h

The messages that a program gets while it runs, such as "stop" (`library/base2h/signal.h`). They come in its
[`signals`](../internals/process.md#signals), which the library reads.

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`: [how a program is linked](README.md#building-it).

A program that does nothing about them is ended by "stop", at once. One that wants to save first does one of two things:
it [reads them](#b2h_signal_read) when it has time, or gives [a function that runs at each](#b2h_signal_on), also in the
middle of a calculation or of a wait. Not both at once.

- [B2hSignal](#b2hsignal)
- [b2h_signal_read](#b2h_signal_read), [b2h_signal_handle](#b2h_signal_handle)
- [b2h_signal_on](#b2h_signal_on)
- [b2h_signal_send](#b2h_signal_send)
- [Example](#example)

## B2hSignal

```c fragment
typedef struct {
    B2hSignalType type;
    B2hEnd child;
    int sender;
    char text[65];
} B2hSignal;
```

| `type` | What happened |
|---|---|
| `B2H_SIGNAL_STOP` | Somebody asks this program to end |
| `B2H_SIGNAL_CONTINUE` | It was paused, and goes on: a program that draws may draw again |
| `B2H_SIGNAL_CHILD_ENDED` | A program that it started ended: see `child` |
| `B2H_SIGNAL_CHILD_PAUSED`, `B2H_SIGNAL_CHILD_CONTINUED` | The same, paused or continued: `child.number` |
| `B2H_SIGNAL_OTHER` | Any other text |

- `child`: as in [`b2h_process_wait`](b2h-process.md#b2h_process_wait).
- `sender`: the number of the program that sent it, or 0 for the kernel. Only the kernel can tell of a child or a
  pause: the same text from a program is `B2H_SIGNAL_OTHER`.
- `text`: as it came.

**A new size of the terminal** is `B2H_SIGNAL_OTHER` with the text `resized` and the sender 0. It comes to the programs in
front, those that Ctrl-C stops, if they read their signals or have a function. Then read `columns` and `rows` in the
terminal's [`settings`](../internals/pty.md#settings). Many changes may give only one signal.

## b2h_signal_read

### Synopsis

```c fragment
Error b2h_signal_read(B2hSignal *signal, uint32_t limit_ms);
```

### Description

Waits for the next signal. From the first call on, also with a limit of 0, "stop" no longer ends the program by itself,
so call it once at the start, and then look often enough.

The end of a child comes here and also to `b2h_process_wait`. Up to 64 signals are kept while threads wait for children;
beyond that the oldest is lost, and the log says so.

### Return value

`OK`. `ERROR_TIME_LIMIT`: none came. `ERROR_NO_MEMORY`. `ERROR_BAD_REQUEST`: they go to a [function](#b2h_signal_on).

## b2h_signal_handle

### Synopsis

```c fragment
Error b2h_signal_handle(Handle **handle);
```

### Description

Gives what to wait on with [`res2h_wait`](res2h.md#res2h_wait), together with other streams. As `b2h_signal_read`, it
keeps "stop" from ending the program. Don't close it, and don't read it.

- **Before each wait, read with a limit of 0 until `ERROR_TIME_LIMIT`.** A signal that a wait for a child has already
  read doesn't make the handle ready.
- No other thread should wait for a child meanwhile: it could take the signal first.

```c fragment
Wait waits[] = { { signals, WAIT_READ }, { HANDLE(keys), WAIT_READ } };

for (;;) {
    while (b2h_signal_read(&signal, 0) == OK)
        handle_signal(&signal);
    if (res2h_wait(waits, 2, FOREVER) == OK && waits[1].ready)
        handle_key(keys);
}
```

### Return value

That of `b2h_signal_read`, without `ERROR_TIME_LIMIT`. After an error `*handle` is NULL.

## b2h_signal_on

### Synopsis

```c fragment
Error b2h_signal_on(void (*function)(const B2hSignal *signal));
```

### Description

From now on each signal runs this function, once and in the order in which they came. It runs in the main thread, which
is interrupted wherever it is and then goes on. It's as a signal handler in Unix, and "stop" no longer ends the program by
itself.

```c fragment
static volatile bool must_stop;

static void on_signal(const B2hSignal *signal)
{
    if (signal->type == B2H_SIGNAL_STOP)
        must_stop = true;
}

b2h_signal_on(on_signal);
while (!must_stop)
    calculate_more();
save();
```

- **Signals that wait to be read** go to the function first, before this call returns.
- **The end of a child** comes here and also to `b2h_process_wait`.
- **Waits of the main thread end early**, with `ERROR_INTERRUPTED`, after the function has run:
  [`b2h_process_wait`](b2h-process.md#waiting-for-the-children), [`b2h_thread_wait`](b2h-thread.md#b2h_thread_wait) and
  [the kernel's](../internals/calls.md#stopping-a-program), such as reading a stream. Simply call again. A signal that comes just before the wait doesn't end it: if only a signal
  can end your wait, give it a limit and look again, or use [`b2h_signal_handle`](#b2h_signal_handle) instead.
- NULL takes the function away. From then on signals wait for `b2h_signal_read`, "stop" too.

### Inside the function

- **No `malloc` or `free`**, nor what uses them: it may have interrupted them, and would wait forever. Of this library,
  these are safe: `b2h_signal_send`, `b2h_process_start`, `b2h_process_stop` and the waits for a child or a thread. Reading
  and writing streams that are already open is safe too. `b2h_pipe_create`, `b2h_process_end`, `_pause`, `_continue`,
  `b2h_thread_start`, `b2h_lock_create` and the folders are not.
- **A wait for a child or a thread only looks**, whatever its limit.
- It never runs inside itself: what comes meanwhile waits until it returns.
- **It may leave by `longjmp`**, and the program must then call `b2h_signal_on` again: until then no signal runs it, and
  none is lost. This is only safe if what it interrupts isn't using `malloc`. A call that it leaves in the middle may also
  leave something open, such as the stream of `b2h_signal_send`.
- It may call `b2h_signal_on`, also with NULL, but only as the last thing it does.

### Return value

`OK`. `ERROR_BAD_REQUEST`: it isn't the main thread. `ERROR_NO_MEMORY`. `ERROR_NOT_SUPPORTED`: a Nano whose kernel has
[no memory protection](../internals/nano.md#memory-protection). After an error there is no function, or still the one before.

## b2h_signal_send

### Synopsis

```c fragment
Error b2h_signal_send(int number, const char *text);
```

### Description

Sends a text to a program, and never waits. `"stop"` is [`b2h_process_stop`](b2h-process.md#b2h_process_stop-_end). Any
other comes to it as `B2H_SIGNAL_OTHER`, and is kept there even if it never reads.

### Return value

`OK`. `ERROR_BAD_REQUEST`: a text that is empty or has more than 64 bytes, or a number under 1. `ERROR_FILE_NOT_FOUND` or
`ERROR_GONE`: no such program. `ERROR_TIME_LIMIT`: too many wait there.

## Example

Counts until somebody stops it, and then says how far it came with its result:

```c
#include "base2h/base2h.h"

int main(void)
{
    B2hSignal signal;
    int count = 0;

    for (;;) {
        while (b2h_signal_read(&signal, 0) == OK)
            if (signal.type == B2H_SIGNAL_STOP)
                return count;
        count++;
    }
}
```
