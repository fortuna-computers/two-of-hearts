# log.h

The kernel's log (`kernel/log.h`): what happened, one line per call. Lines go to the
console and to memory, which keeps the last 64 KB, the platform's
[`LOG_SIZE`](platform.md#platform_limitsh).

```
12.345 kernel: started
12.346 card: ERROR: no answer
```

A line has the seconds since the start, who is talking, and the text. It has at most 256
bytes; a longer one is cut and ends in `...`. Control characters become `?`, so one call
is always one line.

The log uses a lock, so it can't be called from interrupts or while holding an `irq_lock`.

## Functions

- [`log_info`](#log_info): logs what happened
- [`log_error`](#log_error): logs what went wrong
- [`log_read`](#log_read): copies the newest lines
- [`log_set_console`](#log_set_console): keeps the lines off the console for a while
- [`log_write_packet`](#log_write_packet): writes a packet of the PC link between the lines
- [`log_write_text`](#log_write_text): writes what a test says between the lines
- [`log_init`](#log_init): prepares the log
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

## log_set_console

### Synopsis

```c fragment
void log_set_console(bool on);
```

### Description

While it is off, the lines only go to memory. When it is turned on again, the console gets an
empty line and those it missed. If the memory no longer has them all, it gets the newest,
after a line such as `(120 older lines were lost)`.

[Kshell](kernel-kshell.md) turns it off while it is open. `kernel_stop` and `kernel_restart`
turn it on. A kernel crash always goes to the console.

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

For the tests. Writes a text on the console as it is, so that it lands neither inside a line nor
inside a packet of the [PC link](pc-link.md). It isn't kept in memory, and `log_set_console` doesn't
stop it. After `parts_crashed` it takes no lock.

### Parameters

- `text`, `size`: the text, without its final zero.

## log_init

### Synopsis

```c fragment
void log_init(void);
```

### Description

The platform calls it once, before anything logs.

## log_crash

### Synopsis

```c fragment
void log_crash(const char *format, va_list args);
```

### Description

Only for `kernel_crash`: logs a line with `CRASH:` without taking the lock, since the
thread that holds it may never run again.

### Parameters

- `format`, `args`: the reason, as in `vprintf`.
