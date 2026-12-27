# volume.h

The interface of all file systems (`kernel/volume.h`). A `Volume` is one mounted set of
files, such as those of a card. Whoever uses it doesn't know what is below: the calls and
their errors are the same.

- [What is built](#what-is-built)
- [Paths](#paths)
- [Links](#links)
- [Errors](#errors)
- [Calls](#calls)
- [Making a volume](#making-a-volume)
- [The FAT code](#the-fat-code)

## What is built

Today only the FAT code (`kernel/fs/fat.h`) makes volumes, and it only reads. Every call
that changes something gives `ERROR_NOT_SUPPORTED`. The kernel doesn't mount cards yet:
only the tests do.

## Paths

- A path is relative to the volume: UTF-8, with `/` between names and none at the start or
  end. `""` is the volume's own folder.
- `.` and `..` are `ERROR_FILE_BAD_NAME`, as are an empty name, control characters,
  `\ : * ? " < > |`, and a name of more than 255 characters (UTF-16 units, so an emoji
  counts as two).
- A name that ends in a dot or a space is `ERROR_FILE_NOT_FOUND`: there can't be one.
- On a card, `A.txt` and `a.txt` are the same file. `id` in [`FileInfo`](#fileinfo) tells.

## Links

A link is a small file with the path of something else. A volume never follows one:

- As the last name, `volume_file_info`, `volume_read_link`, `volume_change`,
  `volume_remove` and `volume_rename` act on the link itself.
- In every other call, and in the middle of any path, it is `ERROR_FILE_IS_LINK`.

## Errors

| Error | Meaning |
|---|---|
| `ERROR_BAD_REQUEST` | A mistake of the caller |
| `ERROR_NOT_SUPPORTED` | This volume doesn't have the call |
| `ERROR_NO_MEMORY` | Not enough memory |
| `ERROR_FILE_NOT_FOUND` | Nothing there, or a folder of the path is missing |
| `ERROR_FILE_NOT_FOLDER` | It is a file, or one is in the middle of the path |
| `ERROR_FILE_IS_FOLDER` | A folder can't be opened as a file |
| `ERROR_FILE_IS_LINK` | See [Links](#links) |
| `ERROR_FILE_BAD_NAME` | See [Paths](#paths) |
| `ERROR_FILE_OPEN` | Not while a file or folder is open |
| `ERROR_FILE_DAMAGED` | The file system contradicts itself |

Those of the disk below, such as `ERROR_DISK_DAMAGED`, come through as they are. After one,
the same call may be tried again. `error.h` has a few more, for the calls that change
something.

## Calls

From threads only.

- Files: [`volume_open`](#volume_open), [`file_read`](#file_read),
  [`file_info`](#file_info), [`file_close`](#file_close)
- By path: [`volume_file_info`](#volume_file_info),
  [`volume_read_link`](#volume_read_link)
- Folders: [`volume_open_folder`](#volume_open_folder), [`folder_next`](#folder_next),
  [`folder_close`](#folder_close)
- The volume: [`volume_info`](#volume_info)
- That no volume has yet: `file_write`, `file_append`, `file_set_size`, `file_flush`,
  `volume_change`, `volume_create_folder`, `volume_create_link`, `volume_remove`,
  `volume_rename`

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
- `changed`: microseconds since 1970, UTC.
- `id`: two paths with the same `id` are the same file. It may change when the file is
  renamed. Never 0, except from `folder_next`, which doesn't look for it.

### volume_open

```c fragment
Error volume_open(Volume *v, const char *path, unsigned how, File **file);
```

Opens an ordinary file. `how` is `OPEN_READ`, or `OPEN_WRITE` with any of `OPEN_CREATE`,
`OPEN_NEW` and `OPEN_EMPTY`; these three without `OPEN_WRITE` are `ERROR_BAD_REQUEST`.
After an error, `*file` is NULL.

### file_read

```c fragment
Error file_read(File *f, uint64_t position, void *to, size_t size, size_t *got);
```

Reads from any position; a `File` has none of its own. `*got` is less than `size` only at
the end of the file, and 0 past it, which isn't an error. After an error, `*got` bytes were
read well.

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

### volume_read_link

```c fragment
Error volume_read_link(Volume *v, const char *path, char *target, size_t size);
```

Copies where a link leads, with a final zero. A target has at most 1,023 bytes.
`ERROR_BAD_REQUEST` if it doesn't fit, or if this isn't a link.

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

## Making a volume

Fill in a `VolumeFunctions` with one function for each call; a NULL gives
`ERROR_NOT_SUPPORTED`. Put `Volume`, `File` and `Folder` first in structs of your own, and
set `volume` in the last two.

The inline calls already check `how`, and set `*file`, `*folder`, `*got`, `*written` and
`name` to nothing before your function runs.

`test/kernel/volume.h` has the tests that every volume must pass: put `volume_content` in
it, then call `volume_test_reading`.

## The FAT code

```c fragment
Error fat_mount(Sectors *sectors, Volume **volume);
Error fat_unmount(Volume *volume);
```

`kernel/fs/fat.h`: FAT12, FAT16, FAT32 and exFAT, with
[FatFs](https://github.com/fortuna-computers/two-of-hearts/tree/master/third_party/fatfs),
by ChaN. It reads a [`Sectors`](#sectors), and not a device.

- At most 4 volumes at once. `fat_unmount` with something open is `ERROR_FILE_OPEN`.
- One call at a time for each volume, and one `fat_mount` or `fat_unmount` at a time for all.
- FAT has no links and no executables, so two of its marks are used: a hidden file is a
  link if it has one line of text, of 1 to 1,023 bytes, without a line end; any other hidden
  file is an ordinary one. A "system" file is executable.
- Dates on the card are taken as UTC for now. One that was never set is 1980-01-01.

### Sectors

`kernel/fs/sectors.h`: how many sectors of 512 bytes there are, whether they are read-only,
and the functions `read`, `write` and `flush`, which mean the same as those of
[disk.h](drivers.md#diskh).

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
