# `/shared` (7.6a)

Goal: streams, blocks and databases created by name in `/shared`, with folders and links. It needs nothing of `process`: the tests are kernel threads. After 7.5a6, 7.5b3, 7.5b4.

Decisions: `modules/kernel/ipc.md`, all; `modules/kernel/resolver.md` "The small choices of streams and blocks (7.5b)" (the keys that create each thing), "Things in a folder are created as objects".

## Interface

`kernel/ipc.h`, `kernel/ipc.c` (Andre agreed on the three functions). `/shared` uses them too:

```c
typedef struct CreatedFolder CreatedFolder;

CreatedFolder *created_folder_new(void);         /* NULL: no memory */
/* Removes all. Its streams that aren't pipes give ERROR_GONE to who has them open. */
void created_folder_end(CreatedFolder *folder);
/* inside: "" is the folder itself. For an `open` of the resolver, which takes turns with `close`. */
Error created_folder_open(CreatedFolder *folder, const char *inside, unsigned how, Resource **resource);
```

In `kernel/memory-stream.h` (7.5b3), new: `void memory_stream_end(Resource *resource);`. It is `memory_stream_remove`, and if the stream isn't a pipe every read and write from then on is `ERROR_GONE`, and those waiting are woken with `resolver_ready`. `created_folder_end` uses it; removing by hand uses `memory_stream_remove`.

## First: the new name

`/share` is `/shared`, and the type `"share"` is `"shared"`: `kernel/resolver/places.c` (`known`), the comment of `kernel/resolver.h`, `test/kernel/resolver.c`, `doc/internals/resolver.md`.

## How

- An `Entry` as in `ramdisk.c`: name, date, folder above, next, `removed`, `open`; and by type a link's target, a folder's entries, the `Resource *` of a stream or block (`memory_stream_create`, `memory_block_create`), or a `MemoryDatabase *`. Folders, links and databases have their `Resource` inside the `Entry`; streams and blocks are given as they are, after `memory_stream_use` or `memory_block_use`, inside `open`.
- Look first at what of `ramdisk.c` can be shared: the walk of a path, names, the check of a rename. If it comes out cleanly, move it to `kernel/resolver/` for both, in a commit of its own. If the shared part would need options for each user, write it again, short: say which in the Code map.
- One lock of the module for all entries. Never held while a function of the resolver or of the streams and blocks is called, except those that say they may be.
- An `Entry` goes when it has no name and nobody has it open. For a stream or block that is their own business (`_remove`), so its `Entry` can go at once.
- `CreatedFolder` is freed when it ended and the last of its entries closed. A folder that is open when it ends: `list`, `get` and `update` are `ERROR_GONE`.
- **Creating**: `folder_next_change` (`kernel/resolver/folder.c`) reads the changes. It refuses the types `stream`, `block` and `database` today. `FolderChange` gets `MemoryStreamOptions stream` and `uint64_t size`; `set_field` reads the options when creating, and `check_new` refuses an option that isn't of that type, whatever the order of the keys: `ERROR_BAD_REQUEST`. fs, `ramdisk` and the PC folder must go on answering `ERROR_NOT_SUPPORTED` to the three types: check it in their `check_change`, with a test.
- The marks `executable` and `read_only`, when creating or changing, and any change of what exists: `ERROR_NOT_SUPPORTED`.
- **`get` and `list` of the fields**: `folder_get` and `folder_list_fields` know only files, folders and links. `type_name` gets the new types; the options are answered in `ipc.c`. `read_only` isn't shown. `size` of a block is that of now.
  - 7.5a4 answers the fields of a listing from `Details` with those two functions, and asks the module only for `to`. For the three new types it must ask the module: change `db-keys.c`, with a test.
- **Moves**: `to` is a `Resource`; it must be a folder of the same `CreatedFolder`: otherwise `ERROR_NOT_SUPPORTED`. In `/proc` two programs have the same `Place`, so the resolver doesn't catch it. `replace`: as in `/tmp`, and not one type by another, except a link: `ERROR_FILE_EXISTS`.
- **Databases**: `list`, `get`, `get_comment` as `db_memory_*`. `update`: `db_memory_prepare`, `toml_write` of the result, then accept or drop. The text is only to refuse a null (`ERROR_NOT_SUPPORTED`) and more than 1 MB (`ERROR_FILE_TOO_BIG`), and is freed. Measure it on the Nano with 2 KB and 100 KB: if a flush of 2 KB takes over 1 ms, count the size in another way and tell Andre.
- As text (`cat /shared/list`) it needs nothing here: 7.5c3 does it for every `RESOURCE_DATABASE`.
- Subscribing to a folder works by `update` (7.5c1).
- Locks: `res_lock` is of 7.8b5, by `OpenResource`; nothing here.
- The part `ipc`: values `things` and `folders`; in kshell `show ipc`.

`MODULE(ipc_init)`: `resolver_add("shared", ...)`.

## Tests

`test/kernel/ipc.c`, on both, through `db_`, `stream_` and `block_`:

- Create each type with each option, alone and in every order of keys; missing `type`; an option of another type; a wrong value; an unknown key; `type = "file"` and `type = "mutex"`; a name that exists; several in one flush, of which the last is wrong: none is made.
- What `get` and a listing show of each, with `db_keys_enter`; the block after a `block_resize`; trying to change each.
- A stream between two threads, by name; a pipe; "everyone". A block mapped by two. An empty block, opened twice: the same `OpenResource`, since 7.8b5 identifies the lock by it. A database that two change; a null; one byte over 1 MB; comments.
- Folders three deep; removing one that isn't empty; a link to a stream in another folder, opened through it; a link in `/tmp` to `/shared/x`.
- Renaming each type while it is open; onto one that exists, with and without `replace`; a folder into itself.
- Removing by hand while open: stream, block and database go on for who has them, and the name is free for another.
- `created_folder_new` and `_end`, with a small module of the test that gives such a folder: a stream with a reader that waits, a writer that waits for room, and a `stream_wait`: `ERROR_GONE` to all; a pipe goes on until its last writer; block and database go on; an open folder is `ERROR_GONE`; moving something from there to `/shared` is refused.
- Without memory: nothing half made.
- 4 threads that create, open, rename and remove the same 10 names, 10,000 rounds, while another ends and makes folders; no leaks; also in `make test-threads`.
- `test/kernel/ramdisk-shared.c` and those of fs: the three types are still `ERROR_NOT_SUPPORTED` there.
- `test/pc/pc-link-tool.sh`: `do resolver find /shared`.

## Documents

`doc/internals/ipc.md`, new, linked in `README.md`: the three functions, `/shared`, the table of keys for each type, who ends when. `resolver.md` (the list of places), `memory-stream.md` (`memory_stream_end`), `folder.md` (the new types and who takes them). Code map in `modules/kernel/ipc.md`.
