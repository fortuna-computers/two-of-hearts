# POSIX library

`posix.1`, in `/rom/lib`, has the functions of POSIX for programs that are ported from other systems. Our own programs
don't use it: they have [`res2h`](../developer/res2h.md) and [`base2h`](../developer/b2h-program.md). It is being built
in parts: this page says what is there now.

- [What there is](#what-there-is)
- [Descriptors](#descriptors)
- [Files and folders](#files-and-folders)
- [A program that uses it](#a-program-that-uses-it)
- [What differs from Linux](#what-differs-from-linux)
- [Inside](#inside)
- [Tests](#tests)

## What there is

| Header | |
|---|---|
| `fcntl.h` | `open`, `openat`, `creat`, `fcntl` |
| `unistd.h` | `read`, `write`, `lseek`, `close`, `dup`, `dup2`, `dup3`, `pipe`, `pipe2`, `ftruncate`, `fsync`, `fdatasync`, `getpid`, `getppid`, `_exit`, `sleep`, `usleep`, `getopt`; `access`, `truncate`, `unlink`, `rmdir`, `link`, `symlink`, `readlink`, `chdir`, `fchdir`, `getcwd`, `get_current_dir_name` |
| `sys/stat.h` | `stat`, `lstat`, `fstat`, `chmod`, `fchmod`, `umask`, `mkdir` |
| `dirent.h` | `opendir`, `fdopendir`, `readdir`, `rewinddir`, `closedir`, `dirfd`, `scandir`, `alphasort` |
| `sys/uio.h` | `readv`, `writev` |
| `getopt.h` | `getopt_long`, `getopt_long_only` |
| `stdlib.h` | `getsubopt`, `realpath` |
| `libgen.h` | `basename`, `dirname` |

The headers are musl's, and have all of POSIX: a program that calls anything else compiles, and the linker then says
which function is missing. What is standard C is in the [C library](c-library.md).

On the Nano it takes 19 KB of a program's memory, and its file has 25 KB.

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

## Files and folders

What is done to a file by its path is done to [its folder](folder.md#a-folder-as-a-database), as in
[`b2h-folder.h`](../developer/b2h-folder.md). `remove` and `rename` are in the [C library](c-library.md).

**What `stat` gives:**

| | |
|---|---|
| The type | file, database and block: a file. Folder. Link. A stream: a device (`S_IFCHR`). A pipe (`S_IFIFO`): a stream whose path leads to nothing any more |
| Permissions | `0644`; `0755` for folders and what has the mark `executable`; without the three `w` with `read_only`; `0777` for a link; `0666` for a stream |
| `st_ino`, `st_dev` | [`id` and `device`](folder.md#which-file-it-is). What has none, such as `/` and all in `/dev`: a number made from the full path, and 0 |
| `st_uid`, `st_gid`, `st_nlink` | 1000, 1000 and 1, always |
| `st_mtim`, `st_atim`, `st_ctim` | when it was changed, all three; 0 if not known |
| `st_size` | bytes; of a link, the length of its target |
| `st_blksize`, `st_blocks` | 4096, and the size in pieces of 512 bytes |

- **The marks**: `chmod` keeps only whether the owner may write (`read_only` is not) and, of a file, run it
  (`executable`). The same two come from the permissions that `open`, `creat` and `mkdir` get for something new, less
  those of `umask`.
- **In `/dev`** the folder calls everything a folder, so `stat` opens what is there to know its type.
  `readdir` doesn't, and gives `DT_UNKNOWN`.
- **Links**: at most 8 for one path, and then `ELOOP`. `realpath` gives a path without any.
- **An open folder** is only its path. After it is renamed or removed, `fstat`, `fchdir` and `readdir` after
  `rewinddir` don't find it.
- **`access`** to write something read-only is `EACCES`, and `EROFS` in `/rom`.

On the Nano, of 100 files in one folder:

| | `/tmp` | The card |
|---|---|---|
| `stat` of one | 1.3 ms | 34 ms |
| All the names | 62 ms | 478 ms |
| The names, with `lstat` of each, as `ls -l` does | 195 ms | 4.2 s |

Each of the 8 values that `stat` asks for makes the kernel look for the name in the folder again.

## A program that uses it

It is compiled and linked [as others with the C library](c-library.md#a-program-that-uses-it), and names `posix.1` before
`core.1`, outside of `--as-needed`: it has work to do before `main`, so it must be loaded even if the program calls
nothing of it.

## What differs from Linux

| | Here | Linux |
|---|---|---|
| Permissions, in `chmod`, `open`, `creat` and `mkdir` | two marks; the rest is forgotten, and `chmod` still gives 0 | kept |
| A folder without `w` | can't be written in only in the emulator's folder of the PC | nothing in it can be created or removed |
| `umask` | not for `fopen`, and not handed to the programs started | for all that is created |
| `link` | `EPERM` | works |
| `st_nlink` | 1, also of a folder and of what was removed | the number of names |
| `d_ino` of `readdir` | made from the path: not the `st_ino` of `stat` | the same |
| A name of more than 255 bytes | `readdir` leaves it out, with a line in the log | can't exist |
| `fchmod` after the file was renamed or removed | `ENOENT` | works |
| Links in one path | 8 | 40 |
| Names on a card | `A.txt` is `a.txt`; with `: * ? " < > \|` in it, `EINVAL` | any, but `/` |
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
| `..` in a path | takes away the name before it, also that of a link, or one that isn't there | goes up from where the link leads |
| `getcwd` after `chdir` through a link | has the link's name | where it leads |
| The messages of `getopt` | musl's words | glibc's words |
| `optind` when the last option lacks its value | one past the end, as POSIX says | the end |

## Inside

| File | |
|---|---|
| `library/posix/begin.c` | before `main`: what happens when nobody reads |
| `library/posix/descriptor.c`, `pipe.c` | opening, reading, writing, `dup`, `fcntl`; pipes |
| `library/posix/path.c` | a path from the current folder, and its errors; following links; what is at a path |
| `library/posix/stat.c`, `folder.c`, `listing.c`, `link.c` | what a thing is, and its marks; creating and removing, and the current folder; `readdir`; links |
| `library/posix/own.c` | the program's numbers and its end |
| `library/posix/posix.h` | for these files only |
| `library/posix/names.txt` | all the names that it exports, in order |
| `third_party/musl/src/misc/`, `src/unistd/`, `src/dirent/` | `getopt` and its companions, `basename`, `dirname`, `get_current_dir_name`, `sleep`, `usleep`, `scandir`, `alphasort`, unchanged |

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
