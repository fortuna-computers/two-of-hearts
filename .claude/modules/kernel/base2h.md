# `res2h` and `base2h`: our C library

The two libraries for the programs written for this system (9.1). Not in the kernel: this file is here beside `posix.md`, the other part of userland. What they are and why each group is as it is: `design.md` "Our C library". The signatures: `tasks/9.1.md`. How the libraries are built and loaded: `doc/internals/c-library.md`.

## Code map

Of `base2h`, the program itself, starting programs, folders, links, the keyboard, the mouse, settings, sound, the network, Wi-Fi, Bluetooth, the clock, restarting, random bytes, the log, messages, shared memory, names, ptys, threads and locks are built. Each task adds its files.

- `kernel/program-types.h`: the types and constants that programs share with the kernel.
- `library/res2h/`, in `res2h.1` (`library/files.mk`): `res2h.h`, the interface; `stream.c`, `block.c`, `database.c`, one call in each function; `by-path.c`, moving, copying, removing and looking by path; `create.c`, creating; `resource.c`, what was inherited and what works on any of them; `folder.h`, opening the folder of a path; `position.h`, 64 bits in two halves. `kernel/error.c` is compiled into it too.
- `library/base2h/`, in `base2h.1`: `base2h.h`, which includes the others; `program.h`, `program.c`, the streams, variables (with musl's `src/env`) and current folder; `folder.h`, `folder.c`, folders and details; `link.c`; `entry.h`, `entry.c`, a thing in its folder; `details.h`, `details.c`, its values; `date.h`, `date.c` (these three also compiled into `posix.1`); `process.h`, `process.c`, starting, stopping, pausing and pipes; `signal.h`, `signals.h`, `signals.c`, the one reader of `signals`, the children, the queue and the function of `b2h_signal_on`; `waiting.h`, `waiting.c`, the library's two locks, limits, and threads that wake each other; `own.h`, `own.c`, paths in `/proc` and streams and blocks without a name; `keyboard.h`, `keyboard.c`, `mouse.h`, `mouse.c`, with `events.h`, `events.c`, their two streams; `settings.h`, `settings.c`; `clock.h`, `clock.c`, `power.h`, `power.c`, `random.h`, `random.c`; `communication.h`, `communication.c`, `pty.h`, `pty.c`; `thread.h`, `thread.c`, threads and locks; `log.h`, `log.c`, `b2h_log` and a line in `/dev/log` for the code of the library. `kernel/utilities/utf8.c` is compiled into it too.
- `library/base2h/sound.h`, `sound.c` (samples, volume, beep), `notes.c`, `instruments.h` (the enum), `sound-write.h` (writing all, also after an interruption).
- `library/base2h/network.h`; `connection.c`, `server.c`, `udp.c`; `address.h`, `address.c`, addresses as text and the names; `connection.h`, a visitor's connection; `error-words.h`, `error-words.c`, an error from the kernel's words.
- `library/base2h/wifi.h`, `wifi.c`; `key-text.h`, `key-text.c`, a name written as a part of a key.
- `library/base2h/bluetooth.h`; `bluetooth.c`, the search, the paired ones and the radio; `pairing.c`; `bluetooth-entry.h`, `bluetooth-entry.c`, what the two share; `changes.h`, `changes.c`, the messages of a subscription, also of Wi-Fi.
- `library/shared/folder-key.h`, `folder-key.c`: a path cleaned as the kernel reads it, and cut into folder and key.
- `library/shared/network-entry.h`, `network-entry.c`: what is created in `/net` for a connection, also in `posix.1`.
- `library/shared/calls.h`: the calls that aren't of resources, for the code of any library.
- Tests: `test/programs/library-res2h.c` with `test/kernel/library-res2h.c`; `test/programs/library-paths.c` with `test/kernel/library-paths.c`; `test/pc/library-names.sh`, what is exported; `test/programs/try-res2h.c`, the try-out, with `say.c` and `test/user/library.py`; `test/programs/library-program.c` and `library-folders.c` with `test/kernel/library-base2h.c`; `test/programs/try-folders.c`; `test/programs/library-process.c` and `library-child.c` with `test/kernel/library-process.c`, and `library-on-signal.c` with `test/kernel/library-on-signal.c` (`library-children.h` is for both); `test/programs/try-process.c`; `test/programs/library-input.c` with `test/kernel/library-base2h.c`; `test/programs/try-input.c`; `test/programs/library-settings.c` with `test/kernel/library-settings.c`, and `test/programs/try-settings.c`; `test/programs/library-sound.c` with `test/kernel/library-sound.c`; `test/programs/try-sound.c`; `test/programs/library-network.c` with `test/kernel/library-network.c` and `library-network-fake.c`; `test/programs/try-network.c`; `test/programs/try-give.c`, giving a visitor to a worker; `test/programs/library-wifi.c` with `test/kernel/library-wifi.c`, and `test/programs/try-wifi.c`; `test/programs/library-bluetooth.c` with `test/kernel/library-bluetooth.c`, and `test/programs/try-bluetooth.c`; `test/programs/library-whole.c`, that no function was forgotten, with `test/kernel/library-base2h.c`; `test/programs/library-small.c` with `test/kernel/library-base2h.c`, and `test/programs/try-small.c`; `test/programs/library-communication.c` and `library-partner.c` with `test/kernel/library-communication.c`, and `test/programs/try-communication.c`; `test/programs/library-threads.c` with `test/kernel/library-threads.c`, and `test/programs/try-threads.c`.

## Decisions

- **2027-01-01, Bluetooth, what the plan didn't say (9.1.13).** (Claude.)
  - `b2h_bluetooth_pair_close` reads the entry again, and removes it only if it is still pairing. Why: a pairing that ended well without the program asking must stay.
  - The handles are `b2h_bluetooth_search_handle` and `b2h_bluetooth_pair_handle`. The second may be ready for a change that isn't a new step. Why: named as the others; a subscription tells of any change of the entry.
  - An address that isn't one is `ERROR_BAD_REQUEST`. Why: the library makes a key of it, so it checks it first.
  - Wi-Fi and Bluetooth share the wait for a subscription's messages (`changes.c`).
- **2027-01-01, Adding a child, what the plan didn't say (9.1.15).** (Claude.)
  - The main thread that reads `signals` takes a stream to be woken by while it has read the end of a program that isn't added yet. Why: another thread may add that program, and the main one would sleep on. Otherwise it takes none, so a program with one thread pays nothing.
- **2027-01-01, Taking what was given, what the plan didn't say (7.32.2).** (Claude.)
  - `b2h_network_take` asks for memory before it opens the path. Why: with none, what was given stays.
  - A connection whose entry has a name too long for the path of its `settings` is `ERROR_WRONG_TYPE`. Why: it can't be used, as one whose path doesn't fit.
- **2027-01-01, Threads and locks, what the plan didn't say (9.1.6).** (Claude.)
  - A new thread first takes the library's lock, which `b2h_thread_start` holds until it has written the number. Why: the kernel writes it in one place only, and both the record and the program need it before the function runs.
  - A start without memory is tried again only if a thread has ended since the last one that failed. Why: otherwise each start beyond the limit would take 100 ms.
  - What the library keeps of a thread is used again, never freed. Why: a wait inside the function of `b2h_signal_on` takes it, and can't call `free`.
  - On the Nano 7 threads fit beside the main one, not 8: `malloc` has one of the 8 areas.
- **2027-01-01, The function of `b2h_signal_on` (9.1.14).** (Claude.)
  - The library has two locks: `library_lock`, which the function needs and with which nobody asks for memory, and `memory_lock`, for `malloc` and for creating streams. Why: the main thread may be interrupted inside `malloc`, while another thread has the library's lock and waits for `malloc`; the function would then wait forever. It hung so with one lock.
  - Inside the function, `b2h_signal_on` may only be the last thing that it does. Why: the library can't tell that from a call after a `longjmp`, when waits must work as always again.
  - A wait with a limit of 0 is never `ERROR_INTERRUPTED`. Why: as the kernel's calls.
- **2027-01-01, Wi-Fi, what the plan didn't say (9.1.12).** (Claude.)
  - The handle of a search is `b2h_wifi_search_handle`. Why: as the other handles; the signatures don't name it.
  - `key-text.c` only writes a name as part of a key, not the way back that the plan had. Why: a database lists its names already plain.
  - A name that is NULL, empty or over 32 bytes is `ERROR_BAD_REQUEST`. Why: the library makes a key of it, so it checks it first.
- **2027-01-01, A connection that was given is taken with `b2h_network_take` (7.32).** (Andre, Claude's proposal.) `b2h_network_take(path, &connection)` opens what another program gave with `res2h_give` and makes a `B2hConnection` of it, finding its settings by the path that the kernel remembers. Why: with only a `Stream`, a worker couldn't use `b2h_network_send`, `_info` or `_end_sending`, in the very example that giving was designed for. The cost: one more function; and what turns out not to be a connection was already taken, so it is closed, with "of another type" (Claude's pick, Andre agreed). Also `B2H_GIVEN` in `B2hFileType`.
- **2027-01-01, Communication and the pty, what the plan didn't say (9.1.7).** (Claude.)
  - `b2h_memory_open` of a block of size 0 succeeds, with a pointer to nothing. Why: the library passes on what the kernel does; the plan expected an error that the kernel doesn't give (OPEN_QUESTIONS).
  - `b2h_process_register(NULL)` is `ERROR_BAD_REQUEST`.
- **2027-01-01, Clock, power, random and log (9.1.9).** (Claude.) A user test that restarts the computer is marked `@restarts`, and the runner waits until it answers (`doc/internals/pc-tool.md`). Why: the restart of `b2h_power_restart` can only be checked from the PC.
- **2027-01-01, Sound, small choices (9.1.10).** (Claude.)
  - `b2h_sound_open` checks the format itself. Why: the WAV header can't say some wrong numbers (65,537 channels would be 1).
  - The user test runs only `try-sound 3`. Why: all of it takes about 15 s, and a user test on the board waits 10 s.
  - The kernel's test programs still use no library: `use-sound.c` writes the beep's bytes.
- **2027-01-01, Keyboard and mouse, small choices (9.1.8).** (Claude.)
  - `b2h_keyboard_handle` and `b2h_mouse_handle` return the `Handle *`, not an `Error`. Why: they can't fail.
  - The keyboard and the mouse keep `/dev/clock` open. Why: a read with a limit that leaves out a message goes on with what is left of it, by `uptime`.
- **2026-12-31, The kernel's calls are one small source, built into each library that needs it (9.1).** (Andre, Claude's pick.) `process_start`, `process_replace`, `thread_start`, `memory_more`, `process_on_signal` and the way into the kernel are written once, in `library/shared/`, and are hidden inside `core`, `res2h`, `base2h` and the POSIX library. Why: no library depends on another for them, and the kernel's calls don't become part of the interface of any. The cost: a few hundred bytes repeated in each (estimated). Rejected: `core` exporting them; `res2h` having them, which would no longer be only about resources, and which `core` would need.
- **2026-12-31, `res2h_error_text` gives the words of an `Error` (9.1).** (Andre, Claude's proposal.) Made from the kernel's `kernel/error.c`, so there is one list. Why: without it a program could only show a number. The cost: a few KB in each running program (estimated), and a program older than the kernel says "unknown error" for a new one.
- **2026-12-31, `b2h_signal_handle` lets a program wait for signals together with other things (9.1).** (Andre, Claude's proposal.) Why: the terminal waits for keys, the shell's output and the shell's end at once; the other ways are a second thread, or the function of `b2h_signal_on`, which misses a signal that comes just before the wait. The costs: from then on "stop" no longer ends the program by itself, and no other thread may wait for a child meanwhile, since it could take the message first.
- **2026-12-31, How 9.1 is divided, and its small choices.** (Claude's picks, Andre agreed.)
  - Thirteen tasks, 9.1.1 to 9.1.13. Init, the shell and the terminal wait only for those that they use, up to 9.1.8.
  - `b2h_power_off` was made in 7.31, with the kernel's side.
  - Code in `library/res2h/` and `library/base2h/`, one header for each group (`base2h/sound.h`) and `base2h.h` for all. `beep()` becomes `b2h_sound_beep()`.
  - Documentation in a new folder, `doc/developer/`, a page for each header.
  - A try-out program for each group, started with `scripts/pc-link.py run`, which says what should be seen or heard.
  - The try-out programs print with a small helper of the tests, `say`, with only `%d` and `%s`. Why: `printf` comes after all of 9.1 (DECISIONS "Our library is built first, then the C library"). It never goes into a library.
  - The types that programs share with the kernel are in a header of their own, `kernel/program-types.h`. Why: the kernel's headers also declare functions that a program can't call.
  - The end of a child is told both to `b2h_process_wait` and to who reads signals. Why: as in Unix. Waiting for what isn't a child is `ERROR_NOT_FOUND`.
  - `B2hFileType` also has stream, block and database. Why: a listing of `/dev` or `/shared` has them.
  - A key is a number: the character printed on it, or a name such as `B2H_KEY_ENTER`.
  - An address is a struct with the address as text and the port as a number.
  - What fails while joining or connecting comes as an `Error`. Pairing also gives the kernel's sentence, since some of its reasons have no `Error`.
  - A thread has the kernel's default stack, 64 KB.
- **2026-12-31, How `base2h` reads `signals`, from planning (9.1.4).** (Claude, in the plan; not discussed.)
  - One thread at a time reads the stream; the others that wait are woken by it, each through a stream of its own. Why: a message that one thread takes for another must not be missed.
  - Once a function was given to `b2h_signal_on`, only that interruption reads. Then `b2h_signal_read` is `ERROR_BAD_REQUEST`. Why: a function that interrupts can't share a lock, nor ask for memory.
- **2026-12-31, `getenv`, `setenv` and `environ` are in `base2h.1` (9.1.3).** (Andre, Claude's pick.) With `putenv`, `unsetenv` and `clearenv`, all musl's code; `b2h_program_env` and `b2h_program_set_env` are a thin layer on them. Why: ported programs use these names, and some replace `environ` itself, so both ways must see one list; `base2h` is built before `core.1` and can't take them from it. The cost: `base2h.1` exports a few names without `b2h_`, as `res2h.1` does with `strlen`. Rejected: only `environ` here and the functions in `core.1`, two pieces of code that change one list and must agree on who frees what.
- **2026-12-31, The program and its folders, from planning (9.1.3).** (Claude, in the plan; not discussed.)
  - Variables and current folder have no lock. Why: as in POSIX; a text that was given out couldn't be protected anyway.
  - The current folder keeps the names of the links that led to it, and `..` looks only at the text. Why: as the kernel reads paths.
  - Opening a file as a folder is always `ERROR_FILE_NOT_FOLDER`. Why: the kernel would read the file as a database, and say that its text is bad.
- **2027-01-01, How our libraries are compiled (9.1.1).** (Claude.) As programs are, so that `make test-memory` checks their accesses to memory, but with `-Os`. Why: each running program has its own copy.
- **2027-01-01, The names of `kernel/program-types.h` reach the drivers too (9.1.1).** (Claude.) `platform.h` includes it, so that `FOREVER` is written once. A driver can't use its names, such as `Keys` and `NAME_SIZE`, for something else: the two that did were renamed.
- **2027-01-01, By path, as the kernel reads paths (9.1.2).** (Claude.)
  - A path is cleaned (`//`, `.`, `..`) before it is cut into folder and name.
  - `res2h_remove` and `res2h_info_at` take only a folder as a folder. Why: the kernel would open a file there as a database, and `remove` would take a value out of the file.
  - A short link with `..` is read from the folder as it really is, which the library finds name by name. Why: the text of the path is wrong when it went through another link.
- **2027-01-01, Building the first part of `base2h` (9.1.3).** (Claude.)
  - The folder that a program is started with is cleaned; one that is no full path leaves `/`. Why: the kernel doesn't look at it, and `path_join` needs a clean base.
  - `gate.c` has an empty weak `library_begin`, which `base2h` replaces. Why: a weak name that nothing defines is harder to link on every processor.
- **2027-01-01, Settings, what the plan didn't say (9.1.5).** (Claude.)
  - A program name of `.` or `..`, or NULL, is a bad one, as one with a `/`. Why: a path is cleaned before it is read, so `/settings/..` would be `/`.
  - `b2h_settings_open` gives the database as `res2h` does, so it creates no objects that a key is in.
  - On the Nano, with a card in memory, a read takes 3.8 ms and a save 10.8 ms (one run of `library-settings`).
- **2027-01-01, Reading signals, what the plan didn't say (9.1.4).** (Claude.)
  - When the thread that reads leaves, all who wait are woken, not one. Why: one that is just leaving by its own limit could be the one chosen, and then nobody would read.
  - A wait with a limit of 0 waits until another thread has read what is already there. Why: or it would say that nothing came.
  - A limit is measured with `uptime` of `/dev/clock`, which stays open from the first wait with one.
  - A stream without a name is created as `.base2h` in the program's own `shared`, under the library's lock, and loses the name at once.
  - `b2h_signal_on` went to 9.1.14. Why: the plan's limit of 1,500 lines.
- **2027-01-01, Building the network (9.1.11).** (Claude.)
  - The handles are `b2h_network_handle`, `b2h_network_serve_handle` and `b2h_udp_handle`. Why: the signatures ask for one of each type, without naming them.
  - An address that is written wrongly is `ERROR_BAD_REQUEST` in all functions, also where the kernel says `ERROR_FILE_BAD_NAME`. Why: the program never sees a path.
  - `b2h_network_addresses` gives an address in numbers back as it is. Why: the kernel would look for its name instead, and who sends by UDP may have either.
  - A visitor that another program took is left out, as one that is gone. Why: nobody else can have it.
  - A connection that somebody removed says `B2H_ENDED`, also if its `settings` were never opened.
