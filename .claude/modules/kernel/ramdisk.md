# ramdisk

The files of `/tmp`, in memory. Its interface is `Volume` (`fs.md`). Its general decisions: DECISIONS "`/tmp` has only files, in a module `ramdisk`..." and "`ramdisk` is beside fs, not below it". What it does: `doc/internals/ramdisk.md`.

## Code map

| File | What it has |
|---|---|
| `kernel/ramdisk.h`, `kernel/ramdisk.c` | All of the module: memory, entries, paths, the calls of `volume.h`, its values |
| `test/kernel/ramdisk-shared.c` | The tests that any volume must pass (`test/kernel/volume.h`) |
| `test/kernel/ramdisk.c` | What only this one has: names, pieces, memory given back, the limit, its speed |

## Decisions

- **2026-12-26, How `ramdisk` works (7.2).** (Andre, Claude's picks.)
  - A write fails if it would leave less than 2 MB of memory free (`keep_free`, which kshell can change). Why: one big file could otherwise stop every program from starting. So the free space changes as programs start and end.
  - Names can have anything but `/`, and capitals matter. The cost: copying such a file to the card can fail.
  - A read-only file can't be removed, and links have the card's limit. Why: programs work the same in both places.
  - A file is kept in pieces of 4 KB. Why: one solid block would be copied each time it grows, and may find no free space large enough. The cost: the smallest file uses 4 KB.
  - A gap takes real memory, unlike Unix's holes. Why: few programs need them, and a later write inside the file can't fail for lack of space.
  - One lock for all of `/tmp`. Why: its calls only copy memory.
