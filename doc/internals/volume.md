# volume.h

The interface of all file systems (`kernel/volume.h`). A `Volume` is one mounted set of
files, such as those of a card. Whoever uses it doesn't know what is below: the calls and
their errors are the same.

- [What is built](#what-is-built)
- [Paths](#paths)
- [Links](#links)
- [Files that are open](#files-that-are-open)
- [Errors](#errors)
- [Calls](#calls)
- [Making a volume](#making-a-volume)
- [The FAT code](#the-fat-code)

## What is built

The FAT code (`kernel/fs/fat.h`) makes volumes from a disk's sectors, and the module
[fs](fs.md) uses it to mount the cards. The module [ramdisk](ramdisk.md) has one volume in
memory, and [rom](rom.md) one of files that can only be read. The emulator has one more, for a card
that is [a folder of the PC](emulator.md#a-folder). All have every call. What is said here of
[files that are open](#files-that-are-open) is true of all three modules; the FAT code and
the PC folder alone need [care](#the-fat-code) with them.

## Paths

- A path is relative to the volume: UTF-8, with `/` between names and none at the start or
  end. `""` is the volume's own folder.
- `.` and `..` are `ERROR_FILE_BAD_NAME`, as are an empty name and one of more than 255
  characters (UTF-16 units, so an emoji counts as two).

The rest depends on the volume:

| | Cards | PC folder | Memory | `/rom` |
|---|---|---|---|---|
| Control characters, `\ : * ? " < > \|` | `ERROR_FILE_BAD_NAME` | as cards | allowed | allowed |
| A dot or a space at the end | not found; to create it, `ERROR_FILE_BAD_NAME` | as cards | allowed | allowed |
| Not valid UTF-8 | | `ERROR_FILE_BAD_NAME` | `ERROR_FILE_BAD_NAME` | not found |
| More than 255 bytes | allowed | `ERROR_FILE_BAD_NAME` | allowed | allowed |
| `A.txt` and `a.txt` | the same file | the same file | two files | two files |

`id` in [`FileInfo`](#fileinfo) tells whether two paths are the same file.

## Links

A link is a small file with the path of something else. A volume never follows one: the
[resolver](resolver.md#links) does, before the volume is used. In a volume:

- As the last name, `volume_file_info`, `volume_read_link`, `volume_change`,
  `volume_remove` and `volume_rename` act on the link itself.
- In every other call, and in the middle of any path, it is `ERROR_FILE_IS_LINK`. But a call
  that only creates (`OPEN_NEW`, `volume_create_folder`, `volume_create_link`) gives
  `ERROR_FILE_EXISTS`, as for anything else that is there.

## Files that are open

- **Several users.** A file may be opened many times, by any of its names. All see each
  change at once, also by path; the last write wins. Each `file_append` goes in whole at
  the end.
- **Removing** an open file takes away its name, which is free for another file. Those who
  have it open go on reading and writing, and its space comes back with the last
  `file_close`. A file that is replaced by `volume_rename` goes the same way.
- **Renaming** it, or a folder above it, changes nothing for who has it open.
- **The `read_only` mark** counts for who opens it later. Who was writing goes on.
- **A folder that is being listed** may be renamed, and the list goes on. If it is removed,
  the list ends. What is created or renamed inside it meanwhile may be in the list or not.

If the disk fails while an open file is moved, all its users may get that error from then on.

## Errors

| Error | Meaning |
|---|---|
| `ERROR_BAD_REQUEST` | A mistake of the caller |
| `ERROR_NOT_SUPPORTED` | This volume doesn't have the call |
| `ERROR_NO_MEMORY` | Not enough memory |
| `ERROR_FILE_NOT_FOUND` | Nothing there, or a folder of the path is missing |
| `ERROR_FILE_EXISTS` | Something is already there, of any type |
| `ERROR_FILE_NOT_FOLDER` | It is a file, or one is in the middle of the path |
| `ERROR_FILE_IS_FOLDER` | A folder can't be opened as a file |
| `ERROR_FILE_IS_LINK` | See [Links](#links) |
| `ERROR_FILE_NOT_EMPTY` | The folder has something in it |
| `ERROR_FILE_BAD_NAME` | See [Paths](#paths) |
| `ERROR_FILE_READ_ONLY` | The volume, the file's mark, or a file opened only to read |
| `ERROR_FILE_NO_SPACE` | The volume, or its main folder, is full |
| `ERROR_FILE_TOO_BIG` | More bytes than a file can have there |
| `ERROR_FILE_OPEN` | Not while a file or folder is open |
| `ERROR_FILE_DAMAGED` | The file system contradicts itself |

Those of the disk below, such as `ERROR_DISK_DAMAGED`, come through as they are. After one
from a `File`, the same call may be tried again.

## Calls

From threads only.

- Files: [`volume_open`](#volume_open), [`file_read`](#file_read),
  [`file_write`](#file_write), [`file_append`](#file_append),
  [`file_set_size`](#file_set_size), [`file_flush`](#file_flush),
  [`file_info`](#file_info), [`file_close`](#file_close)
- By path: [`volume_file_info`](#volume_file_info), [`volume_change`](#volume_change),
  [`volume_create_folder`](#volume_create_folder),
  [`volume_create_link`](#volume_create_link), [`volume_read_link`](#volume_read_link),
  [`volume_remove`](#volume_remove), [`volume_rename`](#volume_rename)
- Folders: [`volume_open_folder`](#volume_open_folder), [`folder_next`](#folder_next),
  [`folder_close`](#folder_close)
- The volume: [`volume_info`](#volume_info)
- The clock of all volumes: [`volume_set_clock`](#volume_set_clock)

### FileInfo

```c fragment
typedef struct {
    FileType type;   /* FILE_ORDINARY, FILE_FOLDER, FILE_LINK */
    uint64_t size;
    int64_t changed;
    bool executable, read_only;
    uint64_t id;
} FileInfo;
```

- `size`: in bytes. Of a link, that of its target; of a folder, 0.
- `changed`: microseconds since 1970, UTC. Exact for the
  [last files changed](fs.md#exact-dates) on a card, which has only steps of 2 seconds, and
  always in memory.
- `id`: two paths with the same `id` are the same file. It may change when the file is
  renamed. Never 0, except from `folder_next`, which doesn't look for it.

### volume_open

```c fragment
Error volume_open(Volume *v, const char *path, unsigned how, File **file);
```

Opens an ordinary file. `how` is `OPEN_READ`, or `OPEN_WRITE`, which can read too, with any
of these (without `OPEN_WRITE` they are `ERROR_BAD_REQUEST`):

- `OPEN_CREATE`: creates the file if it is missing.
- `OPEN_NEW`: creates it; `ERROR_FILE_EXISTS` if anything is there.
- `OPEN_EMPTY`: cuts it to size 0. Its marks stay.

After an error, `*file` is NULL.

### file_read

```c fragment
Error file_read(File *f, uint64_t position, void *to, size_t size, size_t *got);
```

Reads from any position; a `File` has none of its own. `*got` is less than `size` only at
the end of the file, and 0 past it, which isn't an error. After an error, `*got` bytes were
read well.

### file_write

```c fragment
Error file_write(File *f, uint64_t position, const void *from, size_t size,
                 size_t *written);
```

Writes at any position. Past the end, the gap is filled with zeros; if it doesn't fit,
nothing changes. With `size` 0 there is no gap either.

If the volume gets full in the middle, what fitted stays: `*written` says how much, and the
error is `ERROR_FILE_NO_SPACE`. After any other error, `*written` bytes were written too.
`ERROR_FILE_TOO_BIG` writes nothing.

### file_append

```c fragment
Error file_append(File *f, const void *from, size_t size, size_t *written);
```

The same, at the end of the file.

### file_set_size

```c fragment
Error file_set_size(File *f, uint64_t size);
```

Cuts the file, or makes it grow with zeros. If they don't fit, its size stays as it was.

### file_flush

```c fragment
Error file_flush(File *f);
```

When it returns `OK`, what was written would survive a power cut. In memory it does nothing.

### file_info

```c fragment
Error file_info(File *f, FileInfo *info);
```

The details of an open file.

### file_close

```c fragment
Error file_close(File *f);
```

Always closes. An error is of the last save.

### volume_file_info

```c fragment
Error volume_file_info(Volume *v, const char *path, FileInfo *info);
```

The details of a file, a folder or a link.

### volume_change

```c fragment
Error volume_change(Volume *v, const char *path, const FileChanges *changes);
```

Changes the date and the marks of a file, folder or link: those whose `set_` field is true.
A card keeps dates from 1980 to 2107, in steps of 2 seconds; others become the nearest one.
Memory keeps any date, exact.

- `read_only`: the file can't be opened for writing, removed or replaced. It can still be
  renamed, and changed by this call.
- `executable`, on a folder: `ERROR_NOT_SUPPORTED`.
- In a PC folder, any mark on a link: `ERROR_NOT_SUPPORTED`. And in a `read_only` folder nothing
  can be created, removed or renamed (`ERROR_FILE_READ_ONLY`).
- `""` is `ERROR_BAD_REQUEST`.

### volume_create_folder

```c fragment
Error volume_create_folder(Volume *v, const char *path);
```

The folder above must exist.

### volume_create_link

```c fragment
Error volume_create_link(Volume *v, const char *path, const char *target);
```

`target` has 1 to 1,023 bytes, without control characters, or it is `ERROR_BAD_REQUEST`.
It doesn't have to exist.

### volume_read_link

```c fragment
Error volume_read_link(Volume *v, const char *path, char *target, size_t size);
```

Copies where a link leads, with a final zero. A target has at most 1,023 bytes.
`ERROR_BAD_REQUEST` if it doesn't fit, or if this isn't a link.

### volume_remove

```c fragment
Error volume_remove(Volume *v, const char *path);
```

Removes a file, a link or an empty folder. `""` is `ERROR_BAD_REQUEST`.

### volume_rename

```c fragment
Error volume_rename(Volume *v, const char *from, const char *to);
```

Changes the name, the folder, or both. What is at `to` is replaced:

- A file or a link replaces a file or a link; over a folder it is `ERROR_FILE_IS_FOLDER`.
- A folder replaces only an empty folder: `ERROR_FILE_NOT_FOLDER`, `ERROR_FILE_NOT_EMPTY`.

A folder can't go inside itself, and neither path can be `""`: `ERROR_BAD_REQUEST`.

### volume_open_folder

```c fragment
Error volume_open_folder(Volume *v, const char *path, Folder **folder);
```

Opens a folder, to list it. After an error, `*folder` is NULL.

### folder_next

```c fragment
Error folder_next(Folder *f, char name[FILE_NAME_SIZE], FileInfo *info);
```

The next thing in the folder, in no particular order, without its `id`. At the end the name
is `""`. After an error the list can't go on: each further call gives the same error.

### folder_close

```c fragment
void folder_close(Folder *f);
```

### volume_info

```c fragment
Error volume_info(Volume *v, VolumeInfo *info);
```

The volume's `format` (such as `exFAT`), `size` and `free` in bytes, and `read_only`. The
`name` is for the module that mounts it; from the FAT code it is empty. The free space may
take long the first time, since the whole table may have to be read.

### volume_set_clock

```c fragment
void volume_set_clock(int64_t (*now)(void), int minutes_east);
```

Gives all volumes the time and the time zone. `now` returns microseconds since 1970, UTC, and
may be called by any thread, also while a volume has its lock. `minutes_east` is for the dates on cards, which are in local
time: -180 in Brazil. Until it is called, what changes gets 2026-01-01, and the zone is UTC.

Nobody calls it yet.

## Making a volume

Fill in a `VolumeFunctions` with one function for each call; a NULL gives
`ERROR_NOT_SUPPORTED`. Put `Volume`, `File` and `Folder` first in structs of your own, and
set `volume` in the last two.

The inline calls already check `how`, and set `*file`, `*folder`, `*got`, `*written` and
`name` to nothing before your function runs.

The date of what changes is `volume_now()`, and `volume_minutes_east()` is the time zone.

What to do with files that are open is in [Files that are open](#files-that-are-open). A
volume that has them right on its own does it all; one like the FAT code gets it from
[`files_mount`](fs.md#files-that-are-open).

`test/kernel/volume.h` has the tests that every volume must pass. Its first comment says how
to call them.

## The FAT code

```c fragment
Error fat_mount(Sectors *sectors, Volume **volume);
Error fat_unmount(Volume *volume);
Error fat_finish(Volume *volume);
bool fat_is_unsaved(const Volume *volume);
bool fat_needs_repair(const Volume *volume);
Error fat_remove_left(Volume *volume, const char *path);
```

`kernel/fs/fat.h`: FAT12, FAT16, FAT32 and exFAT, with
[FatFs](https://github.com/fortuna-computers/two-of-hearts/tree/master/third_party/fatfs),
by ChaN. It reads a [`Sectors`](#sectors), and not a device.

- At most 4 volumes at once. `fat_unmount` with something open is `ERROR_FILE_OPEN`.
- One call at a time for each volume, and one `fat_mount` or `fat_unmount` at a time for all.
- **Files that are open.** Don't open one again if either is for writing, and don't remove,
  rename or replace it: nothing checks it, and the card would be damaged. It may be changed
  by its path after `file_flush`, but `file_info` keeps the old details. By path, an open
  file has its old size and date until `file_flush` or `file_close`.
- `fat_finish` saves the card and takes off its
  ["not finished" mark](fs.md#the-not-finished-mark), which the first write puts on. Call it
  before `fat_unmount`, and flush the files open for writing before it. `fat_is_unsaved`: is
  it needed? `fat_needs_repair`: the mark was there at the mounting, or `lost` was set.
- `fat_remove_left` removes what a power cut left in `.removed`. If `fat_needs_repair`, or on
  FAT12, another name may lead to the same content: only a file's name goes, its space stays
  in use until a repair, and a folder stays as it is, which is also `OK`. Otherwise it is
  `volume_remove`.
- A file has at most 4 GB less one byte, except on exFAT.
- `volume_rename` removes what is at `to` before it renames: a power cut in between loses it.
- After a failed write some space may be lost, until the card is repaired.
- A rename that fails is undone. Only a folder may be left with both names, if the disk
  failed between the two writes.
- A folder created as `.removed` in the main folder gets the hidden mark.
- FAT has no links and no executables, so two of its marks are used: a hidden file is a
  link if it has one line of text, of 1 to 1,023 bytes, without a line end; any other hidden
  file is an ordinary one. A "system" file is executable.
- Dates on the card are in local time, with the zone of
  [`volume_set_clock`](#volume_set_clock). One that was never set is 1980-01-01.

### Sectors

`kernel/fs/sectors.h`: how many sectors of 512 bytes there are, whether they are read-only,
and the functions `read`, `write` and `flush`, which mean the same as those of
[disk.h](drivers.md#diskh). Whoever fills it in sets `lost` when something that was written
may not be there.

### partition_find

```c fragment
Error partition_find(Sectors *sectors, Partition *found);
```

`kernel/fs/partition.h`: the first partition with FAT or exFAT, in an MBR (then its logical
partitions) or a GPT, or the whole card if it has no partitions. What counts is the
partition's first sector, not its type in the table.

`others` says how many partitions are ignored. If there is none, the error is
`ERROR_NOT_SUPPORTED` and `problem` says why in one line, for the log. `fat_mount` calls it
by itself.
