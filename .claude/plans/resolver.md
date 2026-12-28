# The resource path resolver (7.4)

Goal: `resolver_find("/sd/music/a.mp3", &found)` says what is at any path, on the PC and the Nano: the modules' tables, their changing folders, files of any volume, links. `/sd`, `/tmp` and `/rom` are registered. Nothing opens anything yet (7.5a, 7.5b, 7.8).

Decisions: `modules/kernel/resolver.md`; DECISIONS "A module registers a table of its keys, with callbacks", "The resolver only finds", "The resolver's small choices", "A path is registered at any depth, but never inside another's", "The calls for resources are safe with threads (7.4, 7.5, 7.8)". Read `doc/internals/volume.md` "Paths" and "Links" first.

## The headers

`kernel/view.h`, only what finding needs. 7.5a adds the values and the other callbacks, 7.5b the streams and blocks:

```c
typedef enum { ROW_DATABASE, ROW_STREAM, ROW_BLOCK, ROW_LINK, ROW_VOLUME } RowType;

typedef struct Row Row;

/* What is at a path. */
typedef struct {
    const Row *what;
    int item;          /* which one, if it is inside a changing folder: 12 for /proc/12/info */
    char inside[1024]; /* ROW_VOLUME: the path inside it. ROW_LINK, only from find: where it leads */
} Found;

/* One row of a module's table. It never changes, and stays for ever. */
struct Row {
    const char *name; /* NULL in resolver_add, and in what find gives */
    RowType type;
    /* ROW_DATABASE, both optional; the rows come first: */
    const Row *keys; /* ends with a row of zeros */
    /* item is the folder's own. Fills in what, and item or inside if needed. Called without any
     * lock, maybe by several threads at once. ERROR_NOT_FOUND... as resolver_find. */
    Error (*find)(int item, const char *name, Found *found);
    Volume *volume; /* ROW_VOLUME */
};

/* Registers /tmp, /rom, and the cards as they are mounted. After resolver_init, ramdisk_init and
 * rom_init, before fs_start. */
void view_init(void);
```

`ROW_DATABASE` is 0, so the row of zeros is known by its `name` being NULL.

`kernel/resolver.h`:

```c
void resolver_init(void); /* before any module adds a path */
void resolver_add(const char *path, const Row *what);
void resolver_remove(const char *path);
Error resolver_find(const char *path, Found *found);
```

`kernel/fs.h`: `const char *fs_name(Volume *volume);`, "sd" or "sd2", also without its card. It reads the slot's name, which never changes after `fs_init`, so no lock.

`kernel/error.h`: `ERROR_FILE_TOO_MANY_LINKS`, at the end; its text is "too many links". Also in `error.c` and `scripts/pc_link/library.c` (`doc/internals/pc-tool.md`).

"Not found" is `ERROR_FILE_NOT_FOUND` everywhere here, also from `find`; "not a folder" is `ERROR_FILE_NOT_FOLDER`; "bad name" is `ERROR_FILE_BAD_NAME`.

## `kernel/resolver.c`

**The table**: a fixed array of 64 registered paths, under one lock, plus the resolver's own folders (`/`, `/dev`, `/dev/storage`...), each with a number that never changes. A folder is made by the first path under it and stays, also when that path is removed. The resolver's folders are one static `Row` of type `ROW_DATABASE` whose `find` is a function of `resolver.c`; `item` is the folder's number, 0 for `/`. So the walk below has no special case for them.

`resolver_add` crashes the kernel, naming the path and the other one, if: the path is taken, inside another's or above one; it doesn't begin with `/`, is `/`, has an empty name, `.`, `..` or a final `/`; `what` is a `ROW_LINK` (a row has no place for a target, so only `find` gives links; `/bin` and the like come with the POSIX layer); the table is full. `resolver_remove` crashes if the path isn't registered. The same path can be added again.

**`resolver_find`**:
1. Clean the path into a buffer of 1,024 bytes: it must begin with `/`; `//`, `.` and a final `/` go away; `..` removes the name before it, and at `/` nothing. This is done on the text, before any link is looked at. Too long: bad name.
2. Walk from the row of `/`, one name at a time. In a `ROW_DATABASE`: first the rows, then `find`, with the item so far; none of them is not found. A row in a table keeps the item. Any other type with names left is not a folder, except:
3. `ROW_VOLUME`: all that is left goes at once to `volume_file_info`. `OK` and not a link: found, with that path in `inside`. A link: step 4. `ERROR_FILE_IS_LINK`: one is in the middle, so try each beginning of the path, from the shortest, until `volume_file_info` says `FILE_LINK`. None, since it changed meanwhile: not found. Any other error is the answer.
4. A link: its target (`volume_read_link`, or `inside` from `find`), if relative, starts from the folder the link is in. The new path is that, the target, and the names that were left; back to step 1. The ninth link is `ERROR_FILE_TOO_MANY_LINKS`. `ERROR_BAD_REQUEST` from `volume_read_link` (no longer a link): not found.

On an error, `found->what` is NULL. A `find` that returns `OK` without `what` is a kernel crash with the path. The lock is held only inside the resolver's own `find` and in add and remove. A target can be read into the caller's `inside`, so that the stack has two buffers of 1 KB at most (programs' calls have 16 KB, `doc/internals/nano.md` "The two stacks").

**The part `resolver`**: a list `paths` with `path` and `type` (`VALUE_NAMED`: database, stream, block, link, files), linked in the order they were added; an action `find` with a text `path`. Its answer is one line: `/sd/music/a.mp3: files of /sd, music/a.mp3`, `/dev/audio: database`, `/proc/12/info: database, item 12`. An action's text has at most 63 characters: enough here.

## `kernel/view.c`

`view_init` adds `/tmp` and `/rom` and registers `MountEvents`. `mounted_event`: `resolver_add("/" + fs_name)`, with a static row for each of the names, since a name keeps its `Volume` for ever (`doc/internals/fs.md`). `unmounted_event`: `resolver_remove`. The events come in order, so each remove has its add.

`start.c`: `resolver_init` first, `view_init` after `rom_init`.

## Steps

1. `fs_name` and the error, with their tests and pages.
2. `view.h`, `resolver.c` with fake rows, `test/kernel/resolver.c`.
3. Volumes and links.
4. `view.c`, `start.c`, the part and its action.
5. Documents. One commit.

## Tests

`test/kernel/resolver.c`, `fresh`, for both platforms, with rows of its own and `ramdisk`:
- Tables inside tables; rows before `find` with the same name; `find` with its item, two levels deep (`/fake/12/threads/2`); `find` that gives an error.
- `/`, `/dev`, `/dev/storage`; a name missing in each; `/dev/mouse/x` and `/tmp/file/x` are not a folder; `/DEV` is not found.
- Cleaning: `//tmp///a/./b/`, `/tmp/x/../a` where `x` doesn't exist, `/..`, `/../tmp`, `""`, `tmp`, 1,023 bytes and 1,024.
- Links in `/tmp`: last, in the middle, two in one path, to a folder and through it, relative, with `..` in the target, to `/fake/...` and from a `find` back to `/tmp`, to nothing, to itself, 8 and 9 in a chain, one that makes the path too long, `/tmp/link/..` is `/tmp`.
- Add, remove and add again; `/dev` still there after its only path was removed; the list and the action.
- Threads: two that find while a third adds and removes the same path: each answer is right or not found. A `find` that waits doesn't stop another thread's `resolver_find`.

`test/kernel/view.c`, `fresh`, with `memory-cards.h`: `/sd` appears and goes with its card; a file and a link found on it; a card out between two finds; the second card is `/sd2`; `fs_name`; `/tmp` and `/rom`.

Each crash of `resolver_add` and `resolver_remove` in `test/pc/crashes.sh`, as `add-volume-twice` there.

By the PC link: `resolver` in the parts that `test/pc/pc-link-tool.sh` looks for, and `do resolver find /tmp`.

Then `make test`, `make test-memory`, `make test-threads`, and on the board `resolver`, `view`, `fs-cards`, `ramdisk`, `rom`.

## Documents

- New `doc/internals/resolver.md` and `doc/internals/view.md` (rows and `find`, how a module describes what it has; how to add a path), linked in `doc/internals/README.md`, whose text says that the resolver passes calls on: it only finds. The same in the diagram (`internals.svg`, `.png`; DOCUMENTATION says how), where `resolver` and `view` are no longer dashed only if all of them is built: `view` stays dashed.
- `doc/internals/fs.md`: `fs_name`. `volume.md` "Links": who follows them. `ramdisk.md`, `rom.md` if they say that nothing reaches them by path. `drivers.md` or wherever the errors are listed.
- `doc/user/kshell.md`, if it lists the parts.
- `modules/kernel/resolver.md` and `view.md`: a Code map in each. STATUS.

## Open

- How one number says both program and thread: `modules/kernel/resolver.md`, "Open design questions".
