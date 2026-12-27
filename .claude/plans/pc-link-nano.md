# `pc-link` on the Nano (3.5b)

Goal: the same link over the cable, without the driver `uart`. After 3.5a2 and 3.6a2, whose tool is what tries it.

Decisions: `modules/kernel/pc-link.md`; DECISIONS "The cable is in one of two states".

## Start with a short trial

The packets have never been on the cable. Steps 1 and 2 first, then flash, run `show` and a loop of 1,000 requests, and look at `damaged` and `resent`. If more than a few are damaged, stop and tell Andre before going on.

## Receiving

The port keeps 128 bytes, 0.4 ms at 3 Mbit/s, and a thread can't look that often. So an interrupt moves them to a buffer. New file `platform/nano/console.c`, with `console_write` and `console_read` moved from `system.c`:
- `esp_intr_alloc` on UART0 in `nano_init`; `RXFIFO_FULL` at 64 bytes and `RXFIFO_TOUT` after 10 bytes' time; a ring of 4 KB in internal memory. Full: the new bytes are dropped (the packets are sent again). Not tried yet: `.claude/plans/nano-serial.md` has what was read in IDF about these registers.
- `console_read` gives what the ring has, then what is still in the port. In a crash interrupts are off, and the same function works: no lock, only the current core's interrupts masked for the moment of the copy.
- `console_receive_off()` and `console_receive_on()` in `nano.h`, for the driver `uart` (5.3), which needs the interrupt for itself.
- `link_read` and `link_write` call `console_read` and `console_write`.

## The rest

- `pc_link_start` also on the Nano. `KSHELL_OPENS_FROM_CABLE` goes away: `pc-link` notices Ctrl-\. The button BOOT opens kshell without it.
- `test/nano/runner.c` reads the port itself (`read_line`): it must use `console_read` until 3.7a2 removes it.
- `Nano` in `scripts/pc_link/computer.py`: opens the port without a reset (`QuietSerial` in `scripts/nano.py`, moved here), and can reset the board. It needs `pyserial`, loaded only here, with a clear message without it.
- `scripts/pc-link.py --nano [--port PORT]`, for all commands, and `reset`, which pulls the reset line. `functions.py` gets `Functions` from `nano.py`, which imports it from there.
- `Crashed` on the Nano: the report ends with `press a key for kshell`. A hello after a crash would open kshell: when the board doesn't answer the hello in 1 s, look for kshell's text, and say "the board has crashed; make nano-kshell shows why".

## Steps

1. `console.c`; the runner; `make nano-test TESTS="log system crash kshell"`.
2. `pc-link` on the Nano, `computer.py`, `--nano`. The trial above.
3. The measures below.
4. Documents: `nano.md` (the link; "Kshell": who notices Ctrl-\, 4 KB in place of 128 bytes), `platform.md`, `doc/user/pc-link.md` (`--nano`), `pc-tool.md` (`Nano`). The Code maps of `platform.md` and `pc-link.md`. In `.claude/plans/nano-serial.md` nothing is left to change unless something above came out different.

## Tests

`test/pc/pc-link.py` gets the option `--nano`, which leaves out what needs an emulator (killing it, two of them). By hand until 3.7a2, since the board has the OS and not the tests: `make nano-flash`, then the script. Also `make nano-test` for the names of step 1, and `make test`.

To measure, and write in `modules/kernel/pc-link.md`:
- the time of a request (one after the other), and of 1,000 with 32 open;
- `damaged`, `resent` and `missed` after 5 minutes of requests with log lines among them; the same with 24 busy loops on the PC (OPEN_QUESTIONS "The times of the PC link": settle it, or say what is missing);
- the free internal memory before and after.

## Left open

- When the driver `uart` runs (5.3) the link has no bytes, until `serial` (3.3) gives them to it.
