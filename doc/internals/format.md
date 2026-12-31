# Formatting a card

How [`format`](../user/kshell.md#formatting-a-card), the command of kshell, writes an empty FAT32 or
exFAT on a card. All of it is in `kshell/`: the command in `commands-format.c`, and the code that formats
in `format-card.c`.

- [The command](#the-command)
- [What is written](#what-is-written)
- [The order](#the-order)
- [The second copy of FatFs](#the-second-copy-of-fatfs)
- [format-card.h](#format-cardh)

## The command

1. It finds who the card is: its name, maker, serial number and size. With the OS alive they come from
   `/dev/sd/settings`, and after a kernel crash from the driver's
   [`crash_disk_describe`](drivers.md#diskh).
2. A rehearsal: `format_card` on sectors that read as zeros and whose writes are only counted. It says
   whether the card is refused, while the OS is still alive, and how many sectors will be written, for the
   percentage. The card isn't touched.
3. The question.
4. [`kshell_be_alone`](kernel-kshell.md#ending-the-os) ends the OS.
5. `crash_disk_describe` asks the card again who it is. Another one isn't formatted.
6. `format_card` on the driver's crash calls, with 4 KB of static memory.
7. A person sees the result, and a key restarts the computer. A script gets the result, and kshell stays
   open, as after a crash.

So the card is reached in the same way with or without a crash. The driver is the first one of type
`disk` with crash calls. The card's new serial number comes from the time since the start, because the
clock takes a lock.

The tests (`test/pc/kshell-format.c`) are users of an emulator with an image.

## What is written

The whole card becomes one partition; what was there is lost. It is quick: the old contents
aren't erased, only no longer found, and bad sectors aren't searched for.

| | FAT32 | exFAT |
|---|---|---|
| Chosen by size | up to 32 GB (67,108,864 sectors) | above |
| Type in the partition table | `0x0c` | `0x07` |
| Partition starts at | sector 63 | sector 63 |
| Files start at a multiple of | 4 MB | 16 MB |
| Copies of the FAT | 2 | 1 |

- The partition table is an MBR.
- FatFs chooses the size of the clusters, by the size of the card.
- The card gets no name.
- The start of the files is counted from the start of the card. Flash is erased in large blocks, and writes
  that match them are faster.

Refused, with the card as it was:

- a card too small for the format: 20 MB is too small for both, 64 MB is enough;
- one of 2^32 sectors (2 TB) or more, which an MBR can't describe;
- a read-only one.

## The order

A card pulled out halfway appears as unformatted, never as half good:

1. Sector 0 is filled with zeros, then a flush. From here on the card has no format.
2. The other places of old partition tables are filled with zeros: sectors 1 to 62, and the last 33, where
   GPT keeps a copy.
3. The new file system is written, then a flush.
4. The new partition table is written in sector 0, then a flush.

Step 1 waits until FatFs has accepted the card's size, so a refused card isn't touched.

After an error of the card, nothing more is written. FatFs alone would ignore the errors of three writes
(FAT32's copy of the first sector, and its two summaries of the free space).

## The second copy of FatFs

The formatting is `f_mkfs`, of the same `third_party/fatfs/` as [fs](fs.md), but the kernel's copy is compiled
without it. `kshell/format-fatfs.c` includes `ff.c` again, with formatting on. The two share no variables, so
a card can be formatted while fs uses another.

`kshell/format-fatfs.h` gives the functions other names for the linker, such as `format_f_mkfs`. After an
update of FatFs, a function missing in that list is a "multiple definition" when linking.

The tests (`test/pc/format.c`) use images of up to 64 GB, which take little space on the PC. `fsck.fat` and `fsck.exfat`
check them, and the kernel's FAT code mounts them and writes a file.

## format-card.h

Only inside kshell. It knows nothing but sectors: whoever calls it finds the card, asks the user and shows the
result.

- [`format_for_size`](#format_for_size)
- [`format_card`](#format_card)

### format_for_size

```c
CardFormat format_for_size(uint64_t sectors);
```

What `FORMAT_BY_SIZE` is for a card with this many sectors: `FORMAT_FAT32` or `FORMAT_EXFAT`.

### format_card

#### Synopsis

```c
typedef enum { FORMAT_BY_SIZE, FORMAT_FAT32, FORMAT_EXFAT } CardFormat;

Error format_card(Sectors *card, CardFormat format, uint32_t serial_number,
                  void *work, size_t work_size);
```

#### Description

Erases the card and writes an empty file system on it. It returns when all is on the card.

It uses no locks, memory allocation, log or clock, so it also works after a kernel crash, if the functions of
`card` do.

#### Parameters

- `card`: the card's sectors (`kernel/fs/sectors.h`).
- `format`: `FORMAT_BY_SIZE` chooses as in [What is written](#what-is-written).
- `serial_number`: any number, such as the date. The card's serial number is made from it and
  the card's size.
- `work`: memory for it to use, at least 512 bytes. With more, it makes fewer and larger writes.

#### Return value

The card wasn't touched after these:

- `ERROR_FILE_READ_ONLY`: the card is read-only.
- `ERROR_NOT_SUPPORTED`: too small for the format, or too large.
- `ERROR_BAD_REQUEST`: `work` is `NULL`, or has less than 512 bytes.

Any other error is of the card's functions, as it came. The card is then without a format, or as it was if the
first write failed. If only the last flush failed, the new format may be there.

#### Notes

- One call at a time.
- On exFAT, up to 511 bytes that were in `work` may stay on the card, after the end of a table, where nobody
  reads them.
