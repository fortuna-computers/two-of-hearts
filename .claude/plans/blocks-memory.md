# Blocks in memory, and mapping (7.5b4)

Goal: the shared memory that programs will create, and `block_map`, also of files. After 7.5b2.

Decisions: `modules/kernel/resolver.md` "Blocks", "A mapping lasts until the block is closed", "The plan of streams and blocks (7.5b)".

## Interface

In `kernel/block.h`: `Error block_map(Block *block, void **memory);`.

`kernel/memory-block.h`, `kernel/resolver/memory-block.c`, with the same life as the streams of 7.5b3 (`memory_stream_use` there says why; if 7.5b3 isn't done, it is explained in its plan):

```c
Error memory_block_create(size_t size, Resource **resource); /* zeros */
void memory_block_use(Resource *resource);
void memory_block_remove(Resource *resource);
```

New error: `ERROR_BLOCK_MAPPED` ("its size can't change while a program has it mapped").

## Mapping

`OpenResource` gets a mapping: the memory, its size, how many `Block`s have it, whether it may have to be saved, and a lock.

- A resource with `map` (a block in memory, later the screen): its pointer. Without `map`, a file: the resolver reads it into memory. A `RESOURCE_BLOCK` without `map`: `ERROR_NOT_SUPPORTED`.
- A `Block` counts once, however often it calls `block_map`, which gives the same pointer. It lasts until `block_close`.
- A file is read once, inside the writing turn; the next to map it get the same memory. It must leave `MEMORY_KEPT_FREE` (`platform_limits.h`, 7.27a) free: `ERROR_NO_MEMORY`. Size 0 gives a pointer that isn't NULL.
- From then on every read and write by calls, as stream or block, uses the memory, in `bytes.c` (7.5b2), with the mapping's lock held for the copy. A write past the end, `block_resize`, and opening with `OPEN_EMPTY` or `OPEN_END` that would change the size: `ERROR_BLOCK_MAPPED`. `OPEN_EMPTY` is done by the module's `open`: check before it, when the file is already open and mapped, or the module would cut it.
- **Saving**: if a `Block` with `OPEN_WRITE` mapped it, or a call wrote to it. At `block_flush` or `stream_flush` of anyone who may write, and when the last `Block` that mapped it closes. It reads the file in pieces of 4 KB and writes only those that differ, so an unchanged file isn't written and keeps its date; then `flush` of the module. Inside the writing turn.
- `block_close` always closes. A save that fails is its error, and the memory is freed. A program that crashed: `process` closes its blocks in the same way, so what it wrote is saved.
- Someone writes to the memory during a save: that piece may go half old, half new, and the next save corrects it. Say it in `doc/`.
- The device goes away: calls are `ERROR_GONE`, but the memory stays until the last `Block` that mapped it closes, since programs have the pointer. So the mapping belongs to the `OpenResource`, not to the module's `Resource`. The `map` of a module has the opposite problem: its memory would go with the device. For blocks in memory the owner never leaves; the screen settles it in 7.17 (OPEN_QUESTIONS).
- `OPEN_READ` and `block_map`: nothing stops the program from writing through the pointer. What it writes is seen by the others, and saved only if one of them may write.

Blocks in memory: `block_resize` keeps the contents and fills with zeros; refused while mapped. A write past the end makes it bigger, as in a file. `MEMORY_KEPT_FREE` stays free.

## Tests

`test/kernel/memory-blocks.c` and `test/kernel/mapped-files.c`, on both; files in `/tmp` and on a card:

- Create, write, read, grow, shrink; mapped by two, both see each write; refused changes of size; allowed again after both closed. Removed while mapped.
- A file mapped by two and read by a stream: the same bytes, both ways. Flush, then the module's own bytes. The last close saves; the first doesn't.
- Unchanged: the date stays, and the module's `write_at` isn't called (a module of the test counts). One byte changed: one piece written.
- Mapped to read only: never saved. Opened again with `OPEN_EMPTY` while mapped: refused, and nothing was lost.
- Not enough memory; size 0; removed and renamed while mapped; the card goes away, and the pointer still works until the close.
- A save that fails, on a card that doesn't answer.
- 4 threads that open, map, change their own part and close, 100 times: nothing lost. No leaks. Also in `make test-threads`.

## Documents

`doc/internals/block.md`: mapping and saving; `doc/internals/memory-block.md`, new; `resolver.md`: `map`. Code map. `STATUS.md`: streams and blocks are done; 7.5c1 is next.
