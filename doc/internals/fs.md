# fs.h

The files of the cards (`kernel/fs.h`). The module `fs` mounts each card by itself, at the
start and when it is put in, and unmounts it when it is taken out. The [resolver](resolver.md) then finds
its files in `/sd`, and what can be done with them is in [Files and folders](folder.md). The card itself,
without its files, is in [`/dev/sd`](#the-raw-card).

- [Cards and names](#cards-and-names)
- [A card that goes away](#a-card-that-goes-away)
- [Restarts of the driver](#restarts-of-the-driver)
- [Saving](#saving)
- [The "not finished" mark](#the-not-finished-mark)
- [Files that are open](#files-that-are-open)
- [Exact dates](#exact-dates)
- [The raw card](#the-raw-card)
- [Looking and commanding](#looking-and-commanding)
- [Threads and locks](#threads-and-locks)
- [Functions](#functions)

What is written is [saved by itself](#saving) about a second later, and a card that wasn't
finished [has a mark](#the-not-finished-mark).

## Cards and names

- A new card gets the first free name of `sd`, `sd2`, `sd3` and `sd4`. A fifth card is
  ignored, and the log says so.
- Only the first partition with FAT or exFAT is used.
- `sd` can be files that aren't on a card, given with [`fs_add_tree`](#fs_add_tree). The
  first card is then `sd2`, and there are at most three.

```
fs: sd: ignored 1 other partition
fs: sd: mounted, exFAT, 59 GB
fs: sd: unmounted: its card is gone
fs: ERROR: sd: can't be mounted: no FAT, exFAT or partition table
```

The line `mounted` comes once the free space is known, which on a large card may take a
moment. The files can be used before that.

A card that can't be mounted is tried once. After formatting it, use the action `mount`.

## A card that goes away

From the moment that the driver says so, every function of what is open gives `ERROR_GONE`, for ever, even
if the same card comes back. A moment later its paths are gone too.

A driver with [`check`](drivers.md#check) can't tell by itself. fs asks it once a second,
when its disk was idle for that second, and also when a call gets no answer: if the card is
out, the call gives `ERROR_GONE` without a restart of the driver.

## Restarts of the driver

A driver that doesn't answer is restarted, and announces its cards again. fs compares the
maker, name, serial number, sector size and number of sectors:

- The same card: the call in progress goes on by itself, files stay open, and no
  [event](#mountevents) is told. A card unmounted by hand stays unmounted.
- Another card, no card when the driver works again, or a driver that failed: the old one is
  gone, as if taken out. Another is mounted as a new one.

So a driver must announce its cards inside `start`. When one of several cards of a driver is
swapped during a restart, another of them may count as gone too.

What the disk had not saved yet when its driver was restarted may be lost, and fs can't know
what. If something was written since the last flush, the log says so and the card keeps its
mark.

## Saving

The thread `fs` saves a card 1 second after its last change, and at the latest 5 seconds
after the first one that wasn't saved. Creating, removing and renaming are changes too. It
flushes each changed file, then the card, and takes the mark off. So a card that was idle for
a moment can be pulled out.

If a file can't be saved, the log says so once, and so does its next write or flush,
which then gives the error (a write does nothing else). If that only happens when the last one closes it,
the log says it. fs tries again every 5 seconds. The
other files are saved.

The `flush` of a file saves it at once. The mark still goes off only with the next saving.

The `flush` of a folder saves the whole card now, as the thread would, so the names in it survive a power cut.
[`copy`](copy.md#moving) needs that before it removes the original of a move.

## The "not finished" mark

A bit on the card that says that something was being written, which Windows uses too. FatFs
doesn't know it; `kernel/fs/fat.c` puts it on before the first write after a rest, and takes
it off after saving.

| Format | Where | While unfinished |
|---|---|---|
| FAT12 | none | |
| FAT16 | entry 1 of the table, bit 15 | 0 |
| FAT32 | entry 1 of the table, bit 27 | 0 |
| exFAT | byte 106 of the first sector, bit 1 | 1 |

A card that has it when it is mounted was cut in the middle of something. It is used as any
other, but the mark stays, whatever is saved later, until a repair, so every later mount treats
it as cut ([`.removed`](#files-that-are-open)):

```
fs: ERROR: sd: was not finished when it was last used, and may need a repair
```

### What a power cut leaves

At most used space that belongs to no file, with these exceptions:

- A rename between two folders, or to a name in another sector, may leave both names, with
  the same content.
- On exFAT, a name whose entries take two sectors may be left half written. That file can't
  be found then, also if it was an old one whose size was being saved.

For this the order of writes matters, and a disk may change it until a flush. So `fat.c`
flushes before each sector of a folder or of the table. It also changes FatFs's order twice,
and replaces contents in its own way:

- A folder that grows gets its new cluster before FatFs empties it. So the last sector of the
  table waits in memory until the next sector of that kind, or the next flush.
- A file that is cut has its entry saved with the new size before its space is freed.
- [`file_replace`](tree.md#file_replace) writes the new contents to free space, flushes, writes the
  file's entry, which then leads to them, and only then frees the old space. If that last part
  fails, the call is `OK`, and the log says that space was lost.

## Files that are open

What callers see is in [Files and folders](folder.md#files-that-are-open). `kernel/fs/files.c` does it,
as a [`FileTree`](tree.md) of its own between fs and the FAT code, or whatever else keeps the files:

```
fs.c      names, cards, locks, resources
files.c   files that are open, exact dates
fat.c     FAT and exFAT, one user for each file; or the tree of fs_add_tree
```

- Below, each file is open once, for reading until the first who writes. Its `id` tells
  that two paths are the same file.
- fs has one resource for each file, folder or link that is open. A folder or link is a `Held`
  of `files.c`, which follows it when it, or a folder above it, gets another path.
- A folder [tells](folder.md#telling-of-new-and-written-files) of its files with the card's lock held. The card is
  asked which folder and which name it is only while some folder of it is open.
- To move an open file it is saved, closed, renamed and opened again.
- A file removed while open goes to `.removed`, in the main folder, until its last user
  closes it. Nobody sees that folder: a path into it is `ERROR_FILE_NOT_FOUND`, and creating
  it is `ERROR_FILE_BAD_NAME`.
- A file that is replaced goes there too, open or not, until the new one has its name. So
  a power cut doesn't lose both, but on a full card, where `.removed` can't be created, it
  is `ERROR_FILE_NO_SPACE`.
- FatFs renames in two writes: the new name, then the old one goes. A power cut between them
  leaves both names with the same content, and one of them may be in `.removed`.
- So the next mount, unless the card is read-only, empties `.removed` with
  [`fat_remove_left`](tree.md#the-fat-code):

| The card | A file in `.removed` | An empty folder there |
|---|---|---|
| had no mark | is removed | is removed |
| had the mark, or is FAT12, which has none | loses its name, and its space stays in use until a repair | stays, hidden, until a repair |

```c fragment
Error files_mount(FileTree *below, const char *name,
                  Error (*remove_left)(FileTree *below, const char *path),
                  bool has_exact_dates, FileTree **tree);
Error files_unmount(FileTree *tree);
Error files_save(FileTree *tree);
unsigned files_unsaved(const FileTree *tree);
```

The tree below must be used only through the new one, one call at a time. `name` is for
the log. `remove_left` removes each thing that a power cut left in `.removed`; it is NULL if
the card is read-only. With `has_exact_dates` the [dates](#exact-dates) always come from below.
`files_save` saves the changed files, and `files_unsaved` counts them.

## Exact dates

A card has dates in steps of 2 seconds. `kernel/fs/dates.c` remembers the exact ones of the
last 512 files, folders and links changed, on all cards together, until the card is
unmounted. The number is the platform's [`EXACT_DATES`](platform.md#platform_limitsh). Setting a date forgets the exact one.

The exact date is that of the change. The card gets the one of when the file was saved, which
may be later.

A list has no ids. So for each thing whose date on the card may be one of those, it is looked
for by its path, which makes a list slower just after many changes. If the time zone changes
meanwhile, a list may show the card's date until the next change.

A tree of [`fs_add_tree`](#fs_add_tree) keeps exact dates itself, so none of this is used
for it. A date changed there by others is seen at once, also of an open file.

## The raw card

`/dev/sd` has the card itself, also when it isn't mounted or has no format. `/dev/sd2` to `/dev/sd4` have the
same for theirs. All of it is only to read. `kernel/fs/raw-card.c` does it.

- **`/dev/sd/data`**: a [block](block.md) with all the bytes of the card. It can be read from any byte, in any
  amount. Opening it to write is `ERROR_FILE_READ_ONLY`, and `block_map` is `ERROR_NOT_SUPPORTED`.
- **`/dev/sd/settings`**: a [database](database.md) with these keys. A change is `ERROR_FILE_READ_ONLY`.

| Key | |
|---|---|
| `name`, `maker`, `serial_number` | texts, as the driver gives them; may be empty |
| `size` | of the whole card, in bytes |
| `read_only` | the card's own lock |
| `free` | the free bytes of its files. Only while they are mounted: otherwise `ERROR_NOT_FOUND`. The first time may take long on a large card |

```c fragment
Block *card;
uint8_t start[512];

if (block_open("/dev/sd/data", OPEN_READ, &card) == OK) {
    block_read(card, 0, start, sizeof start, NULL); /* the first sector */
    block_close(card);
}
```

- While the card is mounted, a read gives what is on it, without what isn't [saved](#saving) yet. For an exact
  copy, [unmount](#fs_unmount) it first, and then open `data`.
- What is open is `ERROR_GONE` for ever once the card is taken out, as with files, and also once it is unmounted by
  hand. Mounting it, or a restart of its driver, changes nothing. During a restart, the first open of a card is
  `ERROR_GONE` too.
- A card whose sectors don't have 512 bytes is `ERROR_NOT_SUPPORTED`.
- If `sd` is [a tree without a card](#fs_add_tree), `/dev/sd` is an empty folder.
- A long read goes in pieces of 64 KB, and between two of them files on the same card get their turn.

On the Nano, 4 MB took 0.45 s in one read (9.2 MB/s), and 0.54 s in reads of 4 KB (7.6 MB/s).

## Looking and commanding

The [part](parts.md) `fs` has two lists:

- `mounted`: with `name`, `format`, `size` and `free` in bytes, `read_only`,
  `open_files`, how many files, folders and links are open, each counted once, `unsaved`, the number of
  files with changes that aren't saved, and `needs_repair`. Reading them never waits for a card, so
  `free` is what was last seen.
- `problems`: the cards that are in and can't be mounted, with the `reason`. While there is
  one, the part has failed, so that kshell's `check` shows it. The other cards work.

The value `no_repair_needed` counts which of the names `sd` to `sd4` need no repair, with or
without a card. It is normally 4; if it is less, `check` shows it.

Its actions are `mount`, `unmount` and `save`, with the name: `do fs unmount sd`.

## Threads and locks

| Lock | Covers | Held |
|---|---|---|
| The card's, one for each name | what is mounted there and what is open | during a whole call |
| `registering` | telling the [resolver](resolver.md) which cards there are | while it is told |
| `fat_lock` | FatFs's variables for all cards | while mounting and unmounting |
| `dates_lock` | the exact dates of all cards | for a moment; no other is taken inside it |
| `fs_lock` | which card is where, the values, the events to tell | never during a call to a driver |

They are taken in this order, but `registering` never inside a card's: the resolver waits for calls that
have it. Two cards work at the same time; calls on one wait for each
other.

`added_event` and `removed_event` run in a thread for which a call may be waiting with the
card's lock, so they take only `fs_lock`, note what happened and wake the thread `fs`. That
thread mounts, unmounts, saves, asks for the free space, and calls `check`.

[Events](#mountevents) are told without any lock, by whoever mounted or unmounted. If a
thread is already telling some, it goes on with the new ones, and the other doesn't wait. The resolver is told
before them, so when `fs_mount` returns the path is there.

`list` lets the card's lock go between two names. `update` holds it for all its changes.

A read of [`/dev/sd/data`](#the-raw-card) takes the card's lock for each piece. After a whole piece it also sleeps
for 1 ms: on the Nano, who lets a lock go can take it again before the thread that waits for it. The resources of
`/dev/sd` are made at the first open and stay, so a card that nobody opens so takes no memory for them.

`kernel/fs/card.c` has the requests to the driver, each with
[`driver_retry`](drivers.md#driver_retry).

## Functions

- [`fs_init`, `fs_start`](#fs_init-and-fs_start): for the kernel's start
- [`fs_add_tree`](#fs_add_tree): `sd` without a card
- [`fs_stop`](#fs_stop): for its end
- [`MountEvents`, `fs_register`](#mountevents): hearing about cards
- [`fs_next`](#fs_next): what is mounted
- [`fs_unmount`](#fs_unmount), [`fs_mount`](#fs_mount): by hand

### fs_init and fs_start

```c fragment
void fs_init(void);
void fs_start(void);
```

`kernel_start` calls the first before `drivers_start`, and the second after it. When
`fs_start` returns, the cards that were in are mounted.

### fs_add_tree

```c fragment
void fs_add_tree(FileTree *below);
```

`fs_start` mounts these files as `sd`, in place of the first card. It is for the emulator, whose
card can be [a folder](emulator.md#a-folder). Files are opened, removed and renamed through fs as on
a card, and it is unmounted and mounted by hand in the same way. It can't be taken out, has no
"not finished" mark, and never needs a repair.

The [tree](tree.md) must:

- keep exact dates, from [`clock_now`](clock.md#clock_now)
- write at once, so that only `file_flush` is needed to save a file
- stay for ever, and be changed by the rest of the kernel only through fs

Its calls come one at a time. Call it once, before a card can come: before `drivers_start`, and
even before `fs_init`. A second call, or one that comes too late, is a kernel crash.

### fs_stop

```c fragment
void fs_stop(void);
```

Saves all cards and takes their marks off. `kernel_stop` and `kernel_restart` call it, after
the programs were stopped and [`settings_stop`](settings.md#settings_start-and-settings_stop), and before the drivers
are. The cards stay mounted. An error is
only logged.

### MountEvents

```c fragment
typedef struct {
    void (*mounted_event)(const char *name);
    void (*unmounted_event)(const char *name);
} MountEvents;

void fs_register(MountEvents *events);
```

For modules that want to know what is mounted. They get the name, such as `sd2`, which stays in memory.
The path is there already, or gone. Up to 8 may register, before
`drivers_start`; both functions are needed, and the struct must stay.

- The events come one at a time and in order, the same for all who registered.
- They may call all of fs, `fs_unmount` and `fs_mount` too. The events of those come after
  the present one ends.
- When one comes, more may have happened already: the card of `mounted_event` may be gone.
- `unmounted_event` also comes when the card was taken out.

### fs_next

```c fragment
const char *fs_next(const char *previous);
```

Goes through the names of what is mounted: NULL gives the first, and the last gives NULL. `previous` may
be unmounted meanwhile.

```c fragment
for (const char *name = fs_next(NULL); name; name = fs_next(name))
    show(name);
```

### fs_unmount

```c fragment
Error fs_unmount(const char *name);
```

Saves a card that stays in, and unmounts it. If it can't be saved, it is unmounted all the
same, and keeps its mark. It is mounted again by `fs_mount`, or when a card is put in,
this one too.

- `ERROR_FILE_OPEN`: a file or folder is open. Nothing was done.
- `ERROR_GONE`: it isn't mounted.
- `ERROR_BAD_REQUEST`: the name isn't `sd`, `sd2`, `sd3` or `sd4`.

### fs_mount

```c fragment
Error fs_mount(const char *name);
```

Mounts it again. `OK` also if it is mounted already.

- `ERROR_GONE`: there is no card.
- `ERROR_BAD_REQUEST`: as above.
- `ERROR_NOT_SUPPORTED`: nothing on the card can be read; the log says why.
- Any other: of the disk, or `ERROR_FILE_DAMAGED`.
