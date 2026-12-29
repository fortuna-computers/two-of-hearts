# Copying and moving one file (7.7a)

Goal: the kernel copies and moves one file or link between any two places. After 7.5a4 (`db_move`), 7.5b2 (`Block`) and 7.27a. Folders are 7.7b, and programs and jobs 7.7c.

Decisions: `modules/kernel/copy.md`.

## Interface (`kernel/copy.h`)

```c
typedef enum { COPY_PREPARING, COPY_RUNNING, COPY_FINISHING, COPY_CANCELLED } CopyState;

/* What others see of one while it runs. All zeros at first, but total, -1. */
typedef struct {
    _Atomic CopyState state;
    _Atomic int64_t done, total;   /* bytes */
} CopyProgress;

Error files_copy(const char *from, const char *to, bool replace, CopyProgress *progress);
Error files_move(const char *from, const char *to, bool replace, CopyProgress *progress);
bool copy_cancel(CopyProgress *progress);   /* false: too late */
```

- `progress` can be NULL. The names differ from those of programs (`file_copy`, `file_move`), which 7.7c adds.
- `PREPARING` until it is known that bytes must be copied: a move within one device never leaves it. `FINISHING`: from just before the final name on. Changes of state by compare-and-exchange, so that a cancel and the end can't both win.
- `ERROR_CANCELLED`, new, at the end of `error.h`.
- `COPY_BUFFER_SIZE`, 64 KB, in both `platform_limits.h` (`memory-limits.md`); taken from the heap for each copy.

## How (`kernel/copy/copy.c`)

1. Divide each path into folder and last name (after cleaning `/` at the end; a last name `.` or `..`, or none: `ERROR_BAD_REQUEST`). Open both folders with `db_open`, with `OPEN_WRITE` for the one of `to`, and for the one of `from` in a move. In a key, `~` of a name is `~0`.
2. The type is `NAME/type` in the folder of `from`. A copy of a link: opens `from` itself, which follows it, and takes the marks from the folder where it leads: resolve one link at a time with `to`, at most 8. A link that leads nowhere: `ERROR_FILE_NOT_FOUND`.
3. **A move** first tries `db_move` and `db_flush`. Only `ERROR_NOT_SUPPORTED` from `db_move` goes on to the copy. It means "two devices", also for two `shared` folders, whose things aren't files: the type check comes before.
4. Checks before any byte is copied: something at `to` without `replace`, `ERROR_FILE_EXISTS`; a folder there, `ERROR_FILE_IS_FOLDER`; its mark `read_only`, `ERROR_FILE_READ_ONLY`; the same file by its open resource, `ERROR_BAD_REQUEST`. In a move, the folder of `from` must be writable: `/rom` and a read-only card give `ERROR_FILE_READ_ONLY` now, not after the copy. Check that `db_open` with `OPEN_WRITE` says so for both; if not, look at `update` of the resource, and give fs what is missing.
5. The temporary file: `NAME.copying`, then `NAME.copying2`..., with `OPEN_WRITE | OPEN_NEW`. A name too long for it is cut before `.copying`, between characters.
6. Copy in pieces of the buffer; before each, look at `state`. Then `block_flush`, close.
7. The marks, and in a move the date, on the temporary name; then `db_move` to the final one with `replace`; one `db_flush` for all.
8. **A move**: what was written must be on the disk before the original goes. fs saves names up to 5 s later (`doc/internals/fs.md` "Saving"), so a folder's resource gets `flush` in fs: it saves the card, with `files_save`. `copy` calls it on the folder of `to`, if it has one. Then take `read_only` off the original, remove it, flush.
9. An error or cancel until 7: remove the temporary file. If that fails too, the log says its path, and the first error is returned.

A link: `to` is its target, created as an object under the temporary name; from 7 on the same.

No lock is held during the copy but those of each call. A cancel is seen within one piece.

## Tests

`test/kernel/copy.c`, on both, between `/tmp`, `/rom` and cards in memory (`memory-cards.h`, `card-files.h`):

- Sizes 0, 1, one piece, one piece and a byte, 1 MB; contents, marks and dates of a copy and of a move. Every pair of places, and within each.
- `replace` with and without; onto a folder; onto a `read_only` file; onto itself, also with other capitals on a card, and through a link. Who had the old file open goes on reading it.
- Links: copied by path, moved, to nowhere, in a circle. A device, a database and `/` as `from`.
- `to` in a missing folder; ending in `/`; names with `~`; of 255 characters; `NAME.copying` that already exists.
- The place fills up; the card of `from`, then of `to`, goes away; a write fails: no temporary file left where that is possible, and the original whole.
- From `/rom` and from a read-only card: a move fails before it copies anything.
- Cancel from another thread, before, in the middle and at the end: either `ERROR_CANCELLED` and nothing left, or `OK` and `copy_cancel` false.
- 4 threads copying to the same name with `replace`: one whole file. `make test-threads`; no leaks.
- In `test/pc`, a power cut: the emulator with two card images is killed at 50 random moments of a move from one to the other. One of the two cards always has the whole file, under its name.

On the Nano, for `doc/`: MB/s from `/tmp` to the card and back, with pieces of 16, 64 and 256 KB; change the limit if 64 is clearly wrong.

## Documents

`doc/internals/copy.md`, new; `fs.md` (`flush` of a folder), `resolver.md` (the same, in `Resource`), `platform.md` (the limit), the diagram in `doc/internals/README.md`. Code map in `modules/kernel/copy.md`.
