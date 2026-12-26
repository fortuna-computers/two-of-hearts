# 4.2g Kshell's commands on the system: `ps`, `tasks`, `heap`, `ram`, `wram`

**Goal:** kshell shows the programs, the threads and the memory. After 4.2d (4.2f isn't needed).

**Decisions:** DECISIONS "Kshell: how it is built (4.2)", "Kshell shows what a process is doing, not only its numbers".

## Interface
For `ps`, in `kernel/program.h`; it takes no lock once `threads_freeze` was called (4.2h uses the same flag as `parts_crashed`; until then a parameter or a small function of `program.c` is enough):

```c
typedef struct {
    int number;
    char name[32];
    const Thread *thread; /* to find it in threads_list */
    bool ending;
} ProgramInfo;
/* Fills at most size entries and returns how many programs there are. */
size_t programs_list(ProgramInfo *list, size_t size);
```
The list is followed with `mem_accessible` and stops at 1,000.

## Behavior (`kshell/commands-system.c`)
- `ps`: number, name, processor time, stack used and total, `ending`. Joined with `threads_list` by `thread`. `ps 12`: the same for one, a value per line. What it waits for, its memory and what it has open come with 7.8; say nothing about them.
- `tasks`: all threads, by processor time, the most first: name, priority (low, normal, high, or `-` for those that aren't ours), time, percent of the time since the start, stack used and total. Unknown values as `-`. Room for 64; more are counted in the last line.
- `heap`: total, free, largest free piece, each in bytes and KB or MB.
- `ram ADDRESS [BYTES]`: 256 bytes if not said, at most 64 KB; 16 a line, with the address, the hexadecimal and the letters. Every 16 bytes are checked with `mem_accessible`: a line that can't be read says so, and the rest goes on. The address is hexadecimal, `0x` optional; the number of bytes is decimal, or hexadecimal with `0x`. Copy the line's bytes first, then format them.
- `wram ADDRESS BYTE...`: up to 16 hexadecimal bytes. All are checked before the first is written. It prints the line before and after.
- All work after a crash.

## Tests
- `test/kshell/system.c`, also on the board: `ram` of a known array compared whole, one that crosses into forbidden memory, NULL, the last address (no overflow); `wram`, and on a constant (refused, nothing written), a wrong byte, 17 bytes; `heap` before and after 1 MB; `tasks` with a thread of the test in it.
- `test/pc/kshell-system.c`: `ps` with none, two running and one paused; `ps` of a number that doesn't exist.
- `make test`, `make test-threads`, `make test-memory`.

## Documentation
`doc/user/kshell.md`: the commands. `kernel-programs.md`: `programs_list`.

## Open
Nothing.
