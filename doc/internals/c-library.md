# C library

The standard C library for programs, in [shared libraries](platform.md#libraries) that the system has in `/rom/lib`. It
is [musl](https://musl.libc.org) 1.2.5: its headers and its functions, with a few changed to use our kernel. It is
being built in parts: this page says what is there now.

- [The libraries](#the-libraries)
- [What differs from standard C](#what-differs-from-standard-c)
- [A program that uses it](#a-program-that-uses-it)
- [How a program starts and ends](#how-a-program-starts-and-ends)
- [The files](#the-files)
- [Building](#building)
- [Adding a function](#adding-a-function)
- [A newer musl](#a-newer-musl)
- [Tests](#tests)

## The libraries

Only `res2h.1` exists. It names no other library, and has:

| Header | |
|---|---|
| `string.h`, `strings.h` | All but `strdup`, `strndup`, `strcoll` and `strxfrm` |
| `ctype.h` | All but the functions that end in `_l` of other locales: there is only one |
| `errno.h` | `errno`, and `strerror`, `strerror_r` and `strsignal` of `string.h` |
| `stdlib.h` | Only `exit`, `_Exit`, `atexit`, `quick_exit`, `at_quick_exit` and `MB_CUR_MAX` |

All of musl's headers are there, so a program that calls anything else compiles, and the linker then says which function
is missing.

It takes 17.5 KB of a program's memory on the Nano, where its file has 24 KB. Each running program has its own copy.

## What differs from standard C

- **Text is always UTF-8.** `MB_CUR_MAX` is 4. The messages are in English.
- **`errno` is one for the whole program**, not for each thread.
- **`atexit` takes 32 functions**, and refuses the next ones. `at_quick_exit` too, as in musl. Two threads must not call
  them at the same time.
- **What a file asks to be called at its start or end isn't called**: GCC's `constructor` and `destructor`.

The first three are so until there is `malloc`, which comes with an `errno` and locks for threads.

## A program that uses it

It is compiled with musl's public headers only, and not the compiler's own:

- `-nostdinc`, and these folders, in this order: `third_party/musl/arch/<processor>`, `third_party/musl/arch/generic`,
  `build/pc/lib/include` or `build/nano/lib/include`, `third_party/musl/include`. The processor is `riscv32`, `x86_64` or
  `aarch64`.
- The kernel's headers, if it needs them, with `-iquote kernel`, so that `<wait.h>` is musl's and `"wait.h"` the
  kernel's.
- `-fPIC -fvisibility=hidden -fno-stack-protector`, as every program.

It is linked with `library/c/start.c` and with the library, such as `-Lbuild/nano/lib -l:res2h.1`. Each program and
library names all the libraries that it uses, since the loader looks only in those.

A test program in `test/programs/` does all that with one line in the `Makefile`:

```
LIBRARIES_c-strings := res2h.1
```

The name begins with `c-`. Without such a line a test program has no C library, as those that test the kernel.

## How a program starts and ends

`library/c/start.c` has the program's `program_entry`. It starts each library, then calls
`main(argc, argv, env)`. The third parameter has the variables that the program was started with, `"NAME=value"`, and
ends with NULL. There is no `getenv` yet.

What `main` returns goes to `exit`, which calls the functions of `atexit`, the last one first, and then ends the program
with [call 1](calls.md). `_Exit` and the kernel's call itself skip those functions.

A library has the way into the kernel from `library_entry`, in `library/shared/gate.c`. It is hidden inside each
library, and a program has its own, in `start.c`.

## The files

| Folder | |
|---|---|
| `third_party/musl/` | musl's files, unchanged, and a `README.md` with the version and the security fixes |
| `library/c/adapted/` | musl's files that are changed here. The first line of each says what |
| `library/c/` | Ours |
| `library/shared/` | Ours too, and compiled into each library, hidden: the way into the kernel, and the mark |
| `library/files.mk` | The libraries of `/rom/lib`, and the files that each is made of |

## Building

`make` builds the libraries for the emulator in `build/pc/lib/`, and `make nano` the board's in `build/nano/lib/`. Both
then [put them in the image](rom.md#the-script) of `/rom`. In the board's image they are without the symbols, from
`build/nano/lib/small/`; the others stay for `addr2line`, so a crash names the function:

```
program: ERROR: c-ends (3) crashed: read from 0x0, in strlen, strlen.c:17 of res2h.1
```

- They are compiled with musl's own flags and `-Os`, on both platforms. Never with the checks of `make test-threads` and
  `make test-memory`: `strlen` and others read a whole word at the end of a text, beyond it.
- `hidden`, which in musl keeps a function inside the library, does nothing here (`library/c/adapted/features.h`):
  another of our libraries may need it. That costs 0.6 KB.

## Adding a function

1. Copy its file from musl to the same place in `third_party/musl/`, and add it to `library/files.mk`. If musl's page
   lists a security fix for it, apply it and write that in the `README.md` there.
2. If it must be changed, put it in `library/c/adapted/` instead, with what changed in the first line.
3. Nothing may call Linux: `test/pc/c-library.sh` fails if an instruction in the library does. The linker refuses a
   library that needs a function that it doesn't have.

A new header in `library/c/adapted/` takes the place of musl's, but `ccache` doesn't notice it and gives back the old
objects: build once with `CCACHE_RECACHE=1 make`.

## A newer musl

1. Copy the same files from it over those of `third_party/musl/`.
2. Compare the old and the new version of each file that is in `library/c/adapted/`, and bring the changes there by hand.
3. Look at the security fixes again, and update the `README.md`.

## Tests

- `test/kernel/c-library.c`, on both: the functions, with `test/programs/c-strings.c`; starting and ending, two programs
  at once and a crash inside the library, with `c-ends.c`.
- `test/user/c-library.py`, on both: with the system's own `/rom`, and the name of the function that crashed.
- `test/pc/c-library.sh`: no call to Linux, the libraries in the image, and a program without its library.
