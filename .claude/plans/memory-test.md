# 7.27b: the test of the memory's budget

`make test-small`: the emulator built with the limits of a small microcontroller, such as a Pico W. It fails if the idle kernel uses more memory than its budget, or doesn't work with those limits.

Decisions: DECISIONS "Memory limits belong to the platform (7.27, 3.9)" and "The kernel has a memory budget, which only Andre raises (7.27)".

## The small limits

`test/small/platform_limits.h`, with every name of `platform/pc/platform_limits.h`:

| Name | Value |
|---|---|
| `LOG_SIZE`, `KSHELL_OUTPUT_SIZE` | 4 KB each |
| `EXACT_DATES` | 32 |
| `PC_LINK_WORK_THREADS` | 1 |
| `PROGRAM_STACK_SIZE` | 8 KB |
| `MEMORY_KEPT_FREE`, `MEMORY_WARNING` | 16 KB each |
| `KSHELL_PROBLEMS_SIZE`, `PC_LINK_READ_SIZE` | 512 bytes each |
| `KSHELL_HISTORY_LINES` | 4 |
| `KSHELL_THREADS`, `KSHELL_PROGRAMS` | 16 each |
| the kernel's stacks | measured, below |

The five names from `KSHELL_PROBLEMS_SIZE` to `KSHELL_PROGRAMS` came with 7.27a; their small values are Claude's picks, which Andre hasn't seen.

**The stacks**: on the Nano with the OS (`make nano-flash`), after using kshell, `scripts/pc-link.py`, a card mounted and unmounted, and a driver restarted, `scripts/pc-link.py --nano kshell tasks` shows the most each stack has used. The limit is that times 1.5, rounded up to 1 KB, at least 2 KB. Write the measured numbers in the file's comment. The emulator can't prove them: Linux gives each thread at least 256 KB (`MIN_STACK`, `platform/pc/thread.c`) but counts the size asked for (`memory_reserve` in `thread_create`).

## The build

Like `test-threads`: another make with `BUILD=build/pc-small LIMITS=test/small`. In the Makefile `$(LIMITS:%=-I%)` comes first in `CFLAGS`, before `-Iplatform/pc`. Nothing in `platform/pc` may include `platform_limits.h`: with quotes, it would find its own first. Targets `test-small` and `test-small-build`, which builds only the emulator, `libpc-link.so`, `hello.prog` and the program below.

## The budget: `test/small/memory.sh`

1. **Static**: `size` of the objects in `$(BUILD)/kernel`, `$(BUILD)/kshell` and `$(BUILD)/third_party`, `data` plus `bss`. Not those of `platform/pc` or the tests.
2. **The rest**: the program `test/small/memory.c`, with its own `kernel_main`, like those of `test/pc`:
   - `mem_info` first; what is used then doesn't count.
   - The same as `kernel/main.c`, but `kernel_start` gets a list with only `disk_driver.common`: no framebuffer and no threads of the emulator's other devices.
   - A FAT32 card **image**, made as `test/pc/fs.c` and `test/pc/image.h` do. The PC folder that is the card by default doesn't use the FAT code.
   - When the card is mounted (`kernel/fs.h`) and all threads have started: `mem_info` again, and it prints the difference. Repeat until two readings 100 ms apart are the same.
3. The script adds the two, and prints `memory: 390 KB of 429 (static 41, stacks and heap 349)`. Above the budget it fails, lists the 10 largest static variables (`nm -S --size-sort`), and says: "Use less memory. Only Andre can raise test/small/budget.txt: ask him."
4. **`test/small/budget.txt`**: one number, in KB. It starts as the first measurement plus 10%. Expected: about 410 KB measured, of which `pc-link` about 340 until 3.9. If it is over 500, find out why before writing it.

Pointers have 64 bits here, so the numbers are a little above a microcontroller's. FreeRTOS, the platform's drivers and programs aren't in it.

## It still works: `test/small/works.py`

With the package `scripts/pc_link`, and a card image, `Emulator.start(...)` of `build/pc-small/emulator` with `--program hello.prog`:

- `kernel: started`, the card mounted, and what `hello` writes in the log.
- `parts()`, and 8 requests at the same time from 8 threads, with one thread to serve them.
- kshell: `check` finds nothing (its `MEMORY_WARNING`); `log` shows the newest lines; a `ram` of more than 4 KB ends with "the rest didn't fit in 4 KB".
- Restart of the driver `sd`: the card comes back. `restart` of the computer: it starts again.

## Steps

1. The small limits, with the stacks measured on the board.
2. The build, `memory.c`, `memory.sh`, the budget.
3. `works.py`.
4. `test/all.sh`: the suite `test-small`, with its build target. Both scripts go through `test/run.sh`.
5. Check that the test catches growth: a `static char` of 100 KB in `kernel/log.c` must make it fail with that name in the list; then take it out.

## Documents

- `doc/internals/emulator.md` "Tests": `make test-small`, the budget and what it doesn't count; the example of `make test-all`.
- `doc/internals/platform.md`, the section on `platform_limits.h`: a new limit goes in `test/small/` too.
- `.claude/skills/test/SKILL.md`, if it lists the suites.
- `.claude/STATUS.md`: the number measured.
- If 3.9 is done after this, it lowers the budget to what it then measures plus 10%.
