# Platform and kernel base

The platform interface (`kernel/platform.h`) and its versions for the PC and the Nano, with the kernel's start, log and crash. What each does: `doc/internals/platform.md`, `emulator.md`, `nano.md`, `kernel-log.md`. Why it is so: DECISIONS "The platform interface", "The emulator's base: smaller choices", "The kernel on the Nano (5.1)", "The board's tests: at most 5 minutes".

## Code map

| File | What it has |
|---|---|
| `Makefile` | The emulator, `make run` (`WINDOW=1`), `make screenshot`, `make test`, `make test-threads`, `make test-memory`, `make test-small`, `make test-all`; the board: `make nano`, `nano-flash`, `nano-log`, `nano-kshell`, `nano-test` |
| `kernel/platform.h` | The interface |
| `kernel/kernel.h` | What the platform calls: `kernel_main`, `kernel_stop`, `kernel_crash`; and `kernel_restart` |
| `kernel/main.c`, `start.c`, `stop.c`, `crash.c` | Those functions; `start.c` starts all but the link, for both builds |
| `kernel/log.h`, `log.c` | The log: lines, the 64 KB in memory |
| `platform/pc/platform_types.h` | `Lock`, `IrqLock` |
| `platform/pc/platform_limits.h`, `platform/nano/platform_limits.h` | How much memory the kernel and kshell may use: buffers, stacks, what stays free (7.27.1) |
| `platform/pc/pc.h` | Shared by the files of `platform/pc` only |
| `platform/pc/thread.c`, `lock.c`, `memory.c`, `system.c` | The calls of the interface; `thread.c` also has the list of threads and the freeze, `memory.c` whether an address can be used |
| `platform/pc/console.c` | The terminal: writing, reading keys, putting it back at the end |
| `platform/pc/link.c` | The emulator's cable: the socket `link` in its folder, with `link_read` and `link_write` (3.5.1.1) |
| `platform/pc/main.c` | Options, signals, start and stop |
| `platform/pc/folder.c` | The emulator's folder and its lock |
| `platform/pc/graphics.c` | The driver `graphics`, and `screen_snapshot`: what a monitor would show |
| `platform/pc/screenshot.c`, `scripts/screenshot.sh` | Saves it as PNG when SIGUSR1 comes; `make screenshot` |
| `platform/pc/input.c` | The keyboard and mouse drivers, moved by the `input_` calls of `pc.h` |
| `platform/pc/network.c`, `network-thread.c`, `network_internal.h` | The network driver: the calls, the addresses and errors; the list of connections and the thread that sends the events |
| `platform/pc/window.c`, `window-none.c` | The SDL3 window; what replaces it in a build without SDL3 |
| `platform/pc/fault.c` | Faults end the program that made them, or become kernel crashes |
| `platform/pc/test-load.c`, `platform/nano/test-load.c` | Loads a test of the kernel; on the Nano also the empty start (3.7.3.1, 3.7.3.2) |
| `platform/pc/code.c` | Programs: their memory and its permissions, run, stop, pause, interrupt, whose memory it is, and where one crashed |
| `platform/pc/tsan.c` | What ThreadSanitizer needs before a `siglongjmp` |
| `platform/pc/checks.c` | The memory checks that programs call in `make test-memory` |
| `platform/nano/platform_types.h`, `nano.h` | The Nano's locks; what its files share |
| `platform/nano/thread.c`, `lock.c`, `memory.c`, `system.c` | The calls of the interface, on FreeRTOS and IDF |
| `platform/nano/console.c` | The cable: writing, the interrupt that keeps 4 KB of what arrives (3.5.2) and sends the packets of `link_write` (3.3), `link_read` |
| `platform/nano/button.c` | BOOT opens kshell |
| `platform/shared/load.h`, `load.c` | The loader, for both platforms: where each file goes, copying, the corrections of each processor, connecting a program with its libraries and listing their first functions (8.5.1, 8.5.2); `code_needs`, `code_check` |
| `platform/shared/elf-check.c` | Whether a file is a program or library of ours, for both platforms |
| `platform/shared/given-memory.h`, `.c` | The list of what `code_add_memory` gave a program, for both platforms. The Nano's areas for it are written by `set_rule` in `code.c` and `give_area` in `traps.S` |
| `platform/nano/load.c`, `code.c`, `gate.S`, `gate.h` | Programs: loading, running, the changes of stack (5.1.3.1), how one that crashed leaves (5.1.3.2), stops and pauses (5.1.3.3), several threads (`divide_first`, `divide_further`; 7.8.4.1) |
| `platform/nano/protection.c` | The list of areas: what the kernel can't write, and what programs can touch (5.1.4.2) |
| `platform/nano/traps.S` | With memory protection: into user mode, and what brings the processor back; the page with the gate (5.1.4.2) |
| `platform/nano/fault.c` | Faults and stack overflows go to `code.c` if a program made them; the others, and IDF's aborts, become kernel crashes |
| `platform/nano/main.c`, `drivers.c` | The start; the list of drivers, empty |
| `platform/nano/kernel.cmake`, `sdkconfig.defaults` | The sources and IDF's options |
| `platform/nano/keep.lf` | Keeps all of our own functions in the kernel, for the tests (3.7.3.2) |
| `test/tests.txt`, `test/list-tests.py` | The list of the kernel's own tests; prints it, and checks that no file is missing |
| `test/build/entry.c`, `tests.h`, `fails.c` | What each test has inside; a test that goes wrong on purpose (3.7.1.1, 3.7.3.1) |
| `test/nano/test.ld`, `program-file.c`, `scripts/compile-flags.py`, `embed-programs.py`, `scripts/pc_link/nano_link.py` | The board's tests: how each is compiled, gets its programs, and is linked for its address (3.7.3.2) |
| `test/nano/cores.c`, `interrupt.c` | An `IrqLock` between the two cores; a real interrupt that wakes a thread |
| `test/nano/console.c` | What arrives over the cable, also after the port overflowed (3.5.2) |
| `test/nano/accessible.c` | `mem_accessible` over the whole address space of the board |
| `test/nano/crash.c` | What must end in a kernel crash on the board, one case per run |
| `test/test.h`, `test/run.sh` | `CHECK`, `test_end`; runs the tests, all at once, with a time limit |
| `test/small/platform_limits.h`, `memory.c`, `memory.sh`, `budget.txt`, `works.py` | `make test-small`: the limits of a small microcontroller, the kernel's memory against its budget, and that all works with them (7.27.2) |
| `test/all.sh` | `make test-all`: builds all the suites, runs them with the board's at the same time, and gives the times |
| `test/platform/*.c` | Tests for every platform, each with its own `kernel_main`, which the build renames |
| `test/pc/console.c` | `console_read`, with a pipe and with a terminal |
| `test/pc/link.c`, `link-user.h` | The link: its users, one after the other, the log, one who doesn't read; how a test connects |
| `test/kernel/log.c` | The log, also for every platform; `test/pc/log.sh` runs it and checks the terminal |
| `test/pc/emulator.sh`, `restart.c` | The emulator as a program: start, stop, folder, options, restart |
| `test/pc/graphics.c` | The driver `graphics`, through its header |
| `test/kernel/network.c`, `test/pc/network.c` | The network driver, on `127.0.0.1`: with itself, also on the Nano, and with Linux's sockets |
| `test/pc/screenshot.sh`, `picture.c` | Screenshots of a test picture, compared with the same picture calculated in Python |
| `test/pc/input.c`, `input-events.h` | The keyboard and mouse drivers; a module that writes down their events |
| `test/pc/window.sh`, `window.c` | The window on SDL's dummy display, with events put in its queue |
| `test/pc/crashes.sh`, `misuse.c`, `crash.c` | What must end in a kernel crash, also with the window |
| `test/programs/*.c` | The programs of the tests, one behavior each. `start.c` and `program.h` go into all: the start, the gate, the mark; `gcc-calls.c` also into the libraries |
| `test/libraries/*.c`, `test/platform/libraries.c` | The test libraries, with their mark in `mark.c`; their test, with the program `use-libraries.c` (8.5.2). `stay.c`, with the program `stay-in-library.c`, is for where a thread is (8.5.4) |
| `test/platform/code.c`, `pause.c`, `stuck.c`, `test/running.h` | Programs that behave, that crash, that are stopped and paused, on both platforms. `stuck.c` has what ThreadSanitizer can't run (`not-threads` in `tests.txt`) |
| `test/platform/interrupt.c`, `test/programs/interrupted.c`, `interrupted.h` | A function of the program that interrupts it (7.8.5.4.1), `interrupted` in `tests.txt` |
| `test/nano/interrupt-program.c`, `test/programs/interrupt-wrong.c`, `interrupt-wrong.h` | The same on the board: the function returns as it shouldn't, 100,000 interruptions, and the time (7.8.5.4.2) |
| `test/platform/threads.c`, `test/programs/threads.c`, `threads.h` | Several threads in one program (7.8.4.1) |
| `test/platform/position.c`, `test/programs/position.c`, `position.h` | Where a thread is in its code (4.3.9.1); after a crash, the case `positions` of `test/pc/crash.c` |
| `test/nano/kshell-program.c` | Kshell on the board with a stuck program: paused while it is open, and then it goes on |
| `test/nano/program.c`, `program-file.c` | Damaged files, the cache, the stacks and overflows, on the board; how a test gets a program from `/rom` |
| `test/nano/protection.c`, `test/programs/touch.c`, `touch.h` | What a program can't touch; the program that tries (5.1.4.2) |
| `test/nano/calculation.h` | The kernel's side of a program that calculates while others crash |
| `test/pc/code.c` | Programs on the PC: Linux's files, and what a crash needs of Linux |
| `test/pc/checks.c`, `test/programs/checked.c`, `checked.h` | The memory checks, only in `make test-memory` |
| `test/pc/end.c`, `program-file.c` | How a test ends on the PC, and how it reads a program's file |

## Decisions

- **2026-12-31, The common loader, as built (8.5.1).** (Claude.) Why a common loader at all: `posix.md` "Our own loader on both platforms (8.5)".
  - The corrections with a symbol are there for RISC-V too, though nothing on the Nano gives a symbol yet. Why: an undefined function gives the same message on both, and 8.5.2 needs them.
  - From the emulator a program gets only names that begin with `__asan_`, so the test `checks` gives `checked.c` the address of its variable in a call. Why: any other name would let a program use the emulator's functions unnoticed.
- **2026-12-31, Libraries in the loader, as built (8.5.2).** (Claude.) What was decided before is in `posix.md`, "Small choices of the shared libraries (8.5)" and the four after it.
  - Each file goes at a multiple of its largest alignment, so a variable can ask for more than a page or 128 bytes. Why: a library may hold anything, and it costs nothing when nobody asks.
  - The Nano's files are linked with `max-page-size=128`. Why: the linker left 4 to 8 KB between code and variables, in each library of each program.
  - The names of the libraries are read from the file, not from memory, also while loading. Why: `code_needs` does it already.
  - The list of the `library_entry` functions is only read by the program, and `code_owns_memory` knows it. Why: `make test-memory` refused it otherwise.
  - The emulator checks that what only the loader writes (`PT_GNU_RELRO`) is in the file's variables. Why: a damaged file made the emulator's own code unusable, a kernel crash.

- **2026-12-30, A test of a driver starts only the drivers that it needs (3.7.5).** Why: stopping them all may wait for the C6, which is still connecting. The runner of the board's tests stayed as it was: its two ways to restart after a `restart` in kshell take about the same time.
- **2026-12-31, The position names the library, as built (8.5.4).**
  - The emulator keeps the address, and finds the program or library when it is asked. Before, it kept the position in the file. Why: one atomic number can't also say which file. The cost: `thread_position` takes the thread's mutex, or the program's `Code` could go away meanwhile; after `threads_freeze` it takes none.
  - `CodePosition` is a copy, not a pointer. Why: the program may end meanwhile.
  - The emulator keeps a file in memory for each library too. Why: `addr2line` and the PC tool read the one that runs, not one built since.
- **2026-12-30, The position of a program's thread, as built (4.3.9.1).** What it says is in `doc/internals/platform.md` "thread_position".
  - `on_freeze` sets `paused` once it has noted the place. Why: the signal comes a little after `threads_freeze` returns, and until then the old place would be a wrong answer.
  - On the Nano an instruction outside the program's code counts as the call that led there. Why: just back from a call, a program is still in the gate for an instruction or two.
- **2026-12-28, The output of a kshell command is in the PSRAM on the Nano (5.12).** (Andre.) `platform/nano/linker.lf` says which variables go there, so kshell's code is the same on all platforms. Why: its 128 KB left the C6's link without the internal memory it needs, and speed doesn't matter for it. The log stays in the internal memory.
- **2026-12-25, The Nano's files are compiled as gnu17 (5.1.1).** IDF's headers use `asm`. The PC still checks the common code as C17.
- **2026-12-25, `console_write` masks its core's interrupts while it fills the serial port's buffer (5.1.1).** So two threads can't both use the same room.
- **2026-12-25, The test firmware and the OS share the start and the sources (5.1.1).** `nano_init` and `platform/nano/kernel.cmake`, so the tests run on what the OS runs.
- **2026-12-25, A crash on the Nano prints its program's hash (5.1.2).** So the PC tool never names functions from the wrong ELF file.
- **2026-12-25, The Nano prints return addresses one byte earlier, inside the call (5.1.2).** The board knows which addresses are returns; the PC tool looks them all up the same way.
- **2026-12-25, A crash test expects several texts (5.1.2).** `expects=` in `test/tests.txt`, separated by ` | `, with `silent for N s` to check that a halted board doesn't restart.
- **2026-12-25, The emulator frees an old framebuffer only when the screen driver starts again (6.3.1).** The module may still be drawing when the driver stops.
- **2026-12-25, The emulator blocks its signals before writing the lock file (6.3.1).** A screenshot asked for too early can't end it.
- **2026-12-25, After a crash with the window, only the kernel's threads are stopped (6.3.2).** SDL's and the graphics driver's go on, since they draw the last picture. `crash_screen_set_mode` stops them too, so that kshell will be alone.
- **2026-12-25, A signal takes the window's thread out of the kernel's code after a crash (6.3.2).** It may be waiting for a lock that the crash left taken. Never from inside SDL: if SDL itself fails, the program just ends.
- **2026-12-25, The thread that crashed waits for Ctrl-C (6.3.2).** So that it works even if the window's thread hangs.
- **2026-12-25, The window's place goes to the restarted program in a copy of the environment (6.3.2).** `setenv` isn't safe while other threads run.
- **2026-12-25, `screen_snapshot` still allocates each time (6.3.2).** Measured: about 7 ms of CPU per frame at the PC's low clock, 4 of them the snapshot; it fits 60 frames a second. Giving SDL its own pixel format didn't lower the total.
- **2026-12-25, `window.sh` stays in `make test-threads` (6.3.2).** A suppression leaves out the false report about libdbus's own locks.
- **2026-12-26, SIGURG stops a program on the PC (6.2.1).** SIGUSR1 asks for a screenshot and is blocked in every thread, and SIGUSR2 freezes them after a crash. `gdb` lets SIGURG pass without stopping.
- **2026-12-26, A program that crashed before its stop arrived ends as crashed (6.2.1).** So the reason isn't lost. One that was just returning ends as stopped.
- **2026-12-26, SIGTRAP is a fault too (6.2.1).** GCC's `__builtin_trap` gives it on ARM, and it would end the emulator.
- **2026-12-26, `code_owns_memory` refuses writing to what the loader makes read-only, such as tables of pointers (6.2.1).** The kernel would crash writing there.
- **2026-12-26, The signal that freezes the threads uses the fault stack and blocks SIGURG (6.2.1).** The program may have used all of its stack, and a late stop would take the thread out of the freeze.
- **2026-12-26, An access refused by the memory checks ends through a real memory fault, made on purpose (6.2.3).** So it is handled on the stack for faults, since the program's may be nearly full, and `gdb` stops there. Rejected: a trap, which `gdb` doesn't pass on when continuing on ARM.
- **2026-12-26, The memory checks leave an address in the first page to the processor (6.2.3).** So a null pointer is reported as in the ordinary build.
- **2026-12-26, When a program's stack runs out inside a function of the emulator that it had called, the crash names the program's function (6.2.3).** Found with `backtrace`, in the ordinary build too. The checks use the program's stack, so it often runs out in them.
- **2026-12-26, GCC doesn't check a variable used by its own name (6.2.3).** Only through pointers and indexes. Accepted: in a real program it is always the program's own.
- **2026-12-26, After a crash, `mem_info` on the Nano gives zeros if the other core was frozen holding the heap's lock (4.2.1, corrected in 4.2.9).** Waiting for it would never end; the core that held it itself can take it again. The lock is read through IDF's private `heap_private.h`. Why: the count of critical sections, used first, changes just after the lock is taken, and about 1 in 22 crashes on core 1 hung there.
- **2026-12-26, `mem_accessible` on the Nano refuses writing to the program's code and constants, and the cache's part of the internal memory (4.2.1).** IDF write-protects the first two in the PSRAM. `test/nano/accessible.c` tries every address it allows.
- **2026-12-26, The Nano counts processor time in 64 bits (4.2.1).** With FreeRTOS's default it starts again after 71 minutes.
- **2026-12-26, The PC's terminal is put back as soon as the emulator starts to stop (4.2.1).** A second Ctrl-C then ends it at once, with no chance to do it.
- **2026-12-26, `console_read` reads nothing in the background (4.2.1).** Linux would stop the emulator.
- **2026-12-26, The lists of threads change with a single store (4.2.1).** A crash may stop a thread in the middle of a change, and the list is then read without its lock.
- **2026-12-26, A paused program waits with `sigwait`, not `sigsuspend` (4.2.2).** No signal handler then runs inside another. With `sigsuspend`, ThreadSanitizer left all signals blocked in the program, and its next fault ended the test.
- **2026-12-26, The handler of SIGURG keeps `errno` (4.2.2).** The wait of a pause changes it, and the signal may interrupt code that is about to read it.
- **2026-12-26, `code_pause` waits with `nanosleep`, not `thread_sleep` (4.2.2).** `thread_sleep` would use up a wake that the caller waits for.
- **2026-12-26, BOOT counts on release, after 20 ms (4.2.9).** Why: the cable's chip pulls the pin for a moment when a program on the PC opens the port, and kshell opened. DTR alone, held longer, presses it from the PC.
- **2026-12-26, The PC tool's `kshell` turns DTR and RTS off in one step (4.2.9).** Why: Linux turns both on at the opening; one alone resets the board or presses BOOT.
- **2026-12-26, After a crash the counter of `time_now_us` no longer stops with the other core (4.2.9).** Why: kshell waits by looking at the time.
- **2026-12-26, On the Nano kshell runs on its own static stack of 16 KB after a crash, and `restart` is then `esp_restart_noos` (4.2.9).** Why: the thread's stack may have run out, and IDF's shutdown handlers may wait for a lock.
- **2026-12-26, If the window's own thread crashes, kshell runs in it and keeps the window working (4.2.8).** From `console_read`. Why: only that thread may use SDL.
- **2026-12-26, Tests with `keys=` are followed by a reset (4.2.9).** Why: kshell takes what arrives, and would take the name of the next test.
- **2026-12-27, Each user of the emulator's link has a file descriptor of a fixed pair (3.5.1.1).** When one leaves, a socket that isn't connected takes its place. Why: no lock can be taken, since it must work after a crash, and a thread that is late with a write then reaches neither the next user nor another file.
- **2026-12-27, A line of the log goes to whoever is at the link, bytes of `link_write` only to the one they were for (3.5.1.1).** If that one has just left, the line goes to the next user and the bytes are lost. Why: a packet belongs to one connection.
- **2026-12-27, The names of a crash's functions go through a pipe (3.5.1.1).** Linux writes them only into a file, and the link's user must get the whole report.
- **2026-12-27, Only the Linux user who started the emulator can connect to the link (3.5.1.1).** Why: whoever connects can do anything to that computer.
- **2026-12-27, After a crash, the emulator ends with the link's last user only if there was one and no terminal (3.5.1.1).** Why: a terminal's emulator in the background may come back.
- **2026-12-27, When the Nano's port overflows it is reset, and what it held is lost (3.5.2).** Why: without that it receives nothing more, seen after interrupts were masked for 50 ms; the PC link sends the packets again.
- **2026-12-27, The buffer of the Nano's console has no lock, only core 0's interrupts masked (3.5.2).** Why: a crash could find the lock taken. All that use it are on core 0.
- **2026-12-27, Programs on the Nano (5.1.3).**
  - Each running program has a second stack, only for the kernel's calls. (Andre.) Why: a program whose stack is nearly full can't crash the kernel, and with protection and several threads, one can't damage the stack that the kernel is using for another. The cost: 16 KB for each, and a gate that changes stacks. Rejected: one stack, with a check of the space left at the gate.
  - Without memory protection first; that is 5.1.4, right after. (Andre.) Why: programs run on the board sooner, and a trial that fails holds nothing up. The cost: the way into the kernel is written twice. Until then, a write to the kernel's variables goes unnoticed.
  - Smaller choices (Claude's picks, Andre agreed): our own loader, with no new library, since the programs need one kind of correction only; the emulator keeps one stack for now; IDF's rule that code can't run from the free memory goes, and our code keeps the kernel's code and constants protected; the board logs the position of a crash and the PC tool adds the function and line; the test programs are in `/rom` of the test build, and the daily build has none until there is a shell.
  - Found while building it (5.1.3.1):
    - FreeRTOS finds the save area of the coprocessors (floating point, hardware loops) from the same two fields of its struct as the limits of the stack. So each change of stack copies the head of that area too, and `code_run` takes the areas of all coprocessors first. Without it, a switch during a call would write over the stack.
    - The protection entries are IDF 6.1.1's own, 10-13 and 16-19: 15 is the registers'. With IDF's option off, the ends of the last pages of the kernel's code and constants (at most 128 KB) are no longer in the heap.
    - The kernel's stack of a program has the 2 KB of spare memory too, as every thread's.
    - The test programs use `float`, not `double`: the compiler's functions for `double` can't be linked into a program (they need another kind of correction). What the SDK does about it is for section 9.
  - Found while building the crashes (5.1.3.2):
    - The guard of the stack has one interrupt for both cores, so the core whose guard didn't fire returns at once. IDF keeps it waiting, since there every overflow is the end.
    - An interrupt that comes with fewer than 128 bytes of the stack left passes the end by itself, and the guard may fire inside it or after a change of thread. It is still the program's crash: the thread to blame is the one whose saved registers are below its program's stack.
    - A write to the lowest 16 bytes, which FreeRTOS checks at each change of thread, counts as an overflow of the program. Rejected: turning the check off, which the kernel's threads would lose too.
    - The gate checks `sp` as well: the guard's interrupt may still be on its way when the program calls.
    - An overflow by far more than the reserve of 1 KB stays a kernel crash: the processor has already written the registers to someone else's memory. 5.1.4.1 looks for a way to close it.
  - Found while building the stops and pauses (5.1.3.3):
    - A stop has a way out of its own in `gate.S`, beside that of a crash, so that `code_run` needs no flag to tell them apart.
    - A flag says that a pause suspended the thread: FreeRTOS also shows as suspended a thread that waits for ever, which must not be resumed.
    - A second thread that runs the same `Code` is a kernel crash. The rule was already in `doc/internals/platform.md`, and breaking it damaged the kernel's stack, far from the cause.
    - The common tests take large buffers from `mem_alloc`: as variables, 64 KB of them left the board without internal memory to start.
- **2026-12-27, Memory protection on the Nano (5.1.4).** (Claude's picks, Andre agreed.) First a trial in `bringup/`, with a report to Andre. A program can touch only its code, variables and stack; the kernel, other programs and the chip's registers are closed. If it works, it is on by default, with a build option to turn it off. If only a part works, Andre chooses after the report, starting from DECISIONS "Fallback for memory protection: only the kernel". No limit for its cost in time was set: the trial measures it.
- **2026-12-28, Memory protection after the trial (5.1.4.2).** (Claude's picks, Andre agreed.) The trial worked whole, so all of it is built, on by default, with our own table of vectors and the chip's module of permissions (PMS). The lock on the kernel's code and constants stays: it protects them from the kernel's own mistakes. Its price: programs can read them, and run that code without the kernel's rights. Rejected: no lock, which hides them from programs but lets a mistake of the kernel write over them.
  - Found while building it:
    - The kernel's stack for a program's calls stays apart from the thread's (5.1.3), and the registers of an interrupted program go there. FreeRTOS's struct has that stack while the program runs, so it changes only when the program starts and ends.
    - The program's areas are written each time it goes on (`return_to_user`), with no hook in FreeRTOS. Why: one place, which every way back passes.
    - The guard of the stack is off while a program runs. Why: its `sp` isn't in the stack that FreeRTOS knows, and its areas already stop it. An access between `sp` and the end of the stack is told as `stack overflow`.
    - The kernel's code in the internal memory is locked too, with 4 entries, since IDF's list, which did it, is gone. 8 entries are left for a program's further pieces of memory (7.8), not 12.
    - What only the loader fills in is with the code, so the program can't write it. A file whose variables aren't apart from its code is refused.
    - The leftover of the last page of the kernel's code needs its own rule without protection: IDF's list has a locked entry further on that covers it.
    - The kernel compares its table of interrupts with IDF's at the start. Why: another version of IDF could change its own.
- **2026-12-27, Spare memory below each stack (3.7.1.2).** (Andre.) On the Nano, 2 KB below every thread's stack belong to it and are never used in normal running. Why: after a stack overflow the crash code goes on using the same stack, and wrote about 1.1 KB over the heap, so kshell crashed too. 512 bytes weren't enough. A function with a frame larger than the spare can still do damage. Rejected: a stack of its own for the crash report (assembly, and the overflow and IDF's saved registers still land below), and kshell not walking the heap (hides the damage).
- **2026-12-28, More limits than the plan listed (7.27.1).** The plan asked to look for others: what `check` tells of one part, kshell's history, its lists of threads and programs, and what the link reads at once are in `platform_limits.h` too, being 1 KB or more and not tied to a packet's size. The packet reader is, so it stays.
- **2026-12-28, The budget of `make test-small` is 165 KB (7.27.2).** (260 since 2027-01-01: DECISIONS "The memory budget is half of a Pico 2".) The 150 measured, after 3.9, plus 10%, as DECISIONS "The kernel has a memory budget" says. The small stacks are what the Nano used times 1.5. Buffer sizes that came with 7.27.1 (`KSHELL_PROBLEMS_SIZE` to `KSHELL_PROGRAMS`) have small values that are Claude's picks.
- **2026-12-29, Several threads in one program (7.8.4.1).**
  - One function, `code_thread_create`, takes all that a further thread needs, in place of the plan's `code_prepare_thread` and a form of `thread_create` with a stack. Why: lack of memory, or of an area, is then an error of the start, and the caller has one thing to undo.
  - On the Nano, the program's stack in a further thread has nothing of the kernel in it: the kernel's functions and the program's calls use the thread's own stack, of 20 KB. Why: an area is a whole power of two, so the program's other threads could write over the kernel's part of a shared one. The cost: 4 KB more than the 16 for the calls.
  - The first thread stays as it was, with the kernel's stack in `Code`. The plan moved it to the thread. Why: every program has that one, so `process` and `code_memory` don't change.
  - The limits of the first thread's stack are in `GivenAreas`, which all threads of the program read, and are cleared when it leaves. Why: its memory may be freed while the others go on.
  - The memory of a stack stays until its thread ends, not only until `code_run` returns. Why: a call of another thread may still use an address there, which 7.8.4.2 has to wait for.
  - On the PC, the stacks are a fixed list of 64 in `Code`, read without a lock. Why: `make test-memory` asks at each access, also when a signal has interrupted the program.
- **2026-12-30, A function that interrupts a program, on the Nano (7.8.5.4.2).** How it works is in `doc/internals/nano.md` "Interrupting a program".
  - A hardware loop outside the program's code is dropped on the way back. Why: the frame is in the program's memory, and the processor would follow the loop in the kernel too.
  - `given_inside`: a function that called `code_set_interrupt` may still return, though it no longer counts as running. Why: it works so on the PC, and a program that takes its function back from inside it is a normal case.
  - While paused, a request waits for `code_resume`. Why: many requests in a pause are then one, as on the PC.
- **2026-12-30, A function that interrupts a program, on the PC (7.8.5.4.1).** What it does is in `doc/internals/platform.md` "code_interrupt".
  - The state is cleared at the end of `code_run`, not before the next one. Why: asking between two programs must be false too.
  - One signal for each open request, not for each call. Why: Linux queues real-time signals, and has a limit.
  - "Stack overflow" is told by `SI_KERNEL` and a stack pointer with less room than `_SC_MINSIGSTKSZ`. Why: what Linux puts there for a signal may be more than a page, which the plan had.
  - The handler obeys a pause by itself. Why: the pause's signal may come after its own, and the function would begin in the pause.
- **2026-12-31, On the Nano, looking at the threads doesn't suspend the scheduler (14.8.2).** `threads_list` and `thread_info` count as lookers instead, and no thread is freed while there are any. Why: core 1's video interrupt could wake a thread meanwhile, and FreeRTOS would put it in a list of core 1 that nobody looks at, so it never ran again.
