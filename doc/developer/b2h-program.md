# b2h-program.h

The program itself: its input and output, its variables and its current folder (`library/base2h/program.h`). What
it is told while it runs is in [b2h-signal.h](b2h-signal.md).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`. A program that uses it also names `res2h.1`, which it needs:
[how a program is linked](README.md#building-it). The arguments of a program come in `main`.

- [Functions](#functions)
- [The variables](#the-variables)
- [The current folder](#the-current-folder)
- [Example](#example)

## Functions

- [b2h_program_input, _output, _error](#b2h_program_input-_output-_error)
- [b2h_program_env](#b2h_program_env), [b2h_program_set_env](#b2h_program_set_env)
- [b2h_program_folder](#b2h_program_folder), [b2h_program_set_folder](#b2h_program_set_folder)
- [b2h_program_full_path](#b2h_program_full_path)

## b2h_program_input, _output, _error

### Synopsis

```c fragment
Stream *b2h_program_input(void);
Stream *b2h_program_output(void);
Stream *b2h_program_error(void);
```

### Description

The streams that the program that started this one handed over as `input`, `output` and `error`. One that wasn't given,
or isn't a stream, is `/dev/null`: reading `input` then gives `ERROR_STREAM_END`, and what is written goes nowhere. So a
program needs no check. They are read and written with [`res2h`](res2h.md#res2h_stream_read), and each call gives the
same one, also to several threads. Don't close them.

### Return value

The stream. NULL only if not even `/dev/null` can be opened, such as without memory.

## The variables

A program gets the variables of whoever started it, as texts `NAME=value`. The functions below are those of `getenv`,
`setenv` and `unsetenv`. Ported programs may use those names, and `putenv`, `clearenv` and `environ`, which are in the same
library and see the same list (declared in `stdlib.h` and `unistd.h`). They have no lock: change them while no other
thread uses them.

## b2h_program_env

### Synopsis

```c fragment
const char *b2h_program_env(const char *name);
```

### Return value

The value of the variable, good until it is changed. NULL if there is none, or if `name` is NULL, empty or has `=`.

## b2h_program_set_env

### Synopsis

```c fragment
Error b2h_program_set_env(const char *name, const char *value);
```

### Description

Sets the variable, in place of what it had. With `value` NULL, removes it.

### Return value

`OK`, also if there was none to remove. `ERROR_BAD_REQUEST` for a `name` that is NULL, empty or has `=`.
`ERROR_NO_MEMORY`.

## The current folder

The folder from which short paths begin, such as `song.mp3`. It is the one given at the start, as a full path without
`.`, `..`, `//` or a `/` at the end (`/` if that wasn't a full path). All the other functions of `res2h` and `base2h` take
only full paths: make one with `b2h_program_full_path`. It has no lock: change it while no other thread uses it.

## b2h_program_folder

### Synopsis

```c fragment
const char *b2h_program_folder(void);
```

### Return value

The current folder, good until the next change.

## b2h_program_set_folder

### Synopsis

```c fragment
Error b2h_program_set_folder(const char *path);
```

### Description

Changes the current folder, to a full path or one from the current folder. The folder must be there: it follows links,
and keeps their names, so that `..` goes back by the text. After an error nothing changes.

### Return value

`OK`, or the errors of [`b2h_folder_open`](b2h-folder.md#b2h_folder_open), and `ERROR_FILE_BAD_NAME` for a path that is
empty or too long.

## b2h_program_full_path

### Synopsis

```c fragment
Error b2h_program_full_path(const char *path, char *full, size_t size);
```

### Description

Puts in `full` the full path of `path`: `song.mp3` gives `/sd/music/song.mp3`, and a full path stays. It takes out `.`,
`..`, `//` and a `/` at the end, looking only at the text, as the kernel does; `..` in `/` stays there. The path needs not
exist. `path` and `full` may be the same memory.

### Return value

`OK`. `ERROR_FILE_BAD_NAME` for an empty path, or a result of more than 1,023 bytes. `ERROR_BAD_REQUEST` if it doesn't fit
in `size`, and then nothing is written.

## Example

Writes the folder where it is, and the variable `HOME`:

```c
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

static void line(const char *text)
{
    res2h_stream_write(b2h_program_output(), text, strlen(text), NULL, FOREVER);
    res2h_stream_write(b2h_program_output(), "\n", 1, NULL, FOREVER);
}

int main(void)
{
    const char *home = b2h_program_env("HOME");

    line(b2h_program_folder());
    line(home ? home : "(no HOME)");
    return 0;
}
```
