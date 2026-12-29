# Copying and moving folders (7.7b)

Goal: `files_copy` and `files_move` take whole folders. After 7.7a, in `kernel/copy/`.

Decisions: `modules/kernel/copy.md`, above all "Both take whole folders".

## How (`kernel/copy/folders.c`)

- **Going through**: one walk, `folder_walk`, with a function for each thing, used for the three passes below. It keeps its place in a list on the heap (path and `Keys` for each level), not by recursion: the kernel's stack for a program is 16 KB. At most 64 levels, or `ERROR_BAD_REQUEST`; a path over 1,023 bytes gives `ERROR_FILE_BAD_NAME`, from the resolver.
- **1. Count**: adds up the sizes into `total`, and checks each type: something that isn't a file, folder or link is `ERROR_WRONG_TYPE` before anything is created. It also finds "into itself": if one of the folders, the first included, is the same open resource as the folder of `to`, `ERROR_BAD_REQUEST`. By the resource, not by the text, because of links and capitals.
- **2. Copy** to the folder `NAME.copying`, beside the final place, each file directly by its own name in there. Marks and dates as in 7.7a; those of a folder after what is inside it, since creating things changes its date. What was removed since the count is skipped, what is new is copied; `done` may pass `total`, which then follows it.
- **The final name**: `db_move` and `db_flush`. At `to`: nothing, or, with `replace`, an empty folder (`doc/internals/folder.md` "Changing a folder"). Anything else fails before pass 1: `ERROR_FILE_EXISTS`, `ERROR_FILE_NOT_EMPTY`, `ERROR_FILE_NOT_FOLDER`.
- **3. In a move, remove the originals**, after the `flush` of the folder of `to`: only what pass 2 copied, the files first, then each folder after its contents. So pass 2 keeps the list of the paths it copied. Something new in a folder keeps that folder: `ERROR_FILE_NOT_EMPTY` at the end, with the copy complete. An error with one doesn't stop the others; the first is returned.
- **Cleaning up** after an error or cancel removes the folder `NAME.copying` with the same walk, taking off `read_only` where needed.
- A cancel is also looked at for each file, so that thousands of small ones don't delay it.
- Copying a whole card, `/sd` to `/sd2/backup`, works: its details come from the list of `/`. Moving one is refused, since `/` can't be changed: `ERROR_FILE_READ_ONLY`, before anything is copied.

## Tests

`test/kernel/copy-folders.c`, on both, between `/tmp` and cards in memory:

- Empty; 3 levels with links, marks and dates; 1,000 small files; 64 and 65 levels; `total` and `done` equal at the end.
- Into itself, into a folder inside it, through a link, and with other capitals on a card.
- At `to`: a file, an empty folder, a full one, each with and without `replace`.
- `read_only` files and folders inside, moved and then cancelled in another run.
- During the copy: a file removed, a file created, one that is open and being written.
- A file created in the original after pass 2: it stays, with its folder, and `ERROR_FILE_NOT_EMPTY`.
- The space ends, or the card goes away, in the middle; cancel at 20 moments: nothing left, the originals whole.
- A whole card copied; a whole card moved: refused.
- `make test-threads`, `make test-memory`; the kernel's stack used on the Nano, in the log.

## Documents

`doc/internals/copy.md`: folders. Code map.
