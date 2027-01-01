# POSIX library

`posix.1`, in `/rom/lib`, has the functions of POSIX for programs that are ported from other systems. Our own programs
don't use it: they have [`res2h`](../developer/res2h.md) and [`base2h`](../developer/b2h-program.md). It is being built
in parts: this page says what is there now.

- [What there is](#what-there-is)
- [Descriptors](#descriptors)
- [A program that uses it](#a-program-that-uses-it)
- [What differs from Linux](#what-differs-from-linux)
- [Inside](#inside)
- [Tests](#tests)

## What there is

| Header | |
|---|---|
| `fcntl.h` | `open`, `openat`, `creat`, `fcntl` |
| `unistd.h` | `read`, `write`, `lseek`, `close`, `dup`, `dup2`, `dup3`, `pipe`, `pipe2`, `ftruncate`, `fsync`, `fdatasync`, `getpid`, `getppid`, `_exit`, `sleep`, `usleep`, `getopt` |
| `sys/uio.h` | `readv`, `writev` |
| `getopt.h` | `getopt_long`, `getopt_long_only` |
| `stdlib.h` | `getsubopt` |
| `libgen.h` | `basename`, `dirname` |

The headers are musl's, and have all of POSIX: a program that calls anything else compiles, and the linker then says
which function is missing. What is standard C is in the [C library](c-library.md).

On the Nano it takes 10 KB of a program's memory, and its file has 15 KB.

## Descriptors

They are [those of `core.1`](c-library.md#descriptors), so `fopen`, `printf` and `open` share the same numbers: after
`dup2(file, 1)`, `printf` writes in the file.

- **What the parent hands over** is found by its [label](process.md#what-a-program-inherits): `input`, `output` and `error`
  are 0, 1 and 2, and the label `3` is the number 3, and so on. Only the kernel knows whether such a one can be read
  or written, so `F_GETFL` says `O_RDWR`; using it the wrong way is still `EBADF`.
- **`FD_CLOEXEC`** belongs to the number, and `O_APPEND` and `O_NONBLOCK` to what is open, which the numbers of `dup`
  share.
- **`O_NONBLOCK`**: what would wait is `EAGAIN`. It changes nothing in a file.
- **A folder** can be opened only to read. Reading it is `EISDIR`; `dup`, `fcntl`, `fsync` and `close` take it.
- **`readv` and `writev`** are one read or write for the kernel, so what others write doesn't come in between. They
  need memory for all the parts together.
- **A write that nobody will read**, in a pipe whose readers have closed, ends the program, and its parent hears
  `stopped`. So `yes | head` ends. `printf` does it too. Our own programs get an error.

On the Nano `dup2` takes about 1 us, and a `read` of 1 byte from `/dev/null` 51 us, where `res2h_stream_read` takes 42.

## A program that uses it

It is compiled and linked [as others with the C library](c-library.md#a-program-that-uses-it), and names `posix.1` before
`core.1`, outside of `--as-needed`: it has work to do before `main`, so it must be loaded even if the program calls
nothing of it.

## What differs from Linux

| | Here | Linux |
|---|---|---|
| The permissions that `open` and `creat` get | ignored | kept |
| `openat` from an open folder | `ENOTSUP`. A full path and `AT_FDCWD` work | works |
| `O_SYNC`, `O_DSYNC` | `EINVAL`. Call `fsync` | each write waits for the disk |
| `O_SEARCH`, `O_PATH` | only for a folder; otherwise `ENOTDIR` | for anything |
| `O_APPEND` taken off with `F_SETFL` | `EINVAL` if the file was opened with it | works |
| `O_NONBLOCK` | of this program alone | of all that share what is open |
| A write with `O_NONBLOCK` in a pipe that has little room | a part may go in, also of a small one | up to 4,096 bytes, all or nothing |
| `lseek` in a folder | `ESPIPE` | works |
| Locks of files, `F_SETLK` | `EINVAL` | work |
| A size over `SSIZE_MAX` in `read` or `write` | `EINVAL` | `EFAULT` |
| `getppid` after the parent ended | 0 | 1 |
| `..` in a path | takes away the name before it, also that of a link | goes up from where the link leads |
| The messages of `getopt` | musl's words | glibc's words |
| `optind` when the last option lacks its value | one past the end, as POSIX says | the end |

## Inside

| File | |
|---|---|
| `library/posix/begin.c` | before `main`: what happens when nobody reads |
| `library/posix/descriptor.c`, `pipe.c` | opening, reading, writing, `dup`, `fcntl`; pipes |
| `library/posix/path.c` | a path from the current folder, and its errors |
| `library/posix/own.c` | the program's numbers and its end |
| `library/posix/posix.h` | for these files only |
| `library/posix/names.txt` | all the names that it exports, in order |
| `third_party/musl/src/misc/`, `src/unistd/` | `getopt` and its companions, `basename`, `dirname`, `sleep`, `usleep`, unchanged |

- Every function gives -1 and `errno`, which comes from the kernel's [`Error`](drivers.md#errors) by `error_to_errno`.
- A new function has `PUBLIC` before it, and its name in `names.txt`. All else is hidden.

## Tests

`test/kernel/posix.c`, on both, starts the programs `test/programs/posix-*.c`. Each of them is **compared with Linux**:

1. When the tests are built, the same program is compiled for the PC's own Linux and its C library (`-DON_LINUX`), and run. It
   writes a line for each call, such as `close(4): -1 EBADF`, in a new folder of `/tmp`.
2. The lines become a header, `build/pc/test/<name>-linux.h`, which goes inside the program for our system.
3. There the program compares each of its lines with that of Linux. At the first one that differs, both are in the log, and
   the result is the line of the source.

```
posix-descriptors: line 93: open(long_name, O_RDWR): -1 EINVAL
posix-descriptors: Linux says: open(long_name, O_RDWR): -1 ENAMETOOLONG
```

So the Nano is compared too. `test/programs/posix-compare.h` has what they use:

| | |
|---|---|
| `CALL(call)` | the call and what it gives |
| `SAY(format, ...)` | any other line |
| `CALL_OURS(ours, call)`, `SAY_OURS(ours, ...)` | where we differ on purpose: we must give `ours`, and Linux's line is ignored. A comment says why |
| `MUST(condition)` | what isn't compared, but must be so |
| `start_itself`, `result_of_child` | the same program again, for what needs two |

- One call in each line: C doesn't say which of several arguments comes first.
- Nothing that changes from run to run may be in a line, such as the number of a program or a time.
- What Linux can't tell, such as what was handed over as `3`, has a letter as its argument, and runs only on our system.
- A new program needs only its line in the `Makefile`, such as
  `LIBRARIES_posix-descriptors := posix.1 core.1 base2h.1 res2h.1`, and the include of its header.

`test/pc/library-names.sh` compares `names.txt` with what the library exports.
