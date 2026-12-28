# view.h

How a module says what it has (`kernel/view.h`), so that the [resolver](resolver.md) finds it by path.
Opening it, as a stream, a block or a database, will be here too, and isn't built yet.

- [Describing what a module has](#describing-what-a-module-has)
- [What view registers](#what-view-registers)
- [Types](#types)
- [Functions](#functions)

## Describing what a module has

A module has a constant table with a row for each name, and registers the row above it:

```c fragment
static const Row keys[] = {
    { "settings", .type = ROW_DATABASE },
    { "events", .type = ROW_STREAM },
    { 0 },
};
static const Row keyboard = { .type = ROW_DATABASE, .keys = keys };

resolver_add("/dev/keyboard", &keyboard);
```

`/dev/keyboard`, `/dev/keyboard/settings` and `/dev/keyboard/events` are then found. A folder is a
database, so there is no type for folders.

A folder whose names change has the function `find`, which gets one name:

```c fragment
static Error find_program(int item, const char *name, Found *found)
{
    int number = program_number(name); /* 0: there is none */

    if (!number)
        return ERROR_FILE_NOT_FOUND;
    found->what = &program_row; /* a table again: info, threads... */
    found->item = number;
    return OK;
}
```

- The item goes along to all that is inside: `/proc/12/info` is the row `info`, with item 12. It is a
  number and never a pointer, since the program may be gone when it is used.
- A folder can have both. The rows come first, so `find` can't replace one.

## What view registers

`view_init` registers `/tmp` and `/rom`. It also listens to [fs](fs.md#mountevents), and registers each
card when it is mounted, with the name that fs gave it, such as `/sd`, until it is unmounted or taken
out.

## Types

### Row

```c fragment
typedef enum { ROW_DATABASE, ROW_STREAM, ROW_BLOCK, ROW_LINK, ROW_VOLUME } RowType;

struct Row {
    const char *name;
    RowType type;
    const Row *keys;
    Error (*find)(int item, const char *name, Found *found);
    Volume *volume;
};
```

A row never changes and stays in memory for ever.

- `name`: NULL in the row given to `resolver_add`, and in one that `find` gives.
- `keys` and `find`: only for `ROW_DATABASE`, both optional. A row of zeros ends `keys`.
- `volume`: only for `ROW_VOLUME`, the files of a [volume](volume.md).
- `ROW_LINK` is only for what `find` gives. In a table, or in `resolver_add`, it is a kernel crash.

### find

```c fragment
Error (*find)(int item, const char *name, Found *found);
```

- `item` is that of the folder itself, or 0.
- It sets `found->what`, and `found->item` if what is there has another number. `OK` without
  `what` is a kernel crash.
- For a link, `what` is a row of type `ROW_LINK`, and the target goes in `found->inside`.
- It is called without any lock, maybe by several threads at once.
- `ERROR_FILE_NOT_FOUND` if there is no such name. Any other error is what `resolver_find` returns.

### Found

```c fragment
typedef struct {
    const Row *what;
    int item;
    char inside[1024];
} Found;
```

What [`resolver_find`](resolver.md#resolver_find) gives.

- `item`: which one, if it is in a changing folder.
- `inside`: for `ROW_VOLUME`, the path inside the volume, without links; `""` is its main folder.
- `what` is never a `ROW_LINK`, since links are followed.

It takes about 1 KB, so mind the stack.

## Functions

### view_init

```c fragment
void view_init(void);
```

`kernel_start` calls it once, after `resolver_init`, `fs_init`, `ramdisk_init` and `rom_init`, and before
`drivers_start`.
