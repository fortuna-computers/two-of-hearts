# POSIX library

`posix.1`, in `/rom/lib`, has the functions of POSIX for programs that are ported from other systems. Our own programs
don't use it: they have [`res2h`](../developer/res2h.md) and [`base2h`](../developer/b2h-program.md). It is being built
in parts: this page says what is there now.

- [What there is](#what-there-is)
- [Descriptors](#descriptors)
- [Files and folders](#files-and-folders)
- [Named pipes](#named-pipes)
- [Finding and making names](#finding-and-making-names)
- [The user and the system](#the-user-and-the-system)
- [Starting programs](#starting-programs)
- [Waiting for them](#waiting-for-them)
- [Groups](#groups)
- [Signals](#signals)
- [Ctrl-C](#ctrl-c)
- [Waiting for several](#waiting-for-several)
- [Alarms](#alarms)
- [Threads](#threads)
- [Sockets](#sockets)
- [Messages: UDP](#messages-udp)
- [Local sockets](#local-sockets)
- [Names of the network](#names-of-the-network)
- [Interfaces](#interfaces)
- [The terminal](#the-terminal)
- [A program that uses it](#a-program-that-uses-it)
- [What differs from Linux](#what-differs-from-linux)
- [Inside](#inside)
- [Tests](#tests)

## What there is

| Header | |
|---|---|
| `fcntl.h` | `open`, `openat`, `creat`, `fcntl`, `posix_fadvise`, `posix_fallocate` |
| `unistd.h` | `read`, `write`, `lseek`, `close`, `dup`, `dup2`, `dup3`, `pipe`, `pipe2`, `ftruncate`, `pread`, `pwrite`, `fsync`, `fdatasync`, `sync`, `syncfs`, `posix_close`, `getpid`, `getppid`, `_exit`, `sleep`, `usleep`, `getopt`; `access`, `eaccess`, `euidaccess`, `faccessat`, `truncate`, `unlink`, `unlinkat`, `rmdir`, `link`, `linkat`, `symlink`, `symlinkat`, `readlink`, `readlinkat`, `chown`, `fchown`, `lchown`, `fchownat`, `pathconf`, `fpathconf`, `chdir`, `fchdir`, `getcwd`, `get_current_dir_name`; `vfork`, `execl`, `execle`, `execlp`, `execv`, `execve`, `execvp`, `execvpe`, `fexecve`, `setpgid`, `getpgid`, `getpgrp`, `setsid`, `getsid`, `pause`, `alarm`, `ualarm`; `isatty`, `ttyname`, `ttyname_r`, `ctermid`, `tcgetpgrp`, `tcsetpgrp`; `getuid`, `setuid` and all their companions, `getgroups`, `getlogin`, `getlogin_r`, `issetugid`; `gethostname`, `sethostname`, `getdomainname`, `gethostid`, `sysconf`, `confstr`, `getpagesize`, `getdtablesize`, `nice` |
| `pwd.h`, `grp.h` | all but the functions on a `FILE` |
| `utmpx.h`, `utmp.h` | all of it, but nobody is ever there |
| `sys/utsname.h` | `uname` |
| `sys/resource.h`, `sys/times.h` | `getpriority`, `setpriority`, `getrlimit`, `setrlimit`, `getrusage`; `times` |
| `syslog.h` | all of it |
| `signal.h` | all but `sigqueue`, `psiginfo`, and the old `sighold`, `sigignore`, `sigpause`, `sigrelse`, `sigset` and `bsd_signal` |
| `pthread.h` | [all of it](#threads), but `pthread_setconcurrency`, `pthread_setaffinity_np`, `pthread_setattr_default_np` and their companions |
| `semaphore.h` | [all of it](#semaphores) |
| `sched.h` | `sched_yield`, `sched_getscheduler`, `sched_setscheduler`, `sched_getparam`, `sched_setparam`, `sched_get_priority_max`, `sched_get_priority_min`, `sched_rr_get_interval`. What only Linux has, such as `sched_setaffinity`, isn't there |
| `threads.h` | all of C11's, on the functions of `pthread.h`. Here and not in the C library |
| `poll.h` | `poll`, `ppoll` |
| `sys/select.h` | `select`, `pselect` |
| `sys/socket.h` | [TCP and UDP over IPv4](#sockets), and [local sockets](#local-sockets): `socket`, `socketpair`, `connect`, `bind`, `listen`, `accept`, `accept4`, `send`, `recv`, `sendto`, `recvfrom`, `sendmsg`, `recvmsg`, `shutdown`, `getsockname`, `getpeername`, `getsockopt`, `setsockopt`, `sockatmark` |
| `sys/un.h` | the address of a local socket |
| `arpa/inet.h`, `netinet/in.h` | all of them: `inet_pton`, `inet_ntop`, `inet_addr`, `inet_aton`, `inet_ntoa`, `htons` and the like |
| `netdb.h` | [all of it](#names-of-the-network): `getaddrinfo`, `getnameinfo`, `gethostbyname`, `getservbyname`, `getprotobyname` and their companions. Of networks (`getnetbyname`) and in `gethostent` there is never anything |
| `net/if.h`, `ifaddrs.h` | [all of it](#interfaces): `if_nametoindex`, `if_indextoname`, `if_nameindex`, `if_freenameindex`; `getifaddrs`, `freeifaddrs` |
| `termios.h` | all of it |
| `sys/ioctl.h` | `ioctl`, only for [terminals](#the-terminal) |
| `setjmp.h` | `sigsetjmp`, `siglongjmp`; the rest is in the C library |
| `spawn.h` | all of it |
| `sys/wait.h` | `wait`, `waitpid`, `waitid`, `wait3`, `wait4` |
| `stdio.h` | `popen`, `pclose`, `renameat`; the rest is in the C library |
| `sys/stat.h` | `stat`, `lstat`, `fstat`, `fstatat`, `chmod`, `fchmod`, `lchmod`, `fchmodat`, `umask`, `mkdir`, `mkdirat`, `mkfifo`, `mkfifoat`, `mknod`, `mknodat`, `futimens`, `utimensat` |
| `sys/time.h`, `utime.h` | `setitimer`, `getitimer`, only with `ITIMER_REAL`; `utimes`, `futimes`, `lutimes`, `futimesat`; `utime` |
| `sys/statvfs.h`, `sys/statfs.h` | `statvfs`, `fstatvfs`; `statfs`, `fstatfs` |
| `dirent.h` | `opendir`, `fdopendir`, `readdir`, `readdir_r`, `rewinddir`, `telldir`, `seekdir`, `closedir`, `dirfd`, `scandir`, `alphasort`, `versionsort` |
| `glob.h` | `glob`, `globfree` |
| `ftw.h` | `nftw`, `ftw` |
| `err.h` | all of it |
| `sys/uio.h` | `readv`, `writev` |
| `getopt.h` | `getopt_long`, `getopt_long_only` |
| `stdlib.h` | `getsubopt`, `realpath`, `system`, `mkstemp`, `mkostemp`, `mkstemps`, `mkostemps`, `mkdtemp`, `mktemp`, `getloadavg` |
| `libgen.h` | `basename`, `dirname` |

The headers are musl's, and have all of POSIX: a program that calls anything else compiles, and the linker then says
which function is missing. What is standard C is in the [C library](c-library.md), and so are `tmpfile`, `tmpnam` and `tempnam`.
`fnmatch` is in [`text.1`](c-library.md#regular-expressions). `wordexp` isn't there.

On the Nano it takes 133 KB of a program's memory, and its file has 167 KB.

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
- **A write that nobody will read**, in a pipe whose readers have closed, is `SIGPIPE`, which ends the program unless it
  [says otherwise](#signals); then the write is `EPIPE`. So `yes | head` ends. `printf` does it too. Our own programs get
  an error.

On the Nano `dup2` takes about 1 us, and a `read` of 1 byte from `/dev/null` 51 us, where `res2h_stream_read` takes 42.

## Files and folders

What is done to a file by its path is done to [its folder](folder.md#a-folder-as-a-database), as in
[`b2h-folder.h`](../developer/b2h-folder.md). `remove` and `rename` are in the [C library](c-library.md).

**What `stat` gives:**

| | |
|---|---|
| The type | file, database and block: a file. Folder. Link. A [socket](#sockets) (`S_IFSOCK`), and the path of a [local one](#local-sockets). A stream: a device (`S_IFCHR`). A pipe (`S_IFIFO`): a stream whose path leads to nothing any more, or [one with a name](#named-pipes) |
| Permissions | `0644`; `0755` for folders and what has the mark `executable`; without the three `w` with `read_only`; `0777` for a link and a socket; `0666` for a stream and a pipe |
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
- **An open folder** is only its path. After it is renamed or removed, `fstat`, `fchdir`, `readdir` after
  `rewinddir`, and the functions with `at` don't find it.
- **The functions with `at`**, such as `openat` and `fstatat`, put that path before theirs, and then are those without
  `at`. A flag that isn't for the function is `EINVAL`, and `AT_EMPTY_PATH` is only for `fstatat`. `fchmodat` and `lchmod`
  of a link itself are `ENOTSUP`, as in Linux.
- **Dates**: there is one, when the thing was changed. `utimensat`, `futimens` and the older ones check that of reading and
  forget it, so nothing is written if only that one is given. It is kept to the microsecond, and [less exactly on a
  card](folder.md#a-folder-as-a-database). A stream has no date: 0, and nothing happens.
- **Owners**: `chown` to 1000, or -1, does nothing, if the thing is there. To another it is `EPERM`.
- **`pread` and `pwrite`** open [a block of the same file](block.md#block_from_stream) for each call, and the position stays.
  What isn't a file is `ESPIPE`.
- **What is open is found by its path** in `fchmod`, `futimens` and `fexecve`. After it was renamed or removed, or if another
  file has its name now, `ENOENT`.
- **`sync` and `syncfs`** save the files that this program has open, and no others.
- **Free space**: `statvfs` and its companions give that of the card where the thing is, from its
  [`settings`](fs.md#the-raw-card), in blocks of 4096 bytes. The size is that of the whole card. `/rom` has 0 and
  `ST_RDONLY`. `/tmp` and all other places have 0 for all, which means "not known".
- **`pathconf`** knows `_PC_NAME_MAX` (255), `_PC_PATH_MAX` (1024), `_PC_LINK_MAX` (1), `_PC_PIPE_BUF` (4096),
  `_PC_NO_TRUNC` and `_PC_CHOWN_RESTRICTED` (1). The others are -1, without an error.
- **`access`** to write something read-only is `EACCES`, and `EROFS` in `/rom`.

On the Nano, of 100 files in one folder:

| | `/tmp` | The card |
|---|---|---|
| `stat` of one | 1.0 ms | 4.9 ms |
| All the names | 59 ms | 450 ms |
| The names, with `lstat` of each, as `ls -l` does | 152 ms | 0.94 s |

`stat` makes the kernel look for the name in the folder once, for all its values, and for each link once more.

## Named pipes

`mkfifo` creates a pipe in `/shared/pipes`, and at the path that the program gave a link to it. `mknod` does it too, with `S_IFIFO`; anything else is `EPERM`.

- The functions of this library show the pipe itself, never a link: `stat`, `lstat` and `readdir` say `S_IFIFO`, and `readlink` is `EINVAL`. All may
  read and write it, whatever permissions it got, and `chmod` changes nothing.
- **`open`** waits until the other side opens it too. A signal or `pthread_cancel` ends the wait. With `O_NONBLOCK`, to read
  it opens at once, and to write it is `ENXIO` if nobody reads.
- **`O_RDWR`** doesn't wait, and then the program is both sides.
- `unlink` removes the pipe with its name, and who has it open goes on. `rename` gives it another name.
- **After a restart** the name is still there, if it is on a card, but leads nowhere: `open` is `ENOENT`. `unlink` it and make another.
- **Our own programs** can use it by its path, as any stream. They don't wait in `open`: one that reads finds the end if nobody writes. And a program with
  this library that opens it to write doesn't count them as readers.

## Finding and making names

`glob`, `nftw`, the temporary names and `err.h` are musl's.

- **The place in a listing**: `telldir` gives how many names were given, with `.` and `..`. `seekdir` passes over names, and to
  go back it begins the list again. If files came or went meanwhile, a name may be given twice or not at all, as POSIX
  allows.
- **Patterns** are in UTF-8: `?` is one character. What isn't ASCII, such as `é`, is in the classes `alpha`, `alnum`, `graph` and
  `print`, and in no other, so `[[:lower:]]` doesn't have it. The `fnmatch` of `text.1` knows all of Unicode.
- **`~`**, with `GLOB_TILDE`, is the variable `HOME`, or `/home` without it. `~user` is the same, and for any other name nothing matches.
- **`nftw`** goes at most as many folders deep as it may have open, its third argument: what is deeper is left out, without
  an error. Against a loop of links it enters no folder that it is already in.
- **`FTW_CHDIR`**: the function runs in the folder that has the thing, and for `FTW_DP` in the folder itself. At the end the
  program is back where it was.
- **Temporary names** have 6 random letters from the kernel. If the name is taken, 99 others are tried.

On the Nano, of 100 files in one folder:

| | `/tmp` | The card |
|---|---|---|
| `glob("*")` | 60 ms | 0.30 s |
| `nftw` | 151 ms | 0.89 s |
| `nftw` with `FTW_CHDIR` | 155 ms | 1.63 s |

Going into a folder of 100 files on the card takes about 0.25 s, so `FTW_CHDIR` does it only when the folder changes.

## The user and the system

**There is one user**, `user`, and one group of the same name, both with the number 1000. The home is the variable `HOME`, or
`/home` without it, and the shell `/bin/sh`. Any other name or number isn't there. Becoming 1000 works and changes nothing; becoming
another is `EPERM`.

**`uname`** gives `TwoOfHearts`, the [computer's name](net.md#the-computers-name-and-clock), and `riscv32` on the Nano, `x86_64` or `aarch64` in
the emulator. The release is always `1` and the version empty: the kernel tells its own to no program. The name is changed in
`/net/settings`, not by `sethostname`.

**`sysconf`** says -1, without an error, of what isn't there, such as IPv6, and of how much memory there is, which no program can
ask. For `_SC_ARG_MAX` it is 16384: all arguments and variables together.

**Priorities** are the kernel's three, in the program's [`settings`](process.md#settings):

| `setpriority` | The kernel's | `getpriority` |
|---|---|---|
| over 0 | `low` | 10 |
| 0 | `normal` | 0 |
| under 0 | `high` | -10 |

- So after `nice(5)` and another `nice(5)` it is still 10. Anyone may go up again, and change any program.
- A group is [what this program knows of it](#groups). `PRIO_USER` can't be set: `EPERM`.

**Limits**: `RLIMIT_AS` and `RLIMIT_DATA` are both the program's [`memory_limit`](process.md#settings), with one value for the two that a
limit has. `RLIMIT_NOFILE` is 1024 and `RLIMIT_STACK` 64 KB. All others are `RLIM_INFINITY`. Only the limit of memory can be changed;
the others are `EPERM`, unless it is to what they are. A program that is started has no limit of memory.

**Time used**: `getrusage` and `times` count all as the program's own. That of the children isn't known: 0.

**`syslog`** writes one line in the system's [log](kernel-log.md), `name: [number] text`, with the name of `openlog` and, with
`LOG_PID`, the program's number. The log puts the program's name before it. The level only counts for `setlogmask`, and the facility
for nothing.

## Starting programs

`posix_spawn`, `vfork` with `exec`, `system` and `popen` all end in one function, `start_program`, which calls the kernel's
[process_start](process.md#process_start_from). `exec` outside of `vfork` is
[process_replace](process.md#turning-into-another-program): the same number, and what is open stays open.

**What the child gets:**

- All numbers without `FD_CLOEXEC`, with [their labels](#descriptors), and the position in each file is shared. Not an open
  folder. One of 0, 1 and 2 that is closed here is `/dev/null` there.
- The current folder, and the variables that the call gives.
- The `umask`, the signals that are ignored here, but for `SIGCHLD`, and the priority. So `nohup` and `nice` can work.
- Not the blocked signals, nor the limit of memory.

The kernel hands over none of these three, so the library does:

- **The `umask` and the ignored signals** are in a variable, such as `POSIX_INHERITED=027:SIGHUP,SIGINT`, if they aren't the usual ones.
  The library of the child takes it out before `main`, so no program with this library sees it. One of our own programs in between
  hands it on as any other variable. Until the child's library has read it, which is a few milliseconds, an ignored signal still ends it.
- **The priority** is set right after the start: for a moment the child has the normal one. A program with a low one is normal
  while it starts another with one that isn't, or it would wait behind a child that only calculates, and never lower it. What a program of
  our own starts is normal.

The first start of a program also asks the kernel for all the numbers that it was given itself, which takes 32 ms on the
Nano.

**Which file.** It must have the mark `executable`, though the kernel would start it without: otherwise `EACCES`.

- `posix_spawnp`, `execvp`, `execlp` and `execvpe` look for a name without `/` in the folders of `PATH`, or in `/bin` if it
  isn't set.
- **A script** begins with `#!` and a program, which is started with the one argument that may follow, the
  script's path and the script's arguments. A script may be started by another, 4 in all, and then `ELOOP`.
- There is no `/usr`, so the library itself does `#!/usr/bin/env lua`: it looks for `lua` in the `PATH` that the child gets.
- A file that is neither is `ENOEXEC`, but the four functions above give it to `/bin/sh`.
- A program without one of its libraries is `ENOENT`, and so is a script whose first line names a program that isn't there. The log
  names what is missing.

**`posix_spawn`** does its actions on a copy of the table of descriptors, in order, so nothing changes here, nor for other
threads. Of the attributes `POSIX_SPAWN_SETPGROUP` and `POSIX_SPAWN_SETSID` make a
[group](#groups), and the signals of `POSIX_SPAWN_SETSIGDEF` aren't ignored in the child; the others are kept and given back.

**`vfork`**: there is no second program until `exec`. This one runs the child's lines itself:

```c fragment
pid_t child = vfork(); /* returns 0, and once more after exec or _exit */

if (child == 0) {
    dup2(file, 1); /* on a copy: here 1 stays as it was */
    execv("/bin/tool", args);
    _exit(127);
}
```

- What those lines do to the descriptors, the current folder, the group, the signals, the `umask` and the priority is only the
  child's. A limit of memory can't be set there: `EPERM`. A variable
  that they change stays changed here, also one of `setenv`, as in other systems.
- After `_exit` without `exec` there never was a program. The child then has an invented number, from 1,000,000,000 up, which
  `waitpid` knows and the kernel doesn't.
- `getpid` gives the parent's number there. `vfork`, `posix_spawn` and `system` are `EINVAL`, and there are no children to
  wait for. `exit` and `_Exit` end the whole program: use `_exit`.
- The current folder is the whole program's, so other threads see those lines change it. The same with
  `posix_spawn_file_actions_addchdir_np`.
- Only one thread at a time prepares a program; the others wait for it, also while the child's lines run.

`fork` can't exist: it needs memory at the same addresses twice.

**`system` and `popen`** start [`/bin/sh`](../user/sh.md), which is always there.

On the Nano `posix_spawn` with `waitpid` takes 62 ms for a small program with this library, and `b2h_process_start` with
`b2h_process_wait` 56 ms for the same one, both the average of 10. 3 ms of the difference are those 32 ms, once. What it inherits
adds nothing for a `umask`, 3 ms for an ignored signal, since the child then listens from the start, and 1 ms for a low priority.

## Waiting for them

`waitpid` and its companions wait with [`b2h_process_wait`](../developer/b2h-process.md), which the library tells of each child.
Each end is given once; then, and for a number that isn't a child, `ECHILD`.

The kernel says only how a program ended, so the status is made from it:

| The kernel says | The status |
|---|---|
| a result | finished, with its last 8 bits |
| crashed | `SIGSEGV` |
| stopped, after this program sent it a signal that ends, with `kill` | the last one of those |
| stopped, while it was in the [list of the terminal](#ctrl-c) by this library, or by its `tcsetpgrp` | `SIGINT` |
| stopped | `SIGTERM` |
| paused, with `WUNTRACED` | the signal that this program paused it with, or `SIGTSTP` |
| goes on, with `WCONTINUED` | continued |

- Waiting for a group (0, or a negative number but -1) looks at each of its children again every 20 ms.
- `waitid` needs `WEXITED` among its options, and has no `WNOWAIT`: `EINVAL`.
- A signal whose function runs meanwhile ends the wait with `EINTR`, unless it has `SA_RESTART`.
- Inside [the function of a signal](#inside-a-function), a wait for a child that hasn't ended can't end: `EDEADLK`.
- What a child used isn't known: `wait3` and `wait4` give zeros.

## Groups

The kernel has no groups of programs. Each program knows only those that it made, with `setpgid` or
`POSIX_SPAWN_SETPGROUP`, of itself and its children. At the start its group is its own number, and nothing tells a child in
which group its parent put it. `setsid` only makes a group.

## Signals

The kernel has only [messages](process.md#signals): "stop", the changes of the children, and any other text. The library
makes signals of them with [`b2h_signal_on`](../developer/b2h-signal.md#b2h_signal_on).

**A program that asks for nothing** never opens its `signals`, and "stop" ends it without any code. It begins to listen when it first gives a
signal a function, ignores one that would do something, or blocks one. This first time must be in the main thread: in
another it is `EINVAL`, unless the main thread has called [`pthread_create`](#threads), which also begins to listen. From then on:

| Comes | Is |
|---|---|
| the name of a signal, such as `SIGHUP` | that one |
| "stop" from the same program right after such a name | nothing: it is the same signal, for who doesn't listen |
| "stop" from the kernel, as [Ctrl-C](#ctrl-c) is | `SIGINT` |
| "stop" from another program | `SIGTERM` |
| "continue" | `SIGCONT` |
| a child ended, was paused or goes on | `SIGCHLD` |
| `resized` from the kernel: the [terminal](pty.md#settings) has a new size | `SIGWINCH` |
| any other text | nothing |

**Without a function** `SIGCHLD`, `SIGCONT`, `SIGURG` and `SIGWINCH` do nothing; `SIGSTOP`, `SIGTSTP`, `SIGTTIN` and `SIGTTOU`
pause the program; all others end it, and its parent hears `stopped`.

**`kill`** sends to another program:

| Signal | What |
|---|---|
| 0 | nothing: only looks whether it is there |
| `SIGTERM` | "stop" |
| `SIGKILL` | the end by force |
| those that pause | the pause, also if the program has a function for it |
| `SIGCONT` | the end of the pause. If it isn't paused, its name |
| `SIGCHLD`, `SIGURG`, `SIGWINCH` | its name |
| any other | its name, and then "stop" |

- When the other program has [no more room](process.md#signals) `kill` tries for a second for each of the two, and then is `EAGAIN`.
- A group is [what this program knows of it](#groups). `kill(-1, ...)`, every program of the computer, is `EPERM`.
- `raise`, and `kill` of the program itself, act before they return, in the thread that calls.

**Blocked signals** wait, once each. Each thread has its mask, which a new one takes from the one that starts it, but only the
main thread's decides what waits, since [the functions run there](#inside-a-function). So both usual ways work: all blocked in the threads that work and not in the main
one, or blocked everywhere, with one thread in `sigwait`. `sigwait` and its companions take the signals that wait, in any thread.

**`pthread_kill`** to the main thread is a signal for the program, and to itself it is `raise`. To another thread it is `ENOTSUP`, but for
0, which asks whether it is there.

**Waits.** When a function has run, `read`, `write` and `waitpid` go on if each that ran had `SA_RESTART`, and otherwise are `EINTR`.
`sleep`, `nanosleep`, `pause`, `sigsuspend` and `sigtimedwait` always end. A signal that is ignored or blocked ends none.
`pause`, `sigsuspend` and `sigwait` look again every 50 ms, since a signal that comes right before a wait of the kernel
doesn't end it.

### Inside a function

- It runs in the main thread, wherever that is, except for `raise`.
- **It may call anything of this library and of the C library**, also `malloc`: while the main thread has one of their locks, the
  function waits until it is given back. Only what the program was doing with the same `FILE`, or with its own variables, may be half done.
- No other signal from outside runs a function until this one returns; then they come. Those of `raise` do.
- **It may leave by `siglongjmp`**, with a place of `sigsetjmp(place, 1)`, which also puts the mask back. After `longjmp` no other
  signal comes.
- While a new program is prepared, which includes the lines of `vfork`'s child, no function runs. What those lines change
  with `signal`, `sigaction` and `sigprocmask` is only the child's: the new program [inherits](#starting-programs) which are ignored, and
  nothing else of it.

Listening costs time in each call that uses a lock, such as `malloc` and `dup2`: on the Nano `dup2` then takes
3.4 us in place of 1.1. `raise` with its function takes 26 us.

## Ctrl-C

A terminal sends "stop" to the programs in its list [`foreground`](pty.md#settings), which a shell writes. When a program that
is in that list starts another, the library adds the child, unless it has another group, and takes it out when its end
was told. So Ctrl-C also ends what a program has started. A child that joins [the group in front](#the-group-in-front) is
added too.

- The list has room for 16. One that doesn't fit runs all the same, with a line in the log.
- For a moment after its start a child isn't there yet.

## Waiting for several

`poll`, `ppoll`, `select` and `pselect` are one wait of the kernel, [`res_wait`](calls.md#call-36-res_wait), which says only whether
a read or a write would go on without waiting. `select` is made of `poll`.

- **Always ready**, to read and to write: a file and a folder. Then nothing waits.
- **A terminal** is ready to read when a [`read`](#reading-keys) would give something: with `ICANON`, a whole line. `/dev/tty`
  opened for both is asked on both sides.
- **A socket** that listens is ready to read when a visitor waits. One that connects is ready to write when that is over, well or
  not. What `MSG_PEEK` has read counts as something to read. Without a connection it is ready at once, and then the call is an error.
- **At most 64 sides** that can wait: reading and writing the same number are two. More is `EINVAL`. `select` takes numbers up to 1023.
- **The end of a pipe** is `POLLIN`, and then `read` gives 0. A pipe that nobody reads is `POLLOUT`, and then a write is `EPIPE`.
  `POLLHUP`, `POLLERR` and `POLLPRI` never come, and in the third set of `select` nothing is ever ready.
- **A signal whose function runs** ends the wait with `EINTR`, also with `SA_RESTART`. One that is ignored or blocked doesn't, and the
  time goes on.
- **With a mask**, `ppoll` and `pselect` look again every 50 ms, so no signal that it lets through is missed. Without one, a signal
  that comes between the program's last look and the wait doesn't end it, as in Linux.
- `select` doesn't change the time that it was given.

On the Nano `poll` of a pipe that is ready takes 81 us, 216 with a time limit, for which the clock is read twice, and
`select` 89.

## Alarms

`alarm`, `ualarm` and `setitimer` share one timer, which sends `SIGALRM`. The kernel has none for programs, so the first
one that is set starts a thread, which stays and sleeps until the time. It takes one of the program's
[areas of memory](nano.md#memory-protection), as any thread.

- The program listens to [signals](#signals) from then on. So the first time must be in the main thread, or after its first `pthread_create`: `EINVAL` otherwise.
- If no thread can start, `setitimer` is `ENOMEM`. `alarm` can't tell an error, so the log does.
- An interval doesn't drift. Ends that pass while the last one wasn't sent yet are lost.
- After `exec` there is no alarm. In the lines of [`vfork`'s child](#starting-programs) `setitimer` is `EINVAL`, and `alarm` does nothing, with
  a line in the log: this program's stays as it is.

On the Nano setting one takes 0.29 ms.

## Threads

A thread of `pthread_create` is one of [the kernel's](process.md#threads), on a stack that the library gives it. There can be 64 in
a program, with the main one; one more is `EAGAIN`, and so is one without memory.

**Stacks** have 64 KB, unless `pthread_attr_setstacksize` asks for another size, up to 1 MB. Less than 4 KB counts as 4 KB. They come from `malloc`,
so threads take none of the program's [areas of memory](nano.md#memory-protection). Up to 4 are kept for the next threads.

**A stack that overflows** isn't noticed by the processor, since what is below it belongs to the program too. So the library puts a mark of 16 bytes at its
end, and looks at it in each wait and when the thread ends. If it changed, the program ends as with `abort`, and the log says:

```
worker: stack overflow in the thread decoder
```

- It can miss one that goes past the mark without writing on it, and something else may have been damaged before.
- `decoder` is the name of `pthread_setname_np`. Only this library knows it: the kernel's lists don't show it.
- The guard size of the attributes is kept and changes nothing. In the emulator there is no mark: Linux guards the stacks there.

**A mutex** that is free is taken without a call to the kernel. Given back, it is free, and the first thread that waits is woken to try again. One that
comes in between may take it first. That is much faster than handing it over, but there is no order.

**A read-write lock** lets readers in also while somebody waits to write, as Linux does, so a thread may take it to read twice. Who
only writes can then wait as long as the readers never all leave.

**A spin lock** waits as a mutex does, and doesn't turn in a loop. Why: programs run on one core, where turning only keeps the other thread from ending.

**`sched_yield`** is a [sleep of 0](calls.md#call-36-res_wait). It doesn't give the turn away at once: threads with the same priority change each 1 ms on the Nano, so
another one goes on within that.

**A wait until a date**, such as `pthread_cond_timedwait` with `CLOCK_REALTIME`, sees within a second that the date was set.

**The end.** When `main` returns, all threads end, as with `exit`. After `pthread_exit` in the main thread the others go on, and the last
one's end is the program's, with 0.

**With signals.** Their functions [run in the main thread](#inside-a-function), also while it waits for a mutex, a condition or another thread, and then it waits
on. They may call `pthread_cond_signal`. But one that interrupted such a wait must not leave by `siglongjmp`: the library would still have the thread in its queue.

**Threads of [`b2h_thread_start`](../developer/b2h-thread.md)** can use all this too, and count among the 64. But `pthread_exit` there ends the program, with
a line in the log, and what they set for a key is never given to its destructor.

Times:

| | Nano | Emulator |
|---|---|---|
| a mutex that is free, taken and given back | 0.29 us | 0.02 us |
| the same, recursive | 0.62 us | 0.17 us |
| a read-write lock that is free, to read | 6.3 us | 0.3 us |
| `sem_post` and then `sem_wait` | 7.5 us | 0.4 us |
| four threads that want one mutex, each time | 9 us | 4 us |
| a turn between two threads, with a condition | 185 us | 4 us |
| `pthread_create` and `pthread_join` | 0.94 ms | 0.12 ms |
| `read` of a pipe that has something, in the main thread | 64 us | 1.1 us |
| the same in another thread, which [can be cancelled](#cancelling) there | 78 us | 1.3 us |
| `write` in a pipe with room, in the main thread | 71 us | 1.2 us |
| the same in another thread | 208 us | 2.8 us |

### Semaphores

**Those of `sem_init`** are in the program's memory, for its threads. `sem_post` may be called in a signal's function.

**Those of `sem_open`** are for several programs. Each is a stream in `/shared/semaphores`, where each byte is 1: `sem_post` writes one, and
`sem_wait` reads one.

- They stay after all programs closed them, until `sem_unlink` or a restart.
- A program that ends by force leaves nothing half done. But what it took with `sem_wait` isn't given back, as in Linux.
- The most is 4,096, the bytes that the stream holds. A larger first value is `EINVAL`.
- `sem_getvalue` is `ENOSYS`: how many bytes a stream has can't be asked.
- The same name opened twice gives the same address, and must be closed twice.

### Cancelling

`pthread_cancel` leaves a mark and wakes the thread. The thread ends at its next call that looks at the mark, or in the one where it waits:

| | Where |
|---|---|
| in any thread | the waits for a condition, a semaphore or another thread, `sleep`, `nanosleep`, `poll`, `select`, `pause`, `sigwait`, `sigsuspend`, `waitpid`, `system`, `pthread_testcancel` |
| before they begin in any thread, and while they wait only outside of the main one | `read`, `write`, `readv`, `writev`, `pread`, `pwrite`, `open`, `close`, `fsync`, `tcdrain` |
| nowhere | a calculation, a mutex, a read-write lock, a barrier, and all of `stdio.h`, whose `FILE` would stay locked |

- **The asynchronous type** is kept, and is the same as the other: a thread that only calculates isn't ended.
- **What came at the same moment counts.** A byte that was read, a child or a `sem_post` is given to the program, and the cancelling waits for the next call.
  A `write` of which a part is in returns that part.
- A `write` with more than the pipe has room for keeps its turn while it waits, for up to a second each time. Only then does it see the mark.
- `waitpid`, `sigwait`, `pause` and `sigsuspend` see it within 50 ms.
- **The cleanups** of `pthread_cleanup_push` run in the thread, the last one first, and then the destructors of the keys. `pthread_cond_wait` has taken its mutex again by then.
- `system` ends its shell, and waits for it. What the shell had started goes on.
- A `pthread_once` whose function was cancelled counts as not run.
- A thread of `b2h_thread_start` can't be cancelled: `ENOTSUP`.

## Sockets

`socket` with `AF_INET` and `SOCK_STREAM` is TCP, and with `SOCK_DGRAM` [UDP](#messages-udp). With `AF_UNIX` it is a [local one](#local-sockets). Under one of the network is an entry in [`/net/tcp/connections`](net.md#the-connections-that-there-are),
which `bind`, `listen` or `connect` creates. `read`, `write`, `poll`, `dup2` and `close` take a socket as any number.

| | |
|---|---|
| `AF_INET6` | `EAFNOSUPPORT` |
| `SOCK_RAW` | `EPROTONOSUPPORT` |

**A server.** `bind` creates it at once, so it says `EADDRINUSE`, and `getsockname` then knows the port, also after port 0.

- Visitors are taken from `bind` on. At most 8 wait for `accept`, whatever number `listen` got. The driver closes one that nobody accepted in 30 s.
- `accept` passes over a visitor that has left. The new socket has the server's options, but not its `O_NONBLOCK`.
- If the program has no number left, `accept` is `EMFILE` and that visitor is closed.
- `shutdown` of the server wakes who waits in `accept`, with `EINVAL`.

**A connection.** `connect` waits up to 30 s, and then it is `ETIMEDOUT`.

- With `O_NONBLOCK` it is `EINPROGRESS`. Then `poll` says when it is over, to write, and `SO_ERROR` why it failed, once. `connect` again is `EALREADY` meanwhile, 0 once when
  it is done, and then `EISCONN`.
- After a signal it is `EINTR`, and goes on connecting.
- One that failed can be tried again with the same socket.
- After `bind`, it goes out from that address.
- `connect` to `AF_UNSPEC` undoes it. 0.0.0.0 is this computer.

**Errors**, besides those:

| | |
|---|---|
| `ECONNREFUSED`, `EHOSTUNREACH`, `ENETUNREACH` | nobody answers there |
| `ENETDOWN` | there is no network now |
| `EADDRNOTAVAIL` | `bind` to an address that isn't this computer's |
| `ENOBUFS` | there are 32 connections and servers in the computer already |
| `ECONNRESET` | the connection was lost, or somebody removed its entry. It is told once; then `recv` gives 0 |
| `EPIPE`, with `SIGPIPE` | sending in one that is over, or after `shutdown`. `MSG_NOSIGNAL` leaves out the signal |
| `ENOTCONN` | sending or receiving without a connection |

**Flags**: `MSG_DONTWAIT`, `MSG_NOSIGNAL`, `MSG_WAITALL` and `MSG_PEEK`, which sees at most 16,384 bytes. `MSG_OOB` is `EOPNOTSUPP`, and `sockatmark`
always gives 0. `recvmsg` and `sendmsg` move only bytes, and nothing beside them.

**Options:**

| | |
|---|---|
| `SO_KEEPALIVE`, `TCP_NODELAY` | the kernel's, in the connection's [`settings`](net.md#the-connections-that-there-are) |
| `SO_RCVTIMEO`, `SO_SNDTIMEO` | `EAGAIN` after that time, also in `read`, `write` and `accept`; in `connect` it is `EINPROGRESS` |
| `SO_RCVLOWAT` | how much `recv` waits for. `poll` doesn't look at it |
| `SO_ERROR`, `SO_TYPE`, `SO_ACCEPTCONN` | only to ask |
| `SO_REUSEADDR`, `SO_BROADCAST`, `SO_LINGER`, `SO_RCVBUF`, `SO_SNDBUF`, `SO_SNDLOWAT`, `SO_DEBUG`, `SO_DONTROUTE`, `SO_OOBINLINE` | kept, given back, and change nothing. `close` never waits |
| any other | `ENOPROTOOPT` |

**`shutdown`** of writing tells the other side that no more comes. Of reading, only the library stops.

**A child** gets a connection or a server as any other number, and finds out by itself that it is a socket. But it is then a socket of its own:

- Options, and what `MSG_PEEK` has read, aren't shared between the two programs.
- If 0 and 1 of the child are the same connection, they are two sockets there.
- A socket that has no entry yet isn't handed over.

On the Nano, 2 MB between two threads over 127.0.0.1 go at 7.5 MB/s, where [`b2h_network`](../developer/b2h-network.md) moves 7.9.

## Messages: UDP

`socket` with `SOCK_DGRAM`. Under it is a server in [`/net/udp/connections`](net.md#udp), which `bind` creates, or else the first
call that needs it, with any free port. All that is said above holds too, but for what follows.

- **Each message is whole.** One that is longer than the reader's memory is cut, and the rest is lost: `recvmsg` then has
  `MSG_TRUNC` in `msg_flags`, and with the flag `MSG_TRUNC` a receive gives the whole length. An empty message gives 0, which isn't
  the end. `read` of 0 bytes doesn't take one.
- **At most 65,507 bytes**; more is `EMSGSIZE`. Over 1,472 it travels in pieces, which the Nano
  [can't join](nano.md) when they come from another computer.
- **`connect`** only remembers the address, and can be repeated. What others send is thrown away, also what came before it, and `poll` doesn't tell of it.
  To `AF_UNSPEC` it is undone, and a port that `bind` didn't give goes too. `sendto` may still name another address.
- **`getsockname`** after `connect` gives this computer's address on the way there, from [the interfaces](#interfaces).
- **Sending** without an address is `EDESTADDRREQ`. To 255.255.255.255, everybody on the local network, needs no
  `SO_BROADCAST`. If there is no room it waits, and `ENOBUFS` says that the driver had no memory. Nobody tells whether a message arrived.
- `listen` and `accept` are `EOPNOTSUPP`, and the options of TCP `ENOPROTOOPT`. Groups, `IP_ADD_MEMBERSHIP`, aren't there: `ENOPROTOOPT`.
- **`shutdown`** is only after `connect`, and only for this side. Sending then is `EPIPE`, without a signal.
- **A child** gets the port, but not the address of `connect`.
- Each takes 64 KB of the kernel's memory while it has a port, and is one of the 32 of the computer.

The library keeps the streams to the last 4 addresses open, so the next message to one of them costs no open.

## Local sockets

`socket` with `AF_UNIX`, between programs of this computer that have this library. What is said of [the others](#sockets) holds too, but for what follows.

| | |
|---|---|
| `SOCK_STREAM` | a connection |
| `SOCK_DGRAM` | [messages](#messages-udp), each at most 8,192 bytes; more is `EMSGSIZE` |
| `SOCK_SEQPACKET` | `EPROTONOSUPPORT` |

**The path.** `bind` makes a name there, which `stat`, `lstat` and `readdir` show as a socket (`S_IFSOCK`). `open` of it is `ENXIO`.

- It stays when the socket is closed, as in Unix. Then `bind` there is `EADDRINUSE` until somebody does `unlink`, and `connect` is `ECONNREFUSED`.
- After `unlink` the server goes on with what it has, and nobody finds it any more.
- A path without a name in it, which Linux chooses by itself or keeps apart from the files, is `EINVAL`.

**A connection.**

- `connect` doesn't wait for `accept`, and what is sent before it waits there. Only when too many wait for the server, some tens, `connect` waits
  too; with `O_NONBLOCK` it is `EAGAIN`.
- If the server ends before `accept`, the client reads the end.
- `accept` passes over a client that has ended without closing. One that closed is still accepted, with what it had sent.
- **`SO_PEERCRED`** gives the number of the other program, and 1000 for its user and its group. `getpeereid` isn't there, as musl's headers don't have it.
- The options of TCP are `EOPNOTSUPP`.

**`socketpair`** gives two that are connected, of either type, without a path.

**Messages.** The reader gets the sender's path, which is empty if it has none. When nobody reads, sending waits for room: nothing is lost. If the other one has closed it is
`ECONNREFUSED`. After `connect` the messages of others still come.

**A child** gets any of them, also as 0 and 1, and then a program without this library can read and write a connection as a pipe. A server can be closed here
and go on in the child. When this program ends, its path leads nowhere, though.

On the Nano, 2 MB between two threads go at 8.1 MB/s. A byte there and another back take 0.7 ms, and `connect`, `accept` and closing both 14 ms.

## Names of the network

`getaddrinfo` asks [`/net/names`](net.md#names), each time again. An address in numbers, and `localhost`, ask nobody.

- Only IPv4, at most 16 addresses of a name, each once for TCP and once for UDP, unless the program asks for one of them. `AF_INET6` alone is
  `EAI_FAMILY`, and `SOCK_RAW` is `EAI_SOCKTYPE`.
- It waits at most 30 s. The function of a signal doesn't end it.
- `AI_CANONNAME` gives the name as it was asked for. `AI_ADDRCONFIG`, `AI_V4MAPPED` and `AI_ALL` change nothing.

| Error | |
|---|---|
| `EAI_NONAME` | there is no such name, or it has no IPv4 address |
| `EAI_AGAIN` | no answer in time, or there is no network |
| `EAI_SERVICE` | the service isn't known, or not for this protocol; a port over 65535 |
| `EAI_FAIL` | anything else of the kernel |

- **`getnameinfo`** gives the numbers if the name isn't found or can't be asked for, as on the Nano; with `NI_NAMEREQD`, `EAI_NONAME`.
- **`gethostbyname`** and the older ones are on these two. `h_errno` is of each thread.
- **Services** are a table of 21, such as `http`, `https`, `ssh`, `domain` and `ntp`, and **protocols** of 4: `ip`, `icmp`, `tcp` and `udp`. There is no
  `/etc/services`.

## Interfaces

Those of [`/net/interfaces`](net.md#the-computers-addresses), always with the same number: `ethernet` is 1 and `wifi` 2. There is none for 127.0.0.1, and
without a driver of the network none at all.

`getifaddrs` gives each once. One without an address has `ifa_addr` NULL. The flags are `IFF_BROADCAST`, and when it is connected `IFF_UP` and `IFF_RUNNING`.

## The terminal

A number is a terminal if its stream is `input` or `output` of a [pty](pty.md), which has `settings` with `foreground`. It
is asked once for what is open, and remembered.

**`/dev/tty`** is the terminal of the variable `TERMINAL`, for `open` and also for `fopen`. Without it, or if it is gone:
`ENXIO`. Opened to read and write, it has two streams, `input` and `output`. It is only a name of the library: the listing
of `/dev` doesn't have it. `stat` and `access` always find it, a device, also without a terminal, as in Linux. `ttyname` gives the real path, such as `/proc/7/shared/pty1/input`.

**`termios`** has four things that a pty has too, in its [settings](pty.md#settings), so all programs there see them:

| `settings` | `termios` |
|---|---|
| `lines` | `ICANON` |
| `echo` | `ECHO` |
| `ctrl_c_as_key`, turned around | `ISIG` |
| `newlines` | `OPOST` with `ONLCR` |

- **All the rest** is kept for this program alone, and given back. At the start it is as in a new terminal of Linux. Only
  `ICRNL`, `VMIN` and `VTIME` do something, [below](#reading-keys).
- `tcsetattr` writes what differs in one change. `TCSADRAIN` is as `TCSANOW`. `TCSAFLUSH` then throws away what was typed and
  nobody read, as `tcflush` does.
- `tcdrain`, `tcflow`, `tcsendbreak` and `tcflush` of the output do nothing.
- If the terminal is gone, `EIO`.

**`ioctl`** knows `TIOCGWINSZ`, `TIOCSWINSZ`, `TCGETS`, `TCSETS`, `TCSETSW`, `TCSETSF`, `TIOCGPGRP` and `TIOCSPGRP`. Any other
is `EINVAL`, also `FIONREAD`, since the kernel can't say how much there is to read.

### Reading keys

Without `ICANON`, `read`, and what of `stdio.h` reads, wait so:

| `VMIN` | `VTIME` | |
|---|---|---|
| 1 or more | any | until there is something, and give what there is |
| 0 | 0 | not at all: 0 if there is nothing |
| 0 | more | that many tenths of a second, and then 0 |

With `ICRNL`, as at the start, Enter is `\n` and not the pty's `\r`.

### The group in front

- **`tcsetpgrp`** writes in `foreground` the programs of the group that this one knows: itself, if it is its own group, and
  its children. If there is none, `EPERM`. Of more than 16, the log names those left out.
- **`tcgetpgrp`** gives this program's own group if it is in the list, or else that of the first one there. With an empty list
  it is `INT_MAX`, which no group has. So `tcgetpgrp(0) == getpgrp()` tells whether one is in front.
- In the lines of [`vfork`'s child](#starting-programs), which has no number yet, putting its own new group in front is `EPERM`.
  The parent can do it after the start.

On the Nano `isatty` takes about 1 us, `tcgetattr` 0.47 ms, and a `read` that finds nothing 0.06 ms, or 0.3 with `VMIN` 0, which
looks at the settings each time.

## A program that uses it

It is compiled and linked [as others with the C library](c-library.md#a-program-that-uses-it), and names `posix.1` before
`core.1`, outside of `--as-needed`: it has work to do before `main`, so it must be loaded even if the program calls
nothing of it.

## What differs from Linux

| | Here | Linux |
|---|---|---|
| Permissions, in `chmod`, `open`, `creat` and `mkdir` | two marks; the rest is forgotten, and `chmod` still gives 0 | kept |
| A folder without `w` | can't be written in only in the emulator's folder of the PC | nothing in it can be created or removed |
| `umask` | not for `fopen` | for all that is created |
| `link` | `EPERM` | works |
| `st_nlink` | 1, also of a folder and of what was removed | the number of names |
| `d_ino` of `readdir` | made from the path: not the `st_ino` of `stat` | the same |
| A name of more than 255 bytes | `readdir` leaves it out, with a line in the log | can't exist |
| `fchmod`, `futimens`, `fexecve` after the file was renamed or removed | `ENOENT` | works |
| Links in one path | 8 | 40 |
| Names on a card | `A.txt` is `a.txt`; with `: * ? " < > \|` in it, `EINVAL` | any, but `/` |
| `openat` and the others with `at`, after the folder was renamed or removed | `ENOENT`, or what has its name now | work in the same folder |
| The date of reading | that of the last change; setting it does nothing | its own |
| `utimensat` of a stream, such as `/dev/null` | 0, and nothing | `EPERM` |
| `pread` of a device, such as `/dev/null` | `ESPIPE` | works |
| `sync` | only the files of this program | all |
| `statvfs` outside of a card | 0 for all | its room |
| `pathconf` of `_PC_PATH_MAX`, though `PATH_MAX` is 4096 | 1024 | 4096 |
| `AT_NO_AUTOMOUNT`, and `AT_EMPTY_PATH` outside of `fstatat` | `EINVAL` | accepted |
| `/dev/tty/x` | `ENOENT` | `ENOTDIR` |
| The error function of `glob`, and `GLOB_ERR` | also for a match that is no folder, such as a link to nothing with `*/*` | only for folders that can't be read |
| `glob` gives that function a folder | as `none/` | as `none` |
| `nftw` deeper than it may have folders open | left out | goes on |
| `nftw` that comes back to a folder by a link | tells of it, and doesn't enter | doesn't tell |
| `nftw` of `t/` | gives `t/` | gives `t` |
| `ftw` | tells of links, as `FTW_SL` | follows them |
| The permissions of `mkstemp` and `mkdtemp` | `0644` and `0755` | `0600` and `0700` |
| `mkstemp` and `mkdtemp` that fail | put the `XXXXXX` back | leave the last name tried |
| The name before the text of `warn` and `err` | without its folders | as the program was started |
| `O_SYNC`, `O_DSYNC` | `EINVAL`. Call `fsync` | each write waits for the disk |
| `O_SEARCH`, `O_PATH` | only for a folder; otherwise `ENOTDIR` | for anything |
| `O_APPEND` taken off with `F_SETFL` | `EINVAL` if the file was opened with it | works |
| `O_NONBLOCK` | of this program alone | of all that share what is open |
| A write with `O_NONBLOCK` in a pipe that has little room | a part may go in, also of a small one | up to 4,096 bytes, all or nothing |
| `lseek` in a folder | `ESPIPE` | works |
| Locks of files, `F_SETLK` | `EINVAL`, until 8.3.3 | work |
| A size over `SSIZE_MAX` in `read` or `write` | `EINVAL` | `EFAULT` |
| `getppid` after the parent ended | 0 | 1 |
| `..` in a path | takes away the name before it, also that of a link, or one that isn't there | goes up from where the link leads |
| `getcwd` after `chdir` through a link | has the link's name | where it leads |
| A program started with 0, 1 or 2 closed | has `/dev/null` there | has them closed |
| An open folder | isn't handed over | is |
| Blocked signals, limits | not inherited | inherited |
| A signal ignored here that comes right after the start of a child | ends it | is ignored |
| `setrlimit` of anything but memory | `EPERM`, unless it is the same | works |
| The two values of a limit | the same | two |
| `getpriority` | 10, 0 or -10 | the number that was set |
| A higher priority | for all | only for root |
| `getrusage` of the children, `tms_stime` | 0 | known |
| `getloadavg` | -1 | known |
| `gethostid` | 0 | a number |
| `getdomainname` into too little memory | `EINVAL` | a part of it |
| A program without the library that it needs, or `#!/usr/bin/env` with a name that isn't there | `ENOENT` from the start | it starts, and ends with 127 |
| Text without `#!`, by `posix_spawnp` | given to `/bin/sh` | `ENOEXEC`; only `execvp` and its companions do |
| `setpgid` of a child after its `exec` | works | `EACCES` |
| `getsid` of a child | this program's number | its session's |
| `vfork`, `posix_spawn` in the lines of `vfork`'s child | `EINVAL` | work |
| Changing the folder for a child while this program's own was removed | `ENOENT` | works |
| How a child ended by its own `raise`, by `SIGPIPE`, or by the `kill` of a third program | `SIGTERM` | that signal |
| `SIGINT` sent by a program that doesn't use this library | `SIGTERM` | `SIGINT` |
| A function for `SIGSEGV`, `SIGBUS`, `SIGFPE` or `SIGILL` | runs only with `raise` or `kill`. At a real crash the program ends, and the log has the functions | runs |
| A function for `SIGABRT` | the same: `abort` is a crash | runs |
| A function for `SIGTSTP`, and `kill` with it | the program is paused, and the function doesn't run | the function runs |
| `SIGCHLD` ignored, or with `SA_NOCLDWAIT` | the children must be waited for all the same | they vanish |
| `system` | changes no signal meanwhile | ignores `SIGINT` and `SIGQUIT`, and blocks `SIGCHLD` |
| `VMIN` over 1 | counts as 1 | waits for so many bytes |
| Enter with `ICANON`, without `ICRNL` | `\n` | `\r`, which ends no line |
| `IXON`, `IGNCR`, `VINTR`, `VEOF` and all else in `termios` that isn't [above](#the-terminal) | changes nothing: Ctrl-S, Ctrl-Z and Ctrl-\\ are keys like the others | works |
| `TCSAFLUSH`, `tcflush`, with `ICANON` | a line that isn't finished stays, unless `ICANON` changes | goes too |
| A program behind that reads from the terminal, or changes it | does so | is paused, by `SIGTTIN` or `SIGTTOU` |
| `send` before a connection | `ENOTCONN`, as POSIX says | `EPIPE` |
| `recv` of 0 bytes | 0 at once | waits until something comes |
| `close` of a socket with something unread | the other side sees the end | it sees `ECONNRESET` |
| `SO_LINGER` with a time of 0 | nothing | breaks the connection |
| Visitors between `bind` and `listen` | are taken | `ECONNREFUSED` |
| The number of `listen` | 8, always | counts |
| A visitor that nobody accepts | is closed after 30 s | stays |
| `accept` without a free number | closes the visitor | leaves it waiting |
| `shutdown(SHUT_RD)` while another thread is in `recv` | it goes on waiting | it gets 0 |
| A local server that ends before `accept` | the client reads the end | it gets `ECONNRESET` |
| `bind` of a local socket without a path, or to one that begins with a zero byte | `EINVAL` | has a name that is no file |
| `SOCK_SEQPACKET` | `EPROTONOSUPPORT` | works |
| A local message of more than 8,192 bytes | `EMSGSIZE` | works, up to about 200 KB |
| A local message to a socket that is connected to another | arrives | `EPERM` |
| `getsockname` and `getpeername` of a local socket, in a child | no path | the path |
| `SO_PEERCRED` in a child that got the client's side | 0 | the server's number |
| A local server given to a child, after the parent ended | its path leads nowhere | goes on |
| The permissions of a named pipe or of a local socket's path | `0666` and `0777`, always | kept, and count |
| `mknod` of a file | `EPERM` | works |
| A named pipe opened with `O_RDWR`, given to a new program | it can only read there. As 1 and 2 it can only write | it can do both |
| What was left in a named pipe when all closed it | the next reader gets it | is gone |
| `poll` of a named pipe opened with `O_NONBLOCK`, before anybody wrote | `POLLIN`, and then `read` gives 0 | nothing |
| `remove` of a named pipe, and `rename` over one | its stream stays in `/shared/pipes` until a restart. `unlink` removes it | nothing stays |
| A message of UDP to a port where nobody is | nobody is told | after `connect`, the next call is `ECONNREFUSED` |
| Messages of others that came before `connect` | are thrown away | stay |
| `connect` to `AF_UNSPEC` after `bind` to port 0 | the port stays | it goes |
| UDP to 255.255.255.255 without `SO_BROADCAST` | works | `EACCES` |
| Groups of UDP | `ENOPROTOOPT` | work |
| `connect` of a UDP socket, in a child | isn't known there | is |
| `getaddrinfo` without a type | TCP and UDP | `SOCK_RAW` too |
| `getaddrinfo` with a port over 65535 | `EAI_SERVICE` | takes its lowest 16 bits |
| `gethostbyaddr` of an address without a name | its numbers | nothing |
| The texts of `gai_strerror` and `hstrerror` | musl's words | glibc's words |
| An interface for 127.0.0.1 | isn't there | `lo` |
| `SO_RCVLOWAT` in `poll` | doesn't count | counts |
| `SO_RCVBUF`, `SO_SNDBUF` | change nothing | change the memory |
| `ioctl` of a socket | `ENOTTY`, also `FIONREAD` and `FIONBIO` | works |
| A socket without an entry, in a child | isn't there | is |
| The options of a socket, in a child | as at the start, and its own | the same |
| `poll` of a connection that is over | `POLLIN`, `POLLOUT` | `POLLHUP`, `POLLERR` too |
| `poll` at the end of a pipe | `POLLIN`, or nothing if it wasn't asked for | `POLLHUP`, always |
| `poll` of a pipe that nobody reads | `POLLOUT` | `POLLERR` too |
| `poll` of a device, for what it wasn't opened for | never ready | ready |
| `poll` of a number handed over as 3 or more, for what it can't do | ready, and then `EBADF` | never ready |
| More than 64 that can wait, in `poll` or `select` | `EINVAL` | work |
| The time given to `select` | stays | what is left of it |
| An alarm after `exec` | gone | stays |
| `pthread_join`, `pthread_detach` of a thread that was joined | `ESRCH` | undefined |
| Mutexes and conditions shared by two programs, robust ones, and those with a priority | `ENOTSUP`, when the attribute is set | work |
| `pthread_attr_setschedpolicy` with `SCHED_FIFO` or `SCHED_RR` | `ENOTSUP` | works |
| `pthread_attr_setstack` of less than 4 KB or more than 1 MB, `pthread_attr_setstacksize` of more than 1 MB | `EINVAL` | the least is 16 KB, and there is no most |
| Read-write locks, barriers, spin locks and `sem_init` for two programs | `ENOTSUP` | work |
| `sem_open` with more than 4,096, `sem_getvalue` of one with a name | `EINVAL`, `ENOSYS` | work |
| `sem_timedwait` after a signal whose function has `SA_RESTART` | goes on, as POSIX says | `EINTR` |
| A policy other than `SCHED_OTHER` in `sched.h` and `pthread.h` | `ENOTSUP` | works |
| `pthread_kill` of a thread that isn't the main one | `ENOTSUP`, but for 0 | its function runs in that thread |
| A thread that is cancelled in `printf`, or with the asynchronous type in a calculation | goes on | ends |
| `mtx_init` with a type that doesn't exist | `thrd_error` | `thrd_success` |
| `pthread_atfork` | 0, and never runs anything, as there is no `fork` | works |
| `pthread_create` in the lines of `vfork`'s child | `EINVAL` | works |
| `ITIMER_VIRTUAL`, `ITIMER_PROF` | `EINVAL` | work |
| `ws_xpixel`, `ws_ypixel` | 0 | kept |
| A size of 0 | `EINVAL` | accepted |
| `tcsetpgrp` with a group that isn't there | `EPERM`; 0 is `EINVAL` | `ESRCH` |
| `tcgetsid` | this program's number | its session's |
| `/dev/tty`, opened for both, given to a new program as 3 or more | it can only read there. As 1 and 2 it can only write | it can do both |
| The same signal several times while it is blocked, from `SIGRTMIN` on | once | each time |
| The third argument of a function with `SA_SIGINFO` | NULL | what the processor was doing |
| `sigaltstack` | kept and given back; functions run on the usual stack | used |
| More than about 200 messages while a function runs, or while this program doesn't wait | the end of a child can be lost, which the log says; waiting for it then never ends | can't happen |
| The messages of `getopt` | musl's words | glibc's words |
| `optind` when the last option lacks its value | one past the end, as POSIX says | the end |

## Inside

| File | |
|---|---|
| `library/posix/begin.c` | before `main`: the name for `err.h`, and what the C library does when nobody reads, and at interruptions |
| `library/posix/descriptor.c`, `pipe.c` | opening, reading, writing, `dup`, `fcntl`; pipes |
| `library/posix/at.c` | the functions with `at`: a path from an open folder, and then those without |
| `library/posix/pattern-classes.c` | the classes of characters for `glob`, without the tables of `text.1` |
| `library/posix/users.c`, `system.c`, `limits.c`, `log.c` | the user and the group; `uname` and `sysconf`; priorities, limits and the time used, from `/proc`; `syslog` |
| `library/posix/date.c`, `owner.c`, `space.c` | dates; `chown`; `statvfs` and `pathconf` |
| `library/posix/path.c` | a path from the current folder, and its errors; following links; what is at a path |
| `library/posix/stat.c`, `folder.c`, `listing.c`, `link.c` | what a thing is, and its marks; creating and removing, and the current folder; `readdir`; links |
| `library/posix/start.c`, `start.h` | what a new program gets, and its start: all ways end here |
| `library/posix/inherit.c` | the `umask`, the ignored signals and the priority, to a child and from the parent |
| `library/posix/script.c` | which file: `PATH`, and the line with `#!` |
| `library/posix/spawn.c`, `exec.c`, `shell.c` | `posix_spawn`; `exec`; `system` and `popen` |
| `library/posix/vfork.c`, `vfork-*.S` | `vfork`, and its jump for each processor |
| `library/posix/children.c`, `wait.c`, `group.c`, `foreground.c` | what is known of each child; waiting; groups; the terminal's list |
| `library/posix/signal.c`, `kill.c`, `signal-wait.c`, `signals.h` | what each signal does, and the mask; sending; `pause`, `sigwait` and the jumps |
| `library/posix/poll.c` | `poll` and `select`: one wait for each side of each number |
| `library/posix/timer.c` | `alarm` and `setitimer`: the thread, which a byte in a pipe wakes when the time changes |
| `library/posix/thread.c`, `thread-attributes.c`, `thread-keys.c` | starting, ending and joining, and the stacks; attributes and names; the values of each thread |
| `library/posix/mutex.c`, `condition.c`, `read-write-lock.c`, `barrier.c` | mutexes; conditions; read-write locks; barriers and spin locks |
| `library/posix/semaphore.c`, `named-semaphore.c`, `semaphores.h` | semaphores; those with a name |
| `library/posix/cancel.c` | the mark, the cleanups, and a wait for a stream with the thread's own beside it |
| `library/posix/thread-signal.c`, `schedule.c`, `c11-threads.c` | `pthread_sigmask` and `pthread_kill`; `sched.h` and its companions in `pthread.h`; `threads.h` |
| `library/posix/thread-wait.c`, `threads.h` | how all of these wait: a queue in the program's memory, and a stream for each thread, which a byte wakes |
| `library/posix/socket.c`, `sockets.h` | sockets: the record of each, `socket`, `bind`, `listen`, closing, and waiting |
| `library/posix/socket-tcp.c`, `socket-move.c` | `connect`, `accept`, `shutdown`; sending and receiving, and `MSG_PEEK` |
| `library/posix/socket-udp.c` | UDP: the port, the streams to the last addresses, and one message that was read ahead |
| `library/posix/socket-local.c` | local sockets: their names, connections, messages and `socketpair`, and how a child gets them |
| `library/posix/named-pipe.c` | `mkfifo`, and the wait in `open` |
| `library/posix/network-names.c`, `network-tables.c`, `interfaces.c`, `network.h` | `getaddrinfo` and its companions; services and protocols; `net/if.h` and `ifaddrs.h` |
| `library/posix/socket-options.c`, `socket-address.c` | options; addresses, to and from the kernel's texts |
| `library/shared/network-entry.c` | an entry in `/net`: also compiled into `base2h.1`, hidden |
| `third_party/musl/src/network/` | `inet_pton` and its companions, `htons` and the like; the older names, `gethostbyname` and `getservbyname`, on ours; the texts of errors. Unchanged |
| `library/posix/terminal.c`, `terminal.h` | which numbers are terminals, `termios`, the size, `ioctl`. The group in front is in `foreground.c` |
| `library/posix/own.c` | the program's numbers and its end |
| `library/posix/posix.h` | for these files only |
| `library/base2h/entry.c`, `details.c`, `date.c` | a thing in its folder, and its values: also compiled into `posix.1`, hidden |
| `library/posix/names.txt` | all the names that it exports, in order |
| `third_party/musl/src/signal/` | the sets, `siginterrupt` and `sigsetjmp`, unchanged |
| `third_party/musl/src/legacy/`, `src/linux/`, `src/stat/`, `src/time/utime.c` | the older functions of dates, unchanged, on `utimensat`; `err.h`, `ftw` and `utmpx.h` |
| `third_party/musl/src/regex/`, `src/temp/` | `glob`, with a hidden copy of `fnmatch`; the temporary names, unchanged |
| `library/c/adapted/nftw.c` | `nftw`, with `FTW_CHDIR`, which musl's ignores |
| `third_party/musl/src/misc/`, `src/unistd/`, `src/dirent/`, `src/termios/` | `getopt` and its companions, `basename`, `dirname`, `get_current_dir_name`, `sleep`, `usleep`, `scandir`, `alphasort`, `versionsort`, `ctermid`, `cfmakeraw` and the speeds, unchanged |

- Every function gives -1 and `errno`, which comes from the kernel's [`Error`](drivers.md#errors) by `error_to_errno`.
- A new function has `PUBLIC` before it, and its name in `names.txt`. All else is hidden.

**A named pipe** is a link to `/shared/pipes/<program>-<count>-<random>`, a pipe with two streams beside it:

| | |
|---|---|
| `.readers` | a pipe in which nobody writes. Each reader has it open to write, so that a writer can ask who reads: the kernel tells only who writes |
| `.arrivals` | a stream for everyone, where each that opens the pipe tells when it comes and when it goes on. Who waits for the other side waits here, and so also hears of one that came and left meanwhile |

The random part is there so that a name on a card, after a restart, never leads to another program's pipe.

**A local socket** is streams in the `/proc/N/shared` of the program that made them, which end with it:

| | |
|---|---|
| `socket-server-<count>-<random>` | of messages: each `connect` sends one. The path of `bind` is a link to it. Its `.open` is a pipe that the server has open to write, so a client that waits sees it end |
| `socket-messages-<count>-<random>` | of messages, for `SOCK_DGRAM`. Before the bytes of each is the sender's path, with a zero |
| `socket-connection-<count>-<random>` | made by the client: `.to-server` and `.to-client` are pipes. `.beside-to-server` and `.beside-to-client` are of messages, for what will go beside the bytes (8.3.3.6) |

- **The message of `connect`** is `1 <name of the connection> <the client's path>`. The 1 is its version. The path may be empty, or have spaces.
- `accept` opens its sides and removes the names, by which the client knows that it was accepted.
- **A child** gets the stream to read with the number as its label, such as `5`, and beside it `5.write`, `5.sent`, `5.received` and `5.other`: the server's `.open`, or
  for messages the stream of `connect`. Of a named pipe, `5.held` is the reader's `.readers`. 1 and 2 have the stream to write first.

## Tests

`test/kernel/posix.c`, `posix-more.c`, `posix-programs.c`, `posix-signals.c`, `posix-terminal.c`, `posix-waits.c`, `posix-pthreads.c`, `posix-more-threads.c`, `posix-sockets.c` and `posix-local.c`, on both, start the programs `test/programs/posix-*.c`. Each of them is **compared with Linux**:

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
- Those that start programs also have `posix-children.h`: the program is its own child, by a link `child`.
- `posix-system.c` runs our [`/bin/sh`](../user/sh.md), and compares it with Linux's. `echo` and `cat` are
  [the tools](../user/tools.md) of `/rom/bin`.
- `posix-terminal.c` runs in a terminal, and asks its other side to type and to change the size. On Linux that is
  `posix-terminal.py`, for which the `Makefile` has `ON_LINUX_posix-terminal`; on our system, `test/kernel/posix-terminal.c`.
- A new program needs only its line in the `Makefile`, such as
  `LIBRARIES_posix-descriptors := posix.1 core.1 base2h.1 res2h.1`, and the include of its header.

`posix-sockets.c` and `posix-udp.c`, both of the test `posix-sockets`, need no network: all is at 127.0.0.1, with ports of the kernel's choice. What
needs names, interfaces or a network without room is in `test/kernel/posix-udp-fake.c`, only in the emulator, with the network of `network-driver.h`. In the emulator, `test/user/posix.py` also
talks from the PC to `test/programs/posix-serve.c`, a small ported server.

`sh` in a terminal is the largest user of the last part: `test/kernel/sh-typing.c` starts `test/programs/sh-typing.c`, which makes
a pty, types in it and checks what comes, without Linux.

`test/pc/library-names.sh` compares `names.txt` with what the library exports.

`posix-local.c` also runs on a card in memory, looks for names left behind, and writes its speed in the log.
