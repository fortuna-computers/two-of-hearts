# `format`: the formatting code (11.1a)

Goal: a function that writes an empty FAT32 or exFAT file system on a card, given as `Sectors`, with its tests on image files on the PC. The command around it is 11.1b, not this task: nothing here finds the card, prints or reads words.

Decisions: `modules/apps/format.md` "The formatting code (11.1a)".

It must also work after a kernel crash (11.1b): no locks, no memory allocation, no log, no clock.

Tried on 2026-12-28 in a scratch folder: `ff.c` included a second time with the renames below, linked beside the normal `ff.o`, and `f_mkfs` with the parameters below. No warnings with `-Wall -Wextra` on the PC. `fsck.fat` and `fsck.exfat` passed on 64 MB. On the Nano's compiler (tried with `-w`) `f_mkfs` is 3.5 KB, with 176 bytes of stack. An earlier trial, compiled in another way, passed `fsck.exfat` on 64 GB too.

## `kshell/format-card.h`

```c
#include "fs/sectors.h"

typedef enum { FORMAT_BY_SIZE, FORMAT_FAT32, FORMAT_EXFAT } CardFormat;

/* Erases the card. work: memory for it to use, at least 512 bytes; with more, fewer and larger
 * writes. One call at a time. Works after a kernel crash too, if the functions of card do. */
Error format_card(Sectors *card, CardFormat format, uint32_t serial_number, void *work, size_t work_size);
```

The card wasn't touched after these:
- `ERROR_FILE_READ_ONLY`: `card->read_only`.
- `ERROR_NOT_SUPPORTED`: too small for the format, or 2^32 sectors or more.
- `ERROR_BAD_REQUEST`: `work_size` under 512.

Any other error is of the card's functions, as it came. The card is then without a format, or as it was if the first write failed.

## FatFs a second time

- `third_party/fatfs/ffconf.h`: `FF_USE_MKFS` is 0 only if it isn't defined yet (`#ifndef`). Nothing else changes there: with `work` given, `f_mkfs` allocates nothing, though `FF_USE_LFN` is 3.
- `kshell/format-fatfs.h`: `#define FF_USE_MKFS 1`; a `#define` that puts `format_` before the name of each function that `ff.c` defines (`f_mount`, `f_open`, ..., `f_mkfs`) and of the six that it calls and we write (`disk_initialize`, `disk_status`, `disk_read`, `disk_write`, `disk_ioctl`, `get_fattime`); then `ff.h` and `diskio.h`. Its comment says why: the kernel has its own copy, with its own card.
- `kshell/format-fatfs.c`: includes `format-fatfs.h`, then `ff.c`. Nothing else. If the Nano's compiler warns about `ff.c`, silence only those warnings with `#pragma GCC diagnostic` there.
- Not renamed: `ff_memalloc` and `ff_memfree` (never called by `f_mkfs`) and the functions of `ffunicode.c`, which only read constant tables. They are the kernel's.
- A name forgotten in the list is a "multiple definition" of the PC's linker, not a silent mistake.
- The Makefile and `kernel.cmake` take `kshell/*.c` and already have the include folders: neither changes for this.
- `third_party/fatfs/README.md`: its first lines say that only `kernel/fs/fat.c` uses it; add `kshell/format-fatfs.c`, and `FF_USE_MKFS` to the options.

## `kshell/format-card.c`

It includes `format-fatfs.h`, and never `devices/disk.h`, which has functions with the same names.

- `FORMAT_BY_SIZE`: exFAT with more than 67,108,864 sectors (32 GB), otherwise FAT32.
- `f_mkfs("", &options, work, work_size)`, `MKFS_PARM`: `fmt` `FM_FAT32` or `FM_EXFAT` (never `FM_SFD`: we want the partition table), `n_fat` 2, `align` 8192 (FAT32) or 32768 (exFAT, the most that it takes), `n_root` and `au_size` 0. It chooses the cluster size.
- FatFs's six functions work on one static pointer to the card in use. `disk_ioctl` has `GET_SECTOR_COUNT` and `CTRL_SYNC` (a flush). `get_fattime` gives `serial_number`: here the date is only used to make the serial number (`ff.c:6188`).
- `disk_write` does three things more:
  1. **Before the first write**, it clears the old tables: sector 0 alone, a flush, then sectors 1 to 62 and the last 33 (GPT's copies). Here and not at the start, because by then `f_mkfs` has accepted the size, and a refused card must stay as it was. The zeros come from a constant sector of its own: `work` already holds what `f_mkfs` is writing.
  2. **Before writing sector 0**, which `f_mkfs` does last (`create_partition`), a flush.
  3. **After an error**, also of a flush, it keeps the first one and refuses every later write. `f_mkfs` ignores errors of three writes (the backup boot sector and the two FSINFO), and would finish with a table on a damaged card.
- `FR_OK` with a kept error is that error; `FR_MKFS_ABORTED` is `ERROR_NOT_SUPPORTED`.

## Test: `test/pc/format.c`

In `FILES` of the Makefile (one thread, slow under ThreadSanitizer). `image.h` for the images, which are already `Sectors`. Large images are sparse (`truncate`), and copies of them too (`dd conv=sparse`).

- FAT32 on 64 MB and 32 GB, exFAT on 64 MB and 64 GB. Each: one partition at sector 63, type 0x0c or 0x07 (`partition_find` with `others` 0); `fsck.fat -n` or `fsck.exfat -n` on the partition, copied out; then `fat_mount`, an empty root folder, a file written and read, `fat_unmount`, and `fsck` again. The mount also shows that the two copies of FatFs don't disturb each other: once, format an image while another is mounted with a file open, and go on writing that file.
- The first sector of files is a multiple of `align`, and the FAT32 has two tables (read from the boot sector).
- `FORMAT_BY_SIZE`: 67,108,864 sectors is FAT32, one more is exFAT. The serial number changes with the argument.
- Refused, and no write made (`image.writes`): a read-only card, FAT32 on 20 MB, exFAT on 20 MB, 2^32 sectors (only the count, no such image), `work_size` 511.
- `work_size` 512 and 32768 give the same card.
- What was there before: a GPT card with two partitions, made by `sfdisk`, and a card with FAT32 and no table (`mkfs.fat`). After: one partition, sectors 1 to 62 and the last 33 all zeros. (The last 33 are inside the partition, but no file is there yet.)
- Cut after each write, on 64 MB in both formats: with the first k writes made and the rest lost, `partition_find` gives the old card for k = 0, `ERROR_NOT_SUPPORTED` for all others, and the new one only with all. Many writes with a small `work`: use 32768.
- The order of flushes, with functions of the test's own around the image's: one right after the first write of sector 0, one right before the last, one at the end.
- Each write failing in turn (`failing_write`), and each flush: the error comes back, nothing is written after it, and there is no partition, except when the first write failed or only the last flush did.

Then `make test` and `make test-small` (the static memory grows by some 100 bytes; if the budget doesn't allow it, ask Andre). For the Nano, only `make nano`: it must compile without warnings. Nothing calls `format_card` yet, so the linker leaves it out; give the size of `format_f_mkfs` and the rest from the object files in the commit message.

## Documents

- `doc/internals/format.md`, in the index of `doc/internals/README.md`: what is written on the card, the limits, the header, the second copy of FatFs, and that no command uses it yet. `doc/user/` nothing until 11.1b.
- `modules/apps/format.md`: the Code map.
- `STATUS.md`: one line.

## Open

Nothing.
