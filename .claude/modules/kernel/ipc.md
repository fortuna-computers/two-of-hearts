# ipc

The module `ipc` (tasks 7.6.1, 7.6.2 and 7.33): the names and owners of the streams, blocks and databases that programs create to communicate. Their contents are the resolver's (`resolver.md` "Streams", "Blocks", "Databases"). The design: DECISIONS "The module `ipc` owns what programs create to communicate".

```
/shared/                      stays until somebody removes it, or a restart
/proc/12/shared/              what program 12 created; ends with it
/proc/12/threads/2/shared/    what its thread 2 created; ends with the thread
```

## Code map

| File | What it has |
|---|---|
| `kernel/ipc.h`, `kernel/ipc.c` | `CreatedFolder` and what is in it, `/shared`, the part |
| `kernel/resolver/named.h`, `named.c` | Names, paths and lists of folders in memory, shared with `ramdisk` |
| `kernel/resolver/folder.h`, `folder.c` | Reading what is to be created, the options of streams and blocks too |
| `kernel/memory-stream.h`, `kernel/memory-block.h` | The streams and blocks themselves |
| `kernel/pty.h`, `kernel/pty.c` | The pty: its two streams, the line discipline, its settings. `ipc.c` only makes, finds and removes it |
| `kernel/process/given.h`, `.c` | `res_give`, and a program's open of what was given. `ipc.c` only keeps it (`GivenThing`) |
| `kernel/process/owned-folder.h`, `.c` | The `shared` of a program or thread, and `process` calling the functions of `ipc.h` |
| `test/kernel/process-shared.c` | Those of programs and threads, with programs: `test/programs/use-shared.c`. Only in the emulator |
| `test/kernel/ipc.c` | `/shared` through the `db_`, `stream_` and `block_` calls; folders that end, given by a module of the test; threads; the speed of a flush |
| `test/kernel/ipc-folders.c` | `/shared` as a folder: the options, what it tells, moving |
| `test/kernel/ipc-given.c` | What was given, with a `GivenThing` that only counts |
| `test/kernel/process-given.c` | The same with programs, `test/programs/give.c`; on both platforms |
| `test/kernel/pty.c`, `pty-programs.c` | The pty; the second with programs, `test/programs/use-pty.c`: Ctrl-C, and the end of its owner |
| `test/kernel/ipc-things.h` | What the two share |

## Giving something open to a running program (7.32)

Built in the kernel (7.32.1; `doc/internals/ipc.md`); our libraries are 7.32.2. A program gives a stream, block or database that it has open to another that already runs, by putting it in a `shared` folder. Here a server hands a visitor to a worker, program 20:

```
server 12                                                worker 20
  res_give(HANDLE(visitor), "/proc/20/shared/visitor1")
  writes that path to the worker's stream          ->    reads it
  closes its own handle                                  stream_open of that path: the same connection
```

- **The same open thing**, not a copy: one position in a file, and it closes with its last user. The giver keeps its own handle and closes it when it wants. After it is taken, it stays open even if the giver ends, as with what a program inherits.
- **The first who opens it takes it**, and the name goes away: a second program gets "not found".
- **Where**: in any `shared`, of the system, a program or a thread; elsewhere "not supported". A name that exists is an error, never replaced. In the receiver's own `shared` the giver may end at once, and what was not taken ends with the receiver. In the giver's, the giver must still run when it is opened.
- **Never taken**: the name keeps it open. It is closed when the owner of the folder ends or somebody removes the name; in `/shared`, only then or at a restart.
- **Opened in the wrong way** (a stream as a block, or to write what the giver could only read): an error, and the thing stays for the right program.
- **Listing** shows the type `given`, and in `open_as` whether it is a `stream`, `block` or `database`, and doesn't take it. Who subscribed to the folder hears when something is put there or taken. Kshell and the PC tool see it there and can't open it.
- **`res_info`** gives the path that the giver opened, not the one in `shared`.
- **In `res2h`** it is `res2h_give`; a given connection is taken with `b2h_network_take` (`base2h.md`).
- **POSIX** (8.3): for `SCM_RIGHTS` the library puts it in `/shared`, since it doesn't know who will read the message, and sends the path. If that message is never read, the thing stays open until a restart.

## Decisions

- **2026-12-28, A mutex that stands alone is an empty block (7.6).** (Andre.) A program creates `type = "block"`, `size = 0`, opens it with `block_open` and uses `res_lock`. Why: every resource already has a lock, so the kernel needs nothing new, while none of the open calls could open a mutex. The cost: the name "block" doesn't say that it's a mutex; the C library can hide it with a small `mutex_create`. Rejected: `type = "mutex"` with a call `mutex_open` (a fourth type, with no data); no such mutexes.

- **2026-12-28, A program's streams end with it, except pipes (7.6).** (Andre.) When a program ends, whoever has open a stream of its `shared` gets `ERROR_GONE`, also in the middle of a wait, and messages not yet read are lost. Pipes go on, since they end with their last writer or reader: `ls | more` survives the shell that created the pipe. Blocks and databases go on until their last user closes them. Nothing of this touches `/shared`, which belongs to no program. Why: a client learns at once that its server is gone, instead of writing to a queue that nobody reads. The cost: two behaviours. Rejected: all go on for those who have them open, as removed files do.

- **2026-12-28, What a program creates is in `/proc/12/shared` (7.6).** (Andre's idea.) Not directly in `/proc/12`, where the kernel has `info`, `settings`, `signals`, `pause` and `threads`. The same for a thread. Why: the two kinds of names never clash, not even with names that the kernel gets later; and `process` only knows that `shared` exists, so the interface has three functions. The cost: a longer path. Rejected: one folder, with `process` passing to `ipc` the names it doesn't know (it would join two lists and divide the changes), or with `ipc` having all of it (`pause` would be a special case there).

- **2026-12-28, `/share` is now `/shared` (7.6).** (Andre.) Why: one word for one idea, what programs created to communicate, of the whole system or of one program.

- **2026-12-28, The small choices of `ipc` (7.6).** (Claude's picks, Andre agreed.)
  - Folders and links are allowed in every `shared`. Why: the POSIX library can use names with folders.
  - Names are as in `/tmp`: 255 characters, and `A` isn't `a`.
  - A listing shows `type`, `date` (of the creation) and the options it was created with. None can be changed, but the size of a block, with `block_resize`.
  - A database is created empty, and filled after it is opened. It keeps comments, and has at most 1 MB as text.
  - Renaming works inside one `shared`, its folders included. To another one it is `ERROR_NOT_SUPPORTED`. Why: the thing would change owner.
  - Removing by hand takes only the name; those who have it open go on. Only the end of the program or thread gives `ERROR_GONE`.
  - A folder that isn't empty can't be removed.
  - Any program can create in the `shared` of another; it ends with the program whose folder it is.
  - After `process_replace` the program's `shared` stays. Why: the number stays.
  - `signals` of a program that ended is `ERROR_GONE` too.
  - `OPEN_CREATE` of a missing name is `ERROR_NOT_SUPPORTED`. Why: it creates files, which belong in `/tmp`.
  - No largest number of things; creating leaves `MEMORY_KEPT_FREE` free.

- **2026-12-29, Choices made while building it (7.6.1).** (Claude's.)
  - `ramdisk` and `ipc` share `kernel/resolver/named.c`: names, the walk of a path, the lists, moving. Why: it came out without options for each user.
  - Giving `date` or a mark when creating is `ERROR_NOT_SUPPORTED`, like changing them. Why: the date is that of the creation.
  - All of a flush is checked before its first change, so the options of a stream have a check of their own, `memory_stream_check`.
  - A stream removed by hand has no owner any more, so the end of its folder doesn't give `ERROR_GONE`.
  - When an owner ends, who subscribed to one of its open folders is told.
  - The size of a database is measured by writing its text. Why: 0.8 ms on the Nano for 2 KB, under the plan's 1 ms; 37 ms for 100 KB.
  - The tests that don't depend on the platform are in `ipc-folders.c`, only for the emulator. Why.

- **2026-12-29, Small choices of the `shared` of programs and threads (7.6.2).** (Claude's.)
  - One small type for both owners, `OwnedFolder`: the folder is taken out with the lock of the list, and ended without it. Why: a stop and an end at the same time can't both end it, and who waits is woken without that lock.
  - A thread's ends before the wait for its stack. Why: a call of another thread that writes to that stack may be waiting for a stream in there, and would never end.
  - With `process_replace` the main thread's ends too. Why: only what is of the process stays, and the new program shouldn't find what it didn't create.
  - Once the owner is ending, one that nobody had opened isn't made: `ERROR_GONE`. One that is there can still be opened until it ends.
  - Renaming a name of the kernel in `/proc/12` is `ERROR_FILE_READ_ONLY`, no longer `ERROR_NOT_SUPPORTED`. Why: the same answer as creating and removing it.

- **2026-12-31, The line discipline is in the pty, in the kernel (7.33).** (Andre.) The echo, the editing of a line, Ctrl-C and Ctrl-D are done by a new type that programs create, `"pty"`: a folder with `input`, `output` and `settings`, as agreed in `design.md` "Terminal", whose two streams change what passes through them. Why: Ctrl-D marks the end in its exact place, a change from lines to keys counts at once, Ctrl-C works even if the terminal is stuck, and every terminal (full screen, window, SSH) gets it. The costs: one more kernel task, and a mistake there can stop the computer. Rejected: the terminal doing it, as agreed earlier the same day, with `input` a pipe that it closes at Ctrl-D (Claude's pick); two separate ends with names of their own, as in Linux, which needs them because its pty is one channel.

- **2026-12-31, The smaller choices of the pty (7.33).** (Claude's proposal, Andre agreed.)
  - Ctrl-C shows `^C`, throws away what wasn't read, and sends "stop" to all in `foreground`; with an empty list it arrives as a key. `ctrl_c_as_key` for an editor.
  - Programs write only `\n`, and the pty adds the return. `newlines` turns it off, for ported editors.
  - Backspace, Ctrl-U, Ctrl-W and Ctrl-D edit a line, of at most 4,096 bytes. What nobody reads is kept up to there, then dropped, so the terminal never waits for a program.
  - What else Linux's terminals have waits for the POSIX library (8.3).
  - From the plan, not discussed (Claude): a listing tells its type as `folder`; one read gives at most one line; a tab is echoed as one space.

- **2026-12-31, What the plan of the pty left open (7.33).** (Claude's.)
  - The last place of `input` is for Enter or Ctrl-D, with or without `lines`. Why: a line that is too long can always be finished, also if keys filled it before.
  - When `lines` changes, either way, a read of lines stops at what was typed until then. Why: keys typed for an editor don't become the beginning of the shell's next line.
  - With `replace`, a pty and an ordinary folder never take each other's place. Why: both tell the type `folder`, so a wrong name would throw a pty away, which isn't even empty.
  - Ctrl-W takes a tab as a space. Without `lines` the echo of Enter is `^M`, since the byte is `\r` and isn't changed.
  - The three things in a pty are freed together, by their last user, and not one by one as streams are. Why: one lock and one piece of memory for the two rings, which each byte typed may touch.

- **2027-01-01, Giving something open to a running program is for our own programs too (7.32).** (Andre.) It is a normal feature, in our own C library and as simple to use as what a program inherits; the POSIX library builds `SCM_RIGHTS` on it. Why: our own servers need it as soon as they have workers that already run, for example to hand over a visitor's connection, and the kernel's part is about the same work. The cost: an interface that is hard to change later. Rejected: one bare call only for the POSIX library.

- **2027-01-01, Something open is given by putting it in a `shared` folder (7.32).** (Andre, Claude's pick.) The giver puts what it has open under a name, such as `/proc/12/shared/visitor1`, and sends that path to the other program, which opens it as anything else and gets the same open thing, position included. Why: programs here already talk by sending paths, so who receives learns nothing new; it shows in `/proc`; and what nobody took follows the rules of `shared`. The cost: the program that takes it must be told the path, and what is never taken in `/shared` stays open until a restart. Rejected: attached to a message of a stream, as in POSIX (plain bytes can't carry it, the kernel must clean up what is never read, and a stream inside itself would never close); straight to a program by a label (it must be told that something came, and anyone could push things into any program).

- **2027-01-01, What is given goes to the first who opens it (7.32).** (Andre, Claude's pick.) Opening takes the name away, and a second program gets "not found". Why: the name keeps the thing open, so one that was forgotten would leave a connection that never closes or a pipe that never ends; and two workers can never get the same visitor. The cost: to give one thing to three programs it is put there three times, and it is an exception, since all else in `shared` stays after it is opened. Rejected: a name that stays until somebody removes it.

- **2027-01-01, `res_give(handle, path)` gives something open (7.32).** (Andre, Claude's pick.) A new call, in our C library too as `res2h_give`. It takes a stream, a block or a database; the giver keeps its own handle and closes it when it wants. The other program uses `stream_open` and its sisters. Why: the documents already say that a parent "gives" things to its child. Rejected: `res_share`, which suggests that many programs can open it.

- **2027-01-01, The small choices of giving (7.32).** (Claude's picks, Andre agreed.) Where it can be put, a name that exists, what was never taken, opening it in the wrong way, the type `given`, and the path of `res_info`: in "Giving something open to a running program (7.32)". Kshell and the PC tool can't open what is given. Why: looking around would take it from the program that it is for.

- **2027-01-01, What the plan of giving decided (7.32).** (Claude's picks, Andre agreed.)
  - Errors of `res_give`: a wrong handle is "bad request", a listing of keys "of another type", a name taken "file exists", and outside a `shared` or inside a pty's folder "not supported".
  - Errors of opening what was given: another type is "of another type"; to write, when the giver could only read, "read only"; to empty it or write at its end, "not supported", since the giver has already opened it. The thing stays.
  - The writing end of a pipe opened without `OPEN_WRITE` is given anyway, and reading it fails. Why: it is the same open thing as the giver's, where a read fails too, and it needs no special case.
  - When the owner of the folder ends, unsaved changes of what nobody took are saved, and an error goes to the log. Why: the giver may have closed its own handle, whose close said OK.
  - Removed by hand, they are thrown away, if nobody else has it open. Why: the removal has the folder's turn to write, and saving a database of the same folder would wait for it for ever.
  - Added in the development (Claude's picks): a path whose folder isn't a folder is "not a folder"; and the log names the path that the giver opened, since the giver may be gone.
