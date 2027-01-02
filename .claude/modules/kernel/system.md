# system

The small devices, in one module: `/dev/clock`, `/dev/power`, `/dev/random`, `/dev/null`, `/dev/log`. And the log itself (`kernel/log.c`), which `/dev/log` shows. Tasks 7.9.1 (the log's thread), 7.9.2 (the first four devices), 7.9.3 (`/dev/log`, reading), 7.9.4 (programs use all five).

## Code map

| File | What it has |
|---|---|
| `kernel/log.h`, `log.c` | The log: lines in memory, and the thread that sends them to the console |
| `test/kernel/log.c`, `test/pc/log.sh`, `test/nano/log-speed.c` | Its tests: the lines, their order and those lost; how long a call takes |
| `kernel/system.c` | `/dev/clock`, `power`, `random`, `null` and `log`, the time that the kernel counts, the time zone from `/settings/system`, and the part `system` |
| `kernel/clock.h`, `clock.c` | The date and time, and the time zone, for whoever keeps files |
| `kernel/stop.c` | `kernel_stop`, `kernel_restart` and `kernel_power_off` |
| `test/kernel/system-devices.c`, `test/pc/power.c`, `test/pc/off.c`, `test/nano/power.c` | The tests of the four devices; the restarts and the off through `/dev/power` |
| `platform/*/system.c`, `kshell/alone.c` | `platform_power_off`, and the message on the Nano |
| `test/kernel/system-time-zone.c` | The time zone, up to the dates on a card |
| `test/kernel/system-log.c` | Reading and writing `/dev/log`, from the kernel |
| `test/kernel/system-programs.c`, `test/programs/devices.c`, `restart.c` | A program uses the five devices; it restarts the computer |

## Decisions

- **2026-12-28, Logging only writes to memory; a thread sends the lines to the cable (7.9.1).** (Andre: logs should have the least possible impact on performance; the thread is Claude's proposal.) Why: on the Nano `log_info` wrote to the cable by itself, with the log's lock. The port holds 128 bytes, so a thread that logs more kept the processor busy until the last bytes fit, and the others that log waited for it. Measured (2026-12-28), a line of 80 characters in a burst of 100: 251 µs on average before, 24 µs with the thread, 30 at most; alone, 30 µs before and 27 after. The cost: in a freeze without a crash the last lines may never leave; if lines come faster than the cable takes them, the oldest are skipped there, with a note. A crash, a stop and a restart send what is waiting first. Rejected: each line on the cable before `log_info` returns.
- **2026-12-28, In a crash, the line that was leaving goes out again, whole (7.9.1).** (Claude's pick.) On a new line, so it may come twice. Why: nobody can tell how much of it had left. Lines missed while kshell was open are sent too, before the report.
- **2026-12-28, The kernel puts the program's name on what it writes to `/dev/log` (7.9.4).** (Andre.) From the thread that writes, since a module's `write` runs in it. Why: every line has the right name, also from `echo hi > /dev/log`, for one lookup without a search. The cost: `system` asks `process` whose thread it is. Rejected: the program writes its own name, and one that forgets leaves lines without an owner.
- **2026-12-28, `/dev/clock` gives the time as text and as a number (7.9.2).** (Andre.) `time`, as the dates of files, and `time_us`, microseconds since 1970, both in UTC; either can be set. Why: the text is readable and set by hand, the number is ready for calculations and POSIX. The cost: two keys for one thing, so a flush that sets both is refused.
- **2026-12-28, The time zone is only in `/settings/system` (7.10).** (Andre.) Why: one place, kept through a restart like every other setting. The cost: UTC until 7.10, which then calls `clock_set_zone`. (Since later the same day `system` itself waits for changes of that key and sets the zone: DECISIONS "A direct change in `/settings/system` counts at the next start".) Rejected: a key of `/dev/clock`, which would need a memory of its own.
- **2026-12-28, The small choices (7.9).** (Claude's picks, Andre agreed.)
  - The log's thread sleeps while the port is busy, through a new platform call, `console_send`.
  - `trusted`, a key of `/dev/clock` that only tells: false after a power cut, until the time is set.
  - The clock chip is read only when it appears, and the kernel counts from there. Why: dating a file must be fast, and takes no lock of a driver. Without a chip the time starts at 2026-01-01.
  - Files changed while the time isn't trusted get what the clock says, the year 2000 after a power cut.
  - `/dev/power` accepts only `restart`, with or without a newline. The write returns, then the computer restarts, by another thread. Why: the restart waits for the programs to end, and the one that asked is one of them. Of two restarts at once, only the first counts.
  - `/dev/random` gives any amount, from the platform's `random_bytes`, and can't be written.
  - `/dev/log` gives the lines still in memory, then the new ones, always whole. The position counts bytes, not lines as in the first design. Why: the memory is found by byte, so nothing is searched.
  - The log's thread wakes the readers of `/dev/log`, not whoever logs. Why: they don't slow logging down.
  - Each line of a text written to `/dev/log` is a line of the log, also without a newline at the end; empty ones are ignored.
- **2026-12-28, The small choices of writing to `/dev/log` (7.9.4).** (Claude's picks, Andre agreed.)
  - What no program writes, such as from the PC over the link, gets the name of the kernel's thread that writes. Rejected: always `kernel`, which hides who it was.
  - The kernel never adds `ERROR:` to a program's line; the program writes it in the text. Why: a stream carries only text.
  - A zero in the text becomes `?`, as other control characters. Why: in the call `log` it ended the text, and the rest was lost without notice.
  - A long text goes in pieces of about 4 KB, always whole lines. Why: a program that is stopped doesn't have to finish it. The cost: lines of others may come in between.
  - The test programs keep `LOG`, which opens `/dev/log` the first time and keeps it open.
  - The trial is one test program that uses all five devices, on both platforms; the restart is a separate test, since it ends the run.
- **2026-12-29, The small choices of the first four devices (7.9.2).** (Claude's picks.)
  - The value `time` of the part `system` is the time as it was last set or read from the chip, not the time now. Why: a part only shows what is in memory. Rejected: a function for a value, which changes `part.h`.
  - Setting `time` also tells who subscribed to `time_us` and `trusted`, and the reverse. Why: the resolver only knows of the key that was set.
  - A chip with a time before 1970 or after 9999 is ignored, with an error in the log. Why: `/dev/clock` couldn't show or set such a time.
  - A lock, not an atomic, covers the time. Why: on the Nano 64 bits have no atomic without a call to a library. Nothing else is done under it, since files ask for the time with their locks held.
- **2026-12-29, The small choices of reading `/dev/log` (7.9.3).** (Claude's picks.)
  - The log knows no resolver: it calls one listener, which `system` sets while somebody has `/dev/log` open. Why: the log starts before everything, and without readers it costs nothing.
  - With the console off and no listener, a new line doesn't wake the log's thread, so setting a listener wakes it once.
  - A crash writes its line in the buffer of the line being logged. Why: 258 bytes less, and `make test-small` was over its budget. The other threads are frozen by then, and the one that crashed never goes back.
  - `log-speed` measures with and without a reader, against the same limits, and has the mark `fresh`, since it starts the modules.
- **2026-12-29, The small choices of programs that use the devices (7.9.4).** (Claude's picks.)
  - The tests that start programs which log start all the modules, in place of a list of their own. Why: those programs need `/dev/log`, and `system` has no header.
  - `log_text` of the test programs waits for its turn without a limit. Why: a long text of another program keeps the turn.
  - `thread_own_name` is the Nano's `running_thread_name`, now for the whole kernel. Why: two functions for one thing.
  - In the kernel's stack a write to `/dev/log` takes 2,920 bytes on the Nano, less than the deepest call known (`process.md`, "Small choices of the handles").
- **2026-12-30, `system` subscribes to the time zone in the start, and its thread only waits (7.10.3).** (Claude.) Why: the zone is read once at the start, after the subscription, so no change is lost and a bad one is logged once. Rejected: the thread subscribes, as in the plan, which reads it twice.
- **2027-01-01, Turning off shows a message (7.31).** (Andre chose the message; the rest Claude's picks, Andre agreed.) `off` in `/dev/power` ends the programs and saves the settings and the cards, as a restart. Then the Nano, which can't cut its own power, shows "You can turn off the power now." and nothing runs any more; the reset button or the power starts it again. Rejected: a dark monitor and deep sleep (Claude's proposal), as a PC does.
  - The Nano freezes everything with its drivers running, and shows the message with the calls for a crash, as `format` does. Why: the video goes on by itself, without the threads and drivers; after its driver has stopped nothing can be shown.
  - No key starts it again. Why: the keyboard is frozen too.
  - The emulator ends, as with Ctrl-C, without a message. Why: it has no power to cut.
  - Kshell's `off` doesn't ask, as `restart`. The PC tool has no command for it.
  - Of a stop, a restart and an off at once, only the first counts; a stop after an off waits for it and then only stops the drivers (Claude). Why: nothing may be stopped twice.
  - In the emulator the first Ctrl-C after an off does nothing, and the second one ends it at once (Claude). Why: one that came just after the off counted as the second, and killed it with status 130.
  - `message_shown_for_test` (before, `crash_shown_for_test`) is called after this message too (Claude). Why: nothing else can look at the screen then.
  - A new function of the platform, `platform_power_off`. Why: what comes after the saving is all that differs.
- **2027-01-02, `/dev/memory` says how much memory there is and how much is free (8.4).** (Andre.) A database that can't be changed, with the PSRAM, where programs live, and the internal memory, which the kernel and the drivers use. Not built yet. Why: `free` and `htop` need it, and no program can ask today; the internal memory shows when the radio is running short (5.12). Rejected: only the PSRAM (Claude's pick); nothing in the kernel. Its keys, in bytes (Claude's pick, Andre agreed): `total` and `free`, of the memory of programs, and `internal/total` and `internal/free`, which the emulator doesn't have. Task 7.38.
- **2027-01-02, The small choices of `/dev/memory` (7.38).** (Claude's picks; Andre agreed to the first two.)
  - `statvfs` of `/tmp`, so `df /tmp`, and `sysconf` of `_SC_PHYS_PAGES` and `_SC_AVPHYS_PAGES` read it. Why: until then they could only say "not known".
  - Nobody is told of changes. Why: the free memory changes all the time; who shows it looks again, as `htop` each second.
  - The platform gets `mem_internal_free_size`, as `mem_free_size` (from planning, not discussed). Why: `mem_info` goes through the whole heap on the Nano, too slow for something read each second.
