# block.h

Reads and writes any part of what is at a path (`kernel/block.h`): a file, or a block that a module gives.
Each call says where, so a block has no position to share. A database is read and written as a file with its
[text](database.md#as-text). Programs [have it too](#from-a-program).

To go through a file from start to end, or to use the same code for a file and a device, open it as a
[stream](stream.md). A file can be open in both ways at once, and all see each change at once.

The blocks of the OS are those that somebody creates in [`/shared`](ipc.md), which are [in memory](memory-block.md),
the bytes of a card, [`/dev/sd/data`](fs.md#the-raw-card), only to read, the registers of an
[I2C chip](i2c.md#registers), and the monitor: its characters, [`/dev/screen/text`](screen.md#devscreentext),
its [two pictures](screen.md#two-pictures), `/dev/screen/pixels0` and `pixels1`, a
[screenshot](screen.md#devscreenscreenshot), and the [colors](screen.md#devscreenpalette) of that.

- [Who writes at the same time](#who-writes-at-the-same-time)
- [Mapping](#mapping)
- [From a program](#from-a-program)
- [Errors](#errors)
- [Functions](#functions)
- [Inside: bytes.h](#inside-bytesh)
- [Inside: mapping.h](#inside-mappingh)

## Who writes at the same time

For each file, one thread changes it at a time, whether it writes to a stream, writes to a block or changes the
size. The others wait in order of arrival. So a write at the end never lands in the middle of another.

There is no time limit, since the one that writes never waits for an event. Only threads of
[`thread_create`](platform.md) can wait: in any other, it is a kernel crash if somebody else is writing.

Reading doesn't wait for this turn. A flush does, if the file is mapped.

## Mapping

[`block_map`](#block_map) gives a pointer to all the contents. All who map the same file or block get the same
memory, and so do the calls, also those of streams: each sees at once what the others write. It lasts until the
`Block` is closed, and there is no other way to give it back. Whoever has the pointer must be done with it, in
all threads, before that.

**The size** can't change while anybody has it mapped. A write past the end, another size in `block_resize`, and
opening with `OPEN_EMPTY` are `ERROR_BLOCK_MAPPED`, and nothing changes. A stream with `OPEN_END` opens, but its
writes are refused.

**A file** is read into memory by the first who maps it, whole. That must leave
[`MEMORY_KEPT_FREE`](platform.md#platform_limitsh) free, or it is `ERROR_NO_MEMORY`. It is saved:

- at a `block_flush` or `stream_flush` of anyone who opened it with `OPEN_WRITE`
- when the last `Block` that mapped it closes, whoever that is

A save reads the file again, in pieces of 4 KB, and writes only those that differ. So a file that nobody changed
isn't written, and keeps its date.

- If all who mapped it opened it only to read, and no call wrote to it, it is never saved. Nothing stops the kernel
  from writing through such a pointer, but a program [may not](#from-a-program).
- What somebody writes through the pointer during a save may go to the disk half old and half new. The next save
  corrects it.
- Unlike `replace`, a save isn't all or nothing: a power cut in the middle leaves some pieces new and some old.
- If the device goes away, the calls are `ERROR_GONE`, but the memory stays until the last `Block` that mapped
  it closes. What wasn't saved is lost, and that close says `ERROR_GONE`.
- A mapped file can't be opened as a [database](database.md#a-file-as-text-and-as-a-database), nor the reverse:
  `ERROR_FILE_OPEN`.

**The memory** of a file, and that of a block [in memory](memory-block.md), come from
[`mem_alloc_area`](platform.md#mem_alloc_area). On the Nano that rounds them up to a power of two, so they take up to
twice their size, mapped by a program or not: 1.1 MB takes 2. What must stay free is counted with that. Without
[memory protection](nano.md#memory-protection), and on the emulator, they take only what they need.

## From a program

Programs have `block_open`, `block_close`, `block_read`, `block_write`, `block_size`, `block_resize`, `block_map` and
`block_from_stream`, as they are [below](#functions). They are [calls 29 to 35](calls.md#call-29-block_open) and
[41](calls.md#call-41-block_from_stream). In place of `block_flush` they have [res_flush](calls.md#call-37-res_flush), in
place of `block_info` [res_info](calls.md#call-40-res_info), and a [lock](process.md#locks) for blocks that they share. What
is different:

- A `Block *` is only a number, a [handle](process.md#what-a-program-has-open). One that is wrong or already closed
  is `ERROR_BAD_REQUEST`, in every call.
- An address that isn't the program's ends it as a crash. The block goes on for the others.
- **Mapped memory is the program's** until it closes the block, also for its other calls: a `stream_read` can put
  its bytes there. Only the size of the block counts, not what was rounded up.
- If another thread closes the block during a call that uses its memory, the block stays open until that call has ended
  ([Threads](process.md#threads)). What can't be saved then is in the log.
- After the close, using the pointer ends the program as a crash, and nobody else is hurt. But if the program has
  the same thing mapped through another `Block`, the pointer is good until that one closes too.
- Without `OPEN_WRITE` the memory is only for reading, and a write ends the program. If the program also has it
  mapped with `OPEN_WRITE`, it may write until both are closed.
- On the Nano a program can have at most 8 things mapped at once, the number of areas that the processor has left.
  The next `block_map` is `ERROR_NO_MEMORY`. After that error the block stays open and works, but its size can't change
  until it is closed.
- A program that crashes, or is stopped, closes what it had open, and a mapped file is saved then too.

The emulator stops none of these accesses, except in `make test-memory`, and neither does a Nano without memory
protection: there a pointer after the close may still seem to work. The calls check their addresses everywhere.

Two programs share memory by mapping the same block of [`/shared`](ipc.md), or one that a parent
[gave its child](process.md#what-a-program-inherits):

```c fragment
Block *block;
void *memory;

if (block_open("/shared/picture", OPEN_WRITE, &block) == OK) {
    if (block_map(block, &memory) == OK)
        ((volatile uint32_t *)memory)[0] = 1; /* the others see it at once */
    block_close(block);
}
```

## Errors

Besides those of [`resolver_open`](resolver.md#resolver_open) and the module's own, such as
`ERROR_FILE_NO_SPACE`:

| Error | |
|---|---|
| `ERROR_FILE_READ_ONLY` | a change, and it was opened without `OPEN_WRITE` |
| `ERROR_FILE_TOO_BIG` | it would end beyond 64 bits, or what the card can have |
| `ERROR_BLOCK_MAPPED` | a change of size, and somebody has it [mapped](#mapping) |
| `ERROR_FILE_OPEN` | `block_map`, and somebody has the file open as a [database](database.md#a-file-as-text-and-as-a-database). [`block_from_stream`](#block_from_stream) |
| `ERROR_GONE` | the device went away. In a program, also: another thread closed the handle |
| `ERROR_NOT_SUPPORTED` | the module can't do this with its block |
| `ERROR_STOPPED` | the program is being stopped, while it waited to write. The program never sees it |
| `ERROR_BAD_REQUEST` | no memory given for a size that isn't 0 |

## Functions

### block_open

```c fragment
Error block_open(const char *path, unsigned how, Block **block);
```

`how` is that of [`resolver_open`](resolver.md#resolver_open), without `OPEN_END`, which is
`ERROR_BAD_REQUEST`: use `AT_END`. A folder or stream is `ERROR_WRONG_TYPE`. A database is opened
[as text](database.md#as-text), with errors of its own, and so is a file to write that somebody has open
[as a database](database.md#a-file-as-text-and-as-a-database). `OPEN_EMPTY` waits for its turn, as
[any change](#who-writes-at-the-same-time). After an error `*block` is NULL.

### block_from_stream

```c fragment
Error block_from_stream(Stream *stream, Block **block);
```

A block of the file that a [stream](stream.md) has open, for who has no path, such as a program that inherits its
input. It may write if the stream may.

- It is independent: the position of the stream doesn't move, and either can close first.
- The file isn't emptied again if the stream was opened with `OPEN_EMPTY`, and `OPEN_END` counts only for the stream.
- It works also after the file was removed or renamed.
- What isn't a file is `ERROR_WRONG_TYPE`: a pipe, a device, a database.
- `ERROR_FILE_OPEN`: the stream has [a text of its own](database.md#a-file-as-text-and-as-a-database), because it was
  opened to write while somebody had the file open as a database. That text is only the stream's.

After an error `*block` is NULL.

### block_close

```c fragment
Error block_close(Block *block);
Error block_abandon(Block *block);
```

Waits for the calls that other threads have in progress on it. No call may begin on it from then on.

It always closes. An error says that this was the last one with the file mapped, and that it couldn't be
[saved](#mapping), or that the [text of a database](database.md#as-text) couldn't. `block_abandon` is the same, but
doesn't save that text: it is for a program that crashed. A mapped file is saved also then.

### block_read

```c fragment
Error block_read(Block *block, uint64_t position, void *to, size_t size, size_t *got);
```

At the end it is `OK` with fewer bytes than asked, or 0. `got` can be NULL.

### block_write

```c fragment
#define AT_END UINT64_MAX

Error block_write(Block *block, uint64_t position, const void *from, size_t size,
                  size_t *written);
```

Returns when all is in. Past the end, the gap is filled with zeros. `AT_END` finds the end and writes there, in
one step. After an error `*written`, which can be NULL, says how much went in; that stays.

```c fragment
Block *block;

if (block_open("/sd/log.txt", OPEN_WRITE | OPEN_CREATE, &block) == OK) {
    block_write(block, AT_END, "started\n", 8, NULL);
    block_close(block);
}
```

### block_size

```c fragment
Error block_size(Block *block, uint64_t *size);
```

### block_may_write

```c fragment
bool block_may_write(const Block *block);
```

Whether it was opened with `OPEN_WRITE`. Only for the kernel, which gives a program its mapped memory in the same way.

### block_info

```c fragment
Error block_info(Block *block, Details *details);
```

What it is, as [`stream_info`](stream.md#stream_info).

### block_resize

```c fragment
Error block_resize(Block *block, uint64_t size);
```

Cuts it, or adds zeros. If they don't fit, nothing changes.

### block_flush

```c fragment
Error block_flush(Block *block, int *bad_line);
```

Returns when what was written would survive a power cut. `OK` if the module has nothing to do. It saves a
[mapped](#mapping) file, if this `Block` has `OPEN_WRITE`, and the [text of a database](database.md#as-text) that was
written here. `bad_line` is that of [`stream_flush`](stream.md#stream_flush).

### block_map

```c fragment
Error block_map(Block *block, void **memory);
```

Gives the memory with all the contents, until `block_close`: see [Mapping](#mapping). Called again, it gives the
same pointer. With size 0 there is a pointer too, to nothing. After an error `*memory` is NULL. A block whose
module has no `map`, or a database, is `ERROR_NOT_SUPPORTED`; a file never is. A file that ends before its size says is
`ERROR_FILE_DAMAGED`.

```c fragment
Block *block;
void *memory;

if (block_open("/sd/scores", OPEN_WRITE, &block) == OK) {
    if (block_map(block, &memory) == OK)
        ((uint32_t *)memory)[3]++;
    block_close(block); /* saves it */
}
```

## Inside: bytes.h

`kernel/resolver/bytes.h` has what blocks and files as streams share: reading, writing, size, resizing and
flushing what is open, at a position, with the turn to write. `stream.c` and `block.c` reach the module's
`read_at`, `write_at`, `size`, `resize` and `flush` only through it. They check `OPEN_WRITE` themselves, since
all who have a file open share one resource, also those who only read.

With a `Draft`, the [text of a database](database.md#as-text), they use that instead, and need no turn.
[`bytes_open`](database.md#inside-drafth) decides who gets one. It also does what `OPEN_EMPTY` asks, with a change of
size, since the module's `open` would empty the file under a database or a mapping.

`resource_info` is behind `stream_info`, `block_info` and `db_info`. What `block_from_stream` needs of a `Stream` is in
`kernel/resolver/stream-share.h`.

A `write_at` that says `OK` without taking all is a kernel crash.

## Inside: mapping.h

`kernel/resolver/mapping.h` has the `Mapping`: the memory, its size, how many `Block`s have it, and whether it may
have to be saved. There is one in each open resource, and not in the module's, since it must outlive the device.
`bytes.c` asks it first, in each call.

- It changes only with the turn to write and its own lock, so either is enough to look at it. The calls copy with
  the lock.
- A save has only the turn, so who reads doesn't wait for the disk.
- After the file, the memory has 4 KB more, where a save reads each piece. So a save never fails for lack of
  memory.
- `mapping_memory` gives the memory, also that of `memory-block.c`: from `mem_alloc_area`, so that a program can get
  it with [`code_add_memory`](platform.md#code_add_memory). The `map` of any other module must give such memory too,
  or `block_map` is `ERROR_NO_MEMORY` for programs on the Nano.
- A file is mapped only if it has no `FileDatabase`, and the reverse. Both are looked at under the lock of the
  updates of the open resource, which is taken before the turn.
