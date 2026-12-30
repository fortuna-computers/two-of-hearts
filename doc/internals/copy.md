# copy.h

Copies and moves files, links and whole folders between any two places, such as `/tmp` and `/sd` (`kernel/copy.h`). It is above
the [resolver](resolver.md), whose calls it uses, so it knows no module by name. It keeps nothing between two calls.

For the kernel. Programs have [`file_copy` and `file_move`](#from-a-program).

- [Copying](#copying)
- [Moving](#moving)
- [Folders](#folders)
- [What is refused](#what-is-refused)
- [Errors and power cuts](#errors-and-power-cuts)
- [From a program](#from-a-program)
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

## Folders

A folder is copied with all that is in it, into `music.copying` beside its final place. So it too appears whole, or not
at all. What is said above of a file is true of each one in it, and besides:

- First all of it is counted, which gives `total` and finds what can't be copied. A folder with something like a
  stream in it is refused before anything is created.
- Links in it are copied as links, with the same text. If `from` itself is a link to a folder, a copy follows it.
- What is removed from the original after the count is left out, and what is new is copied, unless its folder was listed
  already.
- With `replace`, it may take the place of an empty folder. A folder with something in it is never replaced nor merged.
- A folder's own marks, and in a move its date, are set after what is in it was copied.
- Two names that are the same in the new place, such as `A` and `a` on a card, are `ERROR_FILE_EXISTS`, and one that it
  can't have is `ERROR_FILE_BAD_NAME`.
- At most 64 folders inside each other, with the first. While it is copied, each path in it has `.copying` too, and may
  not pass 1,023 bytes: `ERROR_FILE_BAD_NAME`.
- A whole card can be copied, as in `/sd` to `/sd2/backup`, but not moved.

**A move between two devices** removes the originals once all the copy is saved: first the files, then the folders, and
only what was copied. Something that somebody put there meanwhile stays, with the folders that it is in and their
marks, and the move returns `ERROR_FILE_NOT_EMPTY`: the copy is complete. If one can't be removed, the others still
are, and the first error is returned. What somebody wrote in a file after it was copied goes with it.

## What is refused

Before anything is copied:

| | |
|---|---|
| Something at `to`, without `replace` | `ERROR_FILE_EXISTS` |
| A file or link onto a folder | `ERROR_FILE_IS_FOLDER` |
| A folder onto a file or link | `ERROR_FILE_NOT_FOLDER` |
| A folder onto one that isn't empty | `ERROR_FILE_NOT_EMPTY` |
| `from` is a stream, a block or a database of a module, or has one in it | `ERROR_WRONG_TYPE` |
| What is at `to` is `read_only`; `to` can't be written, or, in a move, `from`: `/rom`, a read-only card, `/sd` itself | `ERROR_FILE_READ_ONLY` |
| Onto itself, also through a link or in other capitals | `ERROR_BAD_REQUEST` |
| Moving a link onto the file it leads to | `ERROR_BAD_REQUEST` |
| A folder into itself, also through a link or in other capitals | `ERROR_BAD_REQUEST` |
| More than 64 folders inside each other, unless only the name changes | `ERROR_BAD_REQUEST` |
| A path that ends in `.` or `..`, or `/` | `ERROR_BAD_REQUEST` |

A `/` at the end of a path is ignored.

## Errors and power cuts

- After an error or a cancel, the part that was copied is removed, and the original is whole. If it can't be removed,
  because its card is gone, the log says its path:

```
copy: ERROR: a part of a copy couldn't be removed: not there any more: /sd2/song.mp3.copying
```

- If a move fails when it removes the original, both are there. The copy is whole, and so is the original, unless it is
  a folder: that one may have lost a part.
- After a power cut, a `.copying` may be left, for the user to delete. In a move, one of the two cards always has the
  whole file under its name. `test/pc/copy-cuts.c` cuts the power after each write and each flush.

## From a program

```c fragment
Error file_copy(const char *from, const char *to, bool replace);
Error file_move(const char *from, const char *to, bool replace);
```

[Calls 46 and 47](calls.md#call-46-file_copy) do the same as the functions here, and return when it is done. While
bytes are being copied, the copy is a job, [`/proc/12/jobs/1`](process.md#jobs): any program can read there how far it
is, and cancel it by removing it. The end of the program, for whatever reason, cancels its copies too, and so does
[turning into another program](process.md#turning-into-another-program).

A "stop" for a program that has [a function for it](process.md#being-interrupted) also cancels the copy that its main
thread is making, and the call returns `ERROR_INTERRUPTED` in place of `ERROR_CANCELLED`. Other messages don't.

A module that is in `/proc` has the same with `process_file_copy` and `process_file_move`
(`kernel/process/calls-kernel.h`).

## Speed

On the Nano, a file of 4 MB, with a card in exFAT (2026-12-29). The size of the pieces matters little:

| Pieces | `/tmp` to card | Card to `/tmp` | Inside `/tmp` |
|---|---|---|---|
| 16 KB | 7.1 MB/s | 11.3 MB/s | 41 MB/s |
| 64 KB, as it is | 6.9 MB/s | 10.7 MB/s | 32 MB/s |
| 256 KB | 6.7 MB/s | 9.8 MB/s | 27 MB/s |

Many small files cost more than their bytes. A folder with 1,000 files of 10 bytes takes 45 s to move from `/tmp` to a
card and 19 s to move back (2026-12-29; FAT12, on a card in memory, so without the time of a real one).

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
- `replace`: a file or link at `to` may be replaced by another, and an empty folder by a folder.
- `progress`: `COPY_PROGRESS_START` before the call, or NULL.

#### Return value

`OK`, an error of [What is refused](#what-is-refused), `ERROR_CANCELLED`, or what the resolver or the module
answered, such as `ERROR_FILE_NOT_FOUND`, `ERROR_FILE_NO_SPACE` or `ERROR_GONE`.

### CopyProgress

```c fragment
typedef enum {
    COPY_PREPARING, COPY_RUNNING, COPY_FINISHING, COPY_CANCELLED
} CopyState;

typedef struct CopyProgress CopyProgress;
struct CopyProgress {
    _Atomic CopyState state;
    _Atomic int64_t done, total;
    void (*running)(CopyProgress *progress);
};
```

What other threads can see while it runs. `done` and `total` are bytes, of all the files of a folder; `total` is -1 until
it is known, and grows if `done` passes it. If something is removed from a folder meanwhile, `done` ends below it.

| State | From |
|---|---|
| `COPY_PREPARING` | the start. A move inside one device stays there |
| `COPY_RUNNING` | when it is known that bytes must be copied |
| `COPY_FINISHING` | just before the copy gets its final name |
| `COPY_CANCELLED` | [`copy_cancel`](#copy_cancel) |

After the end, the state says nothing of the result: that is what the call returns.

`running` is NULL, or a function that is called once, in the thread of the copy, when the state has become
`COPY_RUNNING`. The jobs of programs appear with it.

### copy_cancel

```c fragment
bool copy_cancel(CopyProgress *progress);
```

From any thread. The call returns `ERROR_CANCELLED` after the piece or the name that it is at, once it has removed its part.
False if it is too late: the copy is getting its final name, or has it. A move inside one device may still end with
`OK` after a true.
