# 4.2h Kshell after a crash, and when a command is stuck

**Goal:** after a kernel crash kshell opens by itself, on the terminal and the screen, with keys from the terminal; and a stuck command offers the same. On the emulator (the Nano is 4.2i). After 4.2e, 4.2f and 4.2g.

**Decisions:** DECISIONS "Kshell: how it is built (4.2)", "After a crash, kshell doesn't read the card", "How kshell reaches things".

## Interface
- `kernel/kernel.h`: `void kshell_crashed(void);` The platform calls it in `platform_halt`, after the report, with the other threads frozen. It returns only for `restart` not being possible, or if it crashes itself; then the platform halts.
- `kernel/devices/screen.h`, the crash call changes (settles the entry "The screen's crash call" of OPEN_QUESTIONS; remove it):

```c
/* Optional. After a kernel crash: starts the video again from zero, without interrupts, locks or
 * memory allocation. mode->width 0: the mode it had, filled in on return. The first count colors
 * of the palette are set, the others are black. The framebuffer goes in memory, or stays where
 * it is if memory is NULL (ERROR_NO_MEMORY if it is too small). ERROR_GONE: no mode was set. */
Error (*crash_screen_set_mode)(ScreenMode *mode, const Color *palette, unsigned count,
                               void *memory, size_t size, Framebuffer *out);
```

## Behavior
- `kshell/crash.c`: calls `parts_crashed()`, finds the screen's driver by going through the parts (a driver of type `DEVICE_SCREEN` with the call), takes the framebuffer in the present mode, whatever its size, and starts the same loop as always, in this thread: no second thread for the commands, no `thread_sleep` (wait with `time_now_us`), no borrowing.
- First it shows on both places: the crash's reason (red), the thread, and what `check` finds. The list of functions is only on the terminal, where the platform has just printed it. `log_crash` keeps the reason in memory: take it from there.
- Commands not marked `after_crash` say `not after a crash`. `exit` too. `restart` calls `platform_restart()` directly, since `kernel_restart` would wait for frozen threads.
- **`log_read` without its lock** after a crash. It may find the last line half written.
- If kshell was open when the kernel crashed, everything starts from zero: line, output, `less`. The history stays.
- A second crash, inside kshell: `kernel_crash` already goes to `platform_halt`; that now prints `kshell crashed too` and halts.
- **On the emulator**: only if standard input is a terminal, in the foreground. Otherwise it ends with status 134 as now, so tests and scripts don't change. With the window too: the terminal takes the keys, the window shows the picture (`window_crashed` before kshell, and closing the window or Ctrl-C ends it, with 134). The signals are blocked in every thread and `platform_halt` may be running in a signal's handler: check for SIGINT and SIGTERM with `sigtimedwait` inside `console_read`, or unblock them. The terminal must be as before at the end.
- The stack: a fault is handled on 64 KB (`FAULT_STACK_SIZE`), but `kernel_crash` called by a thread runs on that thread's own. Kshell must fit in 8 KB: measure it with the 0xa5 of 4.2a in a test.
- **Stuck**: if a command takes over 5 s, kshell says so and asks: `w` waits 5 s more, `c` switches to the crashed way, which is simply `kernel_crash("kshell: NAME was stuck")`. A command that ends meanwhile withdraws the question. Opening can get stuck too (`devices_borrow` waits for the thread "drivers"; `programs_pause`): do it in the second thread, with the same question, on the terminal.
- `restart` when alive waits for the programs and drivers, so the same question covers it.

## Tests
- `test/pc/kshell-crash.py`, or a `.c` with `posix_openpt`, whichever is shorter (Python only with its standard library), run by a script in `crashes.sh`: for a crash by call, a memory fault, an overflow of the stack, one inside the log and one with `parts_lock` held: kshell opens, `check`, `log` (has the reason), `show`, `tasks`, `heap`, `ps`, `ram` work; `do`, `exit` are refused; Ctrl-C ends with 134; `restart` starts again.
- A list damaged on purpose (a pointer to 0x8, and one to itself): `show` says so and goes on.
- With the window (`dummy` display): the snapshot has the reason in it. With no mode ever set: only the terminal.
- Without a terminal: status 134 within a second, as before.
- Stuck: a fake action that never ends: the question after 5 s, `w`, `c`; one that ends after 7 s. A lock held forever by another thread, then `show`.
- `test/pc/screen.c` and `window.c`: the new form of the crash call.
- Take a screenshot of the crash and show it to Andre.
- `make test`, `make test-threads`.

## Documentation
`doc/user/kshell.md`: after a crash, stuck commands. `emulator.md` "Crashes" and "Screen". `drivers.md`: the crash call. `platform.md`: `platform_halt`.

## Open
- In a mode too small to read, such as a future game's: finding memory for the GUI's mode after a crash. Provisional: it stays in the small mode (OPEN_QUESTIONS).
