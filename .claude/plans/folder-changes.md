# Folders tell of their files (7.5c2)

Goal: who subscribed to a folder hears of files that are created by opening them, and of their size when they are closed. In fs and `ramdisk`. After 7.5c1.

Decision: `modules/kernel/resolver.md` "A folder tells of new files, and of sizes at the close".

What goes through the folder (`update`: renames, removals, marks, folders, links) is told by the resolver already (7.5c1). Nothing here for it.

## When

| What happened | `resolver_changed` on the folder that has it, with the file's name as the key |
|---|---|
| An open created the file | at once |
| Its last user closed it, after a write, `resize`, `replace` or an open with `OPEN_EMPTY` | then |
| Writes, `flush`, and saves by fs itself | no |
| The file was removed meanwhile | no |

The name goes as a key: `~` and `/` written as `~0` and `~1` (`db-key.h` of 7.5a1). Only the folder itself: not those above it. `/rom` never changes.

## `ramdisk`

`Entry.folder` is the folder (NULL: the main one, or removed: look at `removed`). Call it for `folder->resource` if `folder->open`, with `ramdisk_lock` held, which is allowed. `Entry` gets a flag `written`, set by the three functions, cleared at the close. `open_inside` (`ramdisk.c:770`) must know if `find_to_open` created it.

## fs

- `Open` gets `written` in the same way. `open_to_write` (`fs.c:1313`) changes the `File` of an `Open` but not the `Open`, so the flag stays.
- A function `tell_folder(Slot *s, const char *path)`, with the card's lock: cuts the path at the last `/`, `tree_file_info` of what is before it, `find_open` (`fs.c:1289`) for that folder, and `resolver_changed` on its resource. By the id, not by the text, since a folder may be written with other capitals. It does nothing, without asking the card, if the slot has no folder open. The key is the name as it is on the card, not as whoever opened it wrote it.
- In `open_inside` the path is there. In `close_open` it comes from the function of `files.h` that gives the path of a `File` (7.5a5), before the file is closed, since NULL means removed; tell after `close_below`, so that who reads the folder then gets the final size.
- The card goes away: nothing to tell, the subscriptions get `ERROR_GONE`.

## Tests

In `test/kernel/subscriptions.c`, the same function for `/tmp` and for a card (`card-files.h` or `memory-cards.h`):

- Each row of the table, and that the folder above, and one beside it, hear nothing. A subscription to one name, `song.mp3`, hears only of that one.
- `OPEN_CREATE` of a file that exists, and an open only to read and its close: nothing.
- Two users write, one closes: nothing; the second: once. After the message, the size in the folder is right.
- The folder renamed while subscribed: goes on. Opened with other capitals, on a card.
- Removed while open, then closed: only the removal.
- A database file saved (7.5a6), then closed.
- 1,000 files created with nobody subscribed: the time beside that of before, in the log.

## Documents

`doc/internals/folder.md`: what a folder tells, for who writes a file system. `fs.md`, `ramdisk.md`: one line each. `emulator.md` "SD card": what the PC changes in the folder isn't noticed.
