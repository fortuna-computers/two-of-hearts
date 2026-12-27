# Programs on the Nano: load and run (5.1c1)

Goal: `code_load`, `code_unload`, `code_run` and `code_owns_memory` work on the board, for programs that behave. Crashes are 5.1c2, stop and pause 5.1c3.

Decisions: `modules/kernel/platform.md` "Programs on the Nano (5.1c)". What the calls must do: `doc/internals/platform.md`; how the PC does it: `platform/pc/code.c`. `kernel/platform.h` doesn't change.

Everything below about IDF was read in its 6.1 source on 2026-12-27; nothing was tried on the board.

## 1. Building the programs

- A make target for `build/nano/programs/<name>.prog`, from `test/programs/*.c` with `start.c`, by `riscv32-esp-elf-gcc` (in `IDF_ENV`), `-march=rv32imafc_zicsr_zifencei -mabi=ilp32f`, otherwise with `PROGRAM_CFLAGS` and `PROGRAM_LDFLAGS` as they are. Tried: `hello`, `memory`, `overflow` and `bad-read` build and link so.
- Never `checked.c`.
- They go into the test build's image of `/rom`, in the folder `programs`. The exact lists of `test/kernel/volume.h` and `rom.c` count the main folder: add the folder there (`SORTING` and the comment in `rom.c`), in the emulator's test image too, empty if that is simpler. About 35 files of 10 KB.
- `program_file` (`test/test.h`) for the board, in `test/nano/program-file.c`: reads `programs/<name>.prog` through `rom_volume()`. `rom_init` must have run: see how the test build starts, and call it only if it hasn't.

## 2. Memory where code can run

`CONFIG_ESP_SYSTEM_MEMPROT` (on by default) makes the free PSRAM not executable, with locked PMP entries (`components/esp_hw_support/port/esp32p4/cpu_region_protect.c`).

- In `platform/nano/sdkconfig.defaults`: `# CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION is not set`. IDF then leaves entries 10 to 19 empty, and the PSRAM open. The rest of its protection stays.
- `platform/nano/protection.c`, called by `nano_init` on both cores (each core has its own PMP; core 1 through `esp_ipc_call_blocking`): puts back, in the same entries 10-13 and 15-18, what IDF wrote there for the kernel's code (RX), the gap (RW) and the constants (R), and leaves out the last entry of each group, the one for the free memory. Locked, as IDF's.
- `test/nano/accessible.c` must still pass. Add to `test/nano/crash.c` a write to the kernel's code and one to a constant, both `memory fault`, unless they are there.

## 3. The loader, `platform/nano/load.c`

- The checks of `check` and `has_mark` in `platform/pc/code.c`, for ELF32 and `EM_RISCV`. Move them to a file that both platforms compile if that needs no `#if` beyond the ELF class; otherwise write them again. Everything is checked before it is used: offsets, sizes, `p_memsz >= p_filesz`, sums that overflow, segments that overlap.
- One block with `mem_alloc` for all the `PT_LOAD` segments, from the lowest address to the highest, aligned to 128 bytes (the L2 cache's line is 64 or 128, and 128 is the PMP's step, for 5.1d). `mem_alloc` gives 16: allocate more and align.
- Copy, zero the rest, then the corrections: from `PT_DYNAMIC`, `DT_RELA` and `DT_RELASZ`. Only `R_RISCV_RELATIVE` (3) is accepted: `*(base + offset) = base + addend`, each place checked to be inside a segment. Any other type is `CODE_NOT_A_PROGRAM`, with its number in the log. `DT_JMPREL` with entries, too.
- `program_entry`: through `DT_SYMTAB`, `DT_STRTAB` and `DT_HASH` (its second word is the number of symbols), all inside the segments.
- The cache: `esp_cache_msync` of the block, C2M, then M2C with `TYPE_INST`; then `fence.i`. Check that this also clears the L1 instruction caches of both cores; the test below shows it.
- The kernel stack, 16 KB, is allocated here too, so that `code_run` can't fail. Any failure frees everything.

## 4. Running, `platform/nano/code.c` and `gate.S`

Two stacks: the thread's own, 64 KB, which `program_start` already asks for, is the **program's**. The one in `Code` is the **kernel's**, used during each call through the gate.

- The state of a running program goes in `struct Thread` (`thread.c`), which moves to `nano.h`: code, handler, context, `in_program`, `stopping`, `pausing`, the two stacks' limits, `jmp_buf`.
- `code_run`: the program's part of the stack ends below its own frame, rounded down to 128 bytes. The lowest 1 KB of the stack is a **reserve**, not the program's: 5.1c2 saves the registers there after an overflow.
- The gate, in assembly: with core 0's interrupts masked, `in_program` false, stack pointer to the top of the kernel stack, the new limits; unmask; call `handler`; and the same back. The result in `a0`.
- **Limits of the stack.** The hardware guard fires when the stack pointer leaves the limits, and FreeRTOS writes them again at each switch, from the task's `pxStack` and `pxEndOfStack` (`pxDummy6` and `pxDummy8` of `StaticTask_t`). So changing stacks is: guard off (`esp_hw_stack_guard_monitor_stop`), both fields and `esp_hw_stack_guard_set_bounds`, stack pointer, guard on, all masked. IDF's `expression_with_stack.c` does the same.
- `threads_list` uses `usStackHighWaterMark`, which starts from `pxStack`: use our own `stack_used` always. FreeRTOS's own check of overflow at each switch, if it is on, must agree with the changed fields.
- `gp` and `tp` are the kernel's while the handler runs: programs don't change them (built with `-shared`), but the gate sets `gp` again, and `tp` from the thread.
- `code_owns_memory`: the segments, with their permissions and `PT_GNU_RELRO` as on the PC but without rounding to pages, and the program's part of the stack.
- `code_stop`, `code_pause` and `code_resume` still refuse, but `code_stop` on the current thread is needed by exit (`begin_end`): only the flag, which the gate checks on its way back and leaves with `longjmp`, through the thread's own stack. `code_run` clears it.

## 5. Tests

- `test/platform/code.c`, new, from the parts of `test/pc/code.c` that any platform can run: what isn't a program, results, two copies with their own variables, the gate's arguments, `memory`, nothing left behind, `big`. The PC's own (`/proc`, open files, `addr2line`, Linux's files) stay. `test/pc/running.h` moves with them.
- Only on the board, `test/nano/program.c`: a file for x86 or ARM is `CODE_OTHER_PLATFORM`; a file cut at every length, and one with each byte of its headers changed, never crash the kernel in `code_load`; two different programs loaded one after the other at the same address each run their own code (the cache); a handler that uses 12 KB of stack while the program has used nearly all of its own.
- In `test/tests.txt`: the new ones. `programs` stays `skip` until 5.1c3.

## Documents

`platform.md` ("Programs run only on the PC so far", the note on the handler's stack), `nano.md` (new "Programs": how they are loaded, the two stacks, what is protected; "Differences from the PC"), `kernel-programs.md`, `calls.md`. The Code map of `modules/kernel/platform.md`.

## Open

- A program with constructors: not handled, as on the PC.
- Whether 16 KB is enough for the kernel's stack: log how much was used in the tests, and write it in `nano.md`.
