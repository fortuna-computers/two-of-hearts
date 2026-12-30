# System

The module `system` (`kernel/system.c`) has the small devices, and keeps the time that they and the files
show. It has no header: everything is reached by a path. Programs too can open them, as any
[stream](stream.md) or [database](database.md).

| Path | What it is |
|---|---|
| [`/dev/clock`](#devclock) | a database: the date and time |
| [`/dev/power`](#devpower) | a stream to write: restarts the computer |
| [`/dev/random`](#devrandom) | a stream to read: random bytes |
| [`/dev/null`](#devnull) | a stream that takes everything and has nothing |

`/dev/log` isn't built yet.

Nothing is inside them: `/dev/clock/x` is `ERROR_FILE_NOT_FOUND`. None of them ever waits.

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
true when somebody sets the time.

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
- Without a chip, the time starts at 2026-01-01, not trusted, and can be set all the same.
- A chip that shows a time before 1970 or after 9999 is ignored, with an error in the log.
- In the emulator the count stops while the PC sleeps, so the time falls behind until the next restart.

Files get their dates from the same time, through [`clock_now`](clock.md#clock_now).

## /dev/power

Write `restart`, with or without a newline, in one write. It returns, and then the computer restarts:

```c fragment
stream_write(power, "restart", 7, NULL, 0);
```

- The programs are stopped and the cards saved first, as in kshell's `restart`.
- Anything else is `ERROR_BAD_REQUEST`. `ERROR_NO_MEMORY`: there is no memory for the thread that does it.
- Of several restarts at once, only the first counts.
- Opening it only to read is `ERROR_NOT_SUPPORTED`.

### kernel_restart

```c fragment
_Noreturn void kernel_restart(void);
```

In `kernel/kernel.h`, for the kernel's own code: ends the programs, saves the cards, stops the drivers, sends
the rest of the log and restarts. If a restart has already begun, it only sleeps until it comes. Not from an
interrupt, nor in a thread of a program, since it waits for the programs to end.

## /dev/random

Each read fills all that was asked, with the platform's [`random_bytes`](platform.md#random_bytes). Opening it
to write is `ERROR_FILE_READ_ONLY`.

## /dev/null

A write takes everything. A read is `ERROR_STREAM_END`.

## Looking

The [part](parts.md) `system` has two values, which can't be set:

- `time`: as it was last set, or read from the chip. It doesn't go on, since a part only shows what is in
  memory; the time now is in `/dev/clock`.
- `trusted`: as in `/dev/clock`.
