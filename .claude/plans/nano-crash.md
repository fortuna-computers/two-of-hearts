# Kernel crashes on the Nano (5.1b)

**Goal:** whatever goes wrong in the kernel (a memory fault, a stack overflow, IDF's `abort`, blocked interrupts) ends as our `kernel_crash`: the reason in the log, the registers, the functions that led there, and the computer stopped until a reset. After 5.1a. Needs only the cable. Take `.claude/TEST.lock`.

## Decisions

DECISIONS "The kernel on the Nano (5.1)" and "A kernel crash stops the computer and shows why". How the PC does it: `platform/pc/fault.c`, `print_functions` in `platform/pc/system.c`. Read in IDF 6.1.1; nothing was tried.

## How

- **`platform/nano/fault.c`**: `__wrap_esp_panic_handler(panic_info_t *info)`, with `-Wl,--wrap=esp_panic_handler` as in IDF's `tools/test_apps/system/panic/panic_base/CMakeLists.txt`. IDF calls it with the other core already stalled and the group watchdogs off (`port/panic_handler.c`), but the RTC watchdog set to 10 s: **turn it off first** (as the static `disable_all_wdts` in `esp_system/panic.c`), or the board restarts by itself. Then keep `info->frame` for `platform_halt` and call `kernel_crash`:

| Case | Text |
|---|---|
| `g_panic_abort` | `g_panic_abort_details`, or "abort" |
| `info->pseudo_excause` (stack, watchdog, cache) | `info->reason`; for the stack, "stack overflow" and the thread's name |
| `mcause` 5 or 7 | "memory fault at 0x...", with `mtval`, as on the PC |
| `mcause` 2 | "invalid instruction at 0x..." |
| others | `info->reason` and the address |

  - Before the scheduler starts there is no thread: no name then, and nothing that reads the current task.
  - If the panic comes while the other core was inside `kernel_crash`, that core is stalled with `taken` set and ours would wait for it for ever, silently. Accepted: its message has at least begun.
- **`platform_halt`** (`system.c`) prints, only the first time: `thread <name>, called from:`, the addresses on one line, and with a frame `panic_print_registers`. Addresses from `esp_fp_get_callers`, starting at the frame's `s0`, or at `__builtin_frame_address(0)` without a frame; it stops at ROM functions. Then it stops everything, with both watchdogs off.
- **`nano.py`**, in `log` and `test`: turns the addresses of a crash into function, file and line with `riscv32-esp-elf-addr2line -pfiaC -e <elf>`. As on the PC, look one byte earlier for return addresses, but not for the faulting instruction.
- A fault inside the crash: IDF restarts the board at the third panic (`PANIC_ENTRY_COUNT_MAX`). Left as it is.

## Tests

`test/nano/crash.c`, with the case as an argument: the runner's line becomes `name argument`, kept in `const char *test_argument`. In `tests.txt`, `crash:stack test/nano/crash.c expects=stack overflow`; the file is compiled once. With `expects`, the test passes when a `CRASH:` line has that text **and** the board then stays silent for 1 s without restarting; afterwards the script resets it.

| Case | What it does |
|---|---|
| `write` | writes to address 8 |
| `jump` | calls a null function |
| `instruction` | an invalid one |
| `stack` | recursion without end, in a 4 KB thread |
| `abort` | `abort()` |
| `interrupts` | holds an `IrqLock` for ever; the interrupt watchdog takes 0.8 s |
| `log` | a fault while another thread is logging without pause: the message must be whole |
| `core1` | a fault in a task on core 1 while core 0 calculates |
| `relock`, `unlock` | a lock taken twice; one released by another thread |

`write` also checks that the list has the function's name and that the thread's name is right. One halted board is left for 15 s: it must not restart (the RTC watchdog has 10).

They add about 10 resets to the battery: write the new total in the commit message. If it passes 2 minutes, tell Andre.

## Documents, in the same commit

`doc/internals/nano.md`: what a crash shows and how to read it. `platform.md`: `platform_halt`, `lock`. The Code map in `.claude/modules/kernel/platform.md`.

## Open

- What survives of the video after a crash, and kshell: later tasks (5.5, section 4). `platform_halt` is the place where kshell will start.
