# The Nano's serial driver (5.3)

Goal: the Type-C port (UART0) as a `SerialDriver`, with its crash calls, in the OS's list of drivers. The log keeps working before, during and after it. Nobody uses the driver yet: the module above is 3.3.

The driver is named `uart` (Andre, 2026-12-27): `serial` is the module of `/dev/serial` (7.22). The device type, its header and its calls stay `serial`.

Decisions: `modules/kernel/drivers.md` "The Nano's serial driver (5.3)"; DECISIONS "The serial driver's calls". The interface is `kernel/devices/serial.h`, described in `doc/internals/drivers.md`.

Nothing here needs hands on the board, only the Type-C cable. Read in IDF 6.1.1 and not tried: everything that cites IDF's `uart_ll.h` or `uart.c` below.

## What the code needs

`platform/nano/uart.c`, on `hal/uart_ll.h` and `esp_intr_alloc` (component `esp_hw_support`, already in `kernel.cmake`). Shared through `nano.h`: `extern SerialDriver uart_driver;`, `bool uart_hold(void)`, `void uart_release(void)`.

- **Constants**: speeds 9600 to 5000000; at start 3000000, 8 bits, no parity, 1 stop bit. Clock `UART_SCLK_XTAL` (40 MHz), the one the console already has. FIFO of 128 bytes each way. Receive threshold 64, receive timeout 10 bytes' time (`uart_ll_set_rx_tout` counts in bits), send threshold 32.
- **One core.** The interrupt, the thread "drivers" and all kernel threads are on core 0, so masking that core's interrupts (`portSET_INTERRUPT_MASK_FROM_ISR`, as `console_write` does) protects the driver's variables and the register `int_ena`, which is changed by read-modify-write. No `IrqLock`: a crash on core 1 could find it held by the stopped core 0.
- **Configure** (one function, for `start` and the crash calls): `uart_ll_reset_register`, bus clock, `uart_ll_set_sclk`, `uart_ll_sclk_enable`, speed, format, thresholds, both FIFOs reset, all interrupts off and cleared. The pins stay as IDF's start left them. Those calls want `PERIPH_RCC_ATOMIC()`, which takes a spinlock: use it in `start` and `set`; in the crash calls, declare `int __DECLARE_RCC_ATOMIC_ENV __attribute__((unused));` instead (see `esp_private/periph_ctrl.h`).
- **start**: wait until the log's bytes have left (at most 500 ms; then go on, since a restart is also the cure for a stuck port); configure with the initial settings, interrupts masked; allocate the interrupt with `ESP_INTR_FLAG_INTRDISABLED`; `device_add` with the name "Type-C"; only then `esp_intr_enable`. A module may send inside `added_event`: that only sets a bit in `int_ena`, and no event comes before `device_add` returns. On a failure, free what was made: the port still works for the log.
- **stop**: `esp_intr_free`, all of `int_ena` off, forget the piece (no `sent_event`), `device_remove`. The port stays on, with its settings, for the log.
- **The console's own interrupt** (3.5b, `platform/nano/console.c`), if it is there by then: `start` turns it off first with `console_receive_off()`, and `stop`, or a `start` that fails, turns it on again last.
- **set**: check the ranges (`ERROR_NOT_SUPPORTED`; an invalid `parity` value is `ERROR_BAD_REQUEST`); `ERROR_BAD_REQUEST` with a piece in progress; wait until `uart_ll_is_tx_idle`, sleeping 1 ms at a time, at most 500 ms, then `ERROR_NO_ANSWER`. The last check for idle and the change happen with interrupts masked, or a log line could get in between. No reset of the port here. Remember the settings for the crash calls.
- **send**: `ERROR_BAD_REQUEST` for size 0 or with a piece in progress; else keep pointer and size and turn on `TXFIFO_EMPTY`.
- **Interrupt**, repeated until no status bit that is on remains:
  - Receive (`RXFIFO_FULL`, `RXFIFO_TOUT`): read all that is there into a static 128-byte buffer, clear the bits, `serial_received_event`.
  - `RXFIFO_OVF`: hand over what the FIFO has, reset it (IDF resets it too, its `uart.c` at `UART_INTR_RXFIFO_OVF`), clear, `serial_lost_event(d, 1)`. (Seen in 3.5b: without the reset the port receives nothing more, for good.) If the lost-bytes test shows that the FIFO's content is wrong after an overflow, throw it away and report its size plus 1; say so in the commit.
  - `TXFIFO_EMPTY`: fill the FIFO. When the last byte is in, turn it off, clear `TX_DONE` and turn that on. The clearing comes before the last bytes are written, or a short piece could finish unseen.
  - `TX_DONE`: clear it first, then look at the FIFO. Not empty (the log's bytes had just ended, or came after): wait for the next `TX_DONE`. Empty: turn it off, forget the piece, then `serial_sent_event`.
- **The log in the middle of a piece.** `console_write` calls `uart_hold()` at its start and `uart_release()` at its end. `uart_hold` counts, stops the interrupt from filling the FIFO (`TXFIFO_EMPTY` off) and returns whether a piece is in progress; the last `uart_release` turns it on again if there are bytes left. Both only mask interrupts, and do nothing harmful before `start`.
- **platform_halt** calls `uart_hold()` first and never releases it. If it returns true, print a newline: part of the piece may have followed the `CRASH` line, and `nano.py` looks for `thread` at the start of a line.
- **Crash calls**: the first one configures the port again with the remembered settings, after waiting for the bytes already in the FIFO (the crash's text), and with all of `int_ena` off. Send: fill as there is room, then wait for idle. The time limit is without progress: the time of 128 bytes at the present speed plus 100 ms, by `time_now_us`; then `ERROR_NO_ANSWER`. Receive: what the FIFO has, up to `size`.

## Steps

1. `uart.c` with configure, start, stop, describe, set, send and the interrupt; `uart_hold` and `uart_release` in `console_write` and `platform_halt`.
2. `test/nano/uart.c`, as below, until it passes.
3. The crash calls and their test.
4. `&uart_driver.common` in `platform/nano/drivers.c`. `make nano-flash` and `make nano-log`: the log shows the driver starting and stays whole.
5. The comment of `serial_lost_event` in `kernel/devices/serial.h`: "at least this many bytes".
6. Documents: `doc/internals/drivers.md` (`serial_lost_event`: at least; `serial_send`: size 0), `doc/internals/nano.md` (no longer "no drivers"; a section "Serial port": speeds, start settings, the log shares the cable and follows its speed, its text may land inside a piece, damaged bytes are handed over, lost bytes are reported as 1), the Code map of `modules/kernel/platform.md`.

## Tests

On the board, `make nano-test TESTS="uart log system crash"`; the full battery is `/test`'s. `make test` too, for the header's comment.

`test/nano/uart.c`, marked `fresh`, starts the drivers with a list of its own (only `uart_driver`) and a module that copies what arrives into a big buffer and counts events. `uart_ll_set_loop_back` joins the output to the input inside the chip; it is a bit of `conf0`, so set it again after each restart. While it is on, take GPIO 37 from the port (`esp_rom_gpio_connect_out_signal` with `SIG_GPIO_OUT_IDX`, level high), so that the PC doesn't get the data, and give it back before printing. Keep the results in variables and `CHECK` them only then: `CHECK` prints through the same port.

- Describe: 9600 to 5000000, not fixed, 3000000 8N1.
- Pieces of 1, 127, 128, 129 and 100,000 bytes of a numbered pattern: all arrive equal, one `sent_event` each, none lost. The 100,000 take 330 to 400 ms, which shows both directions at full speed.
- The next piece sent as soon as the last one's event wakes the thread, 1,000 times.
- A second `send` during a piece, `set` during a piece, size 0: `ERROR_BAD_REQUEST`.
- `set`: 9600, 115200 and 5000000; 7 bits with even parity, odd parity, 2 stop bits; each followed by a piece that arrives. Speeds 9599 and 5000001, 4 and 9 bits, 3 stop bits: `ERROR_NOT_SUPPORTED`, and the old settings still work.
- Lost bytes: with interrupts masked, write 300 bytes straight to the FIFO as there is room (about 1 ms). `lost_event` comes, and the next piece arrives whole.
- `console_write` during a long piece: its text arrives in one stretch, and the piece's bytes around it are complete and in order.
- `driver_restart` in the middle of a piece: no `sent_event`, the device comes back with the initial settings, a new piece arrives.
- At the end: the initial settings, loop off, pin back, `drivers_stop`. The runner then reads the port by itself (`test/nano/runner.c`, `read_line`), which also proves that `stop` leaves it working.

`uart-crash`, in its own file `test/nano/uart-crash.c`, marked `expects=crash calls work | thread test,`. `platform_halt` never returns, so nothing can run after a real crash until kshell exists. The test makes the same state: a long piece in progress, then core 0's interrupts masked for good and core 1 stopped (`esp_cpu_stall`). In it, crash calls with the loop on: send 100 bytes, in pieces small enough for the FIFO, and receive them; receive with nothing there gives `got` 0. Then loop off, pin back, and `kernel_crash("crash calls work")`, or `"crash calls failed: ..."`. Less than 0.8 s in all, or the interrupts' watchdog comes first.

`crash:sending`, a case in `test/nano/crash.c`, marked `expects=memory fault at 0x8 | thread test, | write_to_8 at` and `fresh` in effect because the case before it crashed: it starts the driver, sends a long piece to the PC and faults in the middle. The report must be readable.

## Left open

- How log and packets share the cable for good: 3.3, after 3.8. Agreed so far (DECISIONS "Log text waits for the packet that is leaving", "The cable is in one of two states"): text will wait for the end of a piece instead of going into it, and kshell will take the port from the driver while it is open. Until then, `console_read` finds nothing while the driver runs, so kshell gets no keys from the cable: ask Andre before step 4 puts the driver in the OS's list. After 3.5b the PC link would stop too, for the same reason.
- The driver together with the video: when the screen driver exists (5.5).
