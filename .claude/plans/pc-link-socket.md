# The emulator's cable: a socket (3.5a1)

Goal: a socket in the emulator's folder that carries what the Nano's cable carries: the log, kshell and, from 3.5a2 on, packets. No packets yet; it needs nothing of 3.2.

Decisions: `modules/kernel/pc-link.md` "In the emulator the socket is the whole cable", "Small choices of the module and the tool".

## Interface

In `kernel/platform.h`, beside `console_read`:

```c
/* The PC link's bytes: the console's port on the Nano, a socket in the emulator. */

/* What has arrived, at most size. Never waits: 0 if none. One thread at a time, and never while
 * another one is in console_read: on both platforms these two take from the same bytes. */
size_t link_read(void *buf, size_t size);

/* Whole, or not at all if nobody is there. The caller keeps the log out meanwhile. */
void link_write(const void *bytes, size_t size);
```

On the Nano, in this task, both just call `console_read` and `console_write` (3.5b does the rest).

New file `platform/pc/link.c`; in `pc.h`: `void link_open(void)` (from `main`, after `folder_open`), `bool link_has_user(void)`.

## Rules

- The socket is `link` in the emulator's folder: `AF_UNIX`, `SOCK_STREAM`, not blocking, close-on-exec (a restart runs the program again). A file left by an earlier run is removed first: the folder's lock says that nobody uses it. Bind through `/proc/self/fd/<folder>/link`, since a socket's path may have only 107 characters. If it can't be opened, the start fails with the reason, as `folder_open` does.
- One user at a time. Nobody has a thread for it: `link_read`, `link_write` and `console_write` first look for a new user if there is none (`accept`, under an `atomic_flag` that is only tried, never waited for). Another one waits in Linux's queue until the first leaves; the PC tool's own lock (3.6a1) keeps that from happening.
- `console_write` writes to the standard output, as today, and then the same to the socket. Packets go only to the socket.
- `console_read` takes from the terminal, and if there is nothing, from the socket. Mind its early return in the background: the socket counts even then.
- A user who doesn't read: the socket's send buffer is 1 MB (`SO_SNDBUF`; Linux may give less). When it is full, wait at most 1 s with `poll`, then close the connection and go on. A log line must never stop the kernel for longer.
- The end of the connection (`read` gives 0, or an error) closes it. `MSG_NOSIGNAL`, or a user who left would end the emulator.
- All of it also works after a crash, in a signal handler: no locks, no `malloc`.
- After a crash, kshell opens if there is a terminal **or** a user of the socket (`console_has_user`, used in `platform_halt`). If the last of them leaves and there is no window, the emulator ends as today with `end_crashed`: a tool that was killed leaves no crashed emulator behind.

## Steps

1. `link.c`, `platform.h`, the Nano's two functions, `console.c`, `system.c`, `main.c`.
2. The test.
3. Documents: `platform.md` (the two calls; `console_read`), `emulator.md` (a section "The link": the file, what it carries, one user, how to try it with `socat - UNIX:$HOME/.two-of-hearts/link`; and "Crashes": when kshell opens). The Code map of `modules/kernel/platform.md`.

## Tests

`test/pc/link.c`, in `PC_TESTS`: the kernel's side and a user in another thread of the same process.
- Log lines arrive in the standard output and in the socket, whole and in order; with nobody there, only in the first.
- `link_write` goes only to the socket, and `link_read` gets what the user sends, also in single bytes.
- The user leaves and another comes: the second gets nothing of the first's.
- A user who doesn't read: 3 MB of log pass within a few seconds, and that connection is closed.
- A folder with a path of 200 characters. A file `link` left behind.

In `test/pc/kshell-crash.c`, or a script if that is simpler: a crash with a user of the socket and no terminal opens kshell there, `log` answers, and the emulator ends when the user leaves. With no user it ends at once, as today.

Run `make test`, `make test-threads`, and `make nano-tests` (it must compile).
