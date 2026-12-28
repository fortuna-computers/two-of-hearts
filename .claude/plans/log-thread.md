# The log's own thread (7.9a)

Goal: `log_info` and `log_error` only format a line and copy it to memory. A low-priority thread sends the lines to the console.

Decisions: `modules/kernel/system.md`, "Logging only writes to memory" and "The small choices".

## Now

- `log_line` (`kernel/log.c`) calls `console_write` with `log_lock` held. On the Nano that is a loop until the port has room (`platform/nano/console.c`). `log_write_packet` holds the same lock during `link_write`, up to several ms.
- `log_set_console(false)` keeps the lines in memory only, and `write_missed` later sends them, with "(N older lines were lost)". The thread does the same work all the time, so this becomes one mechanism.

## Steps

1. **Measure first.** `test/nano/log-speed.c`: with `time_now_us`, one line of 80 characters after 100 ms of silence, and a burst of 100 of them; the average and the slowest call, printed. No limits yet. Run it on the Nano with the old code and keep the numbers.
2. **`console_send`**, in `kernel/platform.h`: as `console_write`, but the thread sleeps while the port is busy. One thread at a time. On the Nano it is today's body of `link_write`, which then calls it; in the emulator it is `console_write`.
3. **Two locks in `log.c`:** `log_lock` for the memory only, a few µs; `cable_lock` for whoever writes on the console. Order: `cable_lock` first, then `log_lock`. Never `console_*` or `link_write` with `log_lock`.
4. **The thread**, `log`, `PRIORITY_LOW`, made by a new `log_start()`: `kernel_main` and the test build's `main.c` call it, right after `pc_link_init`. Before it, and in programs that never call it (`test/kernel/log.c` as a program of its own), `log_line` sends directly, as today.
   - It takes `cable_lock`, copies one whole line under `log_lock`, sends it, lets go. So a packet of the PC link waits for one line at most.
   - It keeps `sent`, the byte up to which the console has all. If the memory no longer has that byte, it goes to the oldest whole line and writes `(N older lines were lost)`, as `write_missed` does.
   - `written` and `sent` become `uint64_t`: with 32 bits they wrap on the Nano.
   - `log_line` wakes it only if it is asleep with nothing to send (a flag under `log_lock`), so a burst costs one wake.
5. **`log_set_console(false)`** waits for `cable_lock`, so that when it returns no line is leaving. `true` sends the empty line and lets the thread go on from `sent`.
6. **`log_drain()`**, new: sends all that waits, in the thread that calls it. `kernel_stop` and `kernel_restart` call it last, after their final line. `log_write_text` drains before it writes, so that a test's text stays in order with the lines.
7. **A crash:** `log_crash` takes no lock. It first sends the waiting lines with `console_write`, beginning on a new line if one was half sent, then the crash line. It must not trust `sent` and `written` to be consistent: go through at most `RING_SIZE` bytes.
8. Measure again. If a call still takes long, find out where before finishing, and report it.

Look for what assumed that a line is on the console when `log_info` returns: `exit` in tests, `test/pc/end.c`, the ends in `platform/pc/main.c`, `test/nano/crash.c`. The lines that IDF writes by itself don't pass through here and stay as they are.

## Tests

- `test/kernel/log.c`, with the thread too: order and no lost line with four threads (as now); more lines than the memory while the console is off; a burst larger than the memory, with the note and its right number.
- `log_write_text` after 100 lines comes after them. `log_drain` with nothing to send returns.
- Packets with `log_write_packet` during a burst: none inside a line, none broken (`test/nano/console.c`, `test/pc/pc-link.py`).
- A crash right after 100 lines: all on the console before `CRASH:`, on both. Also a crash of a thread that holds `log_lock`, and `cable_lock`.
- A restart and a stop right after 100 lines: all there.
- `test/nano/log-speed.c` gets limits: a call in the burst never waits for the cable. Take them from what was measured, with room.

`make test-all`.

## Documents

`doc/internals/kernel-log.md` (the thread, `log_start`, `log_drain`, when a line reaches the cable, the measured times), `platform.md` (`console_send`), `nano.md` if it describes the port. The Code map of `modules/kernel/system.md`; the measured times also in its decision, in place of the calculated ones.

## Open

- A freeze that isn't a crash loses the waiting lines on the cable. Nothing is done about it.
