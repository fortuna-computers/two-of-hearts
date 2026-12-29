# ramdisk

The files of `/tmp`, in memory. It gives the resolver's callbacks (`resolver.md`). Its general decisions: DECISIONS "`/tmp` has only files, in a module `ramdisk`..." and "`ramdisk` is beside fs, not below it". What it does: `doc/internals/ramdisk.md`.

## Code map

| File | What it has |
|---|---|
| `kernel/ramdisk.h`, `kernel/ramdisk.c` | All of the module: memory, entries, the functions of its resources, its values |
| `kernel/resolver/named.h`, `named.c` | Names, paths and lists of folders in memory, shared with `ipc` |
| `test/kernel/ramdisk-shared.c` | The tests that all files must pass (`test/kernel/file-tests.h`, through `resource-files.h`) |
| `test/kernel/ramdisk.c` | What only this one has: names, pieces, memory given back, a folder changed while listed, the folder as a database, the limit, its speed |

## Decisions

- **2026-12-26, How `ramdisk` works (7.2).** (Andre, Claude's picks.)
  - A write fails if it would leave less than 2 MB of memory free (`keep_free`, which kshell can change). Why: one big file could otherwise stop every program from starting. So the free space changes as programs start and end.
  - Names can have anything but `/`, and capitals matter. The cost: copying such a file to the card can fail.
  - A read-only file can't be removed, and links have the card's limit. Why: programs work the same in both places.
  - A file is kept in pieces of 4 KB. Why: one solid block would be copied each time it grows, and may find no free space large enough. The cost: the smallest file uses 4 KB.
  - A gap takes real memory, unlike Unix's holes. Why: few programs need them, and a later write inside the file can't fail for lack of space.
  - One lock for all of `/tmp`. Why: its calls only copy memory.
- **2026-12-27, Choices made while building it (7.2).** (Claude's.)
  - A name has at most 255 UTF-16 units, as on a card. Why: it then always fits in `FILE_NAME_SIZE`; counting characters, 255 emojis wouldn't.
  - A new name in the same folder keeps the `id`; only a move to another folder gives a new one. Why: a list that is going on then gives each file once.
  - Renaming doesn't follow `keep_free`. Why: it takes almost nothing, and is useful with `/tmp` full.
  - What is in the last piece after the end of the file is garbage, and is cleared when the file grows. Why: one place does it, for new pieces and for what a cut left.
- **2026-12-27, `platform.h` gets `mem_free_size()` (7.20).** (Andre, Claude's pick.) `size_t mem_free_size(void)`: only the free bytes, which the heap already counts. `ramdisk` uses it for its 2 MB limit; `mem_info` stays for kshell. Why: `mem_info` goes through every block of the Nano's heap. Measured 2026-12-27: 1 MB written in calls of 4 KB takes 24.4 ms, 10.5 of them there (43%), and it grows with the number of blocks. With `mem_free_size`: 14.7 ms, 0.5 of them there. After a crash it gives the real number even where `mem_info` gives zeros, since it takes no lock. Rejected: accepting it.
