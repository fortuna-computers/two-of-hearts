# fs: writing (7.1b)

After 7.1a. Goal: the rest of `volume.h` on the FAT code, `kernel/fs/fat.c`. Still no module.

Decisions: `modules/kernel/fs.md`; DECISIONS "The file systems' small choices". Behavior: `doc/internals/volume.md`.

FatFs facts were read in ESP-IDF's R0.16, not run.

## What the code needs

- **Names**: refuse the characters and endings of `fs.md` before FatFs sees them, over 255 characters (UTF-16 units) too, only when creating or renaming: an odd name already on the card can still be opened.
- **Read-only card or file**: `ERROR_FILE_READ_ONLY`. A read-only file can't be opened for writing, removed, or replaced; `volume_change` can clear the mark.
- **Write past the end**: `f_lseek` extends the file with whatever was on the card, so write zeros from the old end instead. The same for `file_set_size` when it grows. If the card fills in the middle, cut the file back to its old size and give `ERROR_FILE_NO_SPACE`.
- **`file_write` and `file_append`** when the card fills: what fitted stays, `written` says how much, `ERROR_FILE_NO_SPACE`. FatFs reports this as success with fewer bytes.
- **4 GB on FAT**: FatFs clips the position silently (`f_lseek`: "Clip at 4 GiB - 1"). Check first: `ERROR_FILE_TOO_BIG`, nothing written.
- **`f_truncate`** cuts at the present position: `f_lseek` first.
- **`volume_create_link`**: create the file (an error if it exists), write the target, close, set hidden. The target must pass the test for a link, or `ERROR_BAD_REQUEST`. If a step fails, remove the file.
- **`volume_change`**: `f_chmod` and `f_utime`; date from UTC to local, limited to 1980-2107. The mark executable on a folder: `ERROR_NOT_SUPPORTED`.
- **`volume_remove`**: a folder with something in it is `ERROR_FILE_NOT_EMPTY`; FatFs says `FR_DENIED` for that and for read-only, so tell them apart. `""` is `ERROR_BAD_REQUEST`.
- **`volume_rename`**: FatFs refuses an existing target, and doesn't notice a folder moved into itself, which would lose it. So:
  - Compare the `id` of `from` with that of every folder on the way to `to`: `ERROR_BAD_REQUEST`.
  - Same file, only other capitals: just rename.
  - A file replaces a file or link, a folder only an empty folder; else `ERROR_FILE_IS_FOLDER`, `NOT_FOLDER` or `NOT_EMPTY`. Here: remove the target, then rename. (7.1d does it more safely for the card.)
- **Dates of changes**: FatFs asks `get_fattime()`; take it from one function in `fat.c`, which 7.1c connects to the clock. Now: 2026-01-01.
- **`file_flush`**: `f_sync`, then the `flush` of `Sectors`.

## Tests

Shared ones in `test/kernel/volume.*`, for any `Volume`; then `test/pc/fat.c` on FAT12, FAT16, FAT32 and exFAT, with `fsck.fat -n` or `fsck.exfat -n` after each group: no error at all.

Create, `OPEN_NEW` twice, `OPEN_EMPTY`; write at the start, middle, end and past the end (the gap is zeros, on a card filled with 0xFF before the format); append; grow and cut; write through a file opened for reading; a random series of writes and cuts, compared with a copy in memory (fixed seed); card full in a write, an append, a growth, a new folder; 4 GB limit on FAT32 (a sparse image) and past it on exFAT; every rule of names, removing and renaming above, folders into themselves by other capitals and by the short name; links made, read, renamed, removed, and a target that isn't valid; marks and dates kept after mounting again; a read-only card: every changing call; a write error in the middle.

## Documents

`doc/internals/volume.md`: the writing calls. Code map if a file is added.
