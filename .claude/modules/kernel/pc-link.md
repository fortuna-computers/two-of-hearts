# pc-link

The board's side of the PC link, and the packet code that both sides use. The whole design: `design.md` "PC link". The protocol: `doc/internals/pc-link.md`, from 3.2.1 on.

## Code map

Each task adds its files.

| File | What it has |
|---|---|
| `kernel/pc-link/packet.[ch]` | Packets: building them, and the reader that separates them from text (3.2.1) |
| `kernel/pc-link/connection.[ch]` | The connection: opening, confirming, sending again, silence, pause (3.2.2) |
| `kernel/pc-link/pc-link.[ch]` | The module: the thread of the link, the part, the pause for kshell (3.5.1.2) |
| `kernel/pc-link/requests.[ch]` | The PC's open requests, and the threads that carry them out (3.5.1.2), more when all are busy, and cleaning after the end of a link (3.5.3.1); its place in `/proc` (7.8.5.5) |
| `kernel/pc-link/signatures.[ch]` | The calls for resources: number, name, and the letters of arguments and results. Also in the library for Python (3.5.3.1) |
| `kernel/pc-link/values.[ch]` | Reads and writes those lists of values (3.5.3.1) |
| `kernel/pc-link/resource-calls.[ch]` | The table of those calls, with the C types of their numbers, and the way from a request to its answer (3.5.3.1) |
| `kernel/pc-link/link-calls.h` | What a function of such a call gets, and all of them (3.5.3.2) |
| `kernel/pc-link/calls-streams.c`, `calls-databases.c`, `calls-other.c` | A function for each call: streams and blocks; databases; waiting, saving, programs and copies (3.5.3.2) |
| `kernel/pc-link/loaded-test.[ch]` | The PC's calls for the kernel's tests: receiving one, running it, the empty restart (3.7.3.1) |
| `kernel/crc32.[ch]` | The CRC-32, for the packets and `rom.c` |
| `scripts/pc_link/library.[c,py]` | The packet code as a library for Python, with tables of the structs and numbers of the C headers (3.6.1.1) |
| `scripts/pc_link/structs.py` | The structs in Python, compared with those tables (3.6.1.1) |
| `scripts/pc_link/kernel_tests.py` | Finds the file of a test, sends it and runs it (3.7.3.1) |
| `scripts/make-tests.py`, `test/build/entry.c` | Make those files; what each test has inside (3.7.3.1) |
| `scripts/pc_link/link.py` | `Link`: the PC's thread, requests, text, crashes, commands of kshell (3.6.2.2); the exceptions (3.6.1.1) |
| `scripts/pc_link/computer.py` | `Computer`, `Emulator` and `Nano` (3.5.2), what scripts use; the lock for one user (3.6.1.1) |
| `scripts/pc_link/values.py` | The lists of values in Python, with the letters of `signatures.c` (3.5.3.3) |
| `scripts/pc_link/resources.py` | The part of `Computer` for files, streams, blocks and databases (3.5.3.3) |
| `scripts/pc_link/programs.py` | The part of `Computer` for programs, and who hears of their ends (3.5.3.3) |
| `scripts/pc_link/input.py` | The part of `Computer` for the keyboard and the mouse (3.6.3.3) |
| `scripts/pc_link/port.py` | The Nano's port, opened without a reset; needs `pyserial` (3.5.2) |
| `scripts/pc_link/functions.py` | The names of functions in a crash report (3.6.1.2; the Nano's, 3.5.2) and in `ps 12` (4.3.9.4) |
| `scripts/pc_link/user_test.py` | What the user tests use, and what runs a file of them (3.7.2.2) |
| `scripts/pc_link/picture.py` | `Picture`, screenshots (14.11) and what compares two pictures (14.12) |
| `test/programs/check-picture.c`, `test/user/pictures/` | The program of `check_picture`, and the stored right pictures (14.12) |
| `test/user/*.py` | The user tests, on both; `test/programs/read-events.c` is their program that reads input (3.7.2.2) |
| `scripts/pc-link.py` | The tool: `log`, `show`, `set`, `do`, `restart`, `test` (3.6.1.2), `kshell` (3.6.2.2), `type`, `key` and `mouse` (3.6.3.3), and `--nano` with `reset` (3.5.2) |
| `scripts/pc_link/terminal.py` | The tool's command `kshell` without commands: this terminal becomes that of kshell (3.7.1.2) |
| `scripts/pc_link/file_commands.py` | The tool's commands `ls`, `cp` and `rm` (3.6.3.1) |
| `scripts/pc_link/run_command.py` | The tool's command `run` (3.6.3.2) |
| `scripts/pc_link/board_tests.py` | The board's tests: flashing, resets, the marks of `test/tests.txt` (3.7.1.2) |
| `scripts/pc_link/picture.py` | The part of `Computer` for screenshots, and `Picture`; the text is drawn by `library.c` (14.11) |
| `test/pc/pc-link-tool.sh` | Tests of the tool, with emulators |
| `test/pc/pc-link-files.py` | Tests of `ls`, `cp` and `rm`, with emulators (3.6.3.1) |
| `test/pc/pc-link-run.sh` | Tests of `run`, with an emulator (3.6.3.2) |
| `test/pc/pc-link.py` | Tests of the Python package, with emulators and with an invented board; with `--nano`, on the board |
| `test/kernel/pc-link-packet.c` | Tests of the packets, on the PC and the Nano |
| `test/kernel/pc-link-connection.c` | Tests of the connection, on both |
| `test/kernel/pc-link-values.c` | Tests of the lists of values, and that each signature has a function (3.5.3.1) |
| `test/kernel/pc-link-calls.c` | Tests of the calls for databases, waiting, programs and copies, without a PC. Only in the emulator (3.5.3.2) |
| `test/kernel/pc-link-line.h` | Two sides, the line between them and an invented clock, for the tests |
| `test/pc/pc-link-noise.c` | Random runs over a line that damages data, only on the PC |
| `test/pc/pc-link.c` | Tests of the module, with a PC in the same program; `emulator.sh` uses it to restart an emulator, and `pc-link.py` as a computer that crashes |

## Decisions

- **2026-12-27, One packet code, in C, for both ends (3.2).** (Andre.) The board, the emulator and the PC tool use the same files. Why: resending is where bugs hide, and this way the tests with damaged data check the code that both ends really run. The cost: nobody writes a second version from the document, so a gap in it could go unnoticed; packets written out byte by byte in it, compared by a test, make up for part of that. Rejected: a second version in Python. The language of the PC tool and of the tests that run from the PC is left for the plan of 3.6.1: C code can be used from C and from Python (`ctypes`), and the calls those tests make don't exist yet.
- **2026-12-27, The packet code only calculates (3.2).** (Andre.) It opens nothing, waits for nothing, has no thread, no lock and no clock. Its caller gives it the bytes that arrived and the present time, and asks what to send and when to come back ("sans-IO"). Why: tests play seconds of silence and damaged packets in an instant, always in the same order, and the same code serves a cable, a socket and a Linux port. The cost: a loop in each of the three callers. Rejected: code with its own thread that gets functions to read, write and wait.
- **2026-12-27, Small choices of the packet code (3.2).** (Claude's picks, Andre agreed.)
  - It is in `kernel/pc-link/`, where the module goes later. It uses nothing else of the kernel but the CRC-32, which leaves `rom.c` for a file of its own, so that there is one.
  - A packet carries one message, up to 4,096 bytes plus 128 for the request itself. Why: a piece of a file can be a full 4 KB.
  - At most 8 packets on the way in each direction, in place of 32 KB: simpler, and nearly the same. (2 since 3.10: below.)
  - After a lost packet, all that follow it are sent again. Why: the receiver never puts packets in order. It costs up to 0.1 s for each loss, and losses are rare.
  - A packet is confirmed when the receiver takes its message, not when it arrives. Why: a slow card slows the sender down, and nothing overflows.
  - With no news for 200 ms the sender asks what arrived, and resends only from there. Why: bytes never overtake each other on the cable, so the answer is exact, and a slow receiver causes no useless resending.
  - The PC chooses a random number for each connection, and every packet has it, so those of an earlier one are ignored.
  - A "pause" packet, sent before kshell opens: the other side waits without counting the silence. The next packet of any kind ends the pause.
  - A "goodbye" packet, so that a normal end is noticed at once.
  - Half a packet cut by a crash: the PC side throws away the broken part and shows the text after it. The board's side throws all of it away, because there text is keys for kshell.
  - The tests also run on the Nano, except the long one with random damage.
- **2026-12-27, In the emulator the socket is the whole cable (3.5.1).** (Andre.) The socket in its folder carries the packets, a copy of the log, and kshell's text and keys; the terminal goes on working as before. Why: the PC tool is the same for the emulator and the Nano, it can look into any emulator that runs, and what is tested there is what runs on the board: text and packets mixed, a crash in the middle of a packet, the pause. The cost: a little more code in the emulator's console. Rejected: only packets, with separate code in the tool for the emulator's log, crashes and kshell.
- **2026-12-27, The PC tool is in Python, with the packet code in C (3.6.1).** (Andre.) Python loads the C code as a library (`ctypes`); the tests that run from the PC are in Python too. Why: a step of a test is one short line, nothing is compiled, and flashing and the names of functions already were in Python. No new dependency. The cost: the structs of `introspection.h` are described a second time, so they are compared with the C ones when loaded. Rejected: C, where tests with texts, processes and time limits get long.
- **2026-12-27, Small choices of the module and the tool (3.5.1, 3.5.2, 3.6.1, 3.7.1).** (Claude's picks, Andre agreed.)
  - A request is its number, the number of the kernel call and the bytes a program would give; an answer is the number, the error and the bytes.
  - One thread for the link and four that carry out requests, so that a slow action doesn't stop the others.
  - Two new platform calls, `link_read` and `link_write`. Log and packets use the same lock.
  - Kshell tells `pc-link` to pause and to go on, and `pc-link` notices Ctrl-\ on the cable. If it breaks, BOOT still opens kshell.
  - On the Nano an interrupt keeps what arrives in 4 KB, since the port holds only 0.4 ms of it.
  - The socket is always there, in the daily build too. `pc-link` is a part, with values.
  - The tool is `scripts/pc-link.py`, with kshell's words (`show`, `set`, `do`). A second one stops and says who is using that computer.
  - `nano.py` went away with 3.7.1.2; the names of the `make` targets stay.
- **2026-12-27, Two limits of the packet code (3.2.1).** (Claude.) `packet_build` returns 0 for too much data, since this code has no log to complain in. A packet with a good CRC-32 but more data than the largest is damaged: with many zeros it can fit on the line, and its user has no room for it.
- **2026-12-27, Small choices of the connection (3.2.2).** (Claude.)
  - The answer to a CHECK sends again only messages that were sent before that CHECK. Why: one that left after the question isn't lost, and would be sent twice for nothing. The plan compared with all that was sent.
  - The packet that ends our own pause goes even if the other side is paused too. Why: otherwise two sides that had both paused would wait for each other.
  - Our own pause outlives the connection. Why: a PC program that says hello while kshell is open must not get packets on kshell's screen; it is answered when kshell closes.
  - `connection_wait_ms` never gives more than 1 s. Why: callers need no case for "wait for ever".
- **2026-12-27, Small choices of the module (3.5.1.2).** (Claude.)
  - A pause asked for before `pc_link_start` counts: the link then starts paused. The plan had it do nothing. Why: kshell can be asked for before `kshell_init`, and the link would start reading under an open kshell.
  - The thread reads the link while holding the lock that covers the pause. Why: once kshell has asked, nothing more is read here, even if the PC couldn't be told within 1 s.
  - After the goodbye of the action `restart` the link stops for good. Why: a PC that says hello meanwhile would only be cut off.
- **2026-12-27, Small choices of the Python package (3.6.1.1).** (Claude.)
  - After `Emulator.start` the log comes from a file with the emulator's output, not from the socket. Why: the socket misses what is written before the connection, and a script could wait for ever for `kernel: started`.
  - `Emulator.join` takes a time limit, and with it tries until the emulator answers. Why: right after a restart the first connection may still reach the old socket, which closes.
  - The lock for one user is freed when the line closes. Why: after a restart the same script can join again, while its old object still exists.
  - Python takes the numbers of the headers and the names of the errors from tables in `library.c`. Why: only the structs are written twice, and those are compared.
  - `wait_log` looks at the whole log unless told from which line on. Why: the line may have come before the call.
- **2026-12-27, Small choices of the tool (3.6.1.2).** (Claude.)
  - After a crash `log` leaves the emulator when the report is complete, then waits for one in the same folder. Why: without a terminal a crashed emulator stays only for whoever is connected, so staying would keep the folder taken.
  - The names of `static` functions come from the file that the emulator's process runs (`/proc/<number>/exe`). Why: it is the right one also after another build.
  - A name goes on a line of its own after the address. Why: the Nano's names (3.5.2) also come after a line, so both can have the same call, `explain`.
  - `log` says "ended or restarted". Why: the socket closes the same way in both.
- **2026-12-27, Small choices of the link on the Nano (3.5.2).** (Claude.)
  - After a crash the PC's side sends no more packets. Why: on a cable each one is a key; even the goodbye opened kshell there.
  - A board that had crashed before is recognized by the title of kshell, which the first packet opens. It is a `Crashed` and not a `LinkEnded`. Why: `join` with a time limit tries again after a `LinkEnded`, and each try types into kshell.
  - `Nano.start` resets the board. Why: like `Emulator.start`, it gives the whole log.
  - The port is in `port.py`, not in `computer.py` as planned. Why: only it needs `pyserial`, so the emulator works without it.
- **2026-12-27, The times of the connection stay: 200 ms, 1 s, 5 s (3.2.2, 3.5.2).** (Claude.) Measured on the cable at 3 Mbit/s, below.
- **2026-12-27, Small choices of the test build (3.7.1.1).** (Claude.)
  - One `pc-link.py` runs all the `test:NAME` of `run.sh`, as many at once as there are cores. The plan had one process for each. Why: 39 Pythons, and as many emulators waiting for them, filled the Raspberry Pi's memory in `make test-threads`; it swapped, and tests failed for their time limits.
  - After a test that calls `parts_crashed`, `introspect` refuses every action, `end` too. The emulator then ends by itself, with `exit`, when the PC leaves. Why: ThreadSanitizer must still say what it found.
  - `kernel_main` of each test is renamed after its file's path. Why: the Makefile and `make-table.py` need nothing from each other.
  - `start` is refused after a test; a test after `start` is not.
- **2026-12-27, Small choices of sending by interrupt (3.3).** (Claude.)
  - `link_write` puts the first bytes in the port itself. Why: a packet of up to 128 bytes then needs no interrupt and no sleep.
  - The wake that it leaves for its caller, so that none is lost, also ends the caller's next `thread_sleep` at once. The link only looks once more for nothing; a test that sleeps for a measured time must use the wake up first.
- **2026-12-27, The board's tests over the link (3.7.1.2).** (Claude.)
  - `make nano-log` is one command, `reset --log`. Why: with `reset` and then `log` the first lines would be lost.
  - The interactive `kshell` takes the lock of the PC tool. Why: a second program is told who uses the computer, instead of getting a part of the text.
  - `crash:stack` also runs kshell's `heap`. Why: it walks the free memory that the overflow used to damage.
  - After a crash the tests wait for "Two of Hearts" from a restart. Why: nothing says READY any more.
- **2026-12-28, The memory of a request (3.9).** (Claude's picks, Andre agreed.)
  - Without memory for it, a request is refused at once with `ERROR_NO_MEMORY`. Why: if it waited, the PC would see only silence.
  - It always takes the full 8.3 KB, for the largest request and the largest answer. Why: once accepted, its answer can't fail for lack of memory. Rejected: the exact sizes, a few KB less for a few milliseconds.
  - It is freed when the answer is in the connection, before it goes out. Why: tests that compare the free memory see equal numbers.
  - At most 32 stay open. Why: it limits the memory, to 265 KB.
  - A list in order of arrival replaces the table. Why: the first that waits is the oldest.
- **2026-12-28, The PC's calls go as a list of values (3.5.3).** (Andre.) After the call's number come its arguments one after the other: numbers in 8 bytes, texts and data with their size in front; the answer has the results in the same way. `introspect` keeps its structs. Why: about 40 calls, most with a path or data of any length, and each is one line that says what it takes and gives. The cost: two formats. Rejected: a struct for each call and each answer, as `introspect` has, about 80 written in C and again in Python.
- **2026-12-28, Small choices of the calls for resources (3.5.3).** (Claude's picks, Andre agreed.)
  - One table of the calls, in C, which Python reads from its library. Why: nothing is written twice.
  - Four threads carry out requests, and more are created when all are busy, up to 32, one for each open request; they stay. Why: a call may wait for ever, and mustn't hold back the others. The cost: 16 KB each, 512 KB if all are ever needed.
  - The PC doesn't have the calls that only make sense inside a program (`exit`, `block_map`, `memory_more`, threads, `process_replace`, names, inherited resources), nor `res_lock`: a lock belongs to a thread, and the PC's requests run in any of ours.
  - Large files go in pieces of 4 KB, several on their way at once.
  - Programs that the PC started get "stop" when the link ends, and are ended by force 2 seconds later: they are children with `ends_with_parent` (7.8.3.1).
  - Not in what Andre saw, chosen while writing the plans: a new connection's resource calls wait until all of the old one is closed. Why: otherwise a program started at the last moment would stay. What the PC hadn't flushed in a database is lost with the link, as in a crash.
- **2026-12-28, Small choices of the tool's new commands and of the user tests (3.6.3, 3.7.2).** (Claude's picks, Andre agreed.)
  - `cp`, `ls`, `rm`; in `cp` a `:` marks a path of the computer, as in `scp`.
  - `run FILE` copies a program of the PC to `/tmp` and removes it afterwards; `run :/sd/x.prog` uses one that is there. Its input and output are this terminal's, and its result is the status.
  - Ctrl-C sends "stop", and ends it by force after 2 seconds.
  - `run --keep` leaves it running and shows no output. Why: the pipe ends with the link.
  - `type`, `key c+C`, `mouse 412 230 click`.
  - User tests are in `test/user/`, a file for each subject. In the emulator each file gets a new one; the Nano starts once for all of them, after the kernel's tests and within the same 5 minutes.
  - Between two tests the link closes and opens again, which ends what the first one left.
  - Not in what Andre saw: on the Nano they never touch the card, which is his. In Python, `type` now types on the keyboard, and the old one is `type_in_kshell`.
- **2026-12-30, Small choices of the user tests (3.7.2.2).** (Claude.)
  - "stop" is tested with the program `signals`, which opens its `signals` and ignores it; `stuck` is only ended by force. Why: the plan said that "stop" does nothing to `stuck`, but it ends a program that never opened its `signals`.
  - `@not_threads` leaves a test out of `make test-threads`. Why: a stuck program can't be ended there.
  - After each test a second link ends by force what the first one left, and empties `/tmp`. Why: the kernel gives a program 2 s after "stop", which each test would wait for.
  - Before its link closes, the computer is asked once more. Why: a crash caused by a test's last step would be the next one's failure.
  - The first check that fails ends the test, unlike in the kernel's tests. Why: the steps of a user depend on the ones before.
  - The limit is a function, `soon()`. Why: it differs between the emulator and the Nano, and the file is the same.
- **2026-12-29, Small choices of the calls for streams and blocks (3.5.3.1).** (Claude.)
  - The link's own thread ends the waits of the old PC (`process_stop_calls`) before one of the work threads closes the rest. Why: with 32 calls that wait, no thread would be free to do it.
  - While requests of the old PC take the 32 places, the first ones of the new PC wait in the connection. Why: they would be refused by chance, for what another PC had asked.
  - `res_wait` with nothing to wait for ends with the link too. Why: it sleeps by itself, without the resolver, and would keep its thread for ever.
  - The C type of each number is a letter in the table of functions, checked in one place. Why: no function can forget it.
  - After an empty start, `start_rest` puts the link in `/proc`. Why: there the link starts before the programs.
  - The table of signatures has no pointers. Why: on the PC such a table counts as variables, and the budget of `make test-small` was 535 bytes short.
- **2026-12-29, Small choices of the calls for databases, programs and copies (3.5.3.2).** (Claude.)
  - In a listing the name and the text share the room of the answer: `db_keys_next` is tried with room for the longest file name, and again with less for the name if the text didn't fit. Why: a name of 255 characters can have 765 bytes, and must be listed; the plan had room for 255 bytes.
  - A copy that begins just after its link ended is cancelled at once (`job_start` in `kernel/process/jobs.c`). Why: `process_forget_all` had already looked, so it would go on to its end, and the next PC would wait for it.
  - A `bool` must be 0 or 1. Why: any other number is a mistake of the PC's program.
  - `process_number` gives the number of a `Process`. Why: `process_start_from` takes a number, and the calls get the `Process`.
  - Measured on the board: the threads that carry out the requests used at most 4.4 KB of their 16, starting a program, copying a folder, and with databases in TOML and JSON.

- **2026-12-29, Small choices of the Python package's files, databases and programs (3.5.3.3).** (Claude.)
  - The whole files of one `Computer` take turns. Why: with a write and a read at once the Nano loses bytes, and kshell may open (OPEN_QUESTIONS); one cable gains nothing from two at once.
  - `Stream.read` gives `None` at the end. Why: a message may be empty.
  - After an exception in the `with` of the computer, what is open is left to the goodbye. Why: the kernel then saves nothing, not even the text of a database opened as a stream; the plan had only `db_undo`.
  - Closing a computer whose link has ended raises only for a database that was left open. Why: its changes may be lost.
  - Reading an object or list of a database is a `TypeError`. Why: an empty one would be a lie.
  - An end that was lost is `"unknown"` only after the program was missing in `/proc` and 1 s more was silent. Why: its message may still be on its way.
  - The lock for one user is freed with `LOCK_UN`, not only closed. Why: a process that another thread is starting has a copy of the file until its `exec`.
- **2026-12-29, Small choices of `ls`, `cp` and `rm` (3.6.3.1).** (Claude.)
  - All is listed before the first file is copied. Why: the percentage needs the total, and a copy into a folder inside its own source, as the emulator's card may be, would never end.
  - A first Ctrl-C counts at the next piece, a second one at once. Why: a file whose opening was interrupted couldn't be removed.
  - A `.copying` that is there already is left alone, and the next one is `.copying2`, as in `copy`. Why: it may be somebody's.
  - A link at the target is replaced, unless it leads to a folder. Why: `copy` does the same.
  - `rm` refuses what is directly in `/` before it removes anything. Why: `rm -r /sd` would empty the card and only then fail.
  - A target that ends in `/` must be a folder that exists, as in kshell.
  - The package got `entry(path)`, and `own_number()` is public. Why: the tool needs the details of one thing, and the jobs of `pc-link` for the progress of a copy that the kernel makes.
- **2026-12-30, Small choices of `run` and the pipes (3.6.3.2).** (Claude.)
  - `wait_output` returns all up to the text, and the next call goes on after it. Why: a prompt can be waited for again. `wait_log` looks at everything that came.
  - A third Ctrl-C leaves at once. Why: while kshell is open there, ending the program by force could wait for ever.
  - 130 only when the program was really stopped: one that hears "stop" and returns gives its own result. If it wasn't by a Ctrl-C from here, a line says so.
  - Of the second for output after the program's end, only the time spent waiting for the computer counts. Why: with a slow reader on the PC, output would be lost.
  - When the reader on the PC leaves, as with `head`, the program's `output` loses its reader too.
  - Its tests are a file of their own. Why: the scripts run at the same time.
- **2026-12-30, Small choices of `type`, `key` and `mouse` (3.6.3.3).** (Claude.)
  - `press("a")` is `press("A")`. Why: a key's name is its capital, and the kernel would take `a` for another key.
  - `press` gives no character with Shift and a symbol. Why: the layout decides what that types, and a wrong one is worse than none.
  - What `hold` holds is in the messages of the other keys, and isn't pressed again. Why: a real keyboard does so.
  - After a wrong key, such as `c+XX`, what was pressed for it is released. Why: Ctrl would stay held for the rest of the script.
  - `hold_button` and `release_button`, not in the plan: the tool's `down` and `up` need them. The button `w` is refused in Python. Why: `w+` is the wheel.
  - With nobody reading, the tool's commands send nothing and end with 1; the package drops it, as the kernel does.
- **2026-12-30, At most 2 messages wait in each direction, on every platform (3.10).** (Andre.) `CONNECTION_MESSAGES`, 8 before; the version of the protocol is 3. Why: the `Connection` took 75 KB of the 165 of the memory's budget, also with no PC there, and now takes 25, so 7.10.3 and 7.12.2 fit. Files are as fast, and one request after the other needs only one place (not measured). The same number everywhere, so that the board tested is the same as a small one, and neither side has to tell the other its number. The costs: many small requests at once take 2.7 times as long (measured below), such as listing a large folder from the PC; and when a confirmation is lost while both places are full, the sender waits 200 ms and asks. Rejected: 4 (Claude's pick, faster in those bursts, but 17 KB more); a number for each platform; a limit in bytes, with small messages sharing the room (as fast as now, but more code; the way to go if the bursts matter some day).
- **2026-12-31, The rest of a broken packet isn't text (3.11).** (Andre.) On the board's side, after a piece that was given up because it was too long, all up to the next zero is dropped. Why: a byte `1c` in that rest is Ctrl-\, which opened kshell by itself and left the PC waiting for ever. Rejected: Ctrl-\ counting only without bytes beside it that text can't have; a larger buffer, or reading while it sends. Built the same day; also when the piece was all text (Claude). It isn't enough on the Nano: `OPEN_QUESTIONS.md`.
- **2027-01-01, Screenshots in the PC tool (14.11).** (Andre: the text mode too; the rest Claude's picks, Andre agreed.) In the text mode the PC reads the characters of `/dev/screen/text` and draws them itself, with the kernel's own `text_grid_line` and font, in the C library that the tool already loads. Why: the terminal and the shell are in the text mode, where no picture of the text exists on the Nano, and `/dev/screen/screenshot` has the one underneath. The kernel doesn't change, the look can't differ, and 19 KB cross the cable in place of 518. Rejected: only the picture underneath; the module `screen` drawing the characters.
  - `screenshot FILE`, which must end in `.png`, and replaces one that is there. Why: as `cp`. For scripts, `computer.screenshot()`, which 14.12 will use.
  - The PNG is written with Python's `zlib`. Why: no new library.
  - The cursor is always drawn. Why: the same screen gives the same picture.
  - With kshell open it fails, as the other commands. `make screenshot` stays for that, and for a stuck kernel, in the emulator.
- **2027-01-01, User tests compare pictures (14.12).** (Andre, Claude's picks.) A small test program, copied to `/tmp`, takes the screenshot and calculates a checksum, which the PC compares with that of the right picture. Why: about 0.3 s, an estimate, where the whole picture takes about 2 s, and the kernel doesn't change. The cost: a picture must be exactly right, pixel by pixel. Rejected: a call of `pc-link` that calculates it, code in the kernel only for tests; always sending the picture, slow once there are many. When it is wrong, the picture that was checked is sent, not a later one.
  - What is compared are the colors that one sees, not their numbers in the palette.
  - The right picture is calculated in Python, or is a PNG in `test/user/pictures/`, in git, for what can't be calculated.
  - A wrong one: how many pixels differ, where the first is, and three files in `build/pictures/`: what came, what was expected, the differences in red.
  - A new or changed stored picture: the session looks at it, copies it there and shows it to Andre, without waiting for his approval.
  - In the text mode the PC draws and compares it, as in 14.11. The emulator uses the same program as the board.
  - Left for the windows: comparing a part of the screen, and trying again until it is right. Nothing needs them yet.

## Measured on the cable (3.5.2 and 3.3, 2026-12-27)

On the Raspberry Pi, with other sessions' work beside it.

| | |
|---|---|
| A request, one after the other | median 5 to 12 ms, at most 64 ms |
| 1,000 requests, 32 open | 2.8 to 6.2 s |
| 5 minutes of requests, with 5,470 log lines among them | 72,100 answered; damaged, resent and missed: 0 |
| The same with 24 busy loops on the PC, 5,300 lines | 42,800 answered; 0, 0, 0 |
| Interrupts masked for 50 ms, 30 times, with 8 requests always open | all answered; the board missed messages 20 times, the PC sent 220 again |
| Free internal memory | about 337.5 KB before, 332.5 KB with the link |

One more run of 5 minutes ended after 2 with "the computer is silent": the PC had run out of memory, with the kernel killing programs, and stood still for longer than the 5 s.

Before and after 3.3, when sending by interrupt replaced waiting for the port:

| | before | after |
|---|---|---|
| `pc-link`'s part of core 0, requests one after the other | 63% | 45% |
| The same, 32 open | 92% | 47% |
| A request, one after the other | median 4.9 ms, at most 9 | median 5.0 ms, at most 21 |
| About 1,000 requests, 32 open, three times | 2.8 to 3.0 s | 2.5 to 4.3 s |

After it:
- The interrupt takes about 6% of core 0 while packets go out without pause.
- The CRC-32 takes 0.26 us a byte: about 10% of core 0 with 32 requests open, which is 136 KB/s to the PC and 225 KB/s to the board.
- 5 minutes with 8 requests open and 4,639 log lines among them: 109,624 answered, all lines whole; damaged, resent and missed: 0.

Before and after 3.9, when a request's memory came to be taken as it arrives (2026-12-28, the OS on the board, one after the other):

| | before | after |
|---|---|---|
| Free PSRAM with no request open (`heap`) | 32,115,224 bytes | 32,386,332 bytes: 265 KB more. The same after 5,000 requests |
| 1,000 requests, 32 open, five times | 2.45 to 2.87 s, median 2.48 | 2.46 to 2.90 s, median 2.88 |

Whole files with the Python package (3.5.3.3, 2026-12-29, 1 MB of random data in `/tmp`, pieces of 4 KB, 16 on their way, three times each):

| | |
|---|---|
| To the board | 122 to 123 KB/s; damaged, resent and missed: 0 |
| From the board | 270 KB/s; 0, 0, 0 |
| Both at once | bytes lost, and kshell opened, within 2 s |

By the number of messages that may wait in each direction (3.10, 2026-12-30, on archlinux, medians; nothing resent, missed or damaged with 4 and 2, not looked at with 8). The requests are `block_size`, 10 runs of 1,000 with 32 open:

| | 8 | 4 | 2 | 2, the final build |
|---|---|---|---|---|
| 1 MB to the board, in `/tmp` | 8.36 s | 8.38 s | 8.40 s | 8.46 s |
| 1 MB from the board | 3.79 s | 3.80 s | 3.79 s | 3.80 s |
| 1,000 small requests | 0.41 s | 0.58 s | 1.05 s | 1.10 s |
