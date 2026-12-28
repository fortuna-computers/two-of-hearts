# Files as streams and blocks (7.5b2)

Goal: a file opened as a stream or as a block, and the calls of blocks. After 7.5b1.

Decisions: `modules/kernel/resolver.md` "Streams", "Blocks", "Only streams have a position", "Three ways to write a file as a stream", "A file is a block, and the resolver makes the rest", "The small choices of streams and blocks".

## Interface

`kernel/block.h`, `kernel/resolver/block.c`: `block_open`, `block_close`, `block_read`, `block_write`, `block_size`, `block_resize` with the signatures of `resolver.md`, "The calls of programs" (`block_map` is 7.5b4), `#define AT_END UINT64_MAX`, and `Error block_flush(Block *block)`. In `kernel/stream.h`: `stream_move`, with `FROM_START`, `FROM_HERE`, `FROM_END`, and `Error stream_flush(Stream *stream)`.

`kernel/resolver/bytes.h`, `.c`: reading, writing, size and resizing of an `OpenResource` at a position, with its turn. `stream.c` and `block.c` use only these, so 7.5b4 has one place where a mapped file is different.

## Rules

- `block_open`: a file or a `RESOURCE_BLOCK`; any other `ERROR_WRONG_TYPE`. A `RESOURCE_BLOCK` as a stream: `ERROR_WRONG_TYPE`. `OPEN_END` for a block: `ERROR_BAD_REQUEST`; `AT_END` does it.
- `OPEN_CREATE`, `OPEN_NEW` and `OPEN_EMPTY` go to the module, which does them already (`fs.c`, `ramdisk.c`). `OPEN_END` is ours.
- Two programs with one file have the same `Resource`, also if only one opened it to write. So `stream.c` and `block.c` check `how` themselves: any change without `OPEN_WRITE` is `ERROR_FILE_READ_ONLY`.
- The end of a write (`OPEN_END`, `AT_END`) is asked with `size` inside the writing turn. `block_write`, `block_resize` and `stream_write` of one file all take that turn, so an append never lands in the middle of another. They have no limit: a file doesn't wait for events.
- Stream of a file: reading at the end is `ERROR_STREAM_END`, and gives the new part if the file grew. A write moves the position by what went in; with `OPEN_END` the position is then the end.
- The position is read, used and moved in one step: a lock in the `Stream`, held during the call to the module. Not the resource's reading turn, or two programs reading one file would take turns.
- `stream_move`: before 0 or beyond 64 bits is `ERROR_BAD_REQUEST`; past the end is allowed, and a write there fills with zeros (`folder.md`). Not a file: `ERROR_NOT_SUPPORTED`.
- `block_read` past the end: `OK` with fewer bytes, or 0. A missing `write_at`, `resize` or `size`: `ERROR_NOT_SUPPORTED`. A missing `flush`: `OK`.
- `stream_wait`: a file is always ready.
- `do resolver read PATH` shows the start of a file.

## Tests

`test/kernel/file-streams.c`, on both, in `/tmp`, `/rom` and on a card (`card-files.h` or `memory-cards.h`):

- The three ways to write; `OPEN_NEW` on what exists; write, move, read back; the gap of zeros.
- One file as two streams and a block: each its position, each sees the other's bytes. One reads and may not write.
- The end: `ERROR_STREAM_END` twice, then another appends, then the new part.
- 4 threads that append 1,000 lines each through their own streams, and 2 through `AT_END`: all whole. 4 threads that read one shared `Stream`: each piece once.
- Removed and renamed while open; `/tmp` full in the middle: what went in; the card goes away.
- A folder, a database, a stream as a block; `/rom` to write.
- No leaks after 100 rounds. Also in `make test-threads`.

On the Nano, for `doc/`: MB/s of a 1 MB file read as a stream in pieces of 4 KB, from `/tmp` and a card, beside the module alone.

## Documents

`doc/internals/block.md`, new; `stream.md` (files, `stream_move`, `stream_flush`); `resolver.md`. Code map.
