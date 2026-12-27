# ramdisk.h

The files of `/tmp`, in memory (`kernel/ramdisk.h`). They last until somebody removes them or
the computer restarts. What can be done with them is in [Volumes](volume.md): ramdisk gives
one `Volume`, called `tmp`, which is always there.

Nobody uses it yet: programs reach it when the kernel can find what a path leads to.

- [Memory](#memory)
- [The limit](#the-limit)
- [How it is kept](#how-it-is-kept)
- [Looking and commanding](#looking-and-commanding)
- [Functions](#functions)

## Memory

- A file is kept in pieces of 4 KB, so the smallest one uses 4 KB. An empty one uses none.
- A table has the addresses of the pieces. It doubles when it is full, and is freed when the
  file gets empty.
- A gap takes real memory, filled with zeros.
- Each file, folder and link also uses about 100 bytes on the Nano, and its name.
- Cutting or removing a file gives its memory back at once. If it is open, removing it does
  so when the last user closes it.

A file has less than 4 GB on the Nano, where a size has 32 bits: more is
`ERROR_FILE_TOO_BIG`. In practice the memory ends before.

## The limit

A call that would leave less than `keep_free` bytes of memory free, 2 MB if nobody changes
it, is `ERROR_FILE_NO_SPACE`. So a big file can't stop programs from starting.

- A write puts in what fits. A gap or a new size that doesn't fit changes nothing.
- New files, folders and links follow the limit too. A new name for one that exists doesn't.
- The free space of `volume_info` is the free memory less `keep_free`, so it changes as
  programs start and end. The size is that and the pieces in use.
- A program may take memory at the same moment as a write, which may then leave a little
  less.

Each call that needs memory asks [`mem_info`](platform.md#mem_info) once how much is free. On the Nano
that goes through every block of the heap. Measured there, in calls of 4 KB:

| 1 MB | Time |
|---|---|
| Written | 24 ms, 10 of them in `mem_info` |
| Read | 10 ms |

The more blocks there are, the longer `mem_info` takes: larger files are written more slowly.
Larger calls ask less often.

## How it is kept

An `Entry` is a file, folder or link. A folder has a list of its entries, in the order of
their `id`.

- An `id` is a counter, never used twice. What moves to another folder gets a new one, and
  goes to the end of the list there. A new name in the same folder changes nothing else.
- An open `Folder` remembers only the last `id` that it gave. The next one is the first with
  a larger `id`, whatever was removed meanwhile.
- An open file points to its entry, so renaming doesn't matter to it.

Finding a name compares it with each one in the folder, so folders with thousands of files
are slow.

One lock covers everything, during each whole call.

## Looking and commanding

The [part](parts.md) `ramdisk` has these values, for kshell's `show ramdisk`:

| Value | |
|---|---|
| `files` | how many there are, with folders and links |
| `used` | bytes in pieces, also of removed files that are still open |
| `keep_free` | see [The limit](#the-limit); `set ramdisk.keep_free 4000000` changes it |

## Functions

### ramdisk_init

```c fragment
void ramdisk_init(void);
```

Makes the volume, empty, and registers the part. `kernel_main` calls it once, before
`drivers_start`.

### ramdisk_volume

```c fragment
Volume *ramdisk_volume(void);
```

The volume, always the same one.
