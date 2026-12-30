# log.h

The kernel's log (`kernel/log.h`): what happened, one line per call. A call only writes the line
to memory, which keeps the last 64 KB, the platform's [`LOG_SIZE`](platform.md#platform_limitsh); a
thread sends it from there to the console.

```
12.345 kernel: started
12.346 card: ERROR: no answer
```

A line has the seconds since the start, who is talking, and the text. It has at most 256
bytes; a longer one is cut and ends in `...`. Control characters become `?`, so one call
is always one line.

The kernel's code calls the functions below. The lines of programs come from what they write in
[`/dev/log`](system.md#writing), with the program's name.

The log uses a lock, so it can't be called from interrupts or while holding an `irq_lock`.

## When a line reaches the console

The thread `log` has `PRIORITY_LOW`. It sends one whole line at a time, so a packet of the
[PC link](pc-link.md) waits for one line at most, and it sleeps while the port is busy.

- **Whoever logs doesn't wait for the console.** On the Nano a call with a line of 80 characters takes
  24 to 27 µs, 30 at most, alone or in a burst of 100. Such a line needs 270 µs on the cable.
- **On the Nano a line leaves only when no thread of higher priority wants to run.** While one keeps
  the processor busy, the lines wait in memory. A program never does: all have a lower priority.
- **Lines may be lost on the console**, when more than 64 KB wait. It then gets the oldest that is
  left, after a line such as `(120 older lines were lost)`.
- **At a stop, a restart or a kernel crash** the lines that wait are sent first. In a crash the line
  that was leaving may come twice.
- **If the computer freezes without a crash**, the lines that wait never leave.

Before [`log_start`](#log_start), each call sends its own line and returns when the console has it.
What ESP-IDF writes by itself doesn't pass through the log.

## Functions

- [`log_info`](#log_info): logs what happened
- [`log_error`](#log_error): logs what went wrong
- [`log_drain`](#log_drain): waits until the console has all
- [`log_read`](#log_read): copies the newest lines
- [`log_read_from`](#log_read_from): copies the lines from a position on
- [`log_set_listener`](#log_set_listener): says who hears of new lines
- [`log_set_console`](#log_set_console): keeps the lines off the console for a while
- [`log_write_packet`](#log_write_packet): writes a packet of the PC link between the lines
- [`log_write_text`](#log_write_text): writes what a test says between the lines
- [`log_init`](#log_init): prepares the log
- [`log_start`](#log_start): starts its thread
- [`log_crash`](#log_crash): logs a kernel crash

## log_info

### Synopsis

```c fragment
void log_info(const char *part, const char *format, ...);
```

### Description

Logs a line.

### Parameters

- `part`: who is talking, such as `"kernel"`.
- `format`, ...: the text, as in `printf`, without a newline. The compiler checks it.

## log_error

### Synopsis

```c fragment
void log_error(const char *part, const char *format, ...);
```

### Description

The same as `log_info`, with `ERROR:` before the text.

### Parameters

As in `log_info`.

## log_drain

### Synopsis

```c fragment
void log_drain(void);
```

### Description

Sends the lines that wait, in the thread that calls it, and returns when the console has all that
came before the call. For who is about to end or restart the computer: `kernel_stop` and
`kernel_restart` do it last. While the console is off it returns at once.

## log_read

### Synopsis

```c fragment
size_t log_read(char *buf, size_t size);
```

### Description

Copies the newest lines that fit, oldest first. Only whole lines are copied.

After [`parts_crashed`](parts.md#parts_crashed) it takes no lock, and a line may be only half there.

### Parameters

- `buf`, `size`: where to copy, and its size in bytes.

### Return value

How many bytes were copied. No zero is added at the end.

## log_read_from

### Synopsis

```c fragment
Error log_read_from(uint64_t *position, char *to, size_t size, size_t *got);
```

### Description

Copies whole lines from a position on, oldest first, and moves the position after them. It is what
[`/dev/log`](system.md#devlog) reads with. One call copies at most 4 KB, so that whoever logs meanwhile
doesn't wait long. Unlike `log_read`, it isn't for after a crash.

### Parameters

- `position`: in bytes since the start. 0, for a new reader, is the oldest line in memory. Any other value
  must come from an earlier call.
- `to`, `size`: where to copy, and its size in bytes. With `to` `NULL` it only says whether there is something.
- `got`: how many bytes were copied; 0 after an error, but the last below.

### Return value

- `ERROR_NOTHING_NOW`: no line after the position.
- `ERROR_STREAM_LOST`: the line at the position is no longer in memory. The position moved to the oldest one.
- `ERROR_STREAM_MESSAGE_TOO_LONG`: not even one line fits. `*got` is its size, and the position stays.

## log_set_listener

### Synopsis

```c fragment
void log_set_listener(void (*new_lines)(void));
```

### Description

The thread `log` calls the function after new lines, once for all that came since the last time, also while the
console is off. There is one listener: [`system`](system.md#devlog), while somebody has `/dev/log` open.

The function runs with no lock of the log held. It may not log, or it would be called again for ever.

### Parameters

- `new_lines`: the function, or `NULL` for nobody. One last call to the earlier one may still be on its way
  when this returns.

## log_set_console

### Synopsis

```c fragment
void log_set_console(bool on);
```

### Description

While it is off, the lines only go to memory. When the call returns, no line is on its way any more.
When it is turned on again, the console gets an empty line and then, from the thread, those it missed. If the memory no longer has them all, it gets the newest,
after a line such as `(120 older lines were lost)`.

[Kshell](kernel-kshell.md) turns it off while it is open. `kernel_stop` and `kernel_restart`
turn it on. A kernel crash always goes to the console, after the lines that it missed.

### Parameters

- `on`: `false` turns it off. Twice is the same as once.

## log_write_packet

### Synopsis

```c fragment
void log_write_packet(const void *bytes, size_t size);
```

### Description

Writes a packet of the [PC link](pc-link.md), with [`link_write`](platform.md#link_write), so
that it never lands inside a line. It isn't kept in memory, and `log_set_console` doesn't stop
it.

### Parameters

- `bytes`, `size`: the whole packet.

## log_write_text

### Synopsis

```c fragment
void log_write_text(const char *text, size_t size);
```

### Description

For the tests. Writes a text on the console as it is, after the lines that came before it, and neither
inside a line nor inside a packet of the [PC link](pc-link.md). It isn't kept in memory, and `log_set_console` doesn't
stop it. After `parts_crashed` it takes no lock, and doesn't wait for the lines.

### Parameters

- `text`, `size`: the text, without its final zero.

## log_init

### Synopsis

```c fragment
void log_init(void);
```

### Description

The platform calls it once, before anything logs.

## log_start

### Synopsis

```c fragment
void log_start(void);
```

### Description

Starts the thread `log`. `kernel_main` calls it once, right after `pc_link_init`. If there is no memory
for the thread, it is a kernel crash.

## log_crash

### Synopsis

```c fragment
void log_crash(const char *format, va_list args);
```

### Description

Only for `kernel_crash`: sends the lines that wait, then a line with `CRASH:`. It takes no lock, since
the thread that holds it may never run again.

### Parameters

- `format`, `args`: the reason, as in `vprintf`.
