# fs: saving, power cuts and restarts (7.1e)

After 7.1d; the last of 7.1. Goal: an idle card is always complete, an interrupted one is marked, and open files survive a restart of the driver.

Decisions: DECISIONS "The card can be pulled out without ejecting it", "After a power cut the kernel says the card may need a repair, and doesn't check it"; `modules/kernel/fs.md` (1 and 5 seconds); `design.md` "Disk" (identity after a restart).

## What the code needs

- **Saving**: fs's thread flushes a volume's changed files 1 second after its last write, or 5 after the first that wasn't saved. Names (create, remove, rename) count as writes. Each file is `f_sync`ed, then one `flush` of the card. A failure is logged, and given once, by the next write, flush or close of each file concerned.
- **The "not finished" mark**, in `fat.c`, between FatFs and `Sectors`:
  - Where: FAT16, bit 15 of the table's entry 1; FAT32, bit 27 of the same; exFAT, bit 1 of `VolumeFlags` (byte 106 of the first sector). On while unfinished: the bit is 0 in FAT, 1 in exFAT. FAT12 has none.
  - It goes on, and is flushed, before the first write after a rest; off, after the save's flush, and flushed again.
  - FatFs keeps a copy of the table's first sector and may write it back later. So whenever it writes that sector (both copies on FAT), set the bit in what goes out to what it must be now.
  - exFAT's checksum of the start sectors leaves out `VolumeFlags`.
  - On at mounting: say in the log that the card may need a repair, show it in the part's values as wrong, and leave it on until the repair, also after our own saves.
- **Order of writes**: a cut may leave used space that belongs to no file, never a file with another's data. Look at what FatFs does (`f_sync` writes the table before the folder entry?) and test it, don't trust it. Report to Andre if a case breaks this.
- **Restart of the driver**: `removed_event` with `restarting`: keep the mounting and wait. The new `added_event` compares maker, name, serial number and number of sectors with `disk_describe`: the same, the `Device` is replaced and the request in progress goes on by itself (`driver_retry`); another, the old mounting is gone and the new card is mounted. If the driver failed, the card is gone.
- **No answer**: before the retry, call `check` once: if the card is out, it is `ERROR_GONE` without a restart. A removal that isn't a restart always ends the mounting, even if the same card comes back.
- **What the disk had not saved** before the restart may be lost: after one, save everything again that isn't known to be flushed, or, if that can't be known, turn on the mark and log it.
- **FatFs keeps an error** in the open file (`FIL.err`) and refuses everything after it: after an error that passed, close and open the lower file again.
- **`fs_unmount`, and stopping the computer**: save, take the mark off. A new `fs_stop()` does it for all volumes, called in both functions of `kernel/stop.c` between `programs_stop` and `drivers_stop`.
- Values: `unsaved` for each volume. Action: `save`.

## Tests

`test/kernel/fs-saving.c`, with a fake `DiskDriver` in memory that records every write and flush:
- An idle card is complete: copy it after 1.5 seconds; `fsck` clean, no mark. A writer that never stops: saved within 5 seconds.
- **Power cut**: for a series of creates, writes, appends, renames, replaces and removes, build the card as it was after each write, for all points if they are few or 200 spread ones. Each mounts, has the mark if a save was in progress, `fsck` finds at most lost space, and every file saved before is whole. Also with the writes since the last flush in another order.
- The mark for each format, against `fsck.fat` and `fsck.exfat`, and that FatFs's old copy never turns it back.
- A restart in the middle of a read and a write: the data is right and the file still works. Another card after it; the driver failing for good; a card pulled out in the middle of a write, and the same one put back: old files `ERROR_GONE`.
- A damaged sector: that file's error, the others go on. A failed automatic save: the next write has the error, once.

These run on the PC (they need `fsck`). Keep each program under the 30 s of `test/run.sh`: split it by format if needed. `make test-threads`.

## Documents

`doc/internals/fs.md` (saving, the mark, restarts), `doc/user/`: a card can be taken out when idle, and what the message about a repair means. Code map. `STATUS.md`: 7.1 done; 7.2, 6.5 and the resolver can follow.
