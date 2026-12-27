# fs: files that are open (7.1d)

After 7.1c. Goal: several users of one file, removing and renaming an open file, and exact dates. All in fs, above the FAT code, so that the emulator's PC folder (6.5) gets it too.

Decisions: DECISIONS "The file systems' small choices" (`.removed`, renaming), "Exact dates for the last 512 files changed"; `modules/kernel/fs.md` (`id`).

## What the code needs

`kernel/fs/files.c`:
- **One shared file for each file that is open**: the lower `File`, its path, `id`, exact date, and its number of users. A `File` of fs is only a pointer to it and whether it may write.
- **Opening**: open below for reading, get the `id`; if a shared file has it, close and use that one. When the first writer comes, close the lower file and open it for writing. `OPEN_NEW` and `OPEN_EMPTY` act on what exists: check them before the lower open changes anything.
- **Information by path** of an open file comes from the shared file: size and date are newer than the card's.
- **Removing an open file**: close it below, move it to `.removed/<number>` (a folder with the hidden mark, made when needed), open it there again, get its new `id`. The last close removes it. If the reopening fails, the file's users get that error from then on.
- **`.removed`** isn't in the list of the main folder, and any path into it is `ERROR_FILE_NOT_FOUND`, creating it `ERROR_FILE_BAD_NAME`. With other capitals too. It is emptied when a card is mounted, not on a read-only one; a failure there is only logged.
- **Renaming**: with every open file at that path, or below that folder: close, rename, open again, new path and `id`. If the rename fails, open them where they were.
- **Replacing**, open or not: move the old one to `.removed`, rename, then remove the old one if nobody has it open. If the rename fails, move it back. Why: a power cut in between never loses both.
- **Removing a folder** that somebody is listing: allowed; the list then ends.
- **Exact dates**: a table of the last 512 files changed (volume, `id`, date), the oldest replaced; follows a rename, forgotten on remove, on `volume_change` of the date replaced, and emptied when the card goes. `folder_next` has no `id`: only for a file whose date on the card is within 2 seconds of one in the table, ask for it by path. The same call gives the new size of an open file.
- **A list** saves the changed files of that folder first, so that sizes are right.
- The value `open_files`, and `fs_unmount`, count users, not shared files.

## Tests

In the shared `test/kernel/volume.*` whatever `ramdisk` must do too: two users, one writes and the other sees it at once, also by other capitals and by the short name (FAT only); appends from 4 threads, no line lost or mixed; removed while open: gone from the list, still readable and writable by all, the name free for a new file; renamed while open, and its folder; replaced while open; a rename that fails.

In `test/pc/fs.c`: `.removed` hidden, unreachable, emptied at the next mount after a kill (copy the image while a removed file is open, and mount the copy); space given back after the last close; two changes in one second have different dates, 513 files, a rename, in a list; first a reader, then a writer; `fsck` clean at the end. `make test-threads`.

## Documents

`doc/internals/volume.md` (what every volume does with open files), `doc/internals/fs.md` (`.removed`, dates). Code map.
