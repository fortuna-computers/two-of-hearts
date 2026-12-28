# `replace` and `name` of files (7.5a5)

Goal: two new functions of a file's resource, with which the resolver saves a database (7.5a6). In fs, the FAT code, the emulator's PC folder, `ramdisk` and `rom`. Needs nothing of the other parts of 7.5a.

Decisions: `modules/kernel/resolver.md` "A module replaces the contents of a file (7.5a)".

## Interface

In `Resource`, for a `RESOURCE_FILE`:

```c
/* All its contents, or nothing: also after a power cut the file has the old ones or the new ones.
 * On the disk when it returns. The same file: who has it open sees the new contents, and its name
 * and marks stay. Without it, the file is read-only. */
Error (*replace)(Resource *resource, const void *from, size_t size);

/* Its name now, without the folder; name has NAME_SIZE bytes. ERROR_NOT_FOUND: it was removed. */
Error (*name)(Resource *resource, char *name);
```

`rom` has only `name`. `replace` of a file that was removed works, and is lost with it. The mark `read_only` counts only at the open, as for writes. Moving `NAME_SIZE` from `folder.h` to `resource.h` is fine.

## The FAT code (`kernel/fs/fat.c`)

`TreeFunctions` gets `file_replace(File *, const void *from, size_t size)`, with its inline in `tree.h`.

The new contents go to free space, and one write of the file's entry changes from the old to the new:

1. `save` the file, so that the entry on the card is right and FatFs has nothing pending.
2. Keep `fil->obj`. Then make the `FIL` that of an empty file: `sclust`, `objsize`, `stat`, `n_frag` 0, as in `cut_entry`, and `fptr`, `clust`, `sect` 0.
3. `f_write` all. FatFs takes new clusters and doesn't touch the entry (`ff.c`, `f_write`: only the table and the data; the entry is written by `f_sync`).
4. `write_table`, `flush_card`: data and table are on the card before the entry leads to them. Check with `write_ordered` whether it already does it.
5. `f_sync`: the entry. Then `flush_card`.
6. Free the old clusters: put the old `obj` in the `FIL`, `f_lseek` 0 and `f_truncate`, then put the new one back, without `FA_MODIFIED`, or the entry would be written again with nothing wrong but for no reason. `cut_entry` and `cut` do almost this.

- An error in 3 or 4, such as a full card: free the new clusters in the same way, and put the old `obj` back. The file is as it was. An error in 5: it isn't known what the card has; keep both chains (lost space at worst) and return the error, with the `FIL` on the old one and marked as changed.
- Size 0: no clusters, only the entry.
- Both contents must fit at once: `ERROR_FILE_NO_SPACE` otherwise.
- exFAT: `stat` and `n_frag` of the new chain are set by `f_write`; look at `fill_first_frag` and `fill_last_frag`, which `f_sync` calls before the entry. An entry that takes two sectors may be left half written, as today (`doc/internals/fs.md` "What a power cut leaves").
- `id_of_file` is the place of the entry, so it doesn't change.

## Above and beside it

- `files.c`: passes it on to `s->below`, with `begin_change` and `end_change`; then the file isn't `changed`, and `set_date` as in `save`. The path, for `name`: a function in `files.h` that gives `Shared.path` of a `File`, or NULL if `removed`.
- `fs.c`: `replace_file` as `flush_file`, with `end_change`; `name_of_file`.
- `platform/pc/card-folder.c`: in place, `pwrite` over it and `ftruncate`, after `posix_fallocate` has made sure that it fits. A kill of the emulator in the middle can leave half: said in `doc/internals/emulator.md`. It keeps the same file of the PC, so an editor there isn't confused.
- `ramdisk`: gets the new pieces first, within `available()`, then swaps and frees the old ones. `ERROR_FILE_NO_SPACE` leaves the file as it was.

## Tests

- `test/kernel/file-tests.h`, which all trees pass, through a `file_replace` in `resource-files.h` too: longer, shorter, empty, from empty; two users, both see it; marks and name stay; the date changes; then writes and appends work; removed while open; a read-only user; a full disk, and the old contents are there.
- `name`: after a rename, a rename of its folder, a removal; other capitals on a card give the name as it is on the card.
- `test/pc/fs-cuts.c`: a step `REPLACE`, larger and smaller, on a file in the main folder and in a folder. At each cut the file has the old or the new contents, never others, which is stricter than what `PUT` promises. Afterwards at most lost space.
- `test/pc/fat-write.c`: the card checked with the tool it already uses, after replacements on all formats; free space is the same after 100 of them.
- A card pulled out in the middle: `ERROR_GONE`.

## Documents

`doc/internals/resolver.md` (the table of `Resource`), `folder.md` ("Files that are open"), `tree.md`, `fs.md` ("What a power cut leaves"), `ramdisk.md`, `rom.md`, `emulator.md`.
