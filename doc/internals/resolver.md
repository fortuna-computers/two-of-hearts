# resolver.h

Finds what a path leads to (`kernel/resolver.h`): a file of a card, a stream of a driver's module,
a folder. It only finds. Opening what was found is the work of [view](view.md), and isn't built
yet, so no program reaches anything by path so far.

- [What is registered](#what-is-registered)
- [How a path is read](#how-a-path-is-read)
- [Links](#links)
- [Threads](#threads)
- [Looking and commanding](#looking-and-commanding)
- [Functions](#functions)

## What is registered

Each module registers its paths, at any depth, with a [`Row`](view.md#row) that says what is there:

| Path | What | By |
|---|---|---|
| `/tmp`, `/rom` | files | `view` |
| `/sd` to `/sd4` | files, while the card is mounted | `view` |

- A path is never inside another registered one: what is inside belongs to its module.
- The folders above it, such as `/` and `/dev`, are the resolver's own. They are made by the first
  path that needs them, and stay when it is removed.
- At most 64 paths, and 64 folders of its own.

## How a path is read

- It begins with `/`, and has at most 1,023 bytes once it is clean.
- `//`, `.` and a `/` at the end don't count. `..` removes the name before it; at `/` it does
  nothing. This looks only at the text: `/tmp/x/../a` is `/tmp/a` even if `x` doesn't exist, and
  `/tmp/link/..` is `/tmp`, wherever the link leads.
- Capitals matter, except inside a card.

Then it goes from `/`, one name at a time. In a folder it looks first in the rows, then asks the
folder's `find`. From a volume on, all that is left goes to the volume at once.

## Links

Links are always followed, also as the last name, and from one module to another. To act on a link
itself, use the folder it is in.

- A target that doesn't begin with `/` starts from the folder of the link.
- The names after the link are added to its target, and all is read again as a new path.
- At most 8 for one path: the ninth is `ERROR_FILE_TOO_MANY_LINKS`, which also ends a circle.

Links are in volumes, or come from a module's [`find`](view.md#find).

## Threads

Any number of threads may find, add and remove at the same time. The only lock covers the list of
registered paths, and isn't held while a module or a card is asked, so a slow card stops nobody else.

Something may go away just after it was found. Its `Row` stays in memory, and using it gives an error,
such as `ERROR_GONE` from the volume of a card.

## Looking and commanding

The [part](parts.md) `resolver` has the list `paths`, in the order they were registered, each with its
`path` and `type`: `database`, `stream`, `block` or `files`.

Its action `find` says what is at a path of up to 63 bytes:

```
kshell> do resolver find /sd/music/a.mp3
/sd/music/a.mp3: files of /sd, music/a.mp3
kshell> do resolver find /dev
/dev: database
```

After a link, what follows `files of` is where it led. An item of a changing folder has its number too,
unless it is 0, such as `/proc/12/info: database, item 12`.

## Functions

### resolver_init

```c fragment
void resolver_init(void);
```

`kernel_start` calls it once, before any module adds a path.

### resolver_add

```c fragment
void resolver_add(const char *path, const Row *what);
```

From now on `what` is at `path`. Both must stay in memory for ever, also after `resolver_remove`. So what
comes and goes many times, such as a program, belongs in a folder with [`find`](view.md#find).

A mistake is a kernel crash that names the path: it is taken, inside another or above one; it isn't
clean, or is `/`; the row is a link; there is no more room.

### resolver_remove

```c fragment
void resolver_remove(const char *path);
```

The path may be added again, also with something else. If it isn't registered, it is a kernel crash.

### resolver_find

```c fragment
Error resolver_find(const char *path, Found *found);
```

Fills in a [`Found`](view.md#found). From threads only, and it may wait for a card. It uses about
1 KB of the stack, besides the `Found`. After an error `found->what` is NULL:

- `ERROR_FILE_NOT_FOUND`: nothing has that name.
- `ERROR_FILE_NOT_FOLDER`: there are names after something that isn't a folder.
- `ERROR_FILE_BAD_NAME`: it doesn't begin with `/`, or is too long, maybe because of a link; or
  the volume doesn't accept a name.
- `ERROR_FILE_TOO_MANY_LINKS`: see [Links](#links).
- Any other: what the volume or the module answered.

```c fragment
Found found;
FileInfo info;

if (resolver_find("/sd/a.txt", &found) == OK && found.what->type == ROW_VOLUME)
    volume_file_info(found.what->volume, found.inside, &info);
```
