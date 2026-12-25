# Nano

The kernel on the board, a Waveshare ESP32-P4-Nano. It is the same `kernel/` as in the
[emulator](emulator.md), over the Nano's version of the
[platform interface](platform.md), in `platform/nano/`. That version uses FreeRTOS and the
rest of ESP-IDF. So far there are no drivers and no programs.

## Building and running

These need ESP-IDF in `~/esp/esp-idf` (or `IDF_PATH`), and the Nano's Type-C port connected
to the PC. The rest of the `Makefile` works without IDF.

```sh
make nano        # builds
make nano-flash  # builds, flashes and starts it
make nano-log    # resets the board and shows its log until Ctrl-C
```

`PORT` is the serial port, `/dev/ttyACM0` if not given: `make nano-log PORT=/dev/ttyACM1`.

```
0.002 platform: Nano, 32 MB
0.002 kernel: Two of Hearts 0826e80
0.002 kernel: started
```

The [log](kernel-log.md) goes out at 3 Mbit/s. IDF's own messages appear among its lines,
but only when something is wrong.

## Differences from the PC

- **Threads.** All of the kernel's run on core 0; core 1 is for the video. A thread of
  higher priority always runs first, and equal ones take turns. FreeRTOS gets priorities 4,
  8 and 12, below those of IDF's own tasks.
- **Memory.** `mem_alloc` and the threads' stacks use the 32 MB of PSRAM. The program itself
  is copied there too, so a little less is free. The internal memory is left for what needs
  it.
- **Stacks** have the size asked for, not more.
- **An ended thread** keeps its memory until the next `thread_create`, or until `mem_alloc`
  runs out.
- **Misuse of an `IrqLock`** isn't noticed: run the code on the PC first.

## Tests

```sh
make nano-test                     # all of them
make nano-test TESTS="lock dev"    # those whose names start with "lock" or "dev"
```

It builds one program with all the tests, flashes it if the board has another, and sends the
name of each test over the cable. The tests run one after the other without a reset. The
board is reset only before a test that asks for it, and after one that crashes, restarts the
board or gives no result within 30 seconds. For each failed test, what it wrote is shown.

All the tests together may take 5 minutes, resets included. When they pass that, the run
stops and fails, and says which tests are missing.

The tests are listed in `test/nano/tests.txt`, in the order they run, with a mark if they
need one:

```
lock     test/platform/lock.c
drivers  test/kernel/drivers.c   fresh
```

- `fresh`: the board is reset before it.
- `skip`: not for the board.

`test/platform/` and `test/kernel/` are the PC's tests too, and each file of theirs must be
in the list. `test/nano/` is for what only the board has. A new test is a file with its own
`kernel_main`, as on the PC, and a line in the list.

A test leaves its thread and its global variables behind, so it can't count on starting from
zero, unless it is `fresh`.
