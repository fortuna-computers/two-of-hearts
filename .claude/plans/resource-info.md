# What is open: `info`, and a block from a stream (7.5d)

Goal: the kernel can describe anything that is open, without its path, and give a block of a file that is open as a stream. The calls for programs are 7.8b6. After 7.5b4 and 7.5c3 (both done).

Decisions: `modules/kernel/resolver.md` "What is open can be described, and gives a block (7.5d)".

## Interface

In `kernel/resolver/resource.h`:

```c
typedef struct {
    ResourceType type;
    uint64_t size;
    int64_t changed;
    bool executable, read_only;
    uint64_t id;     /* with device: which file or folder it is. May change on a rename. 0: unknown, as in a list */
    uint64_t device; /* of all that is on one card, or in /tmp. 0: not a file or folder */
} Details;
```

and in `Resource`, for files and folders:

```c
    /* What it is now, also after it was removed or renamed. The same as its folder tells. */
    Error (*details)(Resource *resource, Details *details);
```

In `stream.h`, `block.h`, `database.h`:

```c
Error stream_info(Stream *stream, Details *details);
Error block_info(Block *block, Details *details);
Error db_info(Database *db, Details *details);
/* A file only; ERROR_WRONG_TYPE for anything else. It may write if the stream may. */
Error block_from_stream(Stream *stream, Block **block);
```

- One function behind the three `_info`, `Error resource_info(OpenResource *, Details *)`: inside `resolver_begin` and `resolver_end`, `details` if the resource has it; if not, only `type`, and `size` if it has `size`. `ERROR_GONE` when the device went away.
- `size` of a mapped file, or of one open as a database: what `bytes_size` says, as the other calls do. A stream or block on the text of a database: the type is `RESOURCE_DATABASE` and the size that of its draft.
- The `Database` of a folder gives the folder's details.

## `device`

A number for each card that is mounted, for `/tmp` and for `/rom`, never used again: `uint64_t resolver_new_device_number(void)`, a counter from 1, in `resolver.h`. fs takes one at each mount and keeps it in its `Mounting`, `ramdisk` and `rom` one in their `init`. Each puts it in its `Details`.

## The modules

- **fs**: `details_of` also copies `id`. `details` of a file is `file_info` on its `File`, under the lock, as in `size_of_file`; of a folder, its `Held`'s path with `tree_file_info`. `file_info` gives `id` 0 after a removal (`files.c:734`): keep it so. A removed folder: only its type, with `id` 0.
- The emulator's PC folder comes through the same way; its `id` is from Linux (`card-folder.c:209`).
- **ramdisk**: `fill_details`, with `Entry.id`. After a removal it still has its `id`; give 0 as fs does, so programs see one rule.
- **rom**: the place of the entry in the image, plus 1.
- `list` leaves `id` 0 (`tree.h`: "0 from folder_next"), and `device` as it is.

## Folder entries

- `folder_get` answers `id` and `device`, as whole numbers. An `id` over `INT64_MAX` is given as the negative number with the same bits: only equality matters; say so in `doc/`.
- `folder_list_fields` doesn't list them, and `db_keys_enter` doesn't give them. Setting one is `ERROR_NOT_SUPPORTED`.
- `db_get_int(folder, "song.mp3/id")` must reach the module's `get`, also where `db-overlay.c` answers from a list (`find_in_list`): check that path, where the `id` would be 0.

## `block_from_stream`

In `block.c`, with what it needs from `stream.c` through a small internal header, as `stream_create` has (`subscriptions.h`): `places_hold` on the stream's `OpenResource`, and a `Block` with `how` of the stream without `OPEN_END`, `OPEN_CREATE`, `OPEN_NEW` and `OPEN_EMPTY` (it must not empty the file again). It is independent: the stream may close first, and the position doesn't move.

## Tests

`test/kernel/resource-info.c`, on both, in `/tmp`, `/rom` and a card:

- Every field, of a file and a folder, equal to what the folder's entry says; as stream, block and database.
- After a write: the size and the date. After a rename, a move and a removal: the size still right, no error; `id` 0 after the removal.
- Two opens of the same file, by another name (capitals on a card, a link): the same `id` and `device`. Two files, two folders, a file and a folder: different. The same `id` on two cards: different `device`. A card taken out and put in: another `device`, and the old one `ERROR_GONE`.
- 1,000 files on a card: all `id`s different. FAT32 and exFAT.
- A pipe, a stream of a module, a block in memory, a database of a module, the text of a database: only type, and size where there is one.
- `id` and `device` aren't in a listing; a flush that sets one is refused, and nothing changed.
- `block_from_stream`: reads and writes at any place while the stream's position stays; resizes; maps; after a removal; only to read, and a write is refused; a stream with `OPEN_EMPTY` whose file has contents by then; the stream closed first; a pipe, a device, a database: `ERROR_WRONG_TYPE`.
- 4 threads that ask, write, rename and remove for 10,000 rounds; `make test-threads`. No leaks. `make test-small`: the budget.

## Documents

- `doc/internals/folder.md`: the two keys in the table of "A folder as a database". `stream.md`, `block.md`, `database.md`: the new calls. `resolver.md`: `details`, `resolver_new_device_number`.
- The Code map of `modules/kernel/resolver.md`.

## Open

Nothing.
