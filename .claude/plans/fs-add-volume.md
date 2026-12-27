# fs mounts a volume that isn't a disk (6.5a)

Goal: `fs_add_volume` in `kernel/fs.h`. fs mounts a ready `Volume` as `sd`, with `files.c` above it, as it does with the FAT code. The emulator uses it for the PC folder in 6.5b; here it is tested with `ramdisk`'s volume. Nothing changes for cards or for the Nano.

Decisions: `modules/kernel/fs.md` "The emulator's card as a PC folder (6.5)". How fs works: `doc/internals/fs.md`.

## Interface

```c
/* Mounts this volume as sd, in place of the first card: for the emulator, whose card can be a
 * folder. It must keep exact dates (volume_now) and write at once; its calls come one at a time.
 * Once, before fs_start, also before fs_init. It must stay. */
void fs_add_volume(Volume *below);
```

A second call, or one after `fs_start`, is a `kernel_crash`. It only stores the pointer, because `platform/pc/main.c` runs before `kernel_main` calls `fs_init`, which must not clear it.

`files_mount` gets one more parameter, `bool has_exact_dates`.

## Steps

1. **`kernel/fs/files.c`, exact dates.** With `has_exact_dates`, the volume below is always right about dates, also after a change made behind fs's back, so the table of `dates.c` must not be used: `dates_get` would give the old date of a file edited on the PC, since it never compares with the one below (`kernel/fs/dates.c`, `dates_get`).
   - Every `dates_*` call goes through small static functions of `files.c` that do nothing (or answer false) for such a volume. `dates_forget_all` too.
   - `get_shared_info` takes `changed` from below as well as the size.
   - Update the callers: `kernel/fs/fs.c:440`, `test/pc/files.c`, `test/pc/fs-cuts.c` (two), all with `false`.
2. **`kernel/fs/fs.c`, a slot without a card.**
   - `Slot` gets `Volume *added`, set for `slots[0]` in `fs_init`, with `untried` true, so that `fs_start`'s `follow_cards` mounts it.
   - `Mounting.fat` is NULL for it, and `card` isn't used. Every use of these two has to be looked at: `plan_save`, `save_card`, `mount_below`, `mount_card`, `unmount_card`, `is_card_in`. Prefer small functions (`is_unsaved(m)`, `needs_repair(m)`, `finish(m)`) to a test of `fat` in each place. `Mounting` gets `read_only`, in place of `card.sectors.read_only`.
   - `mount_below`: for an added volume, `volume_info` tells `read_only`; then `files_mount(added, name, read_only ? NULL : volume_remove, true, &m->files)`.
   - `is_card_in`: true while it is mounted. `mount_card`'s `in`: always true.
   - `place_for` never gives this slot to a disk: the first card is then `sd2`. The three other slots work as always.
   - `slot_by_name` finds it too, so that the actions `mount`, `unmount` and `save` work. After `fs_unmount` it stays unmounted until `fs_mount`.
   - It never needs a repair. Saving stays: `files_save` flushes the changed files.
3. **Test**, `test/kernel/fs-added.c` (the wildcard in the `Makefile` takes it), with `memory-cards.h` for the drivers:
   - `ramdisk_init`, `fs_add_volume(ramdisk_volume())` before `fs_init`, start: `fs_next` gives a volume named `sd`, `mounted_event` comes once.
   - The shared tests: opening, writing, names, changes, open files, appends. Not `volume_test_full` (it would fill the memory), nor those for cards' names.
   - A date changed directly on `ramdisk_volume()`, of a file just written through fs, is seen at once, by path and in a list. The same for a file that is open.
   - `fs_unmount` with a file open is `ERROR_FILE_OPEN`; without, its calls are `ERROR_GONE`, and `fs_mount` brings it back with its files.
   - A memory card put in is `sd2`, and taking it out doesn't touch `sd`.
   - The actions by the name `sd`. `.removed` is emptied at the mount and never seen.
   - `fs_stop` works.
4. **Documents**: `doc/internals/fs.md` ("Cards and names", "Exact dates", `files_mount`, and `fs_add_volume` under "Functions"); the Code map of `modules/kernel/fs.md` (the test).

Done when `make test`, `make test-memory` and `make test-threads` pass and the Nano still builds.

## Open

Nothing.
