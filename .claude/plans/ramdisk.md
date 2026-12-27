# `ramdisk`: the files of `/tmp` (7.2)

After 7.1d, which writes the shared tests for open files. Goal: a `Volume` whose files are in memory. Nobody uses it until the resolver (7.4).

Decisions: `modules/kernel/ramdisk.md`; DECISIONS "`/tmp` has only files, in a module `ramdisk`...", "`ramdisk` is beside fs, not below it", "The file systems' small choices"; `modules/kernel/fs.md` (the calls). How every call behaves: `doc/internals/volume.md`.

## `kernel/ramdisk.h`

```c
/* Makes the volume "tmp", empty, and registers the part "ramdisk". Before drivers_start. */
void ramdisk_init(void);

/* Always the same one, and always there: /tmp is never unmounted. */
Volume *ramdisk_volume(void);
```

## What the code needs

`kernel/ramdisk.c`, with no part of fs:
- **An entry** for each file, folder and link: name, type, marks, date, `id` (a counter, never used twice), its folder, the list of what is in it. Names compare byte by byte. Refused: empty, over 255 characters, not valid UTF-8; `/`, `.` and `..` can't be names (`volume.h`).
- **Contents**: a table of pointers to pieces of 4 KB, which doubles when full. New bytes are always zeros, also after a cut and a growth: `mem_alloc` doesn't clear memory. Cutting frees the pieces no longer needed.
- **An entry that is open** has a number of users. Removed or replaced while open: it leaves its folder at once, and is freed by the last close. Renaming changes only the entry, so open files don't notice.
- **An open `Folder`**: entries may be removed during the list. Keep the `id` of the last one given, and the folder's list in the order of `id`, new and moved entries included, so that the next one is always found: a moved entry gets a new `id` (`volume.h` allows it). A folder removed during its list: the list ends.
- **Renaming a folder into itself**: walk up from the target, comparing entries.
- **Limit**: before taking pieces, once for each call and not for each piece, ask `mem_info`: what would remain free must be at least `keep_free`. `file_write` and `file_append` write what fits, then `ERROR_FILE_NO_SPACE`; `file_set_size` and a gap that don't fit change nothing. If `mem_alloc` fails anyway, the same error. Entries (a new file or folder) follow the same limit. Two calls at once can't pass it together, because of the lock, but a program may take memory at the same moment: accepted.
- A size over what a `size_t` can count: `ERROR_FILE_TOO_BIG`.
- **`volume_info`**: format "RAM"; free: free memory less `keep_free`, or 0; size: that plus the pieces in use.
- **One lock**, also the part's. `file_flush` does nothing.
- **Dates**: `volume_now()`, or the name 7.1c gave to the reading side of `volume_set_clock`.
- **The part**: values `files` (with folders and links), `used` (bytes in pieces) and `keep_free` (2 MB, writable).
- `kernel/main.c`: `ramdisk_init` beside `fs_init`.

Ask for all memory before changing anything, so that a failure leaves everything as it was.

## Tests

- The shared ones (`test/kernel/volume.*`) on this volume: reading, writing, names, links, marks, open files. If one assumes FAT (other capitals, 4 GB, refused characters), move it to the card's tests.
- `test/kernel/ramdisk.c`, on the PC and the Nano (`test/nano/tests.txt`): `A.txt` and `a.txt` together, FAT's forbidden characters; pieces: sizes 4095, 4096, 4097, and a file large enough for the table to double several times; zeros after a cut and a growth, with memory dirtied before; 1,000 files made and removed, then `mem_info` as before; removed while open, then memory back at the last close; the list while entries are removed, added and renamed, each remaining one given exactly once; the limit, with `keep_free` set just under the free memory: what fitted stays, a gap that doesn't fit changes nothing, and it works again after a removal; 4 threads at once.
- On the Nano, log the time to write and read 1 MB in calls of 4 KB. `mem_info` walks the whole heap there (`platform/nano/memory.c`): if it takes a large part of the time, say so in the commit and in OPEN_QUESTIONS; don't change `platform.h` without asking Andre.
- `make test`, `make test-threads`, `make nano-test TESTS=ramdisk`.

## Documents

New `doc/internals/ramdisk.md`, in the README's list; `doc/internals/volume.md` where volumes differ (names, limits). A Code map in `modules/kernel/ramdisk.md`.
