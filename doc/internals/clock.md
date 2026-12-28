# clock.h

The date and time for what keeps files (`kernel/clock.h`): [ramdisk](ramdisk.md) and the
[cards](fs.md). Nobody sets it yet, so what changes gets 2026-01-01.

### clock_set

```c fragment
void clock_set(int64_t (*now)(void), int minutes_east);
```

`now` returns microseconds since 1970, UTC, and may be called by any thread, also with a lock held.
`minutes_east` is the time zone, for the dates on cards, which are in local time: -180 in Brazil.

### clock_now

```c fragment
int64_t clock_now(void);
int clock_minutes_east(void);
```

What was set. Before, always 2026-01-01, and UTC.
