# ramdisk.h

The files of `/tmp`, in memory (`kernel/ramdisk.h`). They last until somebody removes them or
the computer restarts. The [resolver](resolver.md) finds them, and what can be done with them is in
[Files and folders](folder.md). Programs can open them as [streams](stream.md) and
[databases](database.md#from-a-program), not yet as blocks.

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

A call that would leave less than `keep_free` bytes of memory free is `ERROR_FILE_NO_SPACE`. So a
big file can't stop programs from starting. If nobody changes it, it is 2 MB, the platform's
[`MEMORY_KEPT_FREE`](platform.md#platform_limitsh).

- A write puts in what fits. A gap or a new size that doesn't fit changes nothing.
- Replacing all the contents of a file takes the new memory before it frees the old, so for a moment
  both must fit. If they don't, nothing changes.
- New files, folders and links follow the limit too. A new name for one that exists doesn't.
- The free space is the free memory less `keep_free`, so it changes as programs start and end.
- A program may take memory at the same moment as a write, which may then leave a little
  less.

Each call that needs memory asks [`mem_free_size`](platform.md#mem_free_size) once how much
is free. On the Nano, 1 MB in calls of 4 KB is written in 15 ms, 0.5 of them in
`mem_free_size`, and read in 10 ms.

## How it is kept

An `Entry` is a file, folder or link. A folder has a list of its entries, in the order of
their `id` ([`Named`](folder.md#resolvernamedh)).

- An `id` is a counter, never used twice. What moves to another folder gets a new one, and
  goes to the end of the list there. A new name in the same folder changes nothing else.
- A list goes by the last `id` that it gave. The next one is the first with a larger `id`,
  whatever was removed meanwhile.
- The [resource](resolver.md#resource) of an open file is in its entry, so a new name doesn't matter to it.
  An entry that is removed while open is freed when the resolver closes it.

A folder [tells](folder.md#telling-of-new-and-written-files) of its files with the lock held.

Finding a name compares it with each one in the folder, so folders with thousands of files
are slow.

One lock covers everything, during each whole call. A list lets it go between two names.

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

Registers `/tmp`, empty, and the part. [`MODULE`](resolver.md#module) has the kernel call it.

### ramdisk_free

```c fragment
uint64_t ramdisk_free(void);
```

How many bytes still fit.
