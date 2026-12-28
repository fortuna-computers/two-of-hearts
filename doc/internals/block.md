# block.h

Reads and writes any part of what is at a path (`kernel/block.h`): a file, or a block that a module gives.
Each call says where, so a block has no position to share. It is for the kernel: programs can't use it yet.

To go through a file from start to end, or to use the same code for a file and a device, open it as a
[stream](stream.md). A file can be open in both ways at once, and all see each change at once.

No module of the OS gives a block yet, and mapping one into memory isn't built.

- [Who writes at the same time](#who-writes-at-the-same-time)
- [Errors](#errors)
- [Functions](#functions)
- [Inside: bytes.h](#inside-bytesh)

## Who writes at the same time

For each file, one thread changes it at a time, whether it writes to a stream, writes to a block or changes the
size. The others wait in order of arrival. So a write at the end never lands in the middle of another.

There is no time limit, since the one that writes never waits for an event. Only threads of
[`thread_create`](platform.md) can wait: in any other, it is a kernel crash if somebody else is writing.

Reading doesn't wait for this turn.

## Errors

Besides those of [`resolver_open`](resolver.md#resolver_open) and the module's own, such as
`ERROR_FILE_NO_SPACE`:

| Error | |
|---|---|
| `ERROR_FILE_READ_ONLY` | a change, and it was opened without `OPEN_WRITE` |
| `ERROR_FILE_TOO_BIG` | it would end beyond 64 bits, or what the card can have |
| `ERROR_GONE` | the device went away |
| `ERROR_NOT_SUPPORTED` | the module can't do this with its block |
| `ERROR_STOPPED` | the program is being stopped, while it waited to write |
| `ERROR_BAD_REQUEST` | no memory given for a size that isn't 0 |

## Functions

### block_open

```c fragment
Error block_open(const char *path, unsigned how, Block **block);
```

`how` is that of [`resolver_open`](resolver.md#resolver_open), without `OPEN_END`, which is
`ERROR_BAD_REQUEST`: use `AT_END`. A folder, database or stream is `ERROR_WRONG_TYPE`. After an error `*block`
is NULL.

### block_close

```c fragment
Error block_close(Block *block);
```

Waits for the calls that other threads have in progress on it. No call may begin on it from then on.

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

### block_resize

```c fragment
Error block_resize(Block *block, uint64_t size);
```

Cuts it, or adds zeros. If they don't fit, nothing changes.

### block_flush

```c fragment
Error block_flush(Block *block);
```

Returns when what was written would survive a power cut. `OK` if the module has nothing to do.

## Inside: bytes.h

`kernel/resolver/bytes.h` has what blocks and files as streams share: reading, writing, size, resizing and
flushing what is open, at a position, with the turn to write. `stream.c` and `block.c` reach the module's
`read_at`, `write_at`, `size`, `resize` and `flush` only through it. They check `OPEN_WRITE` themselves, since
all who have a file open share one resource, also those who only read.

A `write_at` that says `OK` without taking all is a kernel crash.
