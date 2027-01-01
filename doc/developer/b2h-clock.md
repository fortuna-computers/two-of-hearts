# b2h-clock.h

The date and time, and the time since the computer started (`library/base2h/clock.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

## What holds for all

Times are microseconds. The date is in UTC; the computer's time zone is a [setting](../internals/system.md#the-time-zone).
Errors are the kernel's [`Error`](../user/api.md#errors).

## Functions

- [b2h_clock_get](#b2h_clock_get), [b2h_clock_set](#b2h_clock_set), [b2h_clock_uptime](#b2h_clock_uptime)

## b2h_clock_get

### Synopsis

```c fragment
Error b2h_clock_get(int64_t *time_us);
```

### Description

The time now, since 1970. Right after a power cut it may be wrong, until the network or a program sets it.

### Return value

`OK`.

## b2h_clock_set

### Synopsis

```c fragment
Error b2h_clock_set(int64_t time_us);
```

### Description

Sets the computer's time, and the clock's chip.

### Return value

`OK`. `ERROR_BAD_REQUEST`: before 1970 or after 9999. Any other error: the chip couldn't be set. After an error the time is as it was.

## b2h_clock_uptime

### Synopsis

```c fragment
Error b2h_clock_uptime(int64_t *time_us);
```

### Description

The time since the computer started. It never jumps, also when the date is set, so it is the one to measure with. It is cheap enough to ask at each frame of a game: about 66 us on the Nano.

### Return value

`OK`.

## Example

Waits until half a second has passed:

```c
#include "base2h/base2h.h"
#include "res2h/res2h.h"

int main(void)
{
    int64_t start, now;

    if (b2h_clock_uptime(&start) != OK)
        return 1;
    do {
        res2h_wait(NULL, 0, 10); /* a sleep of 10 ms */
        if (b2h_clock_uptime(&now) != OK)
            return 1;
    } while (now - start < 500000);
    return 0;
}
```
