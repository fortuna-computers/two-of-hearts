# Programs

The list of running programs and the numbered kernel calls: the base on which the module `process` (`design.md` "The kernel modules", task 7.8) will be built. What each does: `doc/internals/kernel-programs.md`, `calls.md`. Why it is so: DECISIONS "Programs and the gate (6.2)". Loading and running are the platform's ([Platform](platform.md)).

## Code map

| File | What it has |
|---|---|
| `kernel/program.h`, `program.c` | The list: starts, stops and pauses programs, and tells how they ended |
| `kernel/calls.h` | The numbers of the calls; programs include it |
| `kernel/calls.c` | The table from number to function, the calls, and the check of addresses (`program_memory_ok`) |
| `kernel/program_internal.h` | Shared by those two `.c` only: `Program`, and how a call ends its program |
| `platform/pc/start-program.c` | The emulator's `--program`: reads the file, starts it, logs its end |
| `test/programs/program.h` | The calls as functions, for the test programs, until the SDK |
| `test/programs/hello.c` | The example of `make run PROGRAM=hello` |
| `platform/pc/code.c`, `code_owns_memory` | Whose memory it is. A call that gives a program more memory must tell it, or `make test-memory` refuses that memory |
| `test/kernel/programs.c` | The list and the calls; only common code, but not for the board yet (`skip`) |
| `test/pc/stuck.c` | Stuck programs, also through the list |
| `test/pc/calls.sh` | `calls.h` and `doc/internals/calls.md` must agree |

## Decisions

- **2026-12-26, A program stays on the list until its ended event has returned (6.2b).** So `programs_stop` waits for the event too, and nothing of a program runs once the drivers stop. `program_stop` already answers false by then.
- **2026-12-26, The first thing that ends a program is the one reported (6.2b).** A program stopped just before it calls exit is stopped, and the other way around. A fault of the processor is always told as a crash.
- **2026-12-26, `programs_init` comes before the drivers start, and a stop before it still counts (6.2b).** Ctrl-C can come while the kernel starts, and `--program` must then start nothing.
- **2026-12-26, A program that had crashed or called exit when the pause came still ends during it (4.2b).** Its event comes too. None of its own instructions runs any more, and holding it back would need code of its own.
