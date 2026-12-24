# The Type-C port at 3 Mbit/s (2.5a)

**Goal:** know whether UART0 through the CH343P carries 3 Mbit/s in both directions without errors, and whether flashing can be faster. The PC link depends on it.

## Decisions

`DECISIONS.md`, "How USB is tested (2.5)" and "One cable to the PC: the Type-C port".

## What the board and the PC impose

- UART0 is also the console, at 115200. TX is GPIO 37, RX 38; no RTS/CTS lines, so a receiver that falls behind loses data. The board's hardware buffer is 128 bytes: at 3 Mbit/s it fills in 0.43 ms.
- 3 Mbit/s is 300 KB/s each way. The clock is `UART_SCLK_PLL_F80M`; print what `uart_get_baudrate()` returns.
- The CH343P is a full-speed USB device (12 Mbit/s), handled on this PC by Linux's `cdc_acm` as `/dev/ttyACM0`.
- RTS and DTR reset the board: open the port as `bringup/log.py` does, and don't touch them during a test.

## Steps

New firmware `bringup/serial`. Don't change the other test folders.

1. Project files as in `bringup/sd`; requires `esp_driver_uart`, `esp_timer`, and what holds the CRC (`esp_rom_crc32_le()`, the same as Python's `zlib.crc32`; check with a known value on both sides at start).
2. **The block**, 256 bytes, the same in both directions: a 4-byte start mark, a 4-byte number, 244 bytes of xorshift noise seeded by the number, a CRC32 of everything before it. The receiver counts good, missing and repeated blocks, bad CRCs, and bytes skipped while looking for the start mark. After an error it searches for the next mark.
3. **The PC leads, at 115200.** It sends a line `RUN <baud> <direction> <seconds>`; the board answers `GO`. Both wait until it has left (`uart_wait_tx_done()`), then change speed. After the sending time plus 1 s, both go back to 115200 **by the clock**, whatever arrived: a speed that fails completely must not lose the board. Only then does the board print its counts, so nothing else may write to the console during a run.
4. **`main.c`:** install the UART driver with a receive buffer of 32 KB or more and an event queue. Sending and receiving are separate tasks on core 0 (core 1 will be the video's). Count `UART_FIFO_OVF`, `UART_BUFFER_FULL` and `UART_FRAME_ERR` apart: they say where a loss happened.
5. **`bringup/serial/pc.py`**, run by a new Makefile target, `make serial`, with IDF's Python (it has pyserial). It imports `reset()` from `log.py`. Reading and writing are separate threads, and checking happens after the run, not while reading, so that Python isn't the bottleneck. Print also the kernel's own counts (`TIOCGICOUNT`: overrun, frame, buffer overrun), if `cdc_acm` gives them.
6. **The runs:** board to PC, PC to board, both at once. At 3 Mbit/s 20 s each; at 2 and 1 Mbit/s 5 s each. About 100 s in all. Per run and direction: MB, KB/s, and each count.
7. `pc.py` ends with `RESULT: ok` (exit 0) if the three runs at 3 Mbit/s have no error of any kind and each direction carried at least 270 KB/s. The other speeds are only reported.

## Tests

Hold `TEST.lock` while a command runs. Nothing is needed from Andre but the board connected.

1. `make build T=serial`, `make flash T=serial`, `make serial`: `RESULT: ok`. Run it twice.
2. The checker itself: an option of `pc.py` that damages one byte, drops one block and repeats one in what it sends. The board must count exactly one of each, and the result must be `failed`.
3. **Flashing:** time `make flash T=serial` at the default (460800), then with `ESPBAUD=921600`, `2000000` and `3000000` in the environment (`serial_ext.py:36`). esptool checks what it wrote. Three times each for the fastest that works.

If 3 Mbit/s fails: note where the loss is (board counters or PC counters), and don't tune beyond the buffer sizes and `uart_set_rx_full_threshold()`.

## When done

- `.claude/design.md`: the speeds measured, in "USB" and in the table's "PC link, console" line, marked "measured".
- If 3 Mbit/s fails, `OPEN_QUESTIONS.md`: which speed for the PC link, with the numbers. Andre decides.
- If a faster flash works three times, set `ESPBAUD ?=` with it in `bringup/Makefile` (exported), and tell Andre the times.
- No `doc/` pages. Move 2.5a to `TASKS_DONE.md` and delete this plan, in the same commit.
