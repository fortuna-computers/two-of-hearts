# The cable sends without waiting, and the serial driver type goes (3.3)

Goal: on the Nano, the thread that sends a packet of the PC link sleeps meanwhile, instead of keeping core 0 busy. And the parts for a serial port that nobody will use leave the repository.

Decisions: DECISIONS "The cable is only for kshell and the PC link (3.3)", "Log text waits for the packet that is leaving (3.3)".

Two steps that don't depend on each other. Nothing needs hands on the board.

## Step 1: `link_write` by interrupt, in `platform/nano/console.c`

Now `link_write` calls `console_write`, which turns in a loop until the port has room (128 bytes, 0.4 ms). Measured in 3.5b: 44% of core 0 in a run of requests.

- `link_write` keeps the packet's address and what is left, and the thread, in static variables; turns on `UART_INTR_TXFIFO_EMPTY`; sleeps until nothing is left. `bytes` stays untouched meanwhile, since the caller waits.
- The interrupt is the one that already receives (`bytes_arrived`): it fills the port, and with the last byte turns `TXFIFO_EMPTY` off and wakes the thread. It is enough that the bytes are in the port: what is written next goes behind them. `uart_ll_set_txfifo_empty_thr`: 32 bytes, which leaves 0.1 ms to refill. All changes with the interrupts of core 0 masked, as the rest of the file; the register of enabled interrupts is changed by read-modify-write.
- **Who else writes.** `log_write_packet` holds the log's lock during `link_write` (`kernel/log.c`), so a log line waits for the packet by itself, at most 14 ms. Kshell writes without that lock, but only after `pc_link_pause`. Nothing to add there. IDF's own messages may still land inside a packet, which is then sent again.
- **Lost wakes.** The thread of `pc-link` is also woken by others (`wake_link`), and the sleep in here would use up such a wake. So `link_write` wakes its own thread once before it returns, if it slept. The caller then only looks once more for nothing.
- **A port that stops sending**: 1 s without a single byte sent is `kernel_crash("the cable stopped sending")`. Otherwise the log's lock would stay taken for ever, in silence.
- **In a crash**, `threads_freeze` comes first (`kernel/crash.c`) and masks the interrupts, so the rest of the packet never goes out, and the report comes right after what was sent. The PC's packet reader shows it. `link_write` itself, with `threads_frozen()`, or before the threads start, still goes through `console_write`.
- `console_write` doesn't change: log lines are short, and must work at any time.
- `console_receive_off` was only for the driver `uart`: it goes, and `console_receive_on` gets a name that covers both directions, such as `console_init`.

## Step 2: the serial driver type goes

- `kernel/devices/serial.h`, and `DEVICE_SERIAL` in `kernel/driver.h`.
- `test/kernel/devices.c`: its section "Serial". `test/kernel/borrow.c` uses the type only as one without a module: another free one, such as `DEVICE_RTC`, does.
- Grep for `DEVICE_SERIAL`, `serial.h` and `SerialDriver` in the whole repository, also where the types have names or are counted.
- `introspection.h` doesn't send device types; if that turns out wrong, `INTROSPECTION_VERSION` goes up.

## Tests

- `test/nano/console.c`, with the output joined to the input, as it is there. Print only after taking the joint off.
  - `link_write` of 1, 127, 128, 129 and 3,000 bytes: all arrive, equal.
  - A thread of lower priority counts during 20 packets of 3,000 bytes: it gets most of the time. Compare it with its count in as much time with nobody else; over half is a pass. It fails with today's code, which is the reason of the task: check that first.
  - A wake given just before `link_write` is still there after it.
  - A log line of another thread during a packet, through `log_write_packet`: it arrives whole, after it.
- `test/nano/crash.c`, a new case `crash:sending`, with its line in the list of tests: a fault in one thread while another is in the middle of a `log_write_packet` of 4,000 bytes. The report is whole.
- `python3 test/pc/pc-link.py --nano`, after `make nano-flash`.
- Measure, before and after, in the way of 3.5b, and put both in `modules/kernel/pc-link.md` "Measured on the cable": the processor time of `pc-link` in a run of requests one after the other; 1,000 requests with 32 open; 5 minutes with log lines among them (nothing damaged, resent or missed); the CRC-32's part of the time with both directions as full as requests can make them.
- `make test`, `make test-memory`, and all of the board's tests.

## Documents

- `doc/internals/nano.md` "The PC link": how it sends; the paragraph on a driver that needs the port goes, and the one on core 0's time changes.
- `doc/internals/platform.md`: `link_write` may sleep, so never from an interrupt or with an `IrqLock`. The same in the comment of `platform.h`.
- `doc/internals/drivers.md`: the section `serial.h`, its line in the list, and the mentions of serial bytes elsewhere. `doc/internals/README.md`: the line `serial.h`, and "the serial port under it". Its drawing, `img/internals.svg`: `/dev/serial`, with its module and driver.
- `OPEN_QUESTIONS.md`: "How do Ctrl-\ and the PC link's bytes arrive while the driver `uart` runs?" is already gone; "The PC link's part of the processor on the Nano" goes, with the result in the module file.

## Left open

Nothing.
