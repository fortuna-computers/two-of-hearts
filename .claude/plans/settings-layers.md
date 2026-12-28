# `/settings` with its two layers (7.10a)

Goal: the module `settings`: every database in `/settings`, made from `/rom/settings/NAME` and `/sd/settings/NAME`. After 7.5c3. `secrets` is 7.10b; until then it isn't there. Kernel modules begin to use it in 7.10c.

Decisions: `design.md` "Settings"; DECISIONS, the entries with (7.10), above all "The small choices of `settings`"; `modules/kernel/settings.md`.

## Files

- `kernel/settings/settings.c`: `MODULE(settings_init)`, `resolver_add("settings", ...)`, the folder, the items.
- `kernel/settings/layers.h`, `.c`: combines two trees and translates changes. Knows only `Node`, `MemoryDatabase` and `DbChange`, no paths, so it is tested alone.
- `kernel/settings/user-file.h`, `.c`: reads and saves the file on the card. 7.10b adds the encrypted kind here.
- `rom/settings/system`: empty but for a comment that says what the file is (7.10c adds the time zone).
- See if the Makefile and `platform/nano/kernel.cmake` take the new folder by themselves.

Error, at the end of `error.h`: `ERROR_SETTINGS_NO_CARD`, "no card to save the settings on"; also in `scripts/pc_link/library.c`.

## An item: one database

A `Resource` of type `RESOURCE_DATABASE`, first in its struct, with the name, a lock, and in memory the defaults and the combination of both layers (a `MemoryDatabase`). One for each name that is open, in a list; the same name gives the same pointer; `close` frees it.

- **`open` reads no file**: it checks the name, finds or makes the item, and sets its flag `look_again`. Two reasons: a mistake in a file must not stop the open; and `open` runs with the turn of `/settings` held (`places.c`), so a path that led back here would freeze.
- A missing database opens empty, always `OK`. `OPEN_NEW` is `ERROR_FILE_EXISTS`. A name with a bad character is `ERROR_FILE_BAD_NAME`; `system/x` is `ERROR_FILE_NOT_FOLDER`.
- **The first `list`, `get`, `get_comment` or `update` with `look_again`** loads: the defaults once, with `db_open("/rom/settings/NAME")`; the user's file if its date or size, taken from its folder, isn't that of the last load. No card or no file: an empty user's layer.
- **Only a real file**: before opening, `settings/type` in `/sd` must be `"folder"` and `NAME/type` in `/sd/settings` must be `"file"`. Anything else counts as missing, with a line in the log if it is a link; saving there is `ERROR_WRONG_TYPE`.
- The file is opened with `db_open`, copied whole (the overlay of 7.5a3 has a function that copies a tree; share it) with its comments, and closed. So whoever has `/sd/settings/NAME` open shares it as with any program, and every error is that of `db_open`.
- `ERROR_BAD_TEXT`, or a root that isn't an object: only the defaults, and one line in the log for each load, `settings: /sd/settings/editor: line 12 isn't valid`. A mistake in the file in `/rom` is logged too, and counts as no defaults.
- The lock is held during loads and saves, so readers wait for a save. Order: the item's lock, then those of the resolver and fs. Neither calls `settings` with a lock held: keep it so.

## Combining

- Objects: key by key, all levels. Anything else, or two different types: the user's value whole.
- Order: that of the defaults, then the user's new keys.
- Comment: the user's, or else the default's.

## Changing

`update`, with the resolver's `updating` already held:

1. Open the user's file with `OPEN_WRITE`, if it exists, and copy it again: it may not be what is in memory. Without `/sd`: `ERROR_SETTINGS_NO_CARD`. A broken file: `ERROR_BAD_TEXT`, and it isn't touched.
2. Translate the changes, one after the other, to changes of the user's layer, on a copy in memory. Any error ends here, with nothing changed. Only now create what is missing, the folder `/sd/settings` and the file (`OPEN_CREATE`), so that a refused change creates nothing.
3. Give the list to the file and flush. `database.h` gets a function only for the kernel that takes a `DbChange` (what `db_set_*` share inside), if there is none.
4. Copy the file's tree again, combine, swap, close. The date and size are those of now.

What a change becomes. "There" means in the combination: in the user's layer, or in the defaults with no user's value of another type above it.

| Change | In the user's layer |
|---|---|
| `DB_SET` | First what is above it and is there only by default: objects as empty ones, a list copied whole. Then the value. The parent must be there: `ERROR_NOT_FOUND` |
| `DB_SET` of an empty object that has defaults | The empty object, so the defaults inside show again |
| `DB_REMOVE` of a key | Removed if the user has it; only a default: nothing, `OK`; not there: `ERROR_NOT_FOUND` |
| `DB_REMOVE` or `DB_MOVE` inside a list | The list copied whole first, if it is a default, then the change |
| `DB_MOVE` of a key | What moves is copied from the combination to its new key, then the old one is removed as above, so a default stays there. A name that is there, also by default, without `replace`: `ERROR_FILE_EXISTS` |
| `DB_COMMENT` | The key copied first if it is only a default |

- A value equal to the default is saved too: the user chose it.
- Changes that give nothing to do write nothing.
- `null`, infinite numbers and the format are up to the user's file (7.5a6). `/settings/x.json` needs no code of its own.
- The resolver tells the subscribers (7.5c1), and makes the text (7.5c3): the text shows both layers, and only what was edited comes to `update`.

## The folder `/settings`

- `list`: the names in both folders, once each and in small letters, files with a good name only, and always `system`. Not links, folders, or what begins with `.`. `get` of a name gives its `type`, as in the resolver's own folder `/dev`.
- `update`: only `DB_REMOVE` of a name: removes the card's file. If it has only defaults: nothing, `OK`. Neither: `ERROR_NOT_FOUND`. If the item is open, it gets `look_again`, and `resolver_changed(item, "")`. Any other change: `ERROR_NOT_SUPPORTED`.

## Tests

`test/kernel/settings-layers.c` (`tests.txt`, both platforms), only trees: each rule of "Combining" and each row of the table, with its errors; several changes that depend on each other; the last one refused and nothing changed; order and comments.

`test/kernel/settings.c`, both, with a card of `memory-cards.h` or `card-files.h`, and a file `settings/test` in the image of `test/make-rom.sh` (look at what `rom.c` expects of the main folder):

- Only a default, only the user's, both; set, flush, and the file on the card byte by byte: only what was changed. `db_remove` brings the default back.
- The first save creates `/sd/settings` and the file. A program without a file in either.
- No card: defaults, `ERROR_SETTINGS_NO_CARD`; the card comes, the same flush works. The card taken out and another put in, with the database open and opened again.
- With a database open, its card can be unmounted (`fs_unmount` is `OK`).
- A broken file: defaults, the line in the log, the save refused and the file untouched; corrected through `/sd`, opened again.
- A full card: the error, and the old file is there. A file with the mark `read_only`.
- A change through `/sd/settings/NAME` is seen after opening again. `/sd/settings/NAME` open as a database at the same time, each changing its key: both stay.
- `/settings/Test` and `/settings/test` are the same `Resource`. Bad names.
- Links: the file, and the folder `/sd/settings`, to `/settings`: no freeze.
- A subscriber hears of a set, of a removal, and of the removal of the whole database.
- The text: read, one line edited, one line of a default erased; what is on the card afterwards.
- The folder: the list, removing, each refusal.
- 4 threads, a key each, on one item, while another opens and closes it; no leaks after 100 rounds. Also in `make test-threads`.
- `test/pc/pc-link-tool.sh`: `do resolver find /settings/system`, `do resolver get`.

`make test-all`. On the Nano, the time of a change in a file of 2 KB, in `doc/`.

## Documents

New `doc/internals/settings.md`: the two layers, what each change does, errors, the folder, names, mistakes in a file. `doc/user/settings.md`: where the settings are, how to go back to the defaults, how to correct a broken file; say that changing them from kshell comes later. Links in both READMEs; `tree.md` or wherever `/rom` is listed. Code map in `modules/kernel/settings.md`.
