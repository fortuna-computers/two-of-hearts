# System

The module `system` (`kernel/system.c`) has the small devices, and keeps the time that they and the files
show. It has no header: everything is reached by a path. Programs too can open them, as any
[stream](stream.md) or [database](database.md). With `base2h` there are functions for the
[clock](../developer/b2h-clock.md), [restarting and turning off](../developer/b2h-power.md), [random bytes](../developer/b2h-random.md)
and [the log](../developer/b2h-log.md).

| Path | What it is |
|---|---|
| [`/dev/clock`](#devclock) | a database: the date and time |
| [`/dev/power`](#devpower) | a stream to write: restarts the computer, or turns it off |
| [`/dev/random`](#devrandom) | a stream to read: random bytes |
| [`/dev/null`](#devnull) | a stream that takes everything and has nothing |
| [`/dev/log`](#devlog) | a stream: the lines of the log, and writing more |

Nothing is inside them: `/dev/clock/x` is `ERROR_FILE_NOT_FOUND`. None of them ever waits, except `/dev/log`: a
read for the next line, and a write for its turn.

## /dev/clock

| Key | Type | Can be set |
|---|---|---|
| `time` | text, such as `"2026-12-28T12:34:56.789012Z"` | yes |
| `time_us` | whole number, microseconds since 1970 | yes |
| `uptime` | whole number, microseconds since the start | no |
| `trusted` | true or false | no |

All in UTC. `time` and `time_us` are the same time in two forms, so set only one of them. `uptime` never
jumps when the time is set.

`trusted` is false until the time is known: after a power cut the clock's chip may have lost it. It becomes
true when somebody sets the time, which the kernel does by itself when there is a network.

```c fragment
Database *db;
int64_t now;

if (db_open("/dev/clock", OPEN_WRITE, &db, NULL, 0) == OK) {
    db_get_int(db, "time_us", &now);
    db_set_text(db, "time", "2026-12-28T12:00:00Z");
    Error e = db_close(db); /* sets it */
}
```

What the flush refuses, and then nothing changes:

- `ERROR_NOT_FOUND`: another key.
- `ERROR_NOT_SUPPORTED`: `uptime` or `trusted`.
- `ERROR_BAD_REQUEST`: another type, a text that isn't a date, a time before 1970 or after 9999, both keys at
  once, or removing or moving one.
- Any other: the chip couldn't be set.

Who [subscribed](database.md#hearing-of-changes) to `time`, `time_us` or `trusted` hears when the time is
set, not that it goes on.

### Where the time comes from

- The [clock's chip](drivers.md#rtch) is read once, when its driver announces it. From then on the kernel
  counts by itself, so asking for the time is fast and never waits for a driver.
- If the driver restarts, the chip is read again. While it is away the kernel goes on counting.
- Setting the time sets the chip first. If that fails, nothing changes.
- The [clock from the internet](net.md#the-clock-from-the-internet) sets it as a program would, through `/dev/clock`.
- Without a chip, the time starts at 2026-01-01, not trusted, and can be set all the same.
- A chip that shows a time before 1970 or after 9999 is ignored, with an error in the log.
- In the emulator the count stops while the PC sleeps, so the time falls behind until the next restart.

Files get their dates from the same time, through [`clock_now`](clock.md#clock_now).

### The time zone

`time_zone` under `[system]` in [`/settings/system`](settings.md) is the difference from UTC: `"+HH:MM"` or `"-HH:MM"`,
from `"-12:00"` to `"+14:00"`. The default is `"+00:00"`, and there is no summer time.

`system` reads it at the start, before any program runs, and subscribes to it, so a change counts at once, wherever it
comes from. It goes to [`clock_set_zone`](clock.md#clock_set_zone). With anything else the log has an error, and the
zone is UTC. `/dev/clock` is always in UTC.

## /dev/power

Write `restart` or `off`, with or without a newline, in one write. It returns, and then the computer restarts, or
closes everything so that the power can be turned off:

```c fragment
stream_write(power, "restart", 7, NULL, 0);
```

- The programs are stopped and the cards saved first, as in kshell's `restart` and `off`.
- Anything else is `ERROR_BAD_REQUEST`. `ERROR_NO_MEMORY`: there is no memory for the thread that does it.
- Of several at once, also a restart and an off, only the first counts.
- After `off` a board still has power, and [says so](nano.md#turning-off); the emulator [ends](emulator.md#starting-and-stopping).
- Opening it only to read is `ERROR_NOT_SUPPORTED`.

### kernel_restart

```c fragment
_Noreturn void kernel_restart(void);
_Noreturn void kernel_restart_empty(void);
```

In `kernel/kernel.h`, for the kernel's own code: ends the programs, saves the [settings](settings.md#for-the-kernels-modules) that wait and the cards, stops the drivers, sends
the rest of the log and restarts. If a restart has already begun, it only sleeps until it comes. Not from an
interrupt, nor in a thread of a program, since it waits for the programs to end.
After `kernel_restart_empty` only the PC link starts, [for a test](emulator.md#how-a-test-runs).

### kernel_power_off

```c fragment
_Noreturn void kernel_power_off(void);
```

In `kernel/kernel.h`, with the same conditions as `kernel_restart`: ends the programs, saves the settings that wait and
the cards, sends the rest of the log, and calls [`platform_power_off`](platform.md#platform_power_off). Its last line:

```
12.345 kernel: off: the power can be turned off now
```

The drivers go on, since a board needs that of the screen for its message. In the emulator `kernel_stop` comes
afterwards, and stops only them. It waits if a Ctrl-C comes while the off isn't over.

## /dev/random

Each read fills all that was asked, with the platform's [`random_bytes`](platform.md#random_bytes). Opening it
to write is `ERROR_FILE_READ_ONLY`.

```c fragment
unsigned char bytes[16];

if (stream_open("/dev/random", OPEN_READ, &random, 0) == OK)
    stream_read(random, bytes, sizeof bytes, NULL, 0);
```

## /dev/null

A write takes everything. A read is `ERROR_STREAM_END`. For a program that must write somewhere:

```c fragment
stream_open("/dev/null", OPEN_WRITE, &output, 0);
```

## /dev/log

The lines of the [kernel's log](kernel-log.md). A program can [read](#reading) them and [write](#writing) its own.

### Reading

First come the lines still in memory, from the oldest on, then the new ones as they come.

```c fragment
Stream *log;
char lines[4096];
size_t got;

if (stream_open("/dev/log", OPEN_READ, &log, 0) == OK) {
    while (stream_read(log, lines, sizeof lines, &got, FOREVER) == OK)
        show(lines, got); /* whole lines, each with its newline */
    stream_close(log);
}
```

- Every reader gets every line, at its own pace.
- A read gives as many whole lines as fit, at most 4 KB. With no new line it waits, as long as its limit says.
- `ERROR_STREAM_LOST`: the reader fell behind, and the memory no longer has its next line. It comes once; the
  next read goes on from the oldest line that is left.
- `ERROR_STREAM_MESSAGE_TOO_LONG`: not even one line fits. `got` is the size of the next line, which stays. 257
  bytes are enough for any.
- The thread of the log wakes the readers, so whoever logs doesn't wait for them. It has a low priority: a
  thread that keeps the processor busy also delays them.
- It works the same while kshell keeps the lines off the console.
- A reader that logs something for each line it reads never comes to the end.

### Writing

```c fragment
Stream *log;

if (stream_open("/dev/log", OPEN_WRITE, &log, 0) == OK)
    stream_write(log, "ready\n", 6, NULL, FOREVER);
```

```
3.120 player: ready
```

- Each line of the text is a line of the log, also the last one without a newline. Empty lines are ignored.
- **The kernel puts the program's name on it**, so nobody writes in the name of another. What no program writes,
  such as from the kernel's own code, gets the name of the thread that writes.
- As every line of the log, it is cut at 256 bytes, time and name included, and control characters become `?`, a
  zero too.
- A text of more than 4 KB goes in pieces of whole lines. Lines of the kernel may come between two pieces, but other
  writers wait until the whole text is there. That is the only wait, so give a limit.
- A program that is stopped in the middle of a long text ends after the piece that is being written.
- The kernel never adds `ERROR:`. A program that wants it writes it in the text.

## Looking

The [part](parts.md) `system` has three values, which can't be set:

- `time`: as it was last set, or read from the chip. It doesn't go on, since a part only shows what is in
  memory; the time now is in `/dev/clock`.
- `trusted`: as in `/dev/clock`.
- `time_zone`: in minutes east of UTC, so -180 in Brazil.
