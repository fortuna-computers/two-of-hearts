# b2h-pty.h

The pty: what is between a terminal and the programs in it (`library/base2h/pty.h`). It is a folder with two streams
of bytes, `input` and `output`, and a database, `settings`. What the kernel does with them, such as the echo, editing a
line and Ctrl-C, is in [Internals](../internals/pty.md).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

## What holds for all

What is in the folder is opened with [res2h](res2h.md). The terminal writes keys in `input` and reads the screen's text
in `output`; the programs in it do the reverse.

Errors are the kernel's [`Error`](../user/api.md#errors). Any thread may use these functions.

## Functions

- [b2h_pty_create](#b2h_pty_create)
- [b2h_pty_own](#b2h_pty_own)

## b2h_pty_create

### Synopsis

```c fragment
Error b2h_pty_create(int columns, int rows, char *path, size_t size);
```

### Description

For a terminal. Creates a pty of `columns` by `rows`, each from 1 to 1,000, in this program's own `shared`, named
`pty1`, or the next free number. `path`, which holds `size` bytes, gets its folder, such as
`/proc/7/shared/pty1`.

The terminal gives the programs that it starts the variable `TERMINAL` with this path
([b2h_program_set_env](b2h-program.md)). The pty goes away with `res2h_remove` of its folder, or when the terminal
ends; then who reads or writes its streams gets `ERROR_GONE`.

### Return value

`OK`; `ERROR_BAD_REQUEST`: the size of the terminal, or the path doesn't fit in `size`, and then nothing is created;
`ERROR_NO_MEMORY`.

## b2h_pty_own

### Synopsis

```c fragment
const char *b2h_pty_own(void);
```

### Description

The folder of the terminal where this program runs, from the variable `TERMINAL`. It doesn't look whether the folder is
there.

A program in front of the terminal hears of its new size by the signal [`resized`](b2h-signal.md#b2hsignal).

### Return value

The path, or NULL: no terminal (the variable isn't there, or is empty). The text is good until the variable is
changed.

## Example

A program that says how wide its terminal is:

```c
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

int main(void)
{
    const char *terminal = b2h_pty_own();
    char path[1024];
    Database *settings;
    int64_t columns;

    if (!terminal || strlen(terminal) + sizeof "/settings" > sizeof path)
        return 1;
    strcat(strcpy(path, terminal), "/settings");
    if (res2h_db_open(path, OPEN_READ, &settings, NULL, 0) != OK ||
        res2h_db_get_int(settings, "columns", &columns) != OK)
        return 1;
    res2h_db_close(settings);
    return (int)columns;
}
```
