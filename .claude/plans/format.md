# `format`: the formatting code (11.1a)

**Not ready (2026-12-28):** `format` is now a command of kshell, with its code in `kshell/` (DECISIONS "No `/mounts`: `format` and `repair` are commands of kshell"). A `/planning` session must revise the places, the second copy of FatFs and the build below; what is written on the card doesn't change.

Goal: a function that writes an empty FAT32 or exFAT file system on a card, given as three functions, with its tests on image files on the PC. The program around it is 11.1b, not this task: nothing here opens a path, prints or reads arguments.

Decisions: `modules/apps/format.md` "The formatting code (11.1a)"; DECISIONS "Programs are in `programs/`, one folder each".

Tried on 2026-12-28 in a scratch folder, on images: `ff.c` and `ffunicode.c` with the two options below, `f_mkfs` with the parameters below, and all names but one hidden with `objcopy`. `fsck.fat` passed on 64 MB, `fsck.exfat` on 64 MB and 64 GB.

## `programs/format/format-card.h`

```c
/* The raw card: all its sectors, of 512 bytes. Whoever makes one puts it first in a struct of its own. */
typedef struct RawCard RawCard;
struct RawCard {
    uint64_t sectors;
    Error (*read)(RawCard *, uint64_t sector, uint32_t count, void *to);
    Error (*write)(RawCard *, uint64_t sector, uint32_t count, const void *from);
    Error (*flush)(RawCard *);
};

typedef enum { FORMAT_BY_SIZE, FORMAT_FAT32, FORMAT_EXFAT } CardFormat;

/* Erases the card. work: memory for it to use, at least 512 bytes; with more, fewer and larger writes. */
Error format_card(RawCard *card, CardFormat format, uint32_t serial_number, void *work, size_t work_size);
```

Its only header from the kernel is `error.h`. Not `fs/sectors.h`, which is private to fs.

- `ERROR_NOT_SUPPORTED`: too small for the format, or 2^32 sectors or more. The card wasn't touched.
- `ERROR_BAD_REQUEST`: `work_size` under 512.
- Any error of the card's functions, as it came. The card is then without a format, or as it was if the first write failed.

## `programs/format/format-card.c`

- `FORMAT_BY_SIZE`: exFAT with more than 67,108,864 sectors (32 GB), otherwise FAT32.
- `f_mkfs("", &options, work, work_size)`, `MKFS_PARM`: `fmt` `FM_FAT32` or `FM_EXFAT` (never `FM_SFD`: we want the partition table), `n_fat` 2, `align` 8192 (FAT32) or 32768 (exFAT, the most that it takes), `n_root` and `au_size` 0. It chooses the cluster size.
- It has FatFs's disk functions (`disk_initialize`, `disk_status`, `disk_read`, `disk_write`, `disk_ioctl`: `GET_SECTOR_COUNT` and `CTRL_SYNC`), on one static pointer to the card in use. `get_fattime` gives `serial_number`: in `f_mkfs` the date is only used to make the serial number (`ff.c:6188`).
- `disk_write` does three things more:
  1. **Before the first write**, it clears the old tables: sector 0 alone, a flush, then sectors 1 to 62 and the last 33 (GPT's copies). Here and not at the start, because by then `f_mkfs` has accepted the size, and a refused card must stay as it was.
  2. **Before writing sector 0**, which `f_mkfs` does last (`create_partition`), a flush.
  3. **After an error**, it keeps the first one and refuses every later write. `f_mkfs` ignores errors of three writes (the backup boot sector and the two FSINFO), and would finish with a table on a damaged card.
- `FR_OK` with a kept error is that error; `FR_MKFS_ABORTED` is `ERROR_NOT_SUPPORTED`.

## FatFs compiled twice

- `third_party/fatfs/ffconf.h`: with `FATFS_FOR_FORMAT` defined, `FF_USE_MKFS` is 1 and `FF_USE_LFN` is 1 (a static buffer, so no memory functions; exFAT doesn't compile without long names). Without it, everything as now. `ff.h` finds the `ffconf.h` beside it, so another folder with `-I` wouldn't work. Say it in that folder's README, whose first lines say that only `kernel/fs/fat.c` uses it.
- Makefile: `$(BUILD)/programs/format/` gets its own `ff.o` and `ffunicode.o`, compiled with `-DFATFS_FOR_FORMAT -w`, and `format-card.o` with the usual warnings and `-DFATFS_FOR_FORMAT`. For the test they are joined in one object, `ld -r`, then `objcopy --keep-global-symbol=format_card`: the test also has the kernel, with its own `f_open`, `disk_read` and the rest.
- The kernel's build and the Nano's don't change.

## Test: `test/pc/format.c`

In `FILES` of the Makefile (one thread, slow under ThreadSanitizer), linked with the object above. `image.h` for the images; a small `RawCard` over an `Image`. Large images are sparse (`truncate`), and copies of them too (`dd conv=sparse`).

- FAT32 on 64 MB and 32 GB, exFAT on 64 MB and 64 GB. Each: one partition at sector 63, type 0x0c or 0x07 (`partition_find` with `others` 0); `fsck.fat -n` or `fsck.exfat -n` on the partition, copied out; then `fat_mount`, an empty root folder, a file written and read, `fat_unmount`, and `fsck` again.
- The first sector of files is a multiple of `align`, and the FAT32 has two tables (read from the boot sector).
- `FORMAT_BY_SIZE`: 67,108,864 sectors is FAT32, one more is exFAT. The serial number changes with the argument.
- Refused, and no write made (`image.writes`): FAT32 on 20 MB, exFAT on 20 MB, 2^32 sectors (only the count, no such image), `work_size` 511.
- `work_size` 512 and 32768 give the same card.
- What was there before: a GPT card with two partitions, made by `sfdisk`, and a card with FAT32 and no table (`mkfs.fat`). After: one partition, sectors 1 to 62 and the last 33 all zeros.
- Cut after each write, on 64 MB in both formats: with the first k writes made and the rest lost, `partition_find` gives the old card for k = 0, `ERROR_NOT_SUPPORTED` for all others, and the new one only with all. Many writes with a small `work`: use 32768.
- Each write failing in turn (`failing_write`): the error comes back, nothing is written after it, and there is no partition, except when the first one failed.

Then `make test`.

## Documents

- `doc/internals/format.md`, in the index of `doc/internals/README.md`: what is written on the card, the limits, the header, and that no program uses it yet. `doc/user/` nothing until 11.1b.
- `modules/apps/format.md`: the Code map.
- `STATUS.md`: one line.

## Open

Nothing.
