# The calls for blocks, and mapping (7.8b3)

Goal: programs use blocks, shared memory included. After 7.8b2 and 7.5b4.

Decisions: `modules/kernel/resolver.md` "Blocks", "A mapping lasts until the block is closed"; DECISIONS "The small choices of `process` (7.8)" (12 areas).

## Calls (`kernel/process/calls-blocks.c`)

`block_open`, `block_close`, `block_read`, `block_write`, `block_size`, `block_resize`, `block_map`, as in 7.8b1. On the board a position of 64 bits takes two of the gate's six values, so `block_read` and `block_write` use exactly six; the library divides it, in the same way on both platforms (low, high).

## Memory that a program was given

New in `platform.h`, also for 7.8e1:

```c
/* From now on the program may read this memory, and write it if so. The same start twice counts
 * twice. ERROR_NO_MEMORY: with protection, no area is left, or it isn't a power of two aligned to
 * itself. Not for a Code whose program has ended. */
Error code_add_memory(Code *, void *start, size_t size, bool write);
void code_remove_memory(Code *, void *start);

/* As mem_alloc, for code_add_memory: size becomes the area's. */
void *mem_alloc_area(size_t *size);
```

- `code_owns_memory` looks there too, and `platform/pc/checks.c` through it: otherwise `make test-memory` refuses a mapped block.
- PC: only the list. Nano without protection: the same. With it (5.1d2): one entry each, `NAPOT`, at most 12, written when the program is entered and when a thread of it comes in.
- If 5.1d2 isn't done yet, its plan gets a line: "the areas of `code_add_memory`".
- Mapped memory comes from `memory-block.c` and from the mapping of files (7.5b4): both take it from `mem_alloc_area`, which without protection only calls `mem_alloc`. The rounding costs up to twice the memory: say it in `doc/`.
- The screen's `map` (7.17) isn't of this kind; its design settles it.

`block_map` by a program: the block's mapping, then `code_add_memory`, whose error leaves the block open and not mapped for this program. When the handle goes (close, end): `code_remove_memory` before the block closes. A program that uses the pointer afterwards crashes alone.

`OPEN_READ`: the area is only for reading. Stricter than 7.5b4, where nothing stops the write; correct `block.md`.

This settles OPEN_QUESTIONS "What a mapped block needs for memory protection": remove it.

## Tests

- `test/platform/code.c`: a given memory is owned, and after the removal not; counted twice; only to read; 13 areas with protection.
- `test/kernel/process-blocks.c`: every call; positions over 4 GB; two programs with the same block see each other's writes, without calls; one crashes, the other goes on; a mapped file, saved when the last one ends, also by a crash; a mapped buffer as the memory of `stream_read`; the pointer after the close: a crash, in `make test-memory`, and on the board with protection.

## Documents

`calls.md`, `block.md`, `platform.md`, `process.md`. Code map.
