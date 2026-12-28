# `process` absorbs the list of programs (7.8a1)

Goal: `kernel/program.c` and `kernel/calls.c` become the module `process`, with the same behavior. Only names and places change, so that everything after builds on one struct.

Decisions: `modules/kernel/process.md` "`process` absorbs `program.c` (7.8a)".

## Steps

1. Move, with `git mv`:

| From | To |
|---|---|
| `kernel/program.h` | `kernel/process.h` |
| `kernel/program.c` | `kernel/process/process.c` |
| `kernel/program_internal.h` | `kernel/process/process_internal.h` |
| `kernel/calls.c` | `kernel/process/calls.c` |

`kernel/calls.h` stays: programs include it. Check that the Makefile and `platform/nano/kernel.cmake` find the new folder.

2. Rename:

| Now | Then |
|---|---|
| `Program`, `ProgramInfo`, `ProgramEnd`, `ProgramEndedEvent` | `Process`, `ProcessInfo`, `ProcessEnd`, `ProcessEndedEvent` |
| `PROGRAM_FINISHED`, `_CRASHED`, `_STOPPED` | `PROCESS_FINISHED`, `_CRASHED`, `_STOPPED` |
| `program_start` | `process_start_file`: from a file already in memory, for the kernel and tests. `process_start` is the call of 7.8a3 |
| `program_stop` | `process_end`: "stop" will be the request in `signals` |
| `programs_init`, `_pause`, `_resume`, `_list`, `_stop` | `processes_init`, `_pause`, `_resume`, `_list`, `_end` |
| `program_finish`, `program_crash`, `program_memory_ok` | `process_finish`, `process_crash`, `process_memory_ok` |

`Code` and the `code_` functions are about the file loaded: they stay. So do the log's lines (`program: ERROR: hello (3) crashed...`), which `scripts/pc_link/functions.py` reads, and kshell's texts.

3. Users (`git grep`): `kernel/stop.c`, `kshell/`, `platform/pc/start-program.c`, the comment in `platform.h`, `test/kernel/`, `test/platform/stuck.c`, `test/pc/`, `test/nano/`. `test/kernel/programs.c` becomes `processes.c`.
4. A function for the calls to come, in `process_internal.h`: `Process *process_self(void)`, the one that the current thread runs, or NULL. The list is searched for the thread; a pointer kept by the thread comes with 7.8d2.

## Tests

The present ones, renamed; no test loses a check. New: `process_self` in a kernel thread is NULL, and inside a call it is the right one. `make test-all`, and the board's if the board is there.

## Documents

- `doc/internals/kernel-programs.md` becomes `process.md`; correct the links to it (`git grep kernel-programs`).
- `modules/kernel/programs.md`: its Code map, with the new names, and its decisions go into `process.md`, and the file is deleted. `CLAUDE.md` doesn't name it; `design.md` and others do.
