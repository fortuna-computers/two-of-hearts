# `pc-link` in `/proc` (7.8e5)

Goal: the PC's side of the link is a parent like any other: a number, `info` and `signals`. After 7.8c2 and 7.8c3.

Decisions: DECISIONS "`pc-link` has a folder in `/proc`, kshell doesn't (7.8)".

## How

- A `Process` without a program: no `Code`, no thread. `Error process_add_module(const char *name, int *number)`, called by `pc-link` when it starts (`requests_start`). It never ends.
- `info`: `name` `pc-link`, `path` `""`, `state` `running`, `memory` 0, `parent` 0, `cpu` -1. `settings` isn't there.
- `signals`: "stop" to it is kept, never an end. It counts as opened from the start.
- Removing it, `pause` in it, `process_end`: `ERROR_NOT_SUPPORTED`. `processes_pause`, `processes_end` and the ones that count programs skip it; `processes_list` marks it, and kshell's `ps` shows it as `kernel`.
- **Its handles**: the table of 7.8b1 works with this `Process`. For 3.5c, which will make the calls of resources from the PC, `calls-*.c` must be split where they aren't yet: a function with the kernel's memory, and around it the one that checks the program's. This task checks that and splits what is missing, without a new request over the link.
- `void process_forget_all(int number)`: closes its handles, releases its locks and ends its children with `ends_with_parent`, when the link is lost (`requests_forget`). Its `signals` is emptied.

The numbers: it takes one, usually 1. Tests that expect the first program to be 1 change.

## Tests

`test/kernel/process-module.c`, on both: every row of `info`; what is refused; a child of it that ends is told in `signals`; `process_forget_all` with handles open and children of both kinds; the computer stops with it there. `test/pc/pc-link-tool.sh`: `do resolver find /proc/1/signals`.

## Documents

`process.md`, `pc-link.md`. Code map. `STATUS.md`: `process` is built, but for 7.8e4; what waited for it: `ipc` for programs (7.6b), 3.5c, 4.3, 7.9d.
