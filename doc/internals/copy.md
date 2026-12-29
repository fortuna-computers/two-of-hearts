# copy.h

Copies and moves files and links between any two places, such as `/tmp` and `/sd` (`kernel/copy.h`). It is above
the [resolver](resolver.md), whose calls it uses, so it knows no module by name. It keeps nothing between two calls.

For the kernel only: programs will have [`file_copy` and `file_move`](../user/api.md#copying-and-moving-files),
which aren't built yet. Folders aren't copied or moved yet either: `ERROR_FILE_IS_FOLDER`.

- [Copying](#copying)
- [Moving](#moving)
- [What is refused](#what-is-refused)
- [Errors and power cuts](#errors-and-power-cuts)
- [Speed](#speed)
- [Functions](#functions)

## Copying

A copy is made beside its final place as `song.mp3.copying`, and gets its name when it is whole, so nobody ever
sees half a file under that name. If that name is taken, it is `song.mp3.copying2`, and so on. A long name is cut before
`.copying`, so that the whole has at most 255 bytes.

- The contents go in pieces of [`COPY_BUFFER_SIZE`](platform.md#platform_limitsh), and are flushed before the copy
  gets its name.
- It keeps the marks `executable` and `read_only`, and gets the current date.
- If `from` is a link, what it leads to is copied.
- With `replace`, the old file stays until the new one takes its place. Who has the old one open goes on with it.
- The original isn't locked. If somebody writes to it meanwhile, the copy may have some of that and not the rest.

## Moving

- **Inside one device** only the name changes, with [`db_move`](database.md#db_move). It takes the same time for any size.
- **Between two devices** it is a copy that keeps the date too. Then the card of `to` is saved, with the `flush` of its
  [folder](fs.md#saving), and only then is the original removed, also if it is `read_only`.
- A link is moved itself, and leads to the same text as before. A relative one may then lead somewhere else.
- `from` and `to` may be the same name in other capitals.

## What is refused

Before anything is copied:

| | |
|---|---|
| Something at `to`, without `replace` | `ERROR_FILE_EXISTS` |
| `from` is a folder, or there is one at `to` | `ERROR_FILE_IS_FOLDER` |
| `from` is a stream, a block or a database of a module | `ERROR_WRONG_TYPE` |
| The file at `to` is `read_only`; `to` can't be written, or, in a move, `from`: `/rom`, a read-only card | `ERROR_FILE_READ_ONLY` |
| Onto itself, also through a link or in other capitals | `ERROR_BAD_REQUEST` |
| Moving a link onto the file it leads to | `ERROR_BAD_REQUEST` |
| A path that ends in `.` or `..`, or `/` | `ERROR_BAD_REQUEST` |

A `/` at the end of a path is ignored.

## Errors and power cuts

- After an error or a cancel, the part that was copied is removed, and the original is whole. If it can't be removed,
  because its card is gone, the log says its path:

```
copy: ERROR: a part of a copy couldn't be removed: not there any more: /sd2/song.mp3.copying
```

- If a move fails when it removes the original, both are there, whole.
- After a power cut, a `.copying` may be left, for the user to delete. In a move, one of the two cards always has the
  whole file under its name. `test/pc/copy-cuts.c` cuts the power after each write and each flush.

## Speed

On the Nano, a file of 4 MB, with a card in exFAT (2026-12-29). The size of the pieces matters little:

| Pieces | `/tmp` to card | Card to `/tmp` | Inside `/tmp` |
|---|---|---|---|
| 16 KB | 7.1 MB/s | 11.3 MB/s | 41 MB/s |
| 64 KB, as it is | 6.9 MB/s | 10.7 MB/s | 32 MB/s |
| 256 KB | 6.7 MB/s | 9.8 MB/s | 27 MB/s |

## Functions

### files_copy, files_move

```c fragment
Error files_copy(const char *from, const char *to, bool replace,
                 CopyProgress *progress);
Error files_move(const char *from, const char *to, bool replace,
                 CopyProgress *progress);
```

#### Description

Return when it is done. Several may run at once, also to the same name: each has its own temporary file, and with `replace` the last one stays.

#### Parameters

- `from`, `to`: full paths, of at most 1,023 bytes. `to` is the new path itself, never the folder to put it in, and its
  folder must exist.
- `replace`: a file or link at `to` may be replaced.
- `progress`: `COPY_PROGRESS_START` before the call, or NULL.

#### Return value

`OK`, an error of [What is refused](#what-is-refused), `ERROR_CANCELLED`, or what the resolver or the module
answered, such as `ERROR_FILE_NOT_FOUND`, `ERROR_FILE_NO_SPACE` or `ERROR_GONE`.

### CopyProgress

```c fragment
typedef enum {
    COPY_PREPARING, COPY_RUNNING, COPY_FINISHING, COPY_CANCELLED
} CopyState;

typedef struct {
    _Atomic CopyState state;
    _Atomic int64_t done, total;
} CopyProgress;
```

What other threads can see while it runs. `done` and `total` are bytes; `total` is -1 until it is known, and grows if
the original does.

| State | From |
|---|---|
| `COPY_PREPARING` | the start. A move inside one device stays there |
| `COPY_RUNNING` | when it is known that bytes must be copied |
| `COPY_FINISHING` | just before the copy gets its final name |
| `COPY_CANCELLED` | [`copy_cancel`](#copy_cancel) |

After the end, the state says nothing of the result: that is what the call returns.

### copy_cancel

```c fragment
bool copy_cancel(CopyProgress *progress);
```

From any thread. The call returns `ERROR_CANCELLED` after the piece that it is copying, once it has removed its part.
False if it is too late: the copy is getting its final name, or has it. A move inside one device may still end with
`OK` after a true.
