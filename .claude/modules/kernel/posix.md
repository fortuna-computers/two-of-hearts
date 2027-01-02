# POSIX

How the POSIX functions map to the kernel's design. The library is outside the kernel (DECISIONS "The kernel does not know about POSIX").

## Code map

How it works: `doc/internals/c-library.md`.

| File | What it has |
|---|---|
| `third_party/musl/` | musl 1.2.5, unchanged: the headers, and the functions that are built. `README.md`: the version and the security fixes |
| `third_party/musl/src/env/` | `getenv` and its companions, built into `base2h.1`, not into `core.1` |
| `third_party/compiler-rt/` | LLVM's 23.1.8, unchanged: `double` and 64 bits on the Nano |
| `library/files.mk` | The libraries of `/rom/lib`, and the files of each, also those for one processor |
| `library/c/start.c` | Linked into each program that uses the library: from `program_entry` to `exit` |
| `library/c/lock.c`, `locks.h` | What musl needs inside: the locks, with what the signals of `posix.1` ask of them |
| `library/c/errno.c`, `thread-record.h` | The record of each thread, with its `errno` and what `posix.1` has of it. Exported for `posix.1` |
| `library/c/waits.h` | Inside `core.1`: when a signal ends a read, a write or a sleep |
| `library/c/pages.h`, `pages.c`, `malloc.c` | The pages under `malloc`, from `memory_more`; and the names of `malloc` |
| `library/c/no-files.c` | The `__uflow` that `strtol` never calls, hidden; `core.1` has the real one |
| `library/c/core.c` | What `core.1` does at the start: writing the buffers at the end |
| `library/c/descriptors.h`, `descriptors.c`, `errors.h`, `errors.c` | The numbers of open files, and `Error` as `errno`. Exported, for 8.3 |
| `library/posix/` | `posix.1`: `begin.c` (the hooks of the table), `descriptor.c`, `pipe.c`, `path.c`, `own.c`, `stat.c`, `folder.c`, `listing.c`, `link.c`, `at.c`, `date.c`, `owner.c`, `space.c`, `pattern-classes.c` (for musl's `glob`); `users.c`, `system.c`, `limits.c`, `log.c` (the user, `uname`, `sysconf`, priorities, limits, `syslog`); starting programs: `start.c`, `start.h`, `inherit.c` (`umask`, ignored signals, priority), `script.c`, `spawn.c`, `exec.c`, `vfork.c` with `vfork-*.S`, `shell.c`, `children.c`, `wait.c`, `group.c`, `foreground.c`; signals: `signal.c`, `kill.c`, `signal-wait.c`, `signals.h`; waiting: `poll.c` (`select` too), `timer.c` (`alarm`, `setitimer`); the terminal: `terminal.c`, `terminal.h`, with `foreground.c`; and `names.txt`, what it exports. How it works: `doc/internals/posix.md` |
| `library/posix/thread.c`, `thread-attributes.c`, `thread-keys.c`, `mutex.c`, `condition.c`, `read-write-lock.c`, `barrier.c`, `cancel.c`, `thread-signal.c`, `schedule.c`, `thread-wait.c`, `threads.h` | In `posix.1`: `pthread.h` and `sched.h` |
| `library/posix/semaphore.c`, `named-semaphore.c`, `semaphores.h`, `c11-threads.c` | In `posix.1`: `semaphore.h` and `threads.h` |
| `library/posix/sockets.h`, `socket.c`, `socket-tcp.c`, `socket-udp.c`, `socket-move.c`, `socket-options.c`, `socket-address.c` | In `posix.1`: sockets of TCP and UDP |
| `library/posix/socket-local.c`, `named-pipe.c` | In `posix.1`: local sockets and `socketpair`; `mkfifo` and the wait in `open` |
| `library/posix/network.h`, `network-names.c`, `network-tables.c`, `interfaces.c` | In `posix.1`: `netdb.h`, `net/if.h` and `ifaddrs.h` |
| `library/shared/network-entry.h`, `network-entry.c` | Also compiled into `base2h.1`: an entry in `/net/tcp/connections` or `/net/udp/connections` |
| `third_party/musl/src/network/` | In `posix.1`: `inet_pton` and its companions, the order of bytes, and the older functions of names, which call ours |
| `test/kernel/posix-sockets.c`, `test/programs/posix-sockets.c`, `posix-udp.c`, `posix-serve.c` | Sockets and names compared with Linux, with our own cases behind letters; and a server for `test/user/posix.py` |
| `test/kernel/posix-local.c`, `test/programs/posix-local.c` | Local sockets and named pipes compared with Linux, and ours: names left behind, a card, the speed |
| `test/kernel/posix-udp-fake.c` | `posix-udp.c` with a false network: names, interfaces, no room |
| `library/base2h/entry.c`, `details.c`, `date.c` | Also compiled into `posix.1`: a thing in its folder, and its values |
| `third_party/musl/src/legacy/`, `src/linux/`, `src/stat/`, `src/time/utime.c` | In `posix.1`: `utimes` and its companions, and `utmpx.h` |
| `third_party/musl/src/signal/`, `src/misc/`, `src/unistd/`, `src/dirent/`, `src/termios/` | In `posix.1`: the sets of signals, `siginterrupt`, `sigsetjmp`; `getopt` and its companions, `basename`, `dirname`, `get_current_dir_name`, `sleep`, `usleep`, `scandir`, `alphasort`, `ctermid`, `cfmakeraw` and the speeds |
| `test/programs/posix-compare.h`, `posix-descriptors.c`, `posix-files.c`, `test/kernel/posix.c` | The comparison with Linux, and the programs that use it |
| `test/kernel/posix-more.c`, `test/programs/posix-more-files.c`, `posix-names.c`, `posix-users.c`, `posix-inherit.c` | The same for the functions with `at`, dates, owners, space and `pread`; names; the user, the system, limits and the log; and what a child inherits |
| `test/kernel/posix-programs.c`; `test/programs/posix-children.h`, `posix-programs.c`, `posix-vfork.c`, `posix-system.c` | The same for starting programs, in a test of its own: with `posix` it passed the board's 30 s |
| `test/kernel/posix-signals.c`, `test/programs/posix-signals.c` | The same for signals, also a test of its own |
| `test/kernel/posix-terminal.c`, `test/programs/posix-terminal.c`, `posix-terminal.py`, `test/user/posix.py` | The same for the terminal, whose other side the program asks to type; and a program that asks for a key under our shell |
| `test/kernel/posix-waits.c`, `test/programs/posix-waits.c` | The same for `poll`, `select` and `alarm`, a test of its own: with them `posix-more` would pass the board's 30 s. A new size of the terminal is in `posix-terminal` |
| `test/kernel/posix-pthreads.c`, `test/programs/posix-pthreads.c` | The same for `pthread.h`, with our own cases behind letters. |
| `test/kernel/posix-more-threads.c`, `test/programs/posix-more-threads.c` | The same for the other locks, semaphores, cancelling, the signals of each thread, `sched.h` and `threads.h` |
| `programs/sh/` | The first program on it, which `system` and `popen` start: `modules/apps/sh.md` |
| `library/c/abort.c`, `assert.c` | In `res2h.1`: a crash, and the line before it |
| `third_party/musl/src/math/`, `MATH` in `library/files.mk` | `math.1`: unchanged, with the files that each processor has of its own |
| `third_party/musl/src/fenv/` | In `core.1`: the marks and the rounding of each processor, which `math.1` asks |
| `library/c/clock.c`, `locale.c`, `entropy.c` | In `core.1`: the clocks and sleeping, the one locale, and `getrandom` |
| `library/c/adapted/__tz.c` | The zone, from `TZ` or the setting, without files of zones |
| `third_party/musl/src/regex/`, `text.1_FILES` in `library/files.mk` | `text.1`: regular expressions, and the wide characters in `src/stdio`, `src/string` and `src/ctype` |
| `library/c/adapted/iconv.c`, `library/c/iconv-tables.h`, `iconv-tables.c`, `scripts/make-iconv-tables.c` | `iconv`, which maps its Asian tables, and what makes their files |
| `test/pc/c17-functions.txt`, `c-library-names.sh` | The functions of standard C, and which task brings those that are left |
| `library/c/long-double.c` | On the Nano: `long double` to `double` and back, from GCC's library |
| `library/c/long-double-arithmetic.c`, `divide-long-double.c`, `complex-long-double.c` | In `rare-math.1`, on the Nano: what GCC calls for `long double` and complex numbers |
| `third_party/musl/src/complex/`, `RARE_MATH` in `library/files.mk`, `library/c/adapted/catanl.c` | `rare-math.1`: unchanged, but for `catanl`, which musl rounds to `float` |
| `library/c/adapted/vfprintf.c`, `vfscanf.c`, `floatscan.c`, `floatscan.h`, `strtod.c` | `printf`, `scanf` and `strtod`, in `double` |
| `library/c/remove.c`, `rename.c`, `names.h`, `names.c` | `remove` and `rename`, done to the folder, and the mark `read_only` |
| `third_party/musl/src/stdio/`, `library/c/adapted/` | `FILE`: unchanged what doesn't touch a descriptor or a lock |
| `library/c/adapted/` | Also musl's files that we changed: `exit.c`, `_Exit.c`, `features.h` (`hidden` does nothing), `locale_impl.h` (always UTF-8), `glue.h` and `malloc.c` (`mallocng` on our pages), `riscv32/` (`setjmp` with registers of 32 bits) |
| `library/shared/gate.h`, `gate.c`, `calls.h`, `mark.c` | Compiled into each library: `library_entry`, the way into the kernel, its calls as functions, and the mark |
| `Makefile`, "The libraries of /rom/lib" | The rules for both platforms; `LIBRARIES_<name>` says which test programs use them |
| `test/programs/c-strings.c`, `c-ends.c`, `c-calculations.c`, `c-memory.c`, `c-descriptors.c`, `c-files.c`, `c-answer.c`, `c-children.h`, `c-arithmetic.c` and its table `c-arithmetic.py`, `c-math.c` and its table `c-math.py`, `test/kernel/c-math.c`, `c-rare-math.c` and its table `c-rare-math.py`, `test/kernel/c-rare-math.c`, `c-text.c` and its table `c-text.py`, `test/kernel/c-text.c`, `test/kernel/c-library.c`, `test/pc/c-pages.c`, `test/user/c-library.py`, `test/pc/c-library.sh` | The tests |

## The check (2026-12-22)

All 1,243 names in the POSIX.1-2024 index of system interfaces, each compared on paper with the decisions of that day. Nothing was run. Only a few difficult points (`exec`, `write`, `mmap`, `link`, `fork`) were looked up in the text of POSIX.1-2017; the rest is from Claude's knowledge of it.

| Result | Names |
|---|---|
| Only calculate or handle memory of their own; the kernel isn't involved | 739 |
| Work with what is designed | 283 |
| Work with the additions below (all decided since) | 188 |
| Work only partly, whatever is added | 26 |
| Can't work | 7 |

Each name is counted once, under its main obstacle.

## Additions

All 14 were decided with Andre on 2026-12-22 (DECISIONS). What is still to define in each is noted there.

### 1. Handing over what is already open

The description that starts a program names its `input`, `output` and `error` by path, so each is opened again, from the start of the file. In POSIX a program and the ones it starts share the open file and its position: in `(date; ls) > out.txt`, `ls` writes after `date`. With paths, `ls` would write over it. POSIX also hands over any number of open files, not three.

Decided: the description lists the resources that the child inherits, all open in the parent, each with a label (`process.md` "Inherited resources are a label and something open"; the library uses `3` and so on for its numbers), and the position belongs to the open resource in the kernel, shared by whoever holds it. Only a stream has a position (`resolver.md` "Only streams have a position"), so a file is inherited as one.

Functions (4): `popen` `posix_spawn` `posix_spawnp` `system`

### 2. Turning into another program (`exec` without `vfork`)

`exec` keeps the process number, the parent and the open files. Creating an entry always gives a new number. `env`, `nice` and the shell's `exec` do this.

Decided: a process can replace its program and keep the number. With `process_replace` (DECISIONS "The small choices of `process`").

Functions (7): `execl` `execle` `execlp` `execv` `execve` `execvp` `fexecve`

### 3. Interrupting a busy program

A POSIX signal runs a function of the program at once, even in the middle of a calculation. `signals` is only seen when the program reads it.

Decided: a program can give a function with its `signals`; when a message arrives, the kernel interrupts the main thread and runs it. A program that sets no handler doesn't open its `signals`, and ending it directly is what POSIX does by default. Not for one thread (DECISIONS "Only the whole program gets signals, not one thread"), so `pthread_kill` doesn't work, and `pthread_cancel` only when the thread next calls the library. The kernel never interrupts a thread inside one of its own calls, but makes a waiting call return early.

Functions (12): `alarm` `kill` `killpg` `pthread_cancel` `pthread_kill` `pthread_setcanceltype` `sigaction` `siglongjmp` `signal` `sigqueue` `timer_create` `timer_settime`

### 4. Pausing a program (Ctrl-Z)

`waitpid` and the shell's `fg` and `bg` expect that a program can be paused and continued. The kernel can only end one. The way a program ended by a signal has to reach the parent too.

Decided: creating `/proc/12/pause` pauses, removing it continues; the parent gets `paused` and `continued` in its `signals`. A program ended by a signal is `ended 12 stopped`; which signal, only the library could say.

Functions (3): `wait` `waitid` `waitpid`

### 5. Every waiting call: a time limit, and not waiting

Only sending has the choice not to wait. POSIX needs it for reading, connecting, accepting and locking too, and a time limit for all of them. `poll` also asks whether a stream has room to write.

Decided: every call that can wait takes a time limit, which can be none or zero. With no resources and a time limit, `res_wait` is also `sleep`. `res_wait` takes for each resource what to wait for: something to read, room to write or a change in a database; `res_lock` says when the last holder died (`resolver.md` "The calls of programs").

Functions (37): `accept` `accept4` `aio_suspend` `clock_nanosleep` `cnd_timedwait` `connect` `fcntl` `mtx_timedlock` `mtx_trylock` `nanosleep` `poll` `ppoll` `pselect` `pthread_cond_clockwait` `pthread_cond_timedwait` `pthread_mutex_clocklock` `pthread_mutex_consistent` `pthread_mutex_timedlock` `pthread_mutex_trylock` `pthread_mutexattr_getrobust` `pthread_mutexattr_setrobust` `pthread_rwlock_clockrdlock` `pthread_rwlock_clockwrlock` `pthread_rwlock_timedrdlock` `pthread_rwlock_timedwrlock` `pthread_rwlock_tryrdlock` `pthread_rwlock_trywrlock` `read` `recv` `select` `sem_clockwait` `sem_timedwait` `sem_trywait` `send` `sigtimedwait` `sleep` `thrd_sleep`

### 6. Resources that outlive their creator

What a program creates is in `/proc/12/shared` and disappears with it. POSIX queues, named semaphores, shared memory and named pipes stay, and any program finds them by name.

Decided: `/shared` holds them (`ipc.md`; DECISIONS "`/tmp` has only files, in a module `ramdisk`; the rest goes to `/share`"). Ported software names a pipe or a local socket with any path, often in `/tmp`: the library creates it in `/shared`, and a link to it at the path asked for ("The small choices of the POSIX library"). The library builds everything here on it, including locks on part of a file (a shared table) and local sockets (pairs of streams).

Functions (29): `lockf` `mkfifo` `mkfifoat` `mknod` `mknodat` `mq_close` `mq_getattr` `mq_notify` `mq_open` `mq_receive` `mq_send` `mq_setattr` `mq_timedreceive` `mq_timedsend` `mq_unlink` `msgctl` `msgget` `msgrcv` `msgsnd` `sem_close` `sem_open` `sem_unlink` `semctl` `semget` `semop` `shmat` `shmctl` `shmdt` `shmget`

### 7. Removing something that is open

In POSIX a removed file goes on existing for those who have it open. Not defined for `db_remove`. `rmdir` must refuse a folder that isn't empty.

Decided: the name disappears at once and the contents when the last user closes it; on FAT the kernel delays the real removal. A folder with something in it can't be removed, and a rename replaces the old file even if it is open (DECISIONS "The file systems' small choices").

Functions (8): `remove` `rename` `renameat` `rmdir` `shm_unlink` `tmpfile` `unlink` `unlinkat`

### 8. More information about a resource, and changing it

`stat` needs a number that identifies each file (`cp`, `find` and `tar` compare it), its device, and links seen as links. `touch`, `cp -p` and `chmod +x` change the date and the marks, and `res_info` only reads. `df` needs the free space.

Decided: a folder's entry for a file is a small database (type, size, date, executable, link target). Reading it is `stat`, changing keys in it is `touch` and `chmod`, creating one with a target is `symlink`, each followed by a flush. FAT keeps dates in steps of 2 seconds. The file is identified by `id` and `device`, and `free` in `/dev/sd/settings` is the free space ("Second check").

Functions (15): `fstat` `fstatat` `fstatvfs` `ftok` `futimens` `lstat` `nftw` `readlink` `readlinkat` `stat` `statvfs` `symlink` `symlinkat` `utimensat` `utimes`

### 9. Writing at the end of a file

With `O_APPEND`, two programs writing to one log never write over each other. `block_write` takes a position, which may be out of date by then.

Decided: a special position, "at the end", worked out by the kernel in the same step. A stream opened with `OPEN_END` always writes at the end (`resolver.md`), also when it is handed to a new program (`>>`).

Functions (2): `open` `openat`

### 10. Saving a file now

`db_flush` was only for databases.

Decided: `res_flush`, for any resource, replaces `db_flush`; for a database it is also what makes the changes count (`resolver.md` "A flush is a commit"). `sync` saves only what its own program has open ("Second check").

Functions (5): `aio_fsync` `fdatasync` `fsync` `msync` `sync`

### 11. The rest of the network

Only TCP is designed. Missing: UDP, where each message has an address; asking for the address of a name; the addresses and options of a connection; closing only the sending side.

Decided: `/net/udp`, with the address next to each message; `/net/names/example.com`, a database; every open connection has a database in `/net/tcp/connections` or `/net/udp/connections`, with both addresses and its options. The library creates each connection there with a name of its own, so it knows where its `settings` are: addresses, options, and `sending = false` for `shutdown`. For `sendto` it opens the path of each address inside that of the port, and keeps the streams (`net.md` "What concerns only the network is in the tree, not in calls"). The interfaces are in `/net/interfaces`.

Compared again on 2026-12-31, now also the flags and options, on paper (7.15.11). The kernel lacked only `bind` to an address, and `bind` before `connect`: `from` (`net.md` "Sockets need only this side's address (7.15.11)"). The rest is the library's:
- **`bind`** creates the server at once, so that a taken port is told there, and `getsockname` knows the port; `connect` after it removes the server and creates a connection with the same `from`. `listen` does nothing more, so visitors are accepted by the kernel from `bind` on, up to 8, whatever number `listen` got.
- **UDP**: a socket without `connect` is a server, with port 0 if it had no `bind`. `connect` keeps the server, and the library throws away the messages of others. A message longer than the reader's memory is cut by the library (`MSG_TRUNC`): the kernel keeps it and says that it doesn't fit.
- **Flags**: `MSG_PEEK` (the library keeps what it read), `MSG_WAITALL`, `MSG_DONTWAIT`, `MSG_NOSIGNAL`, `MSG_CTRUNC`, `MSG_EOR`: in the library. `MSG_OOB`: an error, `EOPNOTSUPP`; `sockatmark` always says no.
- **Options**: `SO_KEEPALIVE` and `TCP_NODELAY` are in `settings`. `SO_ERROR`, `SO_TYPE`, `SO_ACCEPTCONN`, `SO_RCVTIMEO`, `SO_SNDTIMEO`, `SO_RCVLOWAT`: the library knows them. `SO_REUSEADDR` and `SO_BROADCAST` are always on. `SO_RCVBUF`, `SO_SNDBUF`, `SO_SNDLOWAT`, `SO_DEBUG`, `SO_DONTROUTE`, `SO_OOBINLINE`: accepted, and change nothing.
- **`SO_LINGER`**: only partly. `close` never waits, and never breaks a connection on purpose (a time of 0).
- **IPv6**: `EAFNOSUPPORT`. The drivers have only IPv4, so one server for both doesn't come up.
- **`shutdown`** of reading: the library stops reading. `getservbyname` and `getprotobyname`: small tables in the library.

Functions (17): `bind` `getaddrinfo` `getnameinfo` `getpeername` `getsockname` `getsockopt` `if_indextoname` `if_nameindex` `if_nametoindex` `listen` `recvfrom` `recvmsg` `sendmsg` `sendto` `setsockopt` `shutdown` `socket`

### 12. What a terminal is

Editors such as vi turn off echo and line editing, ask for the size of the window, and talk to the terminal even when `output` is a file. A program only gets plain streams.

Decided: a terminal is a standard folder with `input`, `output` and `settings` (size, echo, line editing). It is a folder `ptyN` in the terminal's own `shared`, and a program finds its own by the variable `TERMINAL` in `env` (`design.md` "Terminal", 2026-12-31). Ctrl-C reaches those that the shell lists in the pty's `settings` (the same place). The kernel does the line discipline in it (`ipc.md`, 7.33); what `termios` has beyond its `settings` is remembered and changes nothing ("The small choices of the POSIX library").

Functions (20): `ctermid` `grantpt` `isatty` `posix_openpt` `ptsname` `ptsname_r` `tcdrain` `tcflow` `tcflush` `tcgetattr` `tcgetpgrp` `tcgetsid` `tcgetwinsize` `tcsendbreak` `tcsetattr` `tcsetpgrp` `tcsetwinsize` `ttyname` `ttyname_r` `unlockpt`

### 13. More information about a process

Parent, processor time used and priority.

Decided: `parent` and `cpu` in `info`; `priority` in `/proc/<number>/settings`. To define: the same for one thread. When the parent has ended, `parent` is 0.

Functions (12): `clock` `clock_getcpuclockid` `getppid` `getpriority` `getrusage` `nice` `pthread_getcpuclockid` `pthread_getschedparam` `pthread_setschedparam` `pthread_setschedprio` `setpriority` `times`

### 14. Small missing pieces

Random numbers; a clock that never jumps when the time is set; asking the kernel for one more piece of memory; making memory executable (`dlopen`); choosing a thread's stack size.

Decided: `/dev/random` (and `/dev/null`); an `uptime` key in `/dev/clock`; a call for each of the others.

Functions (17): `aligned_alloc` `calloc` `clock_getres` `clock_gettime` `dladdr` `dlclose` `dlerror` `dlopen` `dlsym` `getentropy` `malloc` `posix_memalign` `pthread_create` `realloc` `reallocarray` `thrd_create` `timespec_get`

## Only partly

- **`mmap`, `mprotect`**: the common uses work, on blocks (Andre). Shared memory (`shm_open` and `mmap`) is a block in `/shared`, mapped by each program; memory of one's own is a piece of memory; a file is a block too, read into memory once, shared by every program that maps it, and written back on `msync` or when it is unmapped. The library opens a block for each `mmap`, and `munmap` closes it (`resolver.md` "A mapping lasts until the block is closed"). What doesn't work needs an MMU: choosing the address (`MAP_FIXED`), mapping a file bigger than the free memory, and protecting single pages (`mprotect`).
- **Permissions**: only "executable" and "read-only" are kept; the rest is accepted and forgotten (DECISIONS).
- **Scheduling policies, priority ceilings, limits (`setrlimit`)**: simple priorities and a memory limit exist; the rest gives an error (DECISIONS).
- **`pthread_atfork`** is accepted but never used, since `fork` doesn't exist. **`sigaltstack`** needs addition 3. **`sockatmark`**: urgent data is probably missing in the network library (not checked).

Functions (26): `chmod` `fchmod` `fchmodat` `getrlimit` `mmap` `mprotect` `munmap` `posix_spawnattr_getschedpolicy` `posix_spawnattr_setschedpolicy` `pthread_atfork` `pthread_attr_getschedpolicy` `pthread_attr_setschedpolicy` `pthread_mutex_getprioceiling` `pthread_mutex_setprioceiling` `pthread_mutexattr_getprioceiling` `pthread_mutexattr_getprotocol` `pthread_mutexattr_setprioceiling` `pthread_mutexattr_setprotocol` `sched_getparam` `sched_getscheduler` `sched_setparam` `sched_setscheduler` `setrlimit` `sigaltstack` `sockatmark` `umask`

## Can't work

- **`fork`, `_Fork`**: need a copy of the program at the same addresses, so an MMU. `vfork` followed by `exec` covers most uses (DECISIONS); it is no longer in POSIX.
- **`link`, `linkat`**: FAT can't give a file two names. They return an error (DECISIONS), and most tools then copy.
- **`posix_typed_mem_open`, `posix_typed_mem_get_info`, `posix_mem_offset`**: an optional part of POSIX that hardly any system has.

## Differences that remain in the functions that work

- FAT (all in DECISIONS): capitals are ignored in names; the characters `: * ? " < > |` and `\` are an error; dates are in steps of 2 seconds, except for the last 512 files changed; files up to 4 GB (not on exFAT cards). `/tmp` has none of these.
- One user: every question about users gives the same answer, and changing to another user is an error.
- Between `vfork` and `exec`, `getpid` in the child may give the parent's number.

## Work with what is designed

`_Exit` `_exit` `abort` `access` `aio_cancel` `aio_error` `aio_read` `aio_return` `aio_write` `bindtextdomain` `call_once` `catclose` `catgets` `catopen` `chdir` `chown` `clock_settime` `close` `closedir` `closelog` `cnd_broadcast` `cnd_destroy` `cnd_init` `cnd_signal` `cnd_wait` `creat` `dbm_clearerr` `dbm_close` `dbm_delete` `dbm_error` `dbm_fetch` `dbm_firstkey` `dbm_nextkey` `dbm_open` `dbm_store` `dirfd` `dprintf` `dup` `dup2` `dup3` `endgrent` `endhostent` `endnetent` `endpwent` `endutxent` `environ` `errno` `exit` `faccessat` `fchdir` `fchown` `fchownat` `fclose` `fdopen` `fdopendir` `fflush` `fgetc` `fgetpos` `fgets` `fgetwc` `fgetws` `fmtmsg` `fopen` `fpathconf` `fprintf` `fputc` `fputs` `fputwc` `fputws` `fread` `free` `freopen` `fscanf` `fseek` `fseeko` `fsetpos` `ftell` `ftello` `ftruncate` `fwprintf` `fwrite` `fwscanf` `getc` `getc_unlocked` `getchar` `getchar_unlocked` `getcwd` `getdate` `getdelim` `getegid` `geteuid` `getgid` `getgrent` `getgrgid` `getgrgid_r` `getgrnam` `getgrnam_r` `getgroups` `gethostent` `gethostid` `gethostname` `getline` `getlogin` `getlogin_r` `getnetbyaddr` `getnetbyname` `getnetent` `getpgid` `getpgrp` `getpid` `getpwent` `getpwnam` `getpwnam_r` `getpwuid` `getpwuid_r` `getresgid` `getresuid` `getsid` `getuid` `getutxent` `getutxid` `getutxline` `getwc` `getwchar` `glob` `lchown` `lio_listio` `lseek` `mkdir` `mkdirat` `mkdtemp` `mkostemp` `mkstemp` `mlock` `mlockall` `mtx_destroy` `mtx_init` `mtx_lock` `mtx_unlock` `munlock` `munlockall` `opendir` `openlog` `pathconf` `pause` `pclose` `perror` `pipe` `pipe2` `posix_close` `posix_devctl` `posix_fadvise` `posix_fallocate` `posix_getdents` `posix_madvise` `pread` `printf` `psiginfo` `psignal` `pthread_barrier_destroy` `pthread_barrier_init` `pthread_barrier_wait` `pthread_cond_broadcast` `pthread_cond_destroy` `pthread_cond_init` `pthread_cond_signal` `pthread_cond_wait` `pthread_detach` `pthread_exit` `pthread_getspecific` `pthread_join` `pthread_key_create` `pthread_key_delete` `pthread_mutex_destroy` `pthread_mutex_init` `pthread_mutex_lock` `pthread_mutex_unlock` `pthread_once` `pthread_rwlock_destroy` `pthread_rwlock_init` `pthread_rwlock_rdlock` `pthread_rwlock_unlock` `pthread_rwlock_wrlock` `pthread_self` `pthread_setcancelstate` `pthread_setspecific` `pthread_sigmask` `pthread_spin_destroy` `pthread_spin_init` `pthread_spin_lock` `pthread_spin_trylock` `pthread_spin_unlock` `pthread_testcancel` `putc` `putc_unlocked` `putchar` `putchar_unlocked` `puts` `pututxline` `putwc` `putwchar` `pwrite` `quick_exit` `raise` `readdir` `readdir_r` `readv` `realpath` `rewind` `rewinddir` `scandir` `scanf` `sched_get_priority_max` `sched_get_priority_min` `sched_rr_get_interval` `sched_yield` `seekdir` `sem_destroy` `sem_getvalue` `sem_init` `sem_post` `sem_wait` `setegid` `seteuid` `setgid` `setgrent` `sethostent` `setlogmask` `setnetent` `setpgid` `setpwent` `setregid` `setresgid` `setresuid` `setreuid` `setsid` `setuid` `setutxent` `shm_open` `sigpending` `sigprocmask` `sigsuspend` `sigwait` `sigwaitinfo` `socketpair` `stderr` `stdin` `stdout` `sysconf` `syslog` `telldir` `thrd_current` `thrd_detach` `thrd_exit` `thrd_join` `thrd_yield` `time` `timer_delete` `timer_getoverrun` `timer_gettime` `tmpnam` `truncate` `tss_create` `tss_delete` `tss_get` `tss_set` `uname` `ungetc` `ungetwc` `vdprintf` `vfprintf` `vfscanf` `vfwprintf` `vfwscanf` `vprintf` `vscanf` `vwprintf` `vwscanf` `wordexp` `wprintf` `write` `writev` `wscanf`

## Second check (2026-12-28)

The calls as they were after `resolver`, `process`, `ipc`, `copy` and `/net` were designed, compared on paper with the first check. Nothing was run. No other name became impossible.

Missing in the kernel, and what was decided:
- **What is already open** couldn't be described, nor used as a block, without its path: `fstat`, `ftruncate`, `pread`, `pwrite`, `mmap` on an inherited descriptor. `res_info` and `block_from_stream` (`resolver.md` "What is open can be described, and gives a block (7.5.4)").
- **Which file it is** (`st_ino`, `st_dev`): `id` and `device`, in the same decision.
- **Free space** (`statvfs`): `free` in `/dev/sd/settings` (`fs.md` "The raw card is in fs, and only read (7.11)").
- **`sync`**: no call. The library saves what its own program has open. (Andre, Claude's pick.)
- **`dlopen`**: a call was decided, and isn't designed. With the compiler (section 9).
- **The path of what was inherited**, for `isatty`, `tcsetattr` and the like: `res_info` gives it too (the same decision).

Works, with limits:
- **Signals**: a program that waits for a child must open `signals`, and from then on "stop" doesn't end it directly. With `process_on_signal` (call 48) Ctrl-C also reaches it while it calculates or waits.
- **Which signal**: "stop" has no such word, but its sender tells: from the kernel, as Ctrl-C is, it is `SIGINT`; from a program, `SIGTERM`. The kernel's other ones (restarting, a parent that ended) so look like Ctrl-C.
- **Memory protection**: threads, `mmap` and pieces of `malloc` share 8 areas (not 12, as this was designed with); about 8 MB of `malloc` takes 7 (OPEN_QUESTIONS "Threads and the 8 areas of memory protection").
- **Arguments and `env`**: 16 KB for all, which `sysconf(_SC_ARG_MAX)` must say.
- **`errno` of each thread**: on the Nano the library can set `tp` for its own threads. In the emulator that register belongs to Linux's C library, so there it is found by the address of the stack. Both work (8.7).
- **Giving something open to a program that already runs** (`SCM_RIGHTS`): built in the kernel (7.32.1), not yet in our libraries (7.32.2): the library puts it in `/shared` with `res_give` and sends the path (`ipc.md` "Giving something open to a running program (7.32)"). OpenSSH and tmux use it.
- **`poll`**: at most 64 streams for each `res_wait`.
- **Removing a file with the mark `read_only`**: POSIX allows it, so the library takes the mark off first.

## Where the library comes from

Decided: "musl's headers and calculations, our code towards the kernel", below; that code is built on our own library (DECISIONS "The POSIX layer is built on our own library"). What was measured on 2026-12-28 with musl 1.2.5, on the PC; nothing was run on the Nano:
- **Headers**: all of POSIX.1-2024's (a list from Claude's memory) but `stdatomic.h`, which GCC brings, `ndbm.h` and `devctl.h`. Of the functions above that involve the kernel, 19 aren't in musl's headers: the 9 `dbm_`, 5 new waiting calls (`sem_clockwait` and the like), the 3 for typed memory, `posix_devctl` and `posix_getdents`.
- **Size**, for the P4 with `-Os`: `printf` alone is 28 KB, a small `grep` 39 KB; all of musl is 544 KB of code and data, its headers 450 KB.
- **By part** (2026-12-31, the same musl, `-Os -fPIC`; object files added up, not linked or run; 554 KB in all). A core with strings, `ctype`, `stdlib`, `malloc` (the new one), `stdio` without wide characters, and time: 81 KB with what it pulls in, 4.5 KB of variables, and 26 KB of the compiler's routines, most of it for `long double` (13 KB would do for `double` and 64 bits): about 110 KB. Math: `float` and `double` 95 KB, `long double` 60, complex numbers 15; the `float` functions alone would be 46, since they use some of `double`. `iconv`: 144 KB, of which 133 are the tables for Chinese, Japanese and Korean. Regular expressions, wide characters and the rest of the text: about 56 KB. The core still has musl's Linux code, which ours replaces.
- **`core.1` complete** (2027-01-01, 8.2.4, on the Nano): 56,390 bytes of code and 3,532 of variables, in a file of 72 KB. With the two libraries that it needs, 152 KB. A program with all three has 305 KB besides its own code, with its stack (64 KB) and the first piece for `malloc` (64 KB).
- **The P4**: musl's `setjmp` and `longjmp` for 32-bit RISC-V use `double` registers, which the P4 lacks; with `fsw` and `flw` in place of `fsd` and `fld` it builds.
- **Small compilers**: tcc, for x86-64, read 178 of 183 headers. The others need complex numbers (2) or Linux's own headers (3). vcc, the one chosen, reads 124, and 177 after four small changes to them (2026-12-30, `reports/9.2.md`, also with what else was learned for 8.2).

### Open design questions
- The rule for passing `float` and `double` to functions must be the same for GCC and the compiler on the board, or programs from one can't use a library built by the other. GCC uses `ilp32f` for the P4; vcc uses `ilp32d`, and is to be changed (`reports/9.2.md`).
- With memory protection a mapped file takes a power of two of memory, so the Asian tables (133 KB) would take 256 KB as one file (OPEN_QUESTIONS "A memory block with protection takes a power of two"). They are six files, one for each table ("Small choices of the C library, from planning (8.2)").
- The linker on the board (section 9) must write the names of the libraries that a program needs, as ELF does (`DT_NEEDED`; 8.5.2 documents what a file must have).
- One copy of a library's code in memory, shared by the running programs (8.6, for later; the first step is "Shared libraries in two steps", below). There is no MMU, so the variables must be apart from the code: GCC's normal code finds its variables at a fixed distance from itself.
  - **Claude's proposal, not agreed yet (left for 8.6)**: one copy of the code in memory, for our own library, after a small trial on the Nano (one library with a variable, two programs using it at once). The kernel loads the library once, in memory that programs can't change; each program has a block with the library's variables, found through the register `tp`.
  - Counted in musl 1.2.5 built for the P4: 87 of 1,346 files have variables, 192 in all, about 7 KB. A running program would cost those 7 KB, in place of the 30 to 45 KB of code inside it, or of 550 KB with a whole copy for each.
  - The costs: those files change; about 15 variables that programs use directly (`optarg`, `environ`, ...) become macros in the headers; a program can't replace a function inside the library; other ported libraries need the same work, or have a copy for each program; the emulator, where `tp` is Linux's, would load a copy for each program.
- **Process groups without the kernel**, for planning: `setpgid`, `tcsetpgrp` and `kill` of a group can only know the programs that the library itself started, in this program. Enough for `sh`, as far as Claude sees; not checked for others.
- Smaller points for planning, in OPEN_QUESTIONS, each naming 8.3: how locks inside the C library wait, a `FILE` in use at the end, `errno` with many threads, `..` after a link, and how much `base2h` keeps of `signals`.

## Decisions

- **2026-12-28, How `vfork` is tried (8.1).** (Andre: how much it covers; the rest are Claude's picks, Andre agreed.) The trial has the jump and also a small table of descriptors, a failed `exec`, and waiting for the child. Why: the jump alone would almost surely work, and wouldn't tell whether real programs can use it. The cost: it waits for inherited resources and `signals` (7.8.2.2, 7.8.3.1). Rejected: only the jump, which could come sooner.
  - It is a test program, and the code goes to the POSIX library when there is one.
  - The jump is our own assembly, for three processors. Why: programs have no C library yet.
  - The child's lines work on copies of the descriptors and the folder, which other threads never see.
  - When `exec` fails there was never a child, so the library invents its number, from 1,000,000,000 up, and gives its result to `waitpid`.
  - A `vfork` inside the child's lines is an error.
  - It passes only if it works on the Nano and in the emulator, also with `-O2`.
- **2026-12-30, What the trial of `vfork` settled (8.1).** (Claude.) It works (not run yet on AArch64). Since 8.3.1.3 its code is in `library/posix/`, and the trial is gone.
  - "stop" that arrives in `waitpid` ends the program. Why: `waitpid` opens `signals`, so a program that waits for a child couldn't be stopped otherwise.
  - `execv` outside of a child was left out: the library makes it with `process_replace`.
  - The library's functions stay out of their callers (no inlining). Why: with `-O2 -Wextra`, GCC warns there that `vfork` may change variables.
- **2026-12-28, musl's headers and calculations, our code towards the kernel (8.2, 8.3).** (Andre.) The library has musl's headers, musl's functions for whatever doesn't need the OS, and our own functions for whatever does. Why: we write the kernel side with any library, and musl's headers are almost complete, so there are far fewer gaps. The cost: musl expects Linux underneath, so it has to be cut out of `malloc`, threads and `FILE`. Rejected: newlib, which has a ready place for our functions but no headers for sockets, `poll`, `mmap` and terminals; mlibc, NuttX's library and others, looked at only from what Claude knows of them.
- **2026-12-31, It is musl, headers included (8.2, 8.3).** (Andre, Claude's pick.) Confirms the decision above, which was open again since 2026-12-30. Why: the same library must grow into POSIX (8.3), and musl already has those headers and the threads. The costs: decimals in `long double` ("Open design questions"), and small changes to four headers for vcc (`reports/9.2.md`). Rejected: picolibc, smaller and made for boards like ours, but without most headers for sockets, `poll` and terminals (from what Claude knows of it); mixing two libraries, since each has its own `FILE`, `errno` and basic types.
- **2026-12-31, Our own programs use files only through our library (8.2, 9.1).** (Andre, Claude's pick.) `fopen` and its companions are for ported software, like POSIX; `printf`, `snprintf`, `malloc` and `strlen` are for everyone. It is a rule for our code: nothing blocks it. Why: one way to use a file, and errors are always the kernel's `Error`. The cost: code from a C book needs changing. Rejected: either one, as the programmer likes.
- **2026-12-31, Shared libraries come before the C library (8.5, 8.2).** (Andre.) They are designed and built first, so 8.2 is a shared library from the start. The cost: 8.2, and the sound libraries behind it, wait for them. Rejected: a copy inside each program for now, and sharing later (Claude's pick).
- **2026-12-31, Shared libraries in two steps (8.5, 8.6).** (Andre.) What he wants from them: smaller programs, and less memory. First: a library is one file on the card, and each running program loads its own copy; musl is sliced into a few smaller libraries, so that a program loads less. In the future: how running programs can share one copy in memory. Why: the C library and the applications can go ahead, and ordinary variables just work, so musl isn't changed for this. The cost: until then more memory than linking the simple way, since a library is loaded whole (all of musl is about 550 KB for each program, against the 30 to 45 KB that one uses). Rejected: sharing the memory from the start.
- **2026-12-31, The slices of musl (8.2, 8.5).** (Andre, Claude's pick.) Four libraries, with the sizes measured above; planning may move single functions:
  - **core** (about 110 KB): strings, `ctype`, `stdlib`, `malloc`, `printf`, `FILE`, time. Why so much in one: its parts use each other, and most programs want `printf`.
  - **math** (95 KB): `float` and `double`.
  - **rare math** (75 KB): `long double` and complex numbers. It uses math.
  - **text** (66 KB): regular expressions, wide characters, and `iconv` without its Asian tables.
  - The tables for Chinese, Japanese and Korean (133 KB) are a data file, which `iconv` maps when a program asks for one of those character sets; without the file, `iconv_open` gives an error. Why: programs that map a file share one copy, and a library named by text would always be loaded. The cost: `iconv.c` is one of the adapted files.
  - Rejected: a library for each header, which would mostly load each other; `float` apart from `double`.
- **2026-12-31, `printf` and `strtod` calculate in `double` (8.2).** (Andre, Claude's pick.) musl's do it in `long double`, which on RISC-V has 128 bits and is all software. Why: about 15 KB less in each running program (estimated), faster decimals, and vcc needs less of `long double`. The cost: `%Lf` and `strtold` have only the precision of a `double`; two more adapted files. Calculating with `long double` is still possible, with rare math. Rejected: `long double`, as in musl.
- **2026-12-31, Libraries are in `/rom/lib`, then `/sd/lib` (8.5).** (Andre, Claude's pick; the names are Andre's, first `libraries`.) A program's file has the names of its libraries, and the kernel looks for each in this order; a whole path is used as it is. Why: `/rom` is read-only, so what is compiled on the board needs the card, and the system's programs always get the libraries that they were built with. The cost: a library in the ROM can't be replaced from the card, except by whole path. Rejected: the card first (a bad file there could stop every program); only `/rom`, as in Ace.
- **2026-12-31, A library has a number in its name (8.5).** (Andre, Claude's pick.) `core.1` becomes `core.2` only when old programs would break: a function that is gone or takes other arguments, or a public struct that changed; not for new functions or fixes. A program that needs a number that isn't there doesn't start. Why: the library in the ROM can be newer than a program on the card, and a changed function would otherwise crash it with no explanation. The cost: we must remember to raise it, and rebuild the old programs. Rejected: no versions; only the exact library that the program was built with.
- **2026-12-31, Small choices of the shared libraries (8.5).** (Andre, Claude's picks.)
  - Without one of its libraries, or a function of one, a program doesn't start: a new error, `ERROR_NO_LIBRARY`, and the log says what is missing and who needed it. Why: it must differ from a missing program.
  - A library can need others. Each is loaded once for each program; two that need each other are an error.
  - A program's names are looked up in its libraries, a library's only in those that it names, never in the program. Why: a program with a function `log` of its own can't break a library.
  - The libraries are in the same piece of memory as the program, count in its memory and end with it. Why: they take none of the 8 areas of memory protection.
  - After a crash, the list of functions also names the library.
  - The emulator has the same names, folders and errors, and a copy for each program.
  - What is in `library/` (`beep`, later 9.1) becomes a shared library too, `base2h.1` (DECISIONS "Our C library is `base2h`").
- **2026-12-31, Our own loader on both platforms (8.5).** (Andre, Claude's pick.) The emulator puts programs in memory with the same code as the Nano, no longer with Linux's `dlopen`. Why: tried that day with a small library, `dlopen` gave two programs the same copy of it, with its variables; a program that called `strlen` got the emulator's; and a missing function was silently taken from there. The option against the second (`RTLD_DEEPBIND`) is refused by ThreadSanitizer. The Nano's loader is now also tested on the PC. The cost: `gdb` doesn't see programs by itself, and a small table differs for each processor. Rejected: `dlopen` with names changed inside each file, and our own check for what is missing. It replaces that part of DECISIONS "Programs and the gate (6.2)".
- **2026-12-31, The kernel gathers the libraries, then the platform loads (8.5).** (Andre, Claude's pick.) The platform tells which libraries a file names; the kernel finds and reads them all, and gives the whole list to `code_load`. Why: the platform never calls back into the kernel, and the folders, the order and the errors are in one place. The cost: all the files are in memory at once while a program starts. Rejected: the loader asking for each while it loads. A library that a running program asks for later (`dlopen`, section 9) can go the same way.
- **2026-12-31, Libraries share the area of the program's variables (8.5).** (Andre, Claude's pick.) On the Nano, the program's code keeps its area, which can't be written, and its variables and the libraries, whole, have the other, which can be written and run. Why: a library's code finds its variables by their distance, so they stay side by side, and an area for each would use up the 8 that `memory_more`, threads and mapped blocks need. The cost: on the Nano a program can write over its own copy of a library, and crash later; the kernel and the other programs are as safe as before, and the emulator stops it at once.
- **2026-12-31, How a library starts, and other small choices (8.5).** (Andre, Claude's picks.)
  - A library may have a function `library_entry`, which runs before the program's start and gets the same: the way into the kernel, and how the program was started. Those that others need run first. Why: otherwise a library couldn't call the kernel or read `env`.
  - A function that is in two libraries is that of the one named first.
  - A library that is damaged, for the other platform or can't be read is also `ERROR_NO_LIBRARY`; the log says why.
  - At most 16 for each program, with those that they need.
  - `/proc/12/info` lists them.
  - Programs and libraries have different marks; starting a library is `ERROR_NOT_A_PROGRAM`.
  - Only test libraries are built with 8.5; the first real one is `core.1` (8.2).
- **2026-12-31, Small choices of the C library (8.2).** (Andre, Claude's picks.)
  - The libraries are `core.1`, `math.1`, `rare-math.1` and `text.1`. `core` is linked by default, the others when asked for.
  - `malloc` is the newer of musl's two (`mallocng`). Why: it notices many mistakes, such as freeing twice, and stops the program there.
  - musl stays at 1.2.5 until there is a reason to change.
- **2026-12-31, The table of descriptors is in `core` (8.2, 8.3).** (Andre, Claude's pick.) It says which of the kernel's streams each number stands for, and `core` has only what `FILE` needs of it: open, read, write, seek and close, on the kernel's calls. The POSIX library adds the rest on the same table (`dup2`, sockets, pipes, `poll`). Why: in musl a `FILE` is a number and a buffer, `fopen` is in `core`, and `core` can't need the POSIX library, which needs it. The cost: a small piece of POSIX in `core`. Rejected: a `FILE` that holds the stream itself, which would need a bridge for `fileno` and `fdopen`, and more changes to musl.
- **2026-12-28, The library works for programs compiled on the PC and on the board (8.2, 8.3).** (Andre.) The same headers and library serve GCC on the PC and the compiler on the board.
- **2026-12-28, What is half calculation and half OS is musl's code, adapted (8.2, 8.3).** (Andre.) `malloc`, the inside of `FILE` and threads: we take musl's code and change it to our standards and to the kernel's calls. Rejected: writing threads from nothing (Claude's proposal).
  - `malloc`: the kernel's call for more memory in place of `brk` and `mmap`, in large pieces, because each takes some of the 8 areas of memory protection.
  - `FILE`: only the `read`, `write`, `seek` and `close` functions that each open file has are replaced.
  - Threads: the functions keep musl's shape, and the locks inside become the kernel's. In musl they rest on Linux's futex, which our kernel doesn't have.
- **2026-12-28, Three folders for the library's code (8.2, 8.3).** (Claude's proposal, Andre agreed.) musl's unchanged, musl's adapted, and ours. Why: the unchanged part can be replaced with a newer musl by copying, and it is clear which files are ours to fix. The cost: musl's fixes are brought to the adapted files by hand, so they should be few.
- **2026-12-28, The library is complete, except for the rare functions (8.3).** (Andre, Claude's pick.) Everything that can work is written, group by group; old or rarely used functions (System V queues, `aio_`, `ndbm.h`, typed memory) wait until something needs them. A missing function stops the build with its name. Why: a port doesn't stop at gaps, as in Ace. Rejected: writing all of them; writing each when a port needs it.
- **2026-12-31, How POSIX's threads are tried (8.7).** (Andre asked for just enough for POSIX, and left the choices to Claude.) A test program with a small library, as in 8.1, which passes only on both platforms, also with `-O2`.
  - All waiting is one mechanism: a queue in the program, and a stream for each thread, which a byte wakes. Why: the kernel has no condition, and a stream already has limits, `res_wait` and an end when the program stops.
  - A mutex calls the kernel only when somebody has to wait. Why: programs take mutexes very often, and `PTHREAD_MUTEX_INITIALIZER` can't create a block of the kernel. It makes "its locks become the kernel's" (2026-12-28) more exact: the waits do.
  - Semaphores between programs are bytes in a stream of `/shared`: up to 4,096, where POSIX wants 32,767, and without `sem_getvalue`. Why: a count in memory that both see would take one of the 8 areas of memory protection. Rejected for now for that reason.
  - If something can't be done without a new call of the kernel, the trial says which, in a new task, and adds none.
- **2026-12-31, What the trial of POSIX's threads settled (8.7).** (Claude.) It works, in a library alone (`test/programs/posix-threads.h`), and the kernel needs no new call. Times and details: `reports/8.7.md`; not run yet on AArch64.
  - Which thread is running: `tp` on the Nano, which the kernel keeps for each thread, in 0.02 us; in the emulator, the thread whose stack begins closest above the current function.
  - On the Nano a free mutex takes 0.14-0.23 us, against 79 us for `res_lock` with `res_unlock`; a turn between two threads 0.35-0.43 ms; `pthread_create` with `pthread_join` 1.9 ms. Beside the main thread 8 fit there, the areas of memory protection.
  - A signal, or a `sem_post`, that meets a cancellation or a limit counts, and the cancellation is for the next wait. Why: otherwise it would be lost.
  - `pthread_create` tries again for up to 100 ms after `ERROR_NO_MEMORY`, if a thread has ended. Why: one that was joined may still have its stack for a moment.
  - For 8.3: a thread started without the library has no slot, so whatever uses `tp` must be set wherever threads start; a thread's stream is better made in `pthread_create`, which can fail, than at its first wait; how a mutex is given back is open (OPEN_QUESTIONS).
- **2026-12-31, Where the C library's code goes, and its compiler routines (8.2).** (Andre, Claude's picks.) musl's unchanged files and headers are in `third_party/musl/`; those that we change in `library/c/adapted/`; ours in `library/c/`. Why: `third_party/` stays the place of what is never edited but for the author's own patches, and a newer musl is a copy over it. The cost: one library in two places. Rejected: all in `library/c/`.
  - The routines for `double` and 64-bit division come from LLVM's `compiler-rt`, a new library in `third_party/compiler-rt/`, only the files needed. Why: those of Espressif's `libgcc.a` read a table at a fixed address, and can't be in a shared library (tried one by one). `long double` comes from `libgcc.a`, whose files for it can, and its division is ours, since GCC can't compile that part of `compiler-rt` for 32 bits. Rejected: the compiled copy in Espressif's clang, which every computer that builds would need; writing them all, since `double` is easy to get subtly wrong.
- **2026-12-31, How `res2h.1` was begun (8.2.1.1).** (Claude.)
  - musl's `atexit.c`, `at_quick_exit.c` and `quick_exit.c` stay unchanged, with empty locks and a `__libc_calloc` that refuses. Why: fewer adapted files; the plan had them adapted.
  - `hidden` does nothing in the adapted `features.h`, with no exceptions. Why: our libraries share some of those functions, and it costs only 3.7% of `res2h.1` on the Nano.
  - The C code of `memcpy` and `memset` on the PC too, not musl's assembly. Why: the emulator tests what the Nano runs.
  - Never compiled with the memory checks or ThreadSanitizer. Why: `strlen` reads a whole word, beyond the end of the text.
  - The mark of a library is in `library/shared/`, one for the tests' libraries and the real ones.
- **2027-01-01, The calculations in `res2h.1`, as built (8.2.1.2).** (Claude.)
  - `compiler-rt`'s `fp_mode.c` is the one for all processors, so `double` always rounds to the nearest. Why: with RISC-V's only adding and subtracting would follow `fesetround`, and the rest not.
  - All that GCC may call for 64 bits is there, also what nothing uses yet. Why: the other libraries and programs count on `res2h.1` for it. It is 7 KB in all.
  - `library/files.mk` has lists for one processor only. Why: `setjmp` is assembly, and only the Nano needs `compiler-rt`.
  - The test of CVE-2026-40200 compares the addresses of items that aren't there, and leaves with `longjmp`. Why: it takes 11 million items.
- **2026-12-31, What of the C library is in `res2h.1`, from planning (8.2.1).** (Claude's picks, Andre agreed.) Where it differs from the entries on the slices and on the small choices, this one holds. Checked by compiling musl for the P4: this part needs nothing from the rest.
  - Every program loads `res2h.1`; `core.1` only if it uses something of it, which the linker sees. Why: our own programs that don't print need no `printf`. Before, `core` was always linked.
  - `exit` and `atexit` are in `res2h.1`, and `core.1` registers what writes its buffers with `atexit` when it starts. Why: `res2h.1` can't know `FILE`, and what is registered first runs last.
  - `core.1` has its own copy of the code that `strtol` shares with `scanf`, about 2 KB. Rejected: `res2h.1` knowing about `FILE`.
  - `strtod` is in `core.1`, since it shares its code with `scanf`. Why it is enough: the kernel gives decimal settings as `double` already.
  - The compiler's routines for `double` and 64 bits are in `res2h.1`, for all; those of `long double` aren't.
  - Small functions that only `printf` needs (`frexp`, `fmod`, `wcslen`, ...) are in `core.1`.
  - Two tasks: the library itself with strings, then the calculations. Why: the first has all that is new in the build.
- **2026-12-31, `malloc`, from planning (8.2.2).** (Claude, in the plan; not discussed.)
  - The pages under `malloc` have a lock of their own. Why: `mallocng` takes and gives back large blocks outside its own lock.
  - What turns the kernel's `Error` into `errno` is in `core.1`, not `res2h.1`. Why: only files and POSIX need it; `malloc` has the single error `ENOMEM`.
- **2027-01-01, `malloc`, as built (8.2.2).** (Claude.)
  - Pages come from the smallest free stretch where they fit. Why: with the first one, as planned, a block of 1 MB went into the piece of 4 MB, and the next one of 3 MB needed another piece, which takes an area of memory protection.
  - `assert` in `mallocng` has an empty `asm` before `a_crash`. Why: on RISC-V, GCC took `a_crash` for a trap without other effects, and left out the whole check of what was written past the end. To remember for other files of musl that count on `a_crash`.
  - `mallocng`'s `glue.h` and `malloc.c` are only in `library/c/adapted/`. Why: its other files look first in their own folder.
  - In `library/shared/calls.h` the calls of streams are `kernel_stream_open`, `_read` and `_close`. Why: `kernel/stream.h` has the plain names.
- **2026-12-31, `core.1`, from planning (8.2.3).** (Claude, in the plan; not discussed.)
  - It is on `res2h` and `base2h`, no longer on the kernel's calls. 0, 1 and 2 are the streams of `b2h_program_input`, `_output` and `_error`, and closing one really closes it. Why: both libraries then write in order to one place, and the reader of a pipe must see its end.
  - `abort` and `assert` are in `res2h.1`. Why: our own programs want them without loading `core.1`, and they need only a stream.
  - `rename` between two devices is `EXDEV`, though the kernel could copy. Why: in POSIX it happens whole or not at all, and programs such as `mv` copy by themselves.
  - Each `FILE` always has its lock on. Why: the library can't see that a program starts a thread.
  - Two tasks: files, then `printf` with decimals. Why: each is about an hour's work and can be tested alone.
- **2027-01-01, `core.1` with files, as built (8.2.3.1).** (Claude.)
  - `error_to_errno` is a `switch` without `default`. Why: a new error of the kernel then doesn't compile until it has its `errno`.
  - The number is reserved before the file is opened. Why: with none free, `fopen` must not create or empty the file.
  - `core.1` is the only library linked with `--as-needed`. Why: for the others, a wrong list of libraries should be seen.
  - A folder opened as a file is `EISDIR`, also only to read: after "wrong type", which is all that the kernel says, its folder is asked.
  - `rename` asks the folder which file a name is (`id` and `device`), not `res_info`. Why: that one follows a link, so renaming a link onto its own file would do nothing.
  - At the end of the program the list of open files is also tried for only 100 ms. Why: a thread in `fflush(NULL)` may hold it while it waits for a `FILE`.
- **2027-01-01, `printf`, `scanf`, `strtod` and `assert`, as built (8.2.3.2).** (Claude.) Sizes and times: `reports/8.2.3.2.md`.
  - Mistakes of musl in hexadecimal `strtod` and in `%.12a`, seen when it calculates in `double`, are corrected in our adapted files. Why: the exact bits are what we want. To remember when a newer musl comes.
  - `assert` waits at most 1 s for who reads `error`. Why: a program that is wrong must end, also when nobody reads.
  - `abort` does what `a_crash` does, without calling it. Why: the log then says `in abort`; it has only the innermost function.
  - The functions of `libgcc.a` for `long double` get other names in the `Makefile` (`LONG_DOUBLE`), and `library/c/long-double.c` exports them. Why: there they are hidden, and the linker can't export them as they are. For 8.2.6 too.
  - `core.1` also has `wmemchr` and `wmemset`. Why: `wcsnlen` and `wcsncpy` call them.
- **2027-01-01, Time and the locale, as built (8.2.4).** (Claude.)
  - The clocks are read through `base2h`. Why: it already keeps `/dev/clock` open for all threads, so no lock is needed.
  - Summer time without its dates has those of the United States, as in glibc. Why: musl's code makes it all year.
  - A time zone that the kernel refuses is UTC in programs too. Why: both must show the same time.
  - `clock_nanosleep` until a date looks at the clock each second. Why: the date may be set meanwhile.
  - `uselocale` gives the one locale, never `LC_GLOBAL_LOCALE`. Why: its result is then right for every function that takes one.
  - What standard C has is listed in `test/pc/c17-functions.txt`, from N1570 (C11): C17 added no function.
- **2027-01-01, Small choices of `math.1` (8.2.5).** (Claude.)
  - The processor's file of `fenv.h` is in `core.1`. Why: `lrint`, `nearbyint` and `fmaf` ask it for the marks and the rounding, and 8.2.4 planned `fenv.h` there.
  - Of the files for one processor, only those that differ from the general ones are brought.
  - `lgamma` is compared with the PC's C library, not with Python, whose own is wrong in the last digits near 1 and 2.
- **2027-01-01, `text.1`, as built (8.2.7).** (Claude.) Sizes and times: `reports/8.2.7.md`.
  - `core.1` exports musl's `__intscan` and `__shgetc`, which `wcstol` needs. Why: `text.1` needs no copy of its own. In `res2h.1` they stay hidden.
  - `CURRENT_LOCALE` is a variable of its own each time. Why: musl's functions for wide files put another locale there for a while, and so stay unchanged.
  - `__uflow` and `__overflow` aren't "protected", as in musl. Why: our loader gives other libraries only plain symbols.
  - Bytes of Shift JIS outside of its table are `EILSEQ`. Why: musl 1.2.5 reads beyond the table, which here is a file of its own in memory. To remember when a newer musl comes.
  - The Makefile gives CMake what goes in the image of `/rom` as `PATH=FILE` (`ROM_FILES`). Why: there are tables besides libraries and programs.
  - What the regular expressions find is written in the test. Why: the PC's C library, which it was compared with once, changes with the computer.
- **2027-01-01, `rare-math.1`, as built (8.2.6).** Sizes and times: `reports/8.2.6.md`.
  - The precision is musl's (Andre, Claude's pick): on the Nano `expl`, `logl`, `powl` and 14 more call the `double` version, and are tested at 1e-15. Rejected: the 128-bit versions of another library, and writing `expl`, `logl` and `powl` ourselves.
  - The division of 128 bits is ours, bit by bit (Claude). Why: that of `libgcc.a` reads a table at a fixed address, and `compiler-rt`'s needs `__int128`.
  - Multiplying and dividing complex `long double` is ours (Claude). Why: `compiler-rt`'s needs whole numbers of 128 bits.
  - `catanl` is adapted (Claude). Why: musl joins its result with `CMPLXF`, which rounds it to `float`.
- **2026-12-31, Small choices of the C library, from planning (8.2).** (Andre, Claude's picks.) How the slices need each other was checked in the compiled files: they separate, and only small functions move (`frexp`, `scalbn`, `fmod`, `copysign`, `fabs` and six for wide texts are in `core`).
  - Text is always UTF-8: `setlocale` takes `"C"`, `"POSIX"` and `"C.UTF-8"`, all the same.
  - `printf` writes a file when its buffer is full, anything else at each line, and `stderr` at once.
  - Short paths start from the program's `folder`. `chdir` is 8.3's.
  - `localtime` uses `/settings/system`, or `TZ` in `env`. Names of zones don't work: they need files that we don't have.
  - A failed `assert`, `abort`, and a mistake that `malloc` notices end the program as a crash. Why: the log then has the list of functions.
  - Freed memory stays with the program for its next `malloc`, since the kernel doesn't take it back.
  - Each thread has its own `errno` from the start, found by the call `thread_number`; its locks wait by trying again every 1 ms, until 8.3 (OPEN_QUESTIONS).
  - `signal`, `raise`, `system` and `threads.h` are 8.3's, though standard C has them.
  - `-Os` on both platforms, since each running program has its own copy.
  - The kernel's test programs stay without the library.
  - The math tests compare with values that Python calculates, with a small tolerance; no test suite of others is brought.
  - Each Asian table is a file of its own in `/rom/lib/iconv/`. (Claude, in the plan.)
- **2027-01-01, The POSIX library is one file, built in slices, a shell's first (8.3).** (Andre: a simple shell is the first port; one file is Claude's pick, Andre agreed.) The first slice is what a shell needs: files, processes, signals and the terminal. Threads and sockets come after, in the same library. Why one: `read`, `close` and `poll` must work on sockets, and `pthread_cancel` must interrupt whatever waits, so the parts need each other, which two libraries can't; and a shell would save only about 25 to 30 KB of some 200 to 250. The cost: every ported program carries the parts that it doesn't use. It can be split later, and the ported programs linked again. Rejected: sockets and threads in libraries of their own.
  - Expected size: 60 to 90 KB on the Nano, without the rare functions. It is an estimate: only the trials of threads (about 8 KB without its tests) and of `vfork` (under 9 KB with them) were measured, with `-Os`.
- **2027-01-01, The first port is Ace's `sh` (8.3, 11.7).** (Andre, Claude's pick.) The shell of Ace of Clubs (`../ace-of-clubs/programs/sh/sh/`, about 2,300 lines; `doc/user/apps/shell/sh.md` there) is the first program on the library, and the `sh` that ported programs call. The shell to type in is still our own (11.10). Why: it starts programs only with `posix_spawn`, so it needs no `fork`; it uses what the first slice has (`posix_spawn` with `dup2`, pipes, `waitpid`, `tcsetpgrp`, `termios`, `stat`, folders); and it worked well, so a fault is most likely the library's. The costs: no `if`, `for`, `&&`, `$(...)` or wildcards, so it can't run real scripts, such as a `configure` or git's; and it never uses `vfork` with `exec`, which need tests of their own. Rejected for now: hush (BusyBox) and toysh (Toybox), which run scripts, as far as Claude knows, but are more work; one of them can come later if scripts are needed.
- **2027-01-01, After `sh` come the coreutils and vi (8.3).** (Andre.) So the second slice is what those need: the rest of the functions for files and folders (dates, marks, links, free space, `glob`), the users, and `exec` for `env`, `nice` and the like. Threads and sockets come after it. Which tools, and from where, is 8.4. vi needs mostly the terminal and signals, which the first slice has.
- **2027-01-01, The links in `/` for ported software: `/bin`, `/lib` and `/home` (8.3).** (Andre; Claude's pick was only `/bin`.) `/bin` leads to `/rom/bin`, `/lib` to `/rom/lib` and `/home` to `/sd/home`; the kernel registers them at the start. For other Unix paths the library answers without a file (users, `/dev/tty`), or the path is changed in the port; another link comes when a real program needs it. Why: `/bin/sh` is what ported programs name most. Rejected: a fuller Unix tree (`/usr`, `/etc`, `/var`), which fills `/` with names that mean nothing here; no links, which changes every port.
- **2027-01-01, `base2h` is told of the children that the POSIX library starts (8.3, 9.1.15).** (Andre, Claude's pick.) `posix_spawn` and `exec` after `vfork` start programs with the kernel's call, which can hand over anything open and any `env`; then one small function of `base2h` says "this program is my child too", and `waitpid` waits with `b2h_process_wait`. Why: only `base2h` reads `signals`, which is the one exception to "what only POSIX needs isn't in `base2h`" (`design.md`). A child that ended before `base2h` was told isn't lost: it keeps such ends already, 16 of them. The cost: a public function that our own programs never need. Rejected: `b2h_process_start` handing over anything.
- **2027-01-02, The shell tools come from sbase (8.4).** (Andre.) The suckless tools (MIT), as in Ace of Clubs, where they needed few changes (`../ace-of-clubs/.claude/modules/apps/coreutils.md`).
  - The list: all of sbase, which has `tar` and `cal`, and also `ps`, `df`, `stat`, `base64`, `uptime`, `awk`, `file`, `more`, `less`, `vi`, `clear`, `free`, `htop`, `gzip`, `gunzip`, `diff` and `patch`, ported or written.
  - From where (Claude's picks, Andre agreed). Our own: `ps`, `uptime`, `clear`, `base64`, `df`, `stat`, and `file`, only for the types we use. `gzip` and `gunzip` are Ace's, on zlib. `vi` is neatvi, as in Ace, with `:!` and filters if `vfork` allows. `awk` is the "one true awk", `diff` OpenBSD's. `less` and `more` are one program of our own (below, "`less` is our own"; at first it was the real one). `patch` is OpenBSD's too.
  - `htop` is a small one of our own: the programs by processor time or memory, and a key to end one. Why: the real one needs ncurses and a part written for our system.
  - `db get`, `db set` and `db remove`, one program of our own, take the place of `dbget`, `dbset` and `dbremove` of our shell, which is put away (11.13). (Andre.) Why: no Unix tool changes a value of a database, such as the volume, and one file has the shared code once. Rejected: one program with the three old names, by links (Claude's pick); only kshell.
    - What `db` does (2027-01-02, Claude's picks, Andre agreed): `db list PATH [KEY]`, each value in a line with its whole key, `window/width = 80`, for any database, also with a `null` or that is a list as a whole; `db get PATH [KEY]`, as `dbget`; `db set PATH KEY VALUE [KEY VALUE...]`, all or none; `db remove PATH KEY...`, as `dbremove`; `db watch PATH [KEY]`, which shows the values again at each change, until Ctrl-C (`db_subscribe`). A key that isn't there gives a result other than 0. Left out: JSON as the output, until something needs it, to save flash.
  - Left out of sbase, since they could only fail or do nothing here: `chroot`, `mknod`, `chown`, `chgrp` and `link` (no hard links on our cards; `ln -s` works); and `cron`, which needs a way to run services. Later: `tftp`, `mkfifo` and `flock`, after 8.3.3, and `make`, with the compiler (9.7).
  - The small choices (Claude's picks, Andre agreed):
    - One file for each tool, as in Ace. Why: each start loads only what it needs. Links to one file: `test` and `[`, `less` and `more`, `gzip` and `gunzip`.
    - `ls` has colors in a terminal, as in Ace: folders, links and programs.
    - The sources stay as their authors wrote them, in `third_party/`, with each change of ours marked. Why: a new version is easy to bring in.
    - Every tool is tested in the emulator, and the board has one smoke test for all of them.
    - One page of documentation with a table for sbase's tools, and a page each for `vi`, `awk`, `less`, `htop` and `db`.
  - Flash, measured 2027-01-02 by compiling Ace's copies for the Nano with `-Os`, not run: 97 tools of sbase 558 KB (the largest `tr` 20, `sort` and `sed` 19; without `bc`, `make` and `getconf`), neatvi 113, `gzip` 43. Compressed one by one, sbase's take 309. The others: "The shell tools, from planning (8.4)".
- **2027-01-02, `less` is our own, not the real one (8.4.8).** (Andre, Claude's pick.) It grows from the `more` of our shell, with colors, patterns, searching backwards, and the text shown while it still comes; about 15 KB, a guess. Why: the real `less` (release 710) was agreed on before its size was known, and it is 187 KB for the Nano, a third of all of sbase; leaving out its options (`SECURE`, links, history) saved nothing. The flash is to be watched closely. The cost: its rarer keys and options, such as marks, several files, and following a file that grows.
- **2027-01-02, The shell tools, from planning (8.4).** (Claude's picks, Andre agreed.)
  - Ten tasks: sbase's build and the tools that only need compiling; those that copy or start others; our small ones; `db`; `gzip`; `vi`; `awk`; `less`; `diff` and `patch`; `free` and `htop`, which wait for 7.38. Why: each is about an hour and can be tested alone.
  - Without `sha224sum`, `sha384sum`, `sha512-224sum` and `sha512-256sum`. Why: nobody uses them, and they take 30 KB, compiled for the Nano.
  - `vi` without its part for language servers, which needs sockets, and which Ace left out too. `:!` and filters are in: they compile with `vfork`, not run yet.
  - sbase is compiled with a `PATH_MAX` of 1024, the kernel's limit, and not musl's 4096. Why: `cp -r` has three paths on the stack for each level of folders, and with 64 KB it would end at some 5 levels.
  - The parsers that `bison` makes for `bc` and `awk` are committed. Why: the build needs no new tool.
  - `patch` reads the file into memory in place of `mmap`, which comes with 8.3.3.7.
  - sbase, `vi`, `awk`, `diff` and `patch` are tested by a table of command lines, which run in the emulator, and on the PC with the same sources compiled for its Linux; both must give the same. Why: as the library's own tests, without answers written by hand. What it doesn't find: a mistake of the tool itself. Our own tools have ordinary tests.
  - The board runs only a few tools, about 3 s. Why: its tests take far more than their 5 minutes already.
  - Flash, compiled for the Nano with `-Os` and linked, not run: sbase about 600 KB, `vi` 120 with the part that goes, `awk` 95, `gzip` 43, `patch` 38, `diff` 21. With our own, `/rom` goes from 1.0 to about 2.1 MB of 13.9.
  - Not discussed (Claude, in the plans): `programs/tools.mk` has the names and the files; our small tools are single files in `programs/tools/`; each change in others' sources is marked `Two of Hearts:`; `less` keeps at most 8 MB; what `ps`, `df`, `stat`, `free` and `htop` show.
- **2027-01-01, The library is tested by comparing it with Linux (8.3).** (Andre, Claude's pick.) Each test program is compiled for our system and for the PC's own Linux, and both must print the same; where we differ on purpose (`link`, permissions, ...), the test has a list of exceptions. Why: Linux follows POSIX closely and is already there, and if we wrote the answers ourselves, a misunderstanding would be in the code and in the test alike. The real programs, `sh`, the coreutils and vi, test what no list covers. Rejected: a suite made by others, such as musl's `libc-test`, which is one more thing to bring, with many tests that need `fork` or Linux; only tests with answers written by hand.
- **2027-01-01, Ctrl-C reaches the children of a ported program through `foreground` (8.3).** (Andre, Claude's pick.) When a program that is in `foreground` of its terminal starts another, the POSIX library adds the child there, and takes it out when it has ended. Why: the terminal sends "stop" only to those in the list, which the shell writes without knowing what its programs start (`find -exec grep`, `sh -c`), and the kernel has no process groups, which do this in Unix. It works under our own shell too, and nothing changes in the kernel. The costs: the list has at most 16 programs, and for a moment after its start a child isn't there yet. Rejected: groups in the kernel, one more concept, with changes to the pty and the shell; `ends_with_parent`, with which a background program would end with the script that started it.
- **2027-01-01, The small choices of the POSIX library (8.3).** (Claude's picks, Andre agreed.)
  - Its file is `posix.1`.
  - `kill` with another signal sends its name as a text, such as `SIGHUP`. If the signal would normally end the program, a "stop" follows, which the library on the other side takes as one with the name. Why: a program that handles no signals ends too, and one that does knows which it was. `SIGKILL` ends by force; `SIGSTOP` and `SIGCONT` pause and continue.
  - A function for `SIGSEGV` and the like is accepted, and never runs. The program ends as a crash, and the log has the functions.
  - Giving back a mutex makes it free, and wakes the first in the queue, which tries again. Why: 0.03 s against 18 in the trial (8.7), where it was handed to the first. The cost: when many want it, a thread may wait long.
  - Named pipes and local sockets are created in `/shared`, with a link at the path asked for. (Since 8.3.3 the stream of a local socket is in its program's own `shared`: "Local sockets: a stream of the server".)
  - There is one user, `user`, number 1000, with the home `/home`. Init creates `/sd/home` if there is a card and it is missing, and sets `HOME=/home` (11.9.3).
  - What `termios` has and our terminal doesn't, such as the speed, is remembered and given back, and changes nothing.
  - `/dev/tty` opens the terminal of the variable `TERMINAL`; without it, an error.
  - The library reads a script's `#!` line and starts the program named there. `#!/usr/bin/env lua` looks for `lua` in `PATH`, though there is no `/usr`.
  - Three tasks, one after the other: 8.3.1 for `sh`, 8.3.2 for the coreutils and vi, 8.3.3 for threads and sockets. The links in `/` are 7.35.
- **2027-01-01, The first slice of the POSIX library, from planning (8.3.1, 7.35, 9.1.15).** (Claude's picks, Andre agreed.)
  - Five tasks: the library with descriptors, files and folders, starting programs, signals, the terminal. Why: each is about an hour's work and can be tested alone.
  - `b2h_process_add_child(number)` tells `base2h` of a child. Until then a wait for any child doesn't give its end. Why: another thread could take it before the one that started it has told.
  - `/bin`, `/lib` and `/home` are fixed in the kernel, are in the listing of `/`, and can't be changed or removed. Without a card `/home` leads nowhere.
  - A ported program always loads `posix.1`, also if it calls nothing of it. Why: it has work before `main`, for the files handed over and `SIGPIPE`.
  - Writing to a pipe that nobody reads ends a ported program, as in Unix. Our own programs get the error.
  - Which signal ended a child: the one that this program sent it; or `SIGINT` if it was in `foreground`, else `SIGTERM`. Why: the kernel only says "stopped".
  - Each program knows only the process groups that it made; without any, its group is its own number.
  - `stat` says 0644 for a file, 0755 if executable, without the `w`s if read-only, and `chmod` changes only those two marks.
  - `system` and `popen` start `/bin/sh`; until 11.7 the result is 127.
  - Linux's answers are made when the tests are built. Why: the Nano is compared with them too.
  - Not discussed (Claude, in the plans): a file without the mark "executable" can't be started by a ported program, though the kernel would; the numbers of what was handed over are asked of the kernel one by one, since it has no list; `VMIN` over 1 counts as 1; waiting for a group looks again every 20 ms.
- **2027-01-01, `posix.1` with descriptors, as built (8.3.1.1).** (Claude.) Sizes and times: `reports/8.3.1.1.md`.
  - A file opened with `O_APPEND` can't lose it: `F_SETFL` is `EINVAL`. Why: the kernel writes at the end and can't be told to stop, and going on in silence would put data in the wrong place.
  - `O_SYNC` is `EINVAL`. Why: no write waits for the card, and a program that asks for it must know.
  - `readv` and `writev` go through one piece of memory. Why: as two writes, others could write in between; as two reads, the second could wait.
  - An open folder is a record with a path and no stream, which `posix.1` makes and reads by `descriptor_add_folder` and `descriptor_folder`. Why: only the table knows its records. `fopen` of a folder stays `EISDIR`.
  - The tests compare one call in each line (`CALL`). Why: with several, C leaves open which comes first, and the two compilers may differ.
- **2027-01-01, Files and folders of `posix.1`, as built (8.3.1.2).** (Claude.) Times: `reports/8.3.1.2.md`.
  - A pipe is a stream whose path leads to nothing any more. Why: `base2h` creates it with a name and removes the name, so the kernel still tells a path.
  - In `/dev`, where the folder calls everything a folder, `stat` opens what is there to know its type, and `readdir` gives `DT_UNKNOWN`. Why: `/dev/null` isn't a folder, and a listing shouldn't open each thing.
  - `fchmod` is `ENOENT` when the file isn't at its path any more. Why: the marks are the folder's, and another file may have the name.
  - The target of a link with `..` starts from where its folder really is, as in the kernel. Why: `stat` and `open` must find the same file.
- **2027-01-01, How `posix.1` starts programs (8.3.1.3).** (Claude.)
  - The actions of `posix_spawn` and the lines of `vfork`'s child work on one copy of the table of descriptors, which belongs to their thread; another thread that wants one waits. Why: the program's own table never changes, so nothing has to be undone.
  - The current folder is the whole program's: it is changed until the child starts, then put back. `ENOENT` if the program's own folder was removed. Why: it couldn't be put back.
  - `setpgid` to another group takes a child out of `foreground`. Why: Ctrl-C is for the group in front.
  - A missing library is `ENOENT` in `errno`, as in Linux.
  - `posix-programs` is a test of its own. Why: with `posix` it passed the board's limit of 30 s.
- **2027-01-01, Signals of `posix.1`, as built (8.3.1.4).** (Claude.) Times: `reports/8.3.1.4.md`.
  - A signal's function waits while the main thread has a lock of the libraries, and runs when it is given back (`library/c/locks.h`). Why: functions call `write`, `waitpid` and even `malloc`, and would wait forever for a lock of their own thread. The cost: each lock asks for the thread's number, only in programs that listen to signals.
  - No function runs while a new program is prepared, nor in the lines of `vfork`'s child, whose changes to signals are undone. Why: it would work on the new program's descriptors.
  - A blocking wait for a child inside a function is `EDEADLK`. Why: nothing comes until the function returns, and with `EINTR` programs would try forever.
  - `SIGTTIN` and `SIGTTOU` pause with `kill`, as `SIGTSTP`; `SIGCONT` to a program that isn't paused goes as its name. Why: a program that doesn't listen must pause, and a function for `SIGCONT` must run.
  - `kill(-1)` is `EPERM`. Why: no program should end all others by a mistake.
  - `sleep` goes on after a signal that is ignored or blocked. Why: as Linux; otherwise each child that ends would end it.
- **2027-01-01, The terminal of `posix.1`, as built (8.3.1.5).** (Claude.) Times: `reports/8.3.1.5.md`.
  - How to read from a terminal (`VMIN`, `VTIME`, `ICRNL`) is asked by the table of `core.1`, with two more hooks, and not only in `read`. Why: `getchar` must get the same keys.
  - A child that joins the group in front, at its start or by `setpgid`, is added to `foreground`. Why: otherwise Ctrl-C misses the programs of a pipeline that start after `tcsetpgrp`.
  - In the lines of `vfork`'s child, `tcsetpgrp` with its own new group is `EPERM`. Why: it has no number yet, and `getpid` is the parent's, which would be put in front.
  - `/dev/tty` opened for both is two streams in one record. A new program gets only one for each number: to write for 1 and 2, to read for the others. Why: the kernel hands over one stream for each label.
- **2027-01-01, A new size of the terminal is the message `resized` (8.3.2).** (Andre, Claude's pick.) The kernel's pty sends it to the programs in `foreground`, as "stop" at Ctrl-C, and the library makes `SIGWINCH` of it. Why: it is the way that Ctrl-C already has, it also reaches a program that calculates, and our own programs can use it. Only to those that read their signals, or it would fill a queue that nobody reads. The cost: one more message of the kernel. Rejected: the library subscribing to the size and looking at it in each wait for a key, slower and late; nothing, with a wrong screen until the program asks again.
- **2027-01-01, At most one unread `resized` waits for each program (8.3.2.2).** (Claude.) `process_tell_listener` leaves the message out if the same one is still there. Why: many sizes that nobody read filled the queue, and the "stop" of a Ctrl-C had no room and was lost. The program asks for the size when it reads the message, so it always finds the newest.
- **2027-01-01, One search gives all the values of a name (8.3.2).** (Andre, Claude's pick.) The list of the values of one name (`db_keys_start` on `song.mp3`) looks for it once, and also has `id` and `device`; the list of a whole folder still hasn't, since on a card that means opening each file. Why: `stat` took 34 ms on a card, and `ls -l` of 100 files 4.2 s. There is no new call. Rejected: the kernel remembering the last name that it found, easy to get wrong when something changes; leaving it slow.
- **2027-01-01, The second slice of the POSIX library, from planning (8.3.2).** (Claude's picks, Andre agreed.)
  - Six tasks: the single search, `resized`, files, names, users and the system, waiting. Locks of files, named pipes and `mmap` are 8.3.3's. Why: vi and the usual tools work without them.
  - A file has one date, when it was changed. That of reading is accepted and forgotten.
  - `chown` to `user` works and changes nothing; to another it is `EPERM`.
  - Free space: the card's from its `settings`, and 0 for `/rom`. For `/tmp` Andre agreed to the free memory, but the kernel tells it to no program: 0 until OPEN_QUESTIONS "How does a program hear how much memory is free?" is answered.
  - `nice`: above 0 is `low`, 0 `normal`, below 0 `high`. A child gets its parent's.
  - `umask` and the ignored signals go to the children in a variable, which the library hides from the program. Why: the kernel hands over nothing by itself, and without this `nohup` can't work.
  - `alarm` starts a thread at its first use. Why: the kernel has no timers for programs.
  - `poll` takes at most 64 that can wait, and a file is always ready.
  - `stat` and `access` find `/dev/tty`, since scripts ask for it.
  - `uname` has the name of `/net/settings`, and `syslog` writes in our log.
  - Not discussed (Claude, in the plans): `wordexp` is left out, since musl's needs `fork`; `select` doesn't change the time that it was given; `RLIMIT_AS` is `memory_limit`.
- **2027-01-01, The rest of files, as built (8.3.2.3).** (Claude.)
  - `posix.1` compiles in `entry.c`, `date.c` and `details.c` of `base2h`, hidden. Why: reading what a folder tells is written once, and `base2h.1` exports nothing more.
  - `core.1` has `descriptor_next`. Why: `sync` also saves what has `O_CLOEXEC`, which `descriptor_next_given` leaves out.
  - The mark `read_only` stays while a date is changed. Why: the kernel accepts it, in `/tmp` and on a card.
  - With `UTIME_OMIT` for both dates not even the path counts, as in Linux.
  - `pathconf` says 1024 for `_PC_PATH_MAX`. Why: it is the kernel's real limit, though musl's `PATH_MAX` is 4096.
  - `statvfs` of a card whose lock is on has `ST_RDONLY`, as `/rom`.
- **2027-01-02, Names, as built (8.3.2.4).** (Claude.) Times: `reports/8.3.2.4.md`.
  - `glob` has a hidden copy of musl's `fnmatch.c` with small classes of ours, 2.3 KB. Why: its own classes have 13 KB of tables, and naming `text.1` costs each ported program 65 KB. What isn't ASCII counts as a letter without case.
  - `nftw` is a changed copy: musl ignores `FTW_CHDIR`. The walk then goes by full paths and changes the folder only when it must. Why: going into a folder of 100 files on the card takes about 0.25 s. `pthread_setcancelstate` is back since 8.3.3.2.
  - `FTW_DP` with `FTW_CHDIR` is told from inside the folder, as in Linux, not as POSIX leaves open.
- **2027-01-02, Users, the system and what a child inherits, as built (8.3.2.5).** (Claude.) Times: `reports/8.3.2.5.md`.
  - A program with a low priority is normal while it starts one that isn't. Why: on the Nano programs share one core, and a low one runs only while no normal one wants to, so it waited behind a child that only calculates, and never lowered it.
  - The `umask` and the priority that the lines of `vfork`'s child set are only the child's. Why: they would stay in this program. `setrlimit` there is `EPERM`, since a new program has no limit of memory.
  - `getgrnam_r` needs no memory, so it is never `ERANGE`. Why: nothing of the group changes.
  - `gethostname` into too little memory is `ENAMETOOLONG`, as in glibc. Why: a part of a name is a wrong name. `getdomainname` is `(none)`, as in Linux without one, and `gethostid` 0, as in musl.
- **2027-01-02, Waiting, as built (8.3.2.6).** (Claude.) Times: `reports/8.3.2.6.md`.
  - The end of a pipe is `POLLIN`, never `POLLHUP`. Why: the kernel says only "ready"; a read of 0 bytes would tell, but costs one more call for each `poll`, and takes an empty message from a stream of messages.
  - Each call notes first of all that it begins (`begin_wait` in `poll.c`). Why: a signal that came while it read the clock was forgotten, and vi's wait for a key didn't see the new size.
  - `SIGALRM` from the program itself doesn't announce a "stop". Why: the timer sends only the name.
  - `alarm` in the lines of `vfork`'s child leaves the parent's alone; `alarm(0)` there says nothing, since programs call it to be safe.
- **2027-01-02, Threads, mutexes and conditions, as built (8.3.3.1).** (Claude.) Times: `reports/8.3.3.1.md`.
  - The first in a mutex's queue is taken out before the mutex is free, and nothing touches the mutex after that. Why: the next owner may free its memory.
  - Whether a wait is over is in the waiting thread's own record (`Waiter`); the byte in its stream only says "look again". Why: a signal's function may wait inside another wait and read its byte.
  - A `pthread_t` is its place plus 64 for each use, so it never comes again. Why: a thread that was joined is then `ESRCH`, and never another one.
  - A stack from 2 KB on is accepted, and gets at least 4. Why: programs ask for `PTHREAD_STACK_MIN`, 2 KB in musl.
  - Threads of `b2h_thread_start` get a record at their first use, and `pthread_exit` there ends the program. Why: the library has no way out of a function that it didn't start.
  - The record of each thread, with `errno`, is in `res2h.1`, and one that `posix.1` uses is never given to another thread. Why: `errno` and `posix.1` ask the same, which thread runs, and `tp` answers it once.
- **2027-01-01, `pthread_create` gives its thread the stack (8.3.3, 7.36).** (Andre, Claude's pick.) The library takes the stack from `malloc`, and the kernel's `thread_start` gets its address as one more argument. Why: on the Nano each further thread's stack took one of the program's 8 areas of memory protection, which `malloc` and `mmap` share, so with 4 threads `malloc` stopped at 960 KB, and a program that had used all 8 could start none. `pthread_attr_setstack` also needs it. The cost: a stack that overflows damages the program's own memory, where the processor stopped it at once; the library looks at a mark at its bottom, which can miss one. Only for `posix.1`: the threads of `base2h` keep the safer stacks. Rejected: as it was.
- **2027-01-01, Local sockets: a stream of the server, and streams for each connection (8.3.3).** (Claude's pick, Andre agreed.) The server listens in a stream of messages in its own `/proc/N/shared`, with a link at the path asked for; the client makes the streams of the connection and sends their names there. Why: when the server ends its stream goes too, so the next client hears "refused", as in Unix; in `/shared` it would wait forever. Only programs with `posix.1` speak this. Open files go through one by `res_give` (7.32), in the giver's own `shared`, so that nothing stays behind.
- **2027-01-01, The third slice of the POSIX library, from planning (8.3.3, 7.36, 7.37).** (Claude's picks, Andre agreed.)
  - Ten tasks: the kernel's `thread_start`, why `res_lock` is slow, threads and mutexes, the other locks and cancelling, TCP, UDP and names, local sockets and named pipes, passing open files, `mmap` and locks of files, `timer_create`.
  - Stacks of 64 KB, unless the program asks for another size.
  - Signals' functions run only in the main thread, so only its mask counts. The others' are remembered. `pthread_kill` of another thread is an error, but for signal 0.
  - `pthread_cancel` acts at the thread's next waiting call, never in a calculation.
  - Mutexes and semaphores in memory shared by two programs are an error until something needs them. Those with a name work, up to 4,096, without `sem_getvalue`.
  - `mmap`: a private mapping is a copy in `malloc`'s memory. Why: it takes no area. Only `MAP_SHARED` of a file or of `shm_open` is a block. Protecting memory, or making it run, is an error.
  - Locks of files are a table in `/shared` that only ported programs see; those of a dead program don't count. `flock` belongs to the program, not to the open file.
  - Named pipes are gone after a restart.
  - POSIX's message queues (`mq_`) are left out until something needs them, as the other rare functions.
  - Not discussed (Claude, in the plans): the library's queues are guarded by its own small lock, not by `res_lock` as in the trial, so a signal's function can wake a thread; part of a mapping can't be given back; readers go before writers in a read-write lock, as on Linux.
- **2027-01-02, How the other locks, semaphores and cancelling are built (8.3.3.2).** (Claude.)
  - Cancelling is a mark and a byte in the thread's stream, and never touches the record of its wait. Why: the thread itself knows best how to leave, and nothing is half done.
  - `stdio` is never a place for it. Why: the lock of the `FILE` would stay taken.
  - A `read` tries first, and waits with two streams only if there is nothing. So only who waits pays. A `write` asks for room first, or a small one could go in by halves between those of others.
  - The identity of a named semaphore is its name and its date of creation, since a stream in `/shared` has no id. `sem_open` needs it to give the same address.
  - A new named semaphore is renamed by `res2h_db_move` in its folder. `res2h_move` is only for files.
  - `sched_yield` stays a sleep of 0. Measured on the Nano: another thread goes on within 2 ms with it, its start included, because of the turns of 1 ms. A sleep of 1 ms would always cost that.
  - Waits for children and for signals look at the mark each 50 ms, since `base2h` has those waits.
- **2027-01-02, How TCP sockets are built (8.3.3.3).** (Claude, by the plan.)
  - A socket is a record of `posix.1` in the table of descriptors, with its own functions to read, write and close. Why: `core.1` then knows nothing of sockets, and UDP and local sockets can use the same.
  - A write of 0 bytes tells how a connection is. Why: opening `settings` for it would cost more, and need `error-words.c`.
  - The lock of a record is never held in a call that waits. Why: a signal's function, or another thread's `close`, must get through.
  - `send` before a connection is `ENOTCONN`, where Linux gives `EPIPE`. Why: POSIX says so, and a program sees its mistake.
  - Without a free number, `accept` closes the visitor. Why: the kernel has handed it over already, and it can't go back in the queue.
  - A socket without an entry isn't handed to a child. Why: there is no stream to give.
- **2027-01-02, How UDP and the names of the network are built (8.3.3.4).** (Claude, by the plan.)
  - Each message goes first to memory of the library, and then to the program. Why: MSG_PEEK, `poll`, cutting and throwing away strangers' messages are then one way, for one copy more.
  - `poll` says that a UDP socket can send, unless its last message had no room. Why: the kernel tells of room only on the stream to one address.
  - The port of `bind` stays when `connect` is undone, also one that the kernel chose. Linux drops that one. Why: a program that called `bind` counts on its port.
  - Interfaces have fixed numbers, `ethernet` 1 and `wifi` 2, and there is none for 127.0.0.1. Why: a number then never changes, and the kernel has only these two.
  - `ENOBUFS`, and not `ENOMEM`, when the driver has no memory to send. Why: ported programs know it, and try again.
- **2027-01-02, How local sockets and named pipes are built (8.3.3.5).** (Claude, by the plan.)
  - Who reads a named pipe is told by a second pipe, which each reader holds open to write. A server holds one too, so a client hears its end. Why: the kernel tells only who writes, and this needs no new call and no looking again and again.
  - Who opens a named pipe tells it twice, when it begins and when its wait is over. Why: otherwise the other side can come and leave without being seen, and this one waits forever (the test found it).
  - A question with a limit of 0 may be answered "nothing now" only because another thread looks at that moment. So the named pipe asks with 1 ms; the sockets take the wrong answer, since they look again.
  - Names end with a random part. Why: a link on a card outlives a restart, and the numbers of programs begin again.
  - The message of `connect` has the client's own path too. Why: `accept` and `getpeername` must tell it.
  - A server given to a child keeps its path when the parent closes it. Why: servers start their workers like that.
  - Messages of others are taken also after `connect`. Why: refusing them, as Linux does, needs the state of a socket in another program.
  - A child gets `5.other` and `5.held` besides the plan's three labels; 8.3.3.6 must give `other` too, for a connection that wasn't accepted yet and for messages.
  - Opening what isn't a file, outside of `/dev`, looks once more at its folder. Why: the path of an open stream is the one asked for, and doesn't tell that it led to a named pipe.
