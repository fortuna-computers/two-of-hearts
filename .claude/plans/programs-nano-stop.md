# Programs on the Nano: stop and pause (5.1c3)

Goal: `code_stop`, `code_pause` and `code_resume`, also for a program stuck in a loop, and the kernel's program tests on the board. After 5.1c2.

Decisions: `modules/kernel/platform.md` "Programs on the Nano (5.1c)".

## How it works

All the kernel's threads are on core 0. So while `code_stop` runs, the program isn't running: FreeRTOS has saved its registers on its stack, as an `RvExcFrame`, and the first word of its task (`pxTopOfStack`) points there. Every switch goes through an interrupt, so it is always that frame (`vPortYield`, `rtos_int_enter`). Read in IDF 6.1, not tried.

## Step 1: the trial

Only `code_stop`, by hand, on `stuck` and on `call-loop`, before anything else. If the program doesn't come back to `code_run`, stop here and report to Andre what the frame had.

- With core 0's interrupts masked: `stopping` true. If `t` is `in_program` and isn't the current thread, `mepc` of its frame becomes `leave_program` (5.1c2) and `in_program` false. The program continues there when its turn comes.
- If it isn't in the program: wake it, as `thread_wake`, and the gate leaves at the end of the call.
- The masked parts of the gate (5.1c1) make `in_program` always agree with the stack in use.
- If called on core 1: `kernel_crash`, since the program may be running at that moment.

## Step 2: pause

- `code_pause`, masked: `pausing` true; if `in_program`, `vTaskSuspend`. Otherwise the gate suspends its own thread on the way back, before `in_program`, checking `pausing` again after each time it wakes; `code_run` does the same before the first instruction.
- `code_resume`: `pausing` false, and `vTaskResume` if it was suspended by us. A flag says so: a thread that sleeps for ever in a call also looks suspended to FreeRTOS, and must not be resumed.
- `code_stop` of a paused one resumes it too.
- A wake that comes during a pause must not be lost, nor end the pause (`test_wake_kept`).
- `thread_sleep` in a call goes on during the pause.

## Step 3: tests

- `test/pc/pause.c` and `stuck.c` go to `test/platform/`, for both. `stuck` can't run under ThreadSanitizer: `tests.txt` gets a mark for it, which `test-threads` skips and the board ignores.
- What is left of the stops in `test/pc/code.c` goes to `test/platform/code.c`.
- `programs` loses its `skip`. It has never run on the board: expect small things, such as the size of the list of threads, and lines of a crash without names (compare them by table, as in 5.1c2).
- `introspection`: its programs, if they are only the PC's today, on the board too.
- Kshell on the board: a stuck program, kshell opened over the cable, `ps`, closed, and the program goes on. In `tests.txt`, with `keys=`.
- The limit of 5 minutes for all: write the time in the commit. `test_many` starts 1,000 programs; fewer on the board if it takes over 10 s.

## Documents

`platform.md` (the paragraph "Programs run only on the PC so far" goes), `nano.md`, `kernel-programs.md` ("So far programs exist only on the emulator"), `modules/kernel/programs.md` (Code map), `design.md` (the note for 5.1c in "Platforms" goes). STATUS: the Nano runs programs.

## Open

- A low-priority program never runs while a stuck one of higher priority does, so its stop waits. All have the same priority until 7.8.
