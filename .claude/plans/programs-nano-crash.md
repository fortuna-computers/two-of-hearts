# Programs on the Nano: crashes (5.1c2)

Goal: a program that does something it can't ends alone, as `CODE_CRASHED`, and the log says what and where. After 5.1c1.

Decisions: `modules/kernel/platform.md` "Programs on the Nano (5.1c)".

## How it works

Read in IDF 6.1 (`components/riscv/vectors.S`, `esp_system/port/panic_handler.c`), not tried:
- A fault goes to `_panic_handler`, which saves the registers on the current stack, as an `RvExcFrame`, and calls `xt_unhandled_exception(frame)`. If that one returns, the registers are restored and the thread goes on at `frame->mepc`. The stack pointer isn't taken from the frame.
- A stack that ran out is an interrupt (`ETS_ASSIST_DEBUG_INUM`), which goes the same way to `panicHandler(frame)`.
- Both names can be wrapped by the linker, as `esp_panic_handler` is already (`kernel.cmake`).

## Steps

1. `__wrap_xt_unhandled_exception` and `__wrap_panicHandler` in `fault.c`. If this core is 0, FreeRTOS runs, we aren't inside an interrupt, the current thread is `in_program` and the frame lies inside its stack (reserve included): keep `mcause`, `mepc`, `mtval` and `ra`, set `in_program` false and `mepc` to `leave_program`, and return. Otherwise the real function, and it is a kernel crash as today. For `panicHandler`, only the stack guard counts, never a watchdog or the cache. Both must be in internal memory (`IRAM_ATTR`), as IDF's.
2. The guard's interrupt must be cleared and its monitor stopped before returning, or it fires again at once. Look at `assist_debug_hal_sp_int_clear`.
3. `leave_program`, in `gate.S`: with interrupts masked, stack pointer to the top of the kernel stack, which is empty since the program was running, `gp` and `tp`, the limits; then C code that goes back to `code_run` with `longjmp`, changing the limits again for the thread's stack.
4. `code_run` fills in `what` and `where`:

| `mcause` | `what` |
|---|---|
| 5, 7 (read, write) and 4, 6 (not aligned) | `read from 0x8`, `write to 0x8` |
| 1 (code that can't be run), 0 | `read from 0x0`, with the address of the code |
| 2, 3 | `invalid instruction` |
| the stack guard | `stack overflow` |

`where`: `position 0x15e`, the address less the program's base, so that it fits `addr2line`. `code outside the program` if it isn't in its code. In an overflow, `mepc` may be a little after the place: use `esp_hw_stack_guard_get_pc`.

5. The PC tool: `scripts/pc_link/functions.py` turns `NAME (N) crashed: ..., in position 0x15e` into `..., in crash, bad-read.c:8`, with `build/nano/programs/NAME.prog`, or leaves it if there is no such file. In the board's log only.

## Tests

- `test_crashes` and `run_several` of `test/pc/code.c`, without the stops, to `test/platform/code.c`: the expected texts are the only difference between platforms, in one table.
- On the board: a program that crashes while others run; 200 crashes one after the other, with the free memory the same at the end; one that overflows with a function that has 20 KB of variables; one that crashes after using floating point, and floating point still right in another thread.
- A fault inside a handler is still a kernel crash (`test/nano/crash.c`, a new case `handler`, with its line in `tests.txt`), and so is a handler that uses all of the kernel stack.
- `test/pc/pc-link-tool.sh`, or wherever `functions.py` is tested: the line with its name.
- All of the board's tests: `fault.c` is behind every crash.

## Documents

`nano.md` "Crashes" and "Programs", `kernel-programs.md`, `doc/user/pc-link.md` if the log's text changes there. The Code map.

## Open

- A program that puts any number in its stack pointer: the processor saves the registers there before any code of ours runs, which may damage other memory or fail again without end. So does a function with very large variables, which jumps over the reserve. Put it in `nano.md` as a limit; 5.1d1 looks for a way to close it.
- A division by zero is no fault on RISC-V: it gives a number. In `nano.md`, "Differences from the PC".
