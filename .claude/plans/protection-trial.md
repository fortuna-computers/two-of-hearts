# Memory protection: the trial (5.1d1)

Goal: find out whether the P4 can keep a program inside its own memory, and what it costs. A test firmware, `bringup/protection`; nothing in the kernel. It ends with a report to Andre, and 5.1d2 waits for his answer.

Decisions: `modules/kernel/platform.md` "Memory protection on the Nano (5.1d)"; DECISIONS "Memory protection is a compile-time option", "Fallback for memory protection: only the kernel".

## What was read (IDF 6.1, 2026-12-27; nothing tried)

- The processor has machine mode, where the kernel runs, and user mode. The PMP is a list of 32 areas per core; the lowest entry that contains the address decides. An entry without the lock bit restricts only user mode. In user mode, an address in no entry is refused.
- IDF's entries for revision 3 are **locked**, so they hold for user mode too, and they come first: entries 4 to 9 let anyone read and write the internal memory, where the kernel's variables are, and 27 the registers. So IDF's list can't stay as it is.
- `esp_cpu_configure_region_protection` is one function, called at the start of each core: the linker can put ours in its place (`--wrap`). The bootloader has already locked some entries (0 to 3, 27, 29 at least), and locked ones can't change until a reset. An entry that is locked and comes first can't be hidden: 0 gives read and write to `SOC_CPU_SUBSYSTEM_LOW`, where the interrupt controller is, and 1 to the core's own peripherals. If they stay open to programs, that is a hole to report (the way out would be a bootloader of ours). 27 can be hidden by an unlocked entry before it that refuses user mode.
- Known faults of the chip: entries 24 and 28 can't be the end of a range (`TOR`).
- Interrupts and faults save the registers on the program's own stack, in machine mode, which nothing restricts. `mscratch` isn't used by IDF.

## The questions, in this order

Each one prints `ok` or what happened, over the cable, in one run without hands. A small program written in the firmware itself, in PSRAM, is enough; no loader.

1. Which entries has the bootloader locked? Print all 32, on both cores, before and after our list.
2. Our list: the program's code (read, run), its variables and its stack (read, write), then a refusal of everything for user mode, then IDF's entries for the kernel. Does the chip still start, with both cores and the PSRAM?
3. User mode: enter with `mret`, calculate, come back with `ecall`. It arrives in `xt_unhandled_exception` with `mcause` 8.
4. From user mode, one after the other: read and write the kernel's variables, internal memory, another program's memory, code of the kernel, a register of a peripheral, the interrupt controller (`SOC_CPU_SUBSYSTEM_LOW`), the same memory through its address without cache, a jump into the kernel, a write to its own code, a machine-mode instruction (`csrw mstatus`). Each must be refused, and the fault must say the address.
5. Interrupts and task switches while in user mode: 60 s with two such programs and a kernel thread, on core 0, with their areas changed at each switch (`--wrap=vTaskSwitchContext`). Nothing damaged.
6. Floating point in user mode, in both programs at once.
7. A wild stack pointer, and a wild `gp`, set by the program just before an interrupt: is kernel memory damaged? If so, try a vector table of ours (`mtvt`) that first changes to a safe stack with `mscratch`, and say how much code it takes.
8. Times, average of 100,000: a call through `ecall` and back, and a direct one that also changes stacks; a task switch with and without changing the areas.

## Report

In `design.md` "Memory of a program", replacing what is there to be tested: the answers, the list of entries that worked, how many are left for a program's further pieces of memory (7.8), and the times. To Andre, in one message: does it work whole, in part (what stays open), or not; the times; and the pick for 5.1d2.

## Tests

None beyond the firmware. `make -C bringup protection` as the others there; the board through `scripts/board-lock.sh`.
