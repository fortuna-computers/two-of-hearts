# Developer documentation

How to write programs for Two of Hearts, in C.

There is no SDK yet: programs are compiled in this repository, as its test programs are.

- [res2h.h](res2h.md): opens, reads and changes anything by its path: files, folders, settings and devices
- [b2h-program.h](b2h-program.md): the program itself: its input, output, variables and current folder
- [b2h-process.h](b2h-process.md): starts other programs, joins them with pipes, waits for them and stops them
- [b2h-signal.h](b2h-signal.md): what a program is told while it runs, such as "stop"
- [b2h-communication.h](b2h-communication.md): messages and shared memory between programs, and a program's name
- [b2h-pty.h](b2h-pty.md): the pty, between a terminal and the programs in it
- [b2h-thread.h](b2h-thread.md): threads, which run parts of a program at the same time, and locks for them
- [b2h-folder.h](b2h-folder.md): folders and links
- [b2h-keyboard.h](b2h-keyboard.md): the keys that are pressed, and the layout
- [b2h-mouse.h](b2h-mouse.md): the mouse's movements, buttons and wheel
- [b2h-settings.h](b2h-settings.md): a program's settings, read with a default and saved
- [b2h-sound.h](b2h-sound.md): samples, notes, the volume and a beep
- [b2h-network.h](b2h-network.md): the network: connections, servers, the addresses of a name, and UDP
- [b2h-wifi.h](b2h-wifi.md): the networks in range, joining one and forgetting one
- [b2h-bluetooth.h](b2h-bluetooth.md): Bluetooth keyboards and mice: searching, pairing, forgetting, and the radio
- [b2h-clock.h](b2h-clock.md): the date and time, and the time since the start
- [b2h-power.h](b2h-power.md): restarts the computer, or turns it off
- [b2h-random.h](b2h-random.md): random bytes
- [b2h-log.h](b2h-log.md): writes in the log
- [soundfiles](soundfiles.md): reads sound files: WAV, MP3, MOD, XM and MIDI
- [terminal.h](terminal.md): the core of a terminal: text with codes becomes cells to show, and keys become bytes

## The libraries

A program doesn't call the kernel by itself. Two libraries of our own do it:

- **`res2h`**, the resource library, knows only resources. A resource has a full path, such as `/sd/song.mp3` or
  `/dev/clock`, and is a stream, a block or a database. Its functions begin with `res2h_`, and most are nearly a call of
  the kernel.
- **`base2h`**, our C library, knows what each thing is, such as a folder, a program or a sound. Its functions begin with
  `b2h_`. So far: the program itself, other programs, signals, threads and locks, folders and links, the keyboard and the
  mouse, settings, sound, the network, Wi-Fi, Bluetooth, the clock, restarting and turning off, random bytes, the log,
  messages, shared memory and ptys.

`res2h` also has the part of the [standard C library](../internals/c-library.md) that needs no files: `malloc`, `strlen`,
`qsort` and the like. `fopen` and the rest of `stdio.h` are in [`core.1`](../internals/c-library.md#files), for ported
programs; `printf`, `scanf` and `assert` are those of [standard C](../internals/c-library.md#formats-and-decimals).
`sin`, `sqrt` and the rest of `math.h` are in [`math.1`](../internals/c-library.md#mathematics), complex numbers in
[`rare-math.1`](../internals/c-library.md#long-double-and-complex-numbers),
and [regular expressions](../internals/c-library.md#regular-expressions), wide characters and `iconv` in `text.1`. Others are for one job, such as
[`soundfiles`](soundfiles.md), for sound files. How all the libraries fit together is in
[Internals](../internals/README.md).

## Streams, blocks and databases

| | What it is | For example |
|---|---|---|
| Stream | Bytes or messages, read and written in order | The keys that are pressed, the log, a file |
| Block | Bytes at any position | A file, memory that programs share |
| Database | Values with names | Settings, a folder, a TOML or JSON file |

A file can be opened as any of the three, and a folder is a database of what is in it. So a program needs to learn only
these three ways, whatever it uses.

## A whole program

It counts how many times it was started, and keeps the number in a file:

```c
#include <stdlib.h>
#include <string.h>

#include "res2h/res2h.h"

#define PATH "/tmp/times.toml"

static void fail(Stream *output, Error error)
{
    const char *text = res2h_error_text(error);

    res2h_stream_write(output, text, strlen(text), NULL, FOREVER);
    exit(1);
}

int main(void)
{
    Stream *output;
    Database *file;
    int64_t times = 0; /* if there is no number yet */

    if (res2h_get_inherited_stream("output", &output) != OK)
        return 1;

    Error e = res2h_db_open(PATH, OPEN_WRITE | OPEN_CREATE, &file, NULL, 0);
    if (e != OK)
        fail(output, e);
    res2h_db_get_int(file, "times", &times);
    res2h_db_set_int(file, "times", times + 1);
    e = res2h_db_close(file); /* saves it */
    if (e != OK)
        fail(output, e);

    if (times > 0)
        res2h_stream_write(output, "again\n", 6, NULL, FOREVER);
    else
        res2h_stream_write(output, "the first time\n", 15, NULL, FOREVER);
    return 0;
}
```

## Building it

A program in `test/programs/` whose name begins with `try-`, `library-` or `c-` gets the libraries with one line in the
`Makefile`:

```
LIBRARIES_try-times := res2h.1
```

One that also uses `base2h` names both, `base2h.1 res2h.1`, and is linked with `-l:base2h.1 -l:res2h.1`.

`make test-build` then makes `build/pc/test/programs/try-times.prog`, for the emulator, and `make nano-tests` makes
`build/nano/programs/try-times.prog`, for the board. To run it in the emulator that is open, and see its output:

```sh
scripts/pc-link.py run build/pc/test/programs/try-times.prog
```

With `--nano` it runs on the board; more in [PC tool](../user/pc-link.md). One that reads the keyboard or writes on the
screen needs [`do init stop`](../internals/init.md#without-it) before, since the shell has them. How the compiler and the linker are called is in
[C library](../internals/c-library.md#a-program-that-uses-it).

`test/programs/try-res2h.c` is a larger example: it uses one file as a stream, as a block and as a database,
copies and renames it, and creates a database in `/shared`.
