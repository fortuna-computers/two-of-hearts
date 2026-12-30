# fs/tree.h

Only inside [fs](fs.md): the interface between its common code and what keeps the files of one card
(`kernel/fs/tree.h`). A `FileTree` is one mounted set of files. The rest of the kernel never sees one: it has
[resources](folder.md).

- [What is built](#what-is-built)
- [Paths and links](#paths-and-links)
- [Calls](#calls)
- [Making a tree](#making-a-tree)
- [The FAT code](#the-fat-code)

## What is built

- The FAT code (`kernel/fs/fat.h`) makes a tree from a disk's sectors.
- The emulator has one for a card that is [a folder of the PC](emulator.md#a-folder).
- `kernel/fs/files.c` makes one above another, and adds what these two lack: [files that are
  open](fs.md#files-that-are-open) several times, or removed and renamed meanwhile. Without it they need
  [care](#the-fat-code).

## Paths and links

- A path is relative to the tree: UTF-8, with `/` between names and none at the start or
  end. `""` is its own folder. Which names are accepted is in [Names](folder.md#names).
- As the last name, `tree_file_info`, `tree_read_link`, `tree_change`, `tree_remove` and `tree_rename` act on a
  link itself. In every other call, and in the middle of any path, it is `ERROR_FILE_IS_LINK`. But a call
  that only creates (`OPEN_NEW`, `tree_create_folder`, `tree_create_link`) gives `ERROR_FILE_EXISTS`, as for
  anything else that is there.

The [errors](folder.md#errors) are those of the resources. Those of the disk below, such as
`ERROR_DISK_DAMAGED`, come through as they are. After one from a `File`, the same call may be tried again.

## Calls

From threads only.

- Files: [`tree_open`](#tree_open), [`file_read`](#file_read),
  [`file_write`](#file_write), [`file_set_size`](#file_set_size),
  [`file_replace`](#file_replace), [`file_flush`](#file_flush), [`file_info`](#file_info), [`file_close`](#file_close)
- By path: [`tree_file_info`](#tree_file_info), [`tree_real_name`](#tree_real_name),
  [`tree_change`](#tree_change),
  [`tree_create_folder`](#tree_create_folder),
  [`tree_create_link`](#tree_create_link), [`tree_read_link`](#tree_read_link),
  [`tree_remove`](#tree_remove), [`tree_rename`](#tree_rename)
- Folders: [`tree_open_folder`](#tree_open_folder), [`folder_next`](#folder_next),
  [`folder_close`](#folder_close)
- The tree: [`tree_info`](#tree_info)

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
  [last files changed](fs.md#exact-dates) on a card, which has only steps of 2 seconds.
- `id`: two paths with the same `id` are the same file. It may change when the file is
  renamed. Never 0, except from `folder_next`, which doesn't look for it.

### tree_open

```c fragment
Error tree_open(FileTree *v, const char *path, unsigned how, File **file);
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

If the tree gets full in the middle, what fitted stays: `*written` says how much, and the
error is `ERROR_FILE_NO_SPACE`. After any other error, `*written` bytes were written too.
`ERROR_FILE_TOO_BIG` writes nothing.

### file_set_size

```c fragment
Error file_set_size(File *f, uint64_t size);
```

Cuts the file, or makes it grow with zeros. If they don't fit, its size stays as it was.

### file_replace

```c fragment
Error file_replace(File *f, const void *from, size_t size);
```

Gives the file these contents, or changes nothing, also after a power cut. They are on the disk when it
returns. The old and the new contents must fit at once, or it is `ERROR_FILE_NO_SPACE`.

### file_flush

```c fragment
Error file_flush(File *f);
```

When it returns `OK`, what was written would survive a power cut.

### file_info

```c fragment
Error file_info(File *f, FileInfo *info);
```

The details of an open file. After it was removed, the tree of `files.c` gives `id` 0.

### file_close

```c fragment
Error file_close(File *f);
```

Always closes. An error is of the last save.

### tree_file_info

```c fragment
Error tree_file_info(FileTree *v, const char *path, FileInfo *info);
```

The details of a file, a folder or a link.

### tree_real_name

```c fragment
Error tree_real_name(FileTree *v, const char *path, char name[NAME_SIZE]);
```

The last name of a file's path as the folder has it, since a card also finds a file with other capitals, or
by its short name. The FAT code lists the folder for it.

### tree_change

```c fragment
Error tree_change(FileTree *v, const char *path, const FileChanges *changes);
```

Changes the date and the marks of a file, folder or link: those whose `set_` field is true.
A card keeps dates from 1980 to 2107, in steps of 2 seconds; others become the nearest one.

- `read_only`: the file can't be opened for writing, removed or replaced. It can still be
  renamed, and changed by this call.
- `executable`, on a folder: `ERROR_NOT_SUPPORTED`.
- In a PC folder, any mark on a link: `ERROR_NOT_SUPPORTED`. And in a `read_only` folder nothing
  can be created, removed or renamed (`ERROR_FILE_READ_ONLY`).
- `""` is `ERROR_BAD_REQUEST`.

### tree_create_folder

```c fragment
Error tree_create_folder(FileTree *v, const char *path);
```

The folder above must exist.

### tree_create_link

```c fragment
Error tree_create_link(FileTree *v, const char *path, const char *target);
```

`target` has 1 to 1,023 bytes, without control characters, or it is `ERROR_BAD_REQUEST`.
It doesn't have to exist.

### tree_read_link

```c fragment
Error tree_read_link(FileTree *v, const char *path, char *target, size_t size);
```

Copies where a link leads, with a final zero. A target has at most 1,023 bytes.
`ERROR_BAD_REQUEST` if it doesn't fit, or if this isn't a link.

### tree_remove

```c fragment
Error tree_remove(FileTree *v, const char *path);
```

Removes a file, a link or an empty folder. `""` is `ERROR_BAD_REQUEST`.

### tree_rename

```c fragment
Error tree_rename(FileTree *v, const char *from, const char *to);
```

Changes the name, the folder, or both. What is at `to` is replaced:

- A file or a link replaces a file or a link; over a folder it is `ERROR_FILE_IS_FOLDER`.
- A folder replaces only an empty folder: `ERROR_FILE_NOT_FOLDER`, `ERROR_FILE_NOT_EMPTY`.

A folder can't go inside itself, and neither path can be `""`: `ERROR_BAD_REQUEST`.

### tree_open_folder

```c fragment
Error tree_open_folder(FileTree *v, const char *path, Folder **folder);
```

Opens a folder, to list it. After an error, `*folder` is NULL.

### folder_next

```c fragment
Error folder_next(Folder *f, char name[NAME_SIZE], FileInfo *info);
```

The next thing in the folder, in no particular order, without its `id`. At the end the name
is `""`. After an error the list can't go on: each further call gives the same error.

### folder_close

```c fragment
void folder_close(Folder *f);
```

### tree_info

```c fragment
Error tree_info(FileTree *v, TreeInfo *info);
```

The tree's `format` (such as `exFAT`), `size` and `free` in bytes, and `read_only`. The free space may
take long the first time, since the whole table may have to be read.

## Making a tree

Fill in a `TreeFunctions` with one function for each call; a NULL gives
`ERROR_NOT_SUPPORTED`. Put `FileTree`, `File` and `Folder` first in structs of your own, and
set `tree` in the last two.

The inline calls already check `how`, and set `*file`, `*folder`, `*got`, `*written` and
`name` to nothing before your function runs.

The date of what changes comes from [`clock_now`](clock.md#clock_now).

`test/kernel/file-tests.h` has the tests that every tree must pass, and those of the modules with files too.
Its first comment says how to call them.

## The FAT code

```c fragment
Error fat_mount(Sectors *sectors, FileTree **tree);
Error fat_unmount(FileTree *tree);
Error fat_finish(FileTree *tree);
bool fat_is_unsaved(const FileTree *tree);
bool fat_needs_repair(const FileTree *tree);
Error fat_remove_left(FileTree *tree, const char *path);
```

`kernel/fs/fat.h`: FAT12, FAT16, FAT32 and exFAT, with
[FatFs](https://github.com/fortuna-computers/two-of-hearts/tree/master/third_party/fatfs),
by ChaN. It reads a [`Sectors`](#sectors), and not a device.

- At most 4 trees at once. `fat_unmount` with something open is `ERROR_FILE_OPEN`.
- One call at a time for each tree, and one `fat_mount` or `fat_unmount` at a time for all.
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
  `tree_remove`.
- A file has at most 4 GB less one byte, except on exFAT.
- `tree_rename` removes what is at `to` before it renames: a power cut in between loses it.
- After a failed write some space may be lost, until the card is repaired.
- A rename that fails is undone. Only a folder may be left with both names, if the disk
  failed between the two writes.
- A folder created as `.removed` in the main folder gets the hidden mark.
- FAT has no links and no executables, so two of its marks are used: a hidden file is a
  link if it has one line of text, of 1 to 1,023 bytes, without a line end; any other hidden
  file is an ordinary one. A "system" file is executable.
- Dates on the card are in local time, with the zone of
  [`clock_set_zone`](clock.md#clock_set_zone). One that was never set is 1980-01-01.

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
