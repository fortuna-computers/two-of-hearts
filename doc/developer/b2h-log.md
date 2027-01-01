# b2h-log.h

The [log](../internals/system.md#devlog) of the computer, where a program writes what helps to find what went wrong (`library/base2h/log.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

## What holds for all

Errors are the kernel's [`Error`](../user/api.md#errors). To read the log, open `/dev/log` with `res2h`.

## Functions

- [b2h_log](#b2h_log)

## b2h_log

### Synopsis

```c fragment
Error b2h_log(const char *text);
```

### Description

Writes the text, of one or more lines, with no newline needed at the end. The kernel puts the time and the program's name on each line, and cuts one at 256 bytes, both included. Empty lines are ignored.

### Return value

`OK`, also for an empty text. `ERROR_TIME_LIMIT`: others kept the log busy for 1 s.

## Example

Writes a line such as `3.120 player: ready`:

```c
#include "base2h/base2h.h"

int main(void)
{
    return b2h_log("ready") == OK ? 0 : 1;
}
```
