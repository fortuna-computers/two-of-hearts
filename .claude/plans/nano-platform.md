# The platform interface on the Nano, with its tests (5.1a)

**Goal:** the same kernel starts on the Nano, logs on the cable, and passes the tests of `test/platform` and `test/kernel`, run from the PC with `make nano-test`. Needs only the Nano on the Type-C cable; nobody at the bench. Take `.claude/TEST.lock` while using the board.

## Decisions

DECISIONS "The board's tests: at most 5 minutes" and "The kernel on the Nano (5.1)". Behavior to match: `doc/internals/platform.md`. Everything below about IDF was read in 6.1.1; nothing was tried.

## Folders and build

| File | What it has |
|---|---|
| `platform/nano/CMakeLists.txt`, `main/CMakeLists.txt` | The OS's IDF project: `kernel/*.c` and `platform/nano/*.c` |
| `platform/nano/sdkconfig.defaults` | Our options, after `bringup/sdkconfig.common` (the chip's facts stay there, once) |
| `platform/nano/*.c`, `nano.h`, `platform_types.h` | Below |
| `test/nano/CMakeLists.txt`, `main/CMakeLists.txt` | The test firmware's project: the same sources without `kernel/main.c` and `platform/nano/main.c`'s call to it, plus the tests |
| `test/nano/tests.txt` | The only list of tests |
| `test/nano/runner.c` | Runs the test the PC names |
| `test/nano/cores.c`, `interrupt.c` | Tests of what only the Nano has |
| `scripts/nano.py` | Log and tests, from the PC; IDF's Python has pyserial |

- Root `Makefile`: `nano` (build), `nano-flash`, `nano-log` (resets, then shows the log until Ctrl-C), `nano-test`. Load IDF as `bringup/Makefile` does (`IDF_ENV`), `PORT ?= /dev/ttyACM0`, `ESPBAUD ?= 3000000`. Make's own `make` and `make test` must keep working without IDF installed.
- Outputs in `build/nano/os` and `build/nano/tests`: `idf.py -C platform/nano -B build/nano/os -DSDKCONFIG=<that folder>/sdkconfig -DSDKCONFIG_DEFAULTS="<common>;<ours>"`. IDF keeps an existing `sdkconfig`: delete it when a defaults file is newer.
- `version.h`: the Makefile's rule for `build/pc` made general, so that `build/nano/version.h` is written too. IDF's own `git describe` runs only at configuration.
- C17 and `-Wall -Wextra -Werror` for our files only (`target_compile_options`, PRIVATE). On RISC-V `uint32_t` is `unsigned long`, so `%u` with it fails: use `PRIu32` or a cast in the common code. That is the only change expected in `kernel/` and the tests.

`sdkconfig.defaults`:

| Option | Why |
|---|---|
| `FREERTOS_HZ=1000` | sleeps in steps of 1 ms |
| `FREERTOS_TASK_NOTIFICATION_ARRAY_ENTRIES=2` | index 0 is IDF's, 1 ours |
| `FREERTOS_THREAD_LOCAL_STORAGE_POINTERS=2` | index 0 is pthread's, 1 our `Thread *` |
| `ESP_CONSOLE_UART_CUSTOM`, UART 0, GPIO 37 and 38, `ESP_CONSOLE_UART_BAUDRATE=3000000` | the cable; the bootloader takes it too, only the ROM's first lines are at 115200 |
| `ESP_TASK_WDT_EN=n` | long calculations are allowed; `ESP_INT_WDT` stays |
| `SPIRAM_MEMTEST=n` | faster start |
| `LOG_DEFAULT_LEVEL_WARN`, `BOOTLOADER_LOG_LEVEL_WARN` | the log is ours |
| `COMPILER_OPTIMIZATION_DEBUG`, `ESP_SYSTEM_USE_FRAME_POINTER` | 5.1b lists the functions |

Check in the generated `sdkconfig` that each one was accepted: IDF drops an unknown or impossible one silently.

## The calls (`platform/nano/`)

- **`thread.c`.** `struct Thread { StaticTask_t tcb; TaskHandle_t task; run; arg; void *stack; Thread *next; }`. The struct goes in internal RAM (`xPortCheckValidTCBMem` requires it), the stack in PSRAM, aligned to 16. `xTaskCreateStaticPinnedToCore`, core 0. Priorities 4, 8 and 12, below IDF's own tasks (lwIP 18, esp_timer 22, Wi-Fi 23).
  - `thread_self`: thread-local pointer 1, set by the new thread before `run`; NULL in IDF's tasks.
  - **End of a thread.** It can't free its own stack, and IDF's `vTaskDeleteWithCaps` creates a helper task for each end. Instead: put itself in a list of ended threads (short critical section), then `vTaskSuspend(NULL)`, for ever. `threads_free_ended()` takes the whole list, and for each: `vTaskDelete`, then frees stack and struct. As all our threads are on core 0, an ended one is never running at that moment, so `vTaskDelete` finishes at once. Called by `thread_create`, and by `mem_alloc` when memory runs out, before trying once more. The idle task is not enough: two threads that keep waking each other never let it run.
  - `thread_sleep`: `ulTaskNotifyTakeIndexed(1, pdTRUE, ticks)`; 0 stays 0, `FOREVER` is `portMAX_DELAY`, anything else is `ms + 1`, so that it never ends early. Outside our threads: kernel crash.
  - `thread_wake`: `xTaskNotifyGiveIndexed`, or in an interrupt (`xPortInIsrContext()`) `vTaskNotifyGiveIndexedFromISR` and `portYIELD_FROM_ISR`.
- **`lock.c`.** `Lock`: `StaticSemaphore_t` (`xSemaphoreCreateMutexStatic`, which has priority inheritance) and an atomic owner, checked as in `platform/pc/lock.c`, with the same texts. `IrqLock`: `portMUX_TYPE`, `portENTER_CRITICAL_SAFE`. Its misuse is not checked.
- **`memory.c`.** `heap_caps_aligned_alloc(16, size, MALLOC_CAP_SPIRAM)`. Size 0 must give a block, as on the PC: ask for 1. More than 32 MB: NULL at once.
- **`system.c`.** Time: `esp_timer_get_time`. Random: `esp_fill_random`, with `bootloader_random_enable()` once at the start and never disabled (without a source of noise the numbers are only pseudo-random; it uses the ADC, which nothing else needs). `console_write`: wait for room with `uart_ll_get_txfifo_len`, then `uart_ll_write_txfifo`, on `UART0`; no lock, no IDF driver. Restart: `esp_restart`.
  - `platform_halt`, until 5.1b: `portDISABLE_INTERRUPTS`, `esp_cpu_stall` the other core, `esp_panic_handler_disable_timg_wdts`, endless loop.
- **`main.c`.** `app_main`: random source, `log_init`, `drivers_init`, `log_info("platform", "Nano, 32 MB")`, then the thread "kernel" (16 KB, `PRIORITY_NORMAL`) running `kernel_main`, and returns. The size of the PSRAM comes from `esp_psram_get_size`.
- **`drivers.c`.** An empty list.
- If 6.2a or 6.2b came first, `platform.h` also has the `code_*` calls: write `code.c` with `code_load` answering `CODE_NOT_A_PROGRAM` and the others a kernel crash, and mark the program tests `skip`. 5.1c replaces it.

## The tests

`tests.txt`, one line each: name, file, mark.

```
lock           test/platform/lock.c
log            test/kernel/log.c
devices        test/kernel/devices.c
interrupt      test/nano/interrupt.c
drivers        test/kernel/drivers.c   fresh
```

- `fresh`: the board is reset before it. For the three `drivers*` tests, since drivers start only once per boot. They come last: the `devices*` tests need drivers that haven't started. Tests always run in the file's order, whatever the order asked.
- `skip`: known, not run on the board. CMake fails if a `.c` of `test/platform` or `test/kernel` isn't in the list.
- Each file is compiled with `-Dkernel_main=test_<name>` (`-` becomes `_`), and CMake writes the table of names and functions from the same list. The test files don't change.
- **`runner.c`**: a thread that prints `READY <hash>`, where the hash is `esp_app_get_elf_sha256_str()` (the first 9 digits of the ELF's SHA-256), then reads a line from UART0 (`uart_ll_get_rxfifo_len`, every 10 ms; a name fits in the 128-byte FIFO). It runs the test in a new thread of 16 KB, waits for it and prints `READY` again. Unknown name: `UNKNOWN <name>`.
- `test_exit` on the Nano wakes the runner and then sleeps for ever: it never ends the thread, because a helper of the test may still be about to wake it. Each test leaves a few KB behind until the next reset.
- **`nano.py test [names]`**: a name also means those that start with it; one that matches nothing is an error, before touching the board. If `READY`'s hash isn't the built ELF's, or doesn't come within 5 s, it flashes and resets; if it still doesn't come, it fails. Then one line per test as `test/run.sh` prints, with its seconds, and the output of those that fail; at the end the total. No `RESULT` within 30 s, a `CRASH:` or one of `bringup/log.py`'s `CRASHES`: failed, reset, go on.
- **The limit:** 300 s from the first test to the last, resets included, build and flash not. When it passes, stop, list the tests that didn't run, and fail.
- The reset is `reset()` of `bringup/log.py`.

New tests:
- `test/platform/lock.c`: the same counting with a `Lock` and an `IrqLock` that are in memory from `mem_alloc`. On the Nano that is PSRAM, where atomic instructions weren't tried. If it fails there, stop and tell Andre: it affects every structure of the kernel.
- `test/nano/cores.c`: two FreeRTOS tasks, one per core, counting under one `IrqLock`; in internal RAM and in PSRAM.
- `test/nano/interrupt.c`: a GPTimer at 1 kHz whose interrupt puts numbers in a queue under an `IrqLock` and wakes the thread; 2,000 numbers, none lost or out of order.
- `test/platform/thread.c` already makes 1,000 threads one after the other: it shows whether ended threads are freed.

## Steps

1. The project, `system.c`, `memory.c`, `lock.c`, `thread.c`, `main.c`; `make nano nano-flash nano-log` shows "started". 2. Runner, list and script; the common tests. 3. The Nano's tests. 4. A deliberate failure, a test that never ends and one that crashes: each must be reported, and the next test must run. Also `make test` on the PC. 5. Documents.

Write the seconds of a reset and of the whole battery in the commit message.

## Documents, in the same commit

- `doc/internals/nano.md`, new: build, flash, log, tests (choosing them, the 5 minutes, `tests.txt`), what differs from the PC (cores, priorities, PSRAM). `platform.md`: "Today there is one" and each "The PC ..." note that has a Nano side. The READMEs' lists.
- `.claude/modules/kernel/platform.md`: Code map.
- Skills `dev` and `test`, only where they name `make board-test`: now `make nano-test`. Test mode and kshell drives stay for 3.7.

## Open

- The log's 64 KB are in internal RAM (585 KB free in a small program). If drivers run short, move them to PSRAM with a linker fragment.
- Priorities: OPEN_QUESTIONS "How many thread priorities does the kernel need?".
