# `memory_more` (7.8e1)

Goal: a program gets more memory, for its library's `malloc`. After 7.8b3 and 7.8c3.

Decisions: DECISIONS "A program's memory grows in doubling pieces", "The small choices of `process` (7.8)"; `modules/kernel/process.md` "The plan of `process` (7.8)".

## How

- `CALL_MEMORY_MORE`: the addresses of the pointer and of the size. The first call gives `PROGRAM_MEMORY_FIRST` (new in the `platform_limits.h` of each platform, 7.27a: 64 KB, and 4 KB in `test/small`, if 7.27b is done), the second twice that, and so on, each twice the last one given. If there isn't that much, half, and half again, down to `PROGRAM_MEMORY_FIRST`; then `ERROR_NO_MEMORY`. The next call again tries twice what was given.
- `MEMORY_KEPT_FREE` (`platform_limits.h`, 7.27a) stays free, as in `ramdisk`. `memory_limit` counts it; a piece that would pass it is halved in the same way.
- `mem_alloc_area`, zeros, `code_add_memory` (7.8b3). Zeros because the memory was another program's. No area left: `ERROR_NO_MEMORY`.
- Pieces go back only at the program's end, after its last thread has left. `memory` in `info` counts them.
- Two threads at once: each gets its own piece; the size to try next is under the process's lock.

## Tests

`test/kernel/memory-more.c`, on both: the sizes; all bytes are zero and writable, also by calls; the end of a piece isn't the program's (`make test-memory`, protection); `memory_limit`; until the computer's memory is out, while another program goes on; the 13th area with protection; all is back after the end, a crash and a stop; 4 threads.

## Documents

`calls.md`, `process.md`. Code map.
