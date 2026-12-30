# fs

Files on the card, and mounting. What it must do and its general decisions: `design.md` "File systems" and the DECISIONS entries named there.

## Code map

| File | What it has |
|---|---|
| `kernel/fs/tree.h` | `FileTree`, only inside fs: the calls between its common code and what keeps the files, inline |
| `kernel/fs.h`, `kernel/fs/fs.c` | The module: names and cards, mounting, saving, its thread, events, values and actions, and the resources of the cards with their locks |
| `kernel/fs/files.h`, `files.c` | A `FileTree` above the FAT code: files with several users, removed or renamed while open, folders and links that are held, `.removed` |
| `kernel/fs/dates.h`, `dates.c` | The exact dates of the last 512 changed |
| `kernel/fs/card.h`, `card.c` | A card as `Sectors`, over its driver, also across restarts; `fs_lock` |
| `kernel/fs/raw-card.h`, `raw-card.c` | `/dev/sd`: the card's bytes and details |
| `kernel/fs/sectors.h` | `Sectors`, what the FAT code reads and writes |
| `kernel/fs/partition.h`, `partition.c` | Finding the partition with files, in MBR and GPT |
| `kernel/fs/fat.h`, `fat.c` | `tree.h` on FatFs: mounting, FatFs's disk functions with the order of writes and the "not finished" mark, errors, links, ids |
| `kernel/fs/fat-date.h`, `fat-date.c` | The dates of FAT and exFAT |
| `third_party/fatfs/` | FatFs with its author's patches; ours is only `ffconf.h` (its README) |
| `test/kernel/file-tests.h`, `folder-tests.h` | The tests that all files must pass, on a `FileTree`; those of a folder as a database |
| `test/kernel/resource-files.h`, `test/resource-files.c`, `card-files.h` | The resources of a module, or of a card, as a `FileTree`, for those tests |
| `test/kernel/fs-cards.c`, `fs-writing.c`, `memory-cards.h` | The module with up to 5 cards in memory; the shared tests through it |
| `test/kernel/raw-card.c` | `/dev/sd` with cards in memory: every part of the bytes, cards swapped, restarts, turns with files |
| `test/kernel/fs-added.c` | `fs_add_tree`, with `/tmp` as `sd`: the shared tests, dates changed below, cards beside it |
| `platform/pc/card-folder.c` | The emulator's card as a folder of the PC: `tree.h` on Linux's files |
| `test/pc/card-folder.c` | It, through fs: the shared tests, what Linux sees, links that lead out, hidden names, changes from outside |
| `test/pc/fs.c` | The module with the emulator's card: taken out, swapped, read-only; removed while open; dates |
| `test/kernel/fs-restart.c` | Restarts of the driver, cards swapped or pulled out, a damaged sector, `fs_stop` |
| `test/pc/fs-saving.c` | Saving by itself, on the emulator's card, checked with `fsck` |
| `test/pc/fs-cuts.c` | Power cuts after each write, and with some writes missing |
| `test/pc/files.c` | `files.c` and `dates.c` on images of each format, with writes that fail |
| `test/pc/image.h` | An image file as `Sectors`, and running the PC's tools |
| `test/pc/partition.c` | Partition tables |
| `test/pc/fat.c`, `test/pc/fat-write.c` | The FAT code on images of each format: reading, and writing |

## Decisions

- **2026-12-29, How the raw card works (7.11).** (Claude, while developing.)
  - A read of `data` sleeps for 1 ms after each 64 KB. Why: on the Nano, who lets a lock go can take it again before who waits for it, so files waited for the whole read.
  - What `/dev/sd` needs is allocated at its first open, and stays. Why: in each slot, as planned, it took over 2 KB of the budget of `make test-small`. Freeing it at the close would need a count, for 0.7 KB.
  - The `RawPlace` has the number of the card that the resolver knows, and any other card is `ERROR_GONE`. Why: a new card may be there before the resolver is told that the old one went, and what was open would read the new one.
- **2026-12-28, The raw card is in fs, and only read (7.11).** (Andre: his idea to put it in fs, and only reading.)
  - There is no module `storage`: fs gives `/dev/sd/data` and `/dev/sd/settings`. Why: it already registers `/dev/sd`, reads the sectors across restarts of the driver, has the card's lock and knows its details; another module would need new calls to ask for all that.
  - Programs can't write to it. Why: `format` and `repair`, the reason for writing, are now commands of kshell that don't use it; without writers, fs needs no rule about mounting while someone writes, and no program can erase a card. The cost: writing a card's image is done on the PC. It can be added later without changing those who read. Replaces DECISIONS "The raw card can be written only while its files are not mounted".
  - The small choices (Andre, Claude's picks):
    - `settings` has `name`, `maker`, `serial_number`, `size` in bytes and `read_only`, and none can be changed.
    - Also `free`, the free bytes of its files, only while they are mounted. (2026-12-28, for POSIX's `statvfs`.)
    - `data` is read from any byte, in any amount. Why: programs needn't know about sectors.
    - While `/sd` is mounted, a read gives what is on the card, without what fs hasn't saved. For an exact copy, unmount first. Why: reading never makes fs write.
    - Long reads go in pieces of 64 KB. Why: files on the same card get their turn.
    - A card that isn't mounted, or has no format, has both too.
    - After the card is taken out, what was open is `ERROR_GONE`, also if the same card comes back; a restart of the driver isn't noticed. Why: as with files.
    - With a PC folder as the card, `/dev/sd` is empty: no `settings` either. Why: a folder has no maker or serial number.
- **2026-12-28, How fs gives its files as resources (7.24).** (Claude, while developing.) It replaces the `Volume` of the entries below: what was `volume.h` is `kernel/fs/tree.h`, and `fs_add_volume` is `fs_add_tree`.
  - Inside fs the old interface stays, as `FileTree`. Why: the FAT code, the PC folder and `files.c` still need one between them, and their tests of power cuts run below the module.
  - A file has one `Open`, and one `File` below, for all who opened it: opened to read, and again when the first one writes. Why: the resolver needs the same pointer for the same file, and a file with the mark `read_only` can't be opened to write.
  - An open folder or link is a `Held` of `files.c`, which keeps its path after a rename. Why: FatFs has nothing that stays with a folder.
  - `fs_next`, `fs_mount`, `fs_unmount` and the events use the card's name. Why: no `FileTree` leaves fs, and with the name one has the path. `fs_name` is gone. So whoever formats a card that could never be mounted can mount it, which was an open question (7.1.3).
  - The resolver is told with a lock of its own, before the events. Why: after `fs_mount` the path must be there, even while another thread is in a slow event.
  - `list` takes the card's lock for each name. Why: who gets the names may use the card.
  - The value `volumes` of the part is now `mounted`.
- **2026-12-26, The interface of all file systems is `Volume` (7.1).** (Andre. Replaced on 2026-12-28 by the resolver's callbacks: `resolver.md`.) A `Volume` is one mounted set of files, such as `/sd` or `/tmp`: a struct of functions, called with a path inside it. fs, `ramdisk`, the FAT code and the emulator's PC folder each fill one in. Why: callers don't know which they use, the same tests run on all, and the resolver needs no list of modules. Rejected: functions of each module with the whole path; the name `FS`, tried and dropped, since `fs` is already the module. Programs never see it: they only have resources. (Since 2026-12-28 there are no volumes: `modules/kernel/resolver.md` "No volumes: each card is an instance of fs".)
- **2026-12-26, The calls of `volume.h` (7.1).** (Andre approved the signatures.)
  - Each read and write says its position. Why: `process` keeps the positions.
  - Creating a file is part of opening it. Why: two programs can't both believe they created it.
  - Writing at the end is a call of its own. Why: two programs writing to one log don't overwrite each other.
  - Links aren't followed: a path with one gives `ERROR_FILE_IS_LINK`, and the resolver then looks for it. Why: ordinary paths cost nothing extra.
  - Writing past the end fills the gap with zeros, as in POSIX.
  - Dates are in microseconds since 1970, UTC. Why: `make` must see a change made in the same second (DECISIONS "Exact dates for the last 512 files changed"). Rejected: seconds, approved first by mistake; nanoseconds, which our clock doesn't measure.
  - `FileInfo` has an `id`, equal for two paths of the same file. Why: on FAT, `A.txt`, `a.txt` and a short name (`ATXT~1`) can be one file, and opening it twice would destroy data; POSIX's `stat` needs it too.
- **2026-12-26, A `Volume` is never freed (7.1).** (Andre. Replaced on 2026-12-28: callers have resources.) It belongs to the name `/sd`, not to the card: without a card its calls give `ERROR_GONE`, and the next card uses the same one. `/sd2` is made only when two cards are in at once. What belongs to one card is freed when it is unmounted. A `File` belongs to its card: after that goes it only gives `ERROR_GONE`, even if the card comes back, until it is closed. Why: a card can go away in the middle of any call, and nobody has to count who holds the pointer. Rejected: one for each card put in, freed by its last user.
- **2026-12-26, Small choices of fs (7.1).** (Andre, Claude's picks.)
  - Refused names: `\ : * ? " < > |`, control characters, and a space or dot at the end. Why: FAT can't have the first ones, and FatFs silently drops the last.
  - A file with the read-only mark can't be removed or replaced until the mark is cleared, as on Windows.
  - A link is a "hidden" file with one line of text, up to 1,023 bytes; any other hidden file is ordinary. Why: macOS and Windows leave hidden files of their own.
  - Saving happens one second after the last write, and at least every 5 seconds. Why: a program that never stops writing would never be saved.
  - The clock and the time zone are given to `volume.h`, not to fs. Why: `ramdisk` needs the time too, and doesn't depend on fs.
  - At most 4 cards at once. Why: FatFs has a fixed limit; a fifth is only logged.
  - We find the partition, and FatFs sees only that part of the card. Why: its own search needs another configuration for GPT.
  - FatFs is R0.16 from its author's site, in `third_party/fatfs/`. Why: ESP-IDF's copy is modified.
  - The tests run on the PC, with images made by `mkfs.fat` and `mkfs.exfat` and checked by `fsck`. The Nano only compiles fs until 5.6.
- **2026-12-26, How the FAT code reads (7.1.1).** (Claude, while developing.)
  - `fat_mount` finds the partition itself; whoever wants the number of other partitions, or why there is none, calls `partition_find` too. Why: the approved `fat_mount` has no place for them, and reading the table twice costs nothing.
  - What decides is a partition's first sector; primary partitions come before logical ones.
  - A name that ends in a dot or a space isn't found. Why: FatFs drops the ending, and would open another file.
  - After a read error the same read may be tried again, with FatFs's error mark and buffer cleared; a list that failed keeps giving the error. Why: FatFs would refuse the file for ever, and would say that the list ended.
  - A file with a size and no content is `ERROR_FILE_DAMAGED`. Why: `f_lseek` would give it a cluster, writing on the card during a read.
- **2026-12-26, How the FAT code writes (7.1.2).** (Claude, while developing.)
  - A call that only creates (`OPEN_NEW`, a new folder or link) gives `ERROR_FILE_EXISTS` for whatever is there, a link too. Why: POSIX does so, and a program that wants a new file must not end up writing through a link.
  - `OPEN_EMPTY` opens and cuts. Why: FatFs's own way (`FA_CREATE_ALWAYS`) clears the marks, so a program compiled again would stop being executable.
  - After a failed write the same call may be tried again. For that, `fat.c` sets two marks of `FIL.flag` that `ff.c` keeps to itself. Why: FatFs forgets, after some errors, that it has something to save, and a later flush would say `OK` without writing. Check them when FatFs is updated.
  - On exFAT a new folder needs 3 free clusters. Why: when the folder above can't grow, `f_mkdir` (R0.16) gives back the cluster with an `FFOBJID` that it never filled in, and may free those of other files. Found by reading the code, not seen happening. We don't edit `ff.c`.
  - A file that would grow by more than the whole card is refused at once. Why: finding out by writing zeros would fill the card first.
  - Renaming a path to itself does nothing. Why: with a short name, FatFs would throw the long one away.
  - The FAT code doesn't check whether a file is open. Why: fs has to know it anyway, to share it (7.1.4).
- **2026-12-26, How the module works (7.1.3).** (Claude, while developing.) Threads and locks: `doc/internals/fs.md`.
  - `volume.h` also has `volume_minutes_east`, beside `volume_now`. (Approved by Andre, 2026-12-27.) Why: whoever implements a volume needs the time zone for its dates.
  - Events wait in a queue that any thread may empty, and nobody waits for them. Why: a module may call fs from inside an event, and the others must still hear all in order.
  - In a swap, the old card's `unmounted_event` is told before the new one is mounted. Why: both have the same `Volume`.
  - `fs_mount` on what is mounted is `OK`: the caller has what it wanted.
  - The log says "mounted" once the free space is known. Why: only then the FAT code tells the format; asking earlier needs a new call in `fat.h`.
  - A card that can't be mounted makes the part `fs` failed. Why: it is the only way for `check` to show something that isn't a number.
  - The driver's `check` runs with the volume's lock. Why: a disk gets one call at a time.
- **2026-12-26, How files that are open work (7.1.4).** (Claude, while developing.) What it does: `doc/internals/fs.md` "Files that are open", "Exact dates".
  - `files.c` is itself a `Volume`, above any other. Why: fs keeps only cards and locks, the PC folder (6.5) can use it, and it is tested without cards.
  - Paths are compared by the `id` of their folders, not by their text. Why: a folder has other names too, with other capitals or short ones.
  - A list of a folder that is renamed goes on: the rest of it is read into memory before the rename. Why: the FAT code's list needs the folder's path. Rejected: ending the list, which would hide files without saying so.
  - The table of dates also keeps when each file was saved. Why: the card gets that date, not that of the change, and a list has only the card's to compare.
  - The FAT code marks `.removed` as hidden when it is created. Why: `volume.h` has no call for that mark, and only FAT needs it.
  - A rename that fails is undone or ended in `fat.c`. Why: FatFs may leave a file with two names, and removing one would free the content of the other.
  - Who had a file open to write goes on after it gets the read-only mark, as in POSIX.
  - `test/pc/files.c` isn't in `make test-threads`. Why: it has one thread, and its CPU time there made other tests pass their 30 s.
- **2026-12-26, How saving, power cuts and restarts work (7.1.5).** (Claude, while developing.) What it does: `doc/internals/fs.md` "Restarts of the driver", "Saving", "The not finished mark".
  - `fat.c` flushes before each sector of a folder or of the table. Why: a disk may change the order of writes until a flush, and without this the test with missing writes loses files. The cost: more flushes, not measured on a real card yet (5.6).
  - The last sector of the table waits in memory. Why: FatFs links a folder's new cluster before emptying it, and a cut there would show old data as names. We don't edit `ff.c`.
  - A file that is cut has its entry saved before its space is freed. Why: otherwise the old entry could lead to another file's new content.
  - If the driver restarted with something not flushed, the mark stays on. Why: nobody knows what was lost; keeping copies of all that isn't flushed would cost memory.
  - A failed saving is tried every 5 seconds and logged once. Why: the disk may recover, and a broken one must not fill the log.
  - `fs_unmount` unmounts even if the card can't be saved. Why: a broken card could never be unmounted; its mark tells.
  - A card unmounted by hand stays so after a restart of the driver. Why: someone may be writing to the raw card (when decided, `repair`, which since 2026-12-28 ends the OS instead).
  - `fs_stop` leaves the cards mounted. Why: a later write puts the mark on again, which is right.
  - fs's thread has a note that there is work, besides being woken. Why: a call of its own that waits for a driver takes the waking. That made `fs-cards` wait for ever.
- **2026-12-27, After a power cut, `.removed` loses only its names (7.19).** (Andre, Claude's pick.) On a card that has the "not finished" mark when it is mounted, the names in `.removed` are taken away without freeing their space; `repair` (11.2) frees it later. Without the mark, they are removed as now. Why: FatFs renames in two writes, so a cut between them leaves two names for the same content, and freeing it through the one in `.removed` destroys the file that the other still leads to. The worst is then lost space. The mark stays until a repair, so every later mount does the same.
  - FAT12, which has no mark, always counts as cut. Why: nothing tells whether it was, and lost space on so small a card is better than a lost file.
  - An empty folder that was replaced stays in `.removed`, hidden, until `repair`. Why: FatFs can't take away a folder's name without freeing its space, and we don't edit `ff.c`. The cost is one cluster.
  - The FAT code decides, in one function that `files_mount` receives. Why: `files.c` works above any volume and knows nothing of marks.
- **2026-12-27, `repair` mends half-written names on exFAT (11.2, not built yet).** (Andre, Claude's pick.) A name whose entries take two sectors is written in two writes, and a power cut between them leaves it unreadable: its file can't be found, though the content is still there. `fs-cuts.c` saw it with new names; for an old file whose size changes it follows from the code (`store_xdir`). fs stays as it is, and `repair` rebuilds such names where it can, when it learns exFAT. Why: it is rare, and FAT doesn't have it. Rejected: accepting the loss.
- **2026-12-27, The emulator's card as a PC folder (6.5).** (Andre, Claude's picks.) A `Volume` in `platform/pc/`, below `files.c` as the FAT code is.
  - fs gets it with one new call, `void fs_add_volume(Volume *below)`, which only the emulator uses. Why: the smallest way, and the Nano doesn't change. Rejected: a function in `platform.h`, which the Nano would need only to answer "none"; a device type for volumes, with a driver for one user.
  - With a folder there is no raw card: no `/dev/sd/data` (at first no `/dev/sd` at all; since 2026-12-28 "A PC folder is `/dev/sd` too"), and `format` and `repair` need an image. Why: a folder has no sectors. Rejected: inventing them from the files, as QEMU's `vvfat`; much code, and a mistake would destroy files on the PC.
  - `--card` takes an image or a folder. Without it, `/sd` is the folder `sd` in the emulator's folder, so files are kept between runs; `--no-card` is the empty slot.
  - Capitals are compared with FatFs's table. An exact name wins; if two differ only in capitals, a list shows one, and the log says so.
  - What a card can't have (names, sockets and the like) is hidden, and logged once. Names have at most 255 bytes, Linux's limit.
  - Links are symbolic links, never followed by the emulator. Why: a link must not lead a program out of the folder. They can't have marks, since Linux has none for them.
  - The marks are the owner's permissions. Unlike on a card, nothing can be created or removed in a read-only folder.
  - What the PC changes appears at once, with its exact date. So fs's table of exact dates isn't used for it. (Claude, while planning: the table would hide the date of a file edited on the PC.)
  - Dates come from the emulator's clock, not the PC's, as in every volume.
  - It can't be taken out, only unmounted by hand. Why: an image already tests that; so tests that take the card out need an image.
  - Writes go to Linux at once, with no "not finished" mark and no repair. A second emulator with the same folder is refused. The free space is the PC's; a folder without write permission is a read-only card.
- **2026-12-27, How `fs_add_volume` works (6.5.1).** (Claude, while developing.)
  - The slot of `sd` keeps the pointer, and `fs_init` leaves it as it is. Why: `platform/pc/main.c` runs before `fs_init`.
  - It is a kernel crash too if a card already has the name `sd`. Why: that card would be lost without a word. So it is called before `drivers_start`, a little earlier than the header asks.
  - Its test isn't for the board. Why: only the emulator calls it.
- **2026-12-27, How the card as a PC folder works (6.5.2).** (Claude, while developing.)
  - The tests' programs start with `--no-card`. Why: all of them have the emulator's `main`, which would give fs the default folder, and those of fs put in their own card.
  - Only a gap before a write, and the growth of `file_set_size`, is compared with the free space. Why: `volume.h` says that what fitted of a write stays.
  - `card-folder.c` refuses to move a folder with something in it to `.removed`. Why: `files.c` moves there a folder that is replaced, having seen nothing in it, but it may have hidden things, which would disappear from where the user put them.
  - A file that replaces another gets the capitals that were asked for. Why: it is what a rename says.
  - Something hidden counts with other capitals too. Why: beside a FIFO `fifo`, a new `FIFO` would be the same name on a card.
- **2026-12-28, How the contents of a file are replaced (7.5.1.5).** (Claude, while developing the plan; why it is done so: `resolver.md` "A module replaces the contents of a file".)
  - The name of an open file comes from a list of its folder (`real_name` in `fat.c`, `tree_real_name` in `tree.h`). Why: FatFs's `f_stat` gives back the name with the capitals it was asked for. A short name, or other capitals outside ASCII, are found by the file's id, tried only on those of the same size and date.
  - On exFAT the free space is checked before anything is written. Why: FatFs can't free all of a new content that is in pieces before its entry is written, so a full card would lose space.
  - On FAT32 the entry is saved once more after the old space is freed. Why: FatFs writes the card's count of free space only when it saves something, and `fsck` found it wrong.
  - If only freeing the old space fails, the call is `OK` and the log says that space was lost. Why: the file has its new contents, and an error would say that it doesn't.
  - `fs-cuts` accepts a half-written number in the table of FAT12. Why: there a number may be in two sectors; it was of a new content that no file had yet.
- **2026-12-28, A PC folder is `/dev/sd` too (7.26).** (Andre, Claude's pick.) When the emulator's card is a PC folder, `/dev/sd` exists, but never has `data`, and `format` and `repair` still need an image, and fail with a clear error. Why: programs see the same in the emulator and on the Nano, and the resolver already registers `/dev/sd` for a folder. Replaces "no `/dev/sd`" of 6.5. (It was decided for what `/mounts` shows, dropped the same day: DECISIONS "No `/mounts`: `format` and `repair` are commands of kshell".)
