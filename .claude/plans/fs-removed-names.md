# fs: what a power cut left in `.removed` (7.19)

Goal: when a card that may have been cut is mounted, the names in `.removed` go but their space stays in use, so a rename cut by a power loss never destroys the file that the other name leads to.

Decisions: `modules/kernel/fs.md` "After a power cut, `.removed` loses only its names". Behavior today: `doc/internals/fs.md` "The "not finished" mark", "Files that are open".

## What is there

- `empty_removed_folder` (`kernel/fs/files.c:798`), called by `files_mount`, removes each name with `volume_remove`, which frees its space.
- `remove_second_name` (`kernel/fs/fat.c`) already takes away a file's name without its content: it empties the entry and then unlinks it. It returns nothing and only works on files: `f_open` refuses folders.
- `find_mark` sets `needs_repair` at the mount, and leaves `mark_bit` 0 on FAT12.
- Folders get into `.removed` too: `replace` (`files.c:966`) puts the replaced folder there, always an empty one.

## What the code needs

`fat.h`:

```c
/* For what a power cut left in REMOVED_FOLDER. If the card had the mark when it was mounted, or is
 * FAT12, which has none, another name may lead to the same content: then only the name goes, its
 * space stays in use until a repair, and a folder stays as it is, which is also OK. Otherwise the
 * same as volume_remove. */
Error fat_remove_left(Volume *volume, const char *path);
```

`files.h`: `remove_left` takes the place of `read_only`:

```c
/* remove_left: how to remove what a power cut left in REMOVED_FOLDER; NULL if the card is read-only. */
Error files_mount(Volume *below, const char *name,
                  Error (*remove_left)(Volume *below, const char *path), Volume **volume);
```

- `fat_remove_left`: the condition is `!v->mark_bit || v->needs_repair`. It checks the path and finds what is there as `remove_path` does; a read-only file is `ERROR_FILE_READ_ONLY`, as today.
- `remove_second_name` returns its `Error`; `settle_rename` goes on ignoring it.
- `empty_removed_folder` calls `remove_left`. A folder that stays gives no error, so no log line at each mount. `move_to_removed` already skips names that are taken.
- `mount_below` (`kernel/fs/fs.c:440`) passes `read_only ? NULL : fat_remove_left`. It has only the volume's lock there, as today, not `fat_lock`.
- Calls while the card is in use (`end_shared`, `replace`) don't change: there the rename is known to have ended.

## Steps

1. In `test/pc/fs-cuts.c`, add the checks below, and see them fail with today's code. If they don't, stop and find out why before going on.
2. `fat.c`, `fat.h`, `files.c`, `files.h`, `fs.c`, and the callers in the tests.
3. The other tests, the documents, `make test`.

## Tests

- `test/pc/fs-cuts.c`, in `check_cut`, after `files_mount(fat, "sd", fat_remove_left, &v)`:
  - If `fat_needs_repair(fat)` or the format is FAT12: `volume_info`'s `free` is the same as before `files_mount`.
  - When the step is a `RENAME`: at least one of its two names has the content that `from` had before. `from` has that content or is absent; `to` has its old content, the new one, or is absent.
  - When it is `REMOVE_OPEN`: the name has its old content or is absent.
- `test/pc/fs.c`, `test_removed`: `killed.img` has the mark, so its 200,000 bytes now stay in use: `before - FREE >= sizeof data` after its mount, and `fsck.fat` may say "unused" but still not `share` or `truncat`. Add the opposite case: the file removed and still open, `save()`, then the copy: no mark, so after the mount the space is back and `fsck.fat` finds nothing.
- `test/pc/files.c`: `mount` passes `volume_remove`, so `test_removed_folder` stays as it is and covers the way that frees.
- `test/pc/fat-write.c`, for each format, on a card mounted with the mark (copied without `fat_finish`) and on one without it (FAT12 always counts as marked):
  - A file: the name goes; the free space is the same with the mark, and grows without it.
  - An empty folder: with the mark `OK` and still there; without it, gone.
  - An empty file, a read-only one, and a path with nothing there (`ERROR_FILE_NOT_FOUND`).

## Documents

- `doc/internals/fs.md`: "What a power cut leaves", and "Files that are open": what the next mount does with `.removed` with the mark, without it and on FAT12; the last item of that list (the lost content) goes; `files_mount`'s new signature. Say that a marked card keeps its mark until a repair, so every later mount leaves the space in use too.
- `doc/internals/volume.md`: `fat_remove_left`, beside `fat_needs_repair`.
- `modules/kernel/fs.md`: take "not built yet" from the decision.

## Open

Nothing. The lost space, and the folders left in `.removed`, are for `repair` (11.2).
