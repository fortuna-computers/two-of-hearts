# FatFs

The FAT and exFAT code of the kernel, by ChaN. `kernel/fs/fat.c` uses it. `kshell/format-fatfs.c` includes
`ff.c` a second time, with other names for its functions, to [format cards](../../doc/internals/format.md).

- Version: R0.16, from http://elm-chan.org/fsw/ff/arc/ff16.zip
  (SHA-256 `99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e`).
- Patches of http://elm-chan.org/fsw/ff/patches.html, both applied to `ff.c`:
  - `ff16p1.diff` (2025-09-13): the smallest volume has 64 sectors.
  - `ff16p2.diff` (2026-07-10): CVE-2026-6682, CVE-2026-6683 and CVE-2026-6687, damaged or
    malicious cards.
- License: `LICENSE.txt`.

`ff.c`, `ff.h`, `diskio.h` and `ffunicode.c` are the author's, line endings included: don't edit
them. Ours is only `ffconf.h`, the author's file with these options changed:

| Option | Value | Why |
|---|---|---|
| `FF_FS_EXFAT` | 1 | Cards of 64 GB and more |
| `FF_USE_CHMOD` | 1 | Marks and dates |
| `FF_USE_LFN` | 3 | Long names, with their buffers in the heap: threads' stacks are small |
| `FF_LFN_UNICODE` | 2 | Names in UTF-8 |
| `FF_LFN_BUF` | 765 | 255 characters of up to 3 bytes |
| `FF_SFN_BUF` | 34 | A short name: 11 characters of up to 3 bytes, and the dot |
| `FF_USE_MKFS` | 0, or what is defined before | Only `kshell/format-fatfs.h` turns formatting on |
| `FF_CODE_PAGE` | 437 | Short names; 932 has large tables |
| `FF_VOLUMES` | 4 | Cards at once |

The functions it needs (sectors, memory, date) are in `kernel/fs/fat.c`, and
those of the second copy in `kshell/format-card.c`.
