# `res_info` and `block_from_stream` for programs (7.8b6)

Goal: programs ask what something open is, and get a block of a file that they have as a stream, such as an inherited `input`. After 7.5d, 7.8b3 and 7.8b4.

Decisions: `modules/kernel/resolver.md` "What is open can be described, and gives a block (7.5d)".

## Calls

```c
typedef struct {
    ResourceType type;
    uint64_t size;          /* bytes; 0 for what has none */
    int64_t changed;        /* microseconds since 1970, UTC; 0 if not a file or folder */
    bool executable, read_only;
    uint64_t id, device;    /* together: which file or folder. 0: none */
    char *path;             /* the program's memory, for the path it was opened with; NULL: not wanted */
    size_t path_size;       /* in: how much fits; out: what the path and its zero need */
} ResourceInfo;

Error res_info(Handle *handle, ResourceInfo *info);          /* HANDLE(x): a Stream, Block or Database */
Error block_from_stream(Stream *stream, Block **block);
```

- `ResourceInfo` is a struct of its own, in a header that programs include, filled from `Details` field by field, so that the kernel's may change. All its bytes are written, the gaps too: clear it first. It is copied in first, for `path` and `path_size`.
- **The path**: as given at the open, links not followed, and not corrected after a rename. `Shared` keeps a copy, made by each open call (7.8d2 uses the same one for `waits_for`; whichever task comes first adds it), so who inherits it gets the path of its parent's open. A block from a stream has the stream's; the stream of `db_subscribe` has `""`. One that doesn't fit: `ERROR_BAD_REQUEST`, with `path_size` and all the other fields filled in.
- `res_info` in `kernel/process/calls-resources.c` (7.8b5; create it if that isn't done): `handle_begin`, then `stream_info`, `block_info` or `db_info` by the type, `copy_out`. A `Keys`: `ERROR_WRONG_TYPE`.
- `block_from_stream` in `calls-blocks.c`: a new handle, of its own, with a `Shared` of its own. A bad address for the new handle: the program crashes and the block closes with it, as in `block_open`.
- Numbers in `calls.h`; the functions in `test/programs/resources.h`.

## Tests

`test/kernel/process-info.c`, on both:

- `sort < list.txt`: a child inherits only a stream of a file, as `input`. It gets the size, and reads the file from its end to its start through the block; then through the stream, whose position didn't move. With the file removed by the parent before. With a pipe as `input`: the type, and `ERROR_WRONG_TYPE` for the block.
- `> out.txt`: the child cuts its `output` with `block_resize`.
- Mapped from an inherited stream, with memory protection too; the stream closed before.
- The path: of an inherited stream, in a grandchild too; through a link; after a rename; one that just fits and one that just doesn't; NULL; of a block from a stream.
- Each type of handle; wrong, closed and `Keys` handles; bad addresses.
- 100 programs that end with such blocks open: no leaks.

## Documents

`calls.md`, `process.md` "What a program inherits", `block.md`. Code map.

## Open

Nothing.
