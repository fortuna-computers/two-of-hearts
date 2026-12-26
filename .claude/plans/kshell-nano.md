# 4.2i Kshell on the Nano, over the cable

**Goal:** kshell works on the board through the Type-C cable: opened by BOOT, and after a crash. No screen or keyboard (their drivers are 5.5 and 5.7). After 4.2h.

**Decisions:** DECISIONS "Kshell: how it is built (4.2)", "The kshell button is in the platform interface".

Only the Type-C cable is needed, except for pressing BOOT, which is left for Andre.

## Work
- **BOOT** (`platform/nano/button.c`): GPIO 35, low when pressed, with its pull-up. An interrupt on the falling edge calls `kshell_ask()`; bounces do no harm, since asking twice is as once. `nano_init` sets it up. Leave a comment: the Ethernet driver takes this pin (5.10) and must turn it off and on again.
- **Typing**: `python scripts/nano.py kshell` and `make nano-kshell`: opens the port, sends the PC's keys raw, shows what arrives, and leaves with Ctrl-]. Without a reset of the board, unlike `log`: open the port with DTR and RTS off (pyserial: set both before `open()`), and check that the board really didn't restart. It must also see a `CRASH` that comes meanwhile, with the names of the functions, as `log` does.
- **Asking from the PC**: until the PC link exists there is no way to open it without BOOT. Provisional: while closed, kshell's thread also looks at `console_read` every 100 ms, and Ctrl-\ (byte 28) opens it, only on the board. In OPEN_QUESTIONS; settled with 3.3.
- **After a crash**: `platform_halt` calls `kshell_crashed()` after the registers, instead of the endless loop, which stays for when it returns. Nobody may be at the other end, and the test runner expects silence: so it stays silent until a byte arrives, and only then shows the title and what `check` finds. The report itself ends with a line that says so: `press a key for kshell`.
- **The stack after a crash**: find out on which one the handler runs. If it is the thread's own, which may have run out, move to a static one of 16 KB (internal memory) before `kshell_crashed`.
- With interrupts masked, `time_now_us` must go on (`esp_timer_get_time` reads the counter): check. The thread that sends bytes waits for the FIFO, so no change.
- `restart`: `esp_restart` after a crash may hang on its locks; if so, reset through the RTC watchdog.

## Tests
- All `test/kshell/*.c` in `test/nano/tests.txt`, if not there yet.
- `scripts/nano.py`: the mark `expects=` may be followed by `keys=TEXT => ANSWER | ...`, sent after the silence. With it: after `crash:write` and `crash:stack`, `log` has the reason, `tasks` has the thread, `ram 0` is refused, `restart` brings `READY` back. The description of the marks in `tests.txt` too.
- `test/nano/kshell.c`: `kshell_ask()` from an interrupt opens it; typed text through the PC is answered.
- `make nano-test` with the new ones, `crash` and `thread`; `make nano-flash`, then `make nano-kshell`: `show` (no drivers yet), `tasks`, `heap`, `log`, and copy the output to Andre.
- `make test`.

## Documentation
`doc/internals/nano.md`: BOOT, `make nano-kshell`, after a crash. `doc/user/kshell.md`: opening it on the board.

## Open
- Pressing BOOT: Andre, by hand. Add it to `STATUS.md`.
- With the serial driver (5.3) running, its interrupt takes the bytes: 3.3 decides how they reach `console_read`. Whichever of 5.3 and this comes second makes `console_read` work with both; the simplest is that the driver isn't in the list until 3.3.
