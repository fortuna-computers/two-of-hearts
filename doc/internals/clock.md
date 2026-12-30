# clock.h

The date and time for what keeps files (`kernel/clock.h`): [ramdisk](ramdisk.md) and the
[cards](fs.md). The module [`system`](system.md#where-the-time-comes-from) gives it the time and the
[time zone](system.md#the-time-zone). With a network, the time comes [from the internet](net.md#the-clock-from-the-internet).

### clock_set_source

```c fragment
void clock_set_source(int64_t (*now)(void));
```

`now` returns microseconds since 1970, UTC, and may be called by any thread, also with a lock held.
`system` calls this at the start; a test may give a clock of its own. NULL: there is no clock.

### clock_set_zone

```c fragment
void clock_set_zone(int minutes_east);
```

The time zone, for the dates on cards, which are in local time: -180 in Brazil. `system` calls
this at the start and at each change of the setting.

### clock_now

```c fragment
#define CLOCK_UNKNOWN /* 2026-01-01 */

int64_t clock_now(void);
int clock_minutes_east(void);
```

The time now, and the zone. Without a clock it is always `CLOCK_UNKNOWN`; without a zone, UTC.
