# copy

The module `copy` (tasks 7.7.1 to 7.7.3): copies and moves of files and folders between places that no single module knows whole, such as `/tmp` and `/sd`. Why it is a module: DECISIONS "Copies and moves have their own module, `copy`". It is above the resolver, whose calls it uses, and below `process`, which keeps the jobs and gives the calls to programs.

## Code map

| File | What it has |
|---|---|
| `kernel/copy.h`, `kernel/copy/copy.c` | The two calls: what is refused, the temporary name, a file in pieces, the final name, and removing the original of a move |
| `kernel/copy/folders.c` | What is inside a folder: the walk, the count, the copy, and removing the originals or a copy that failed |
| `kernel/copy/copying.h` | What the two share |
| `kernel/process/calls-files.c`, `kernel/process/jobs.h`, `.c` | The calls of programs and their jobs: in the module `process` |
| `test/kernel/copy.c`, `test/kernel/copy-folders.c`, with `test/kernel/copy-places.h` | Between `/tmp`, `/rom` and cards in memory; only in the emulator, for lack of room in the board's test build |
| `test/pc/copy-cuts.c` | Power cuts at each write and each flush of a move between two cards |

## Decisions

- **2026-12-28, `file_copy` copies files, by path and at once (7.7).** (Andre.) It takes two paths and returns when the copy is done. Why: only files and folders need copying (a value of a database is a get and a set), so it isn't a `db_` call and nothing has to be flushed; files are created at once too, by opening them. The cost: a program that must stay responsive calls it in a thread of its own. Replaces `db_copy`, and its option to return at once with a job number (DECISIONS "Copies and moves can run as jobs"). Rejected: `db_copy`, noted in the folder and done at its flush, as `db_move` (Claude's first pick).

- **2026-12-28, `file_move` moves files, wherever they are (7.7).** (Andre.) Within one device it changes the name; between two it copies, then removes the original. `db_move` stays for keys, items and names within one device, and between two devices it stays "not supported". Why: it is still one call wherever the files are, no flush takes minutes, and copying and moving look alike. The cost: two ways to rename a file within a card. Replaces DECISIONS "`db_move` works the same between storage devices", and `resolver.md` "A flush waits for a long move, and a job shows it".

- **2026-12-28, Both take whole folders (7.7).** (Andre.) Why: moving a folder within a card already takes all that is inside, so it must work between cards too; one job has the total, and cancelling removes all that was copied. The originals are removed only after everything was copied. The cost: more code in the kernel. Rejected: only files, with the rest in each program or in the C library.

- **2026-12-28, The small choices of `copy` (7.7).** (Claude's picks, Andre agreed.)
  - The copy is made as `song.mp3.copying`, beside its final place, and gets its name when it is complete. With `replace`, the old file stays until then. Why: nobody sees half a file.
  - After an error, a cancel or the end of the program, what was copied is removed and the original stays. After a power cut the `.copying` stays, for the user to delete.
  - When a move removes the originals, the copy is already complete. An error or a power cut there leaves the copy and the originals not yet removed. It can't be cancelled any more.
  - `to` is always the full new path, never "into this folder". A missing folder in it is an error.
  - `replace`: a file or link takes the place of a file or link. A folder with something in it is never replaced nor merged.
  - Both keep `executable` and `read_only`. A move keeps the date, and a copy gets the current one, as in Unix.
  - Inside a folder, links are copied as links. If the path itself is a link, a copy follows it and a move moves the link.
  - Anything that isn't a file, folder or link is `ERROR_WRONG_TYPE`; a folder into itself, `ERROR_BAD_REQUEST`.
  - An open file is copied without a lock, with what was already written or flushed.
  - A job, `/proc/12/jobs/1`, has `action`, `from`, `to`, `done` and `total`. `total` is -1 until the sizes are added up. It disappears when the call ends, since the call gives the result. A move within one device has none.
  - Removing the job cancels, and the call returns `ERROR_CANCELLED`.
  - Not in what Andre saw, chosen while writing the plans: a file onto itself is `ERROR_BAD_REQUEST`; cancelling when the originals are already being removed is refused, with `ERROR_NOT_SUPPORTED`.

- **2026-12-29, What building one file settled (7.7.1).** (Claude.)
  - The marks of what a link leads to come from the open file, not from following the links one by one: the resolver already does that, and a relative link inside a linked folder would be followed wrong.
  - Moving a link onto the file it leads to is `ERROR_BAD_REQUEST`. Why: the file would be lost, and the link lead to itself.
  - A move inside one device never leaves `COPY_PREPARING`, so that 7.7.3 shows no job for it. The cost: it may end well after a `copy_cancel` that said true.
  - The temporary name has at most 255 bytes, which fits in every place, also in the emulator's PC folder.
  - A folder of a read-only card has no `update`, as in `/rom`. Why: a move from there is refused before anything is copied.
  - Before the original is removed, the card of the copy is saved by the `flush` of its folder. FatFs already flushes at each rename, but `copy` doesn't count on it.

- **2026-12-29, What building folders settled (7.7.2).** (Claude.)
  - A move removes the originals by the list of what was copied, not by walking them again: the files in its order, then the folders from its end. Why: what is new must stay, and each folder must come after its contents.
  - The mark `read_only` is taken off a folder before what is in it is removed, and comes back on what stays. Why: in the emulator's PC folder nothing in a marked folder can be removed.
  - A path that passes 1,023 bytes with `.copying` in it is refused before its name is created. Why: nothing could open it by path to remove it again. The cost: a folder whose final paths would just fit may be refused.
  - A folder onto itself, with `replace`, is `ERROR_BAD_REQUEST`, as a file is.
  - If something is removed from the original after the count, `done` ends below `total`.
  - What somebody writes in a file after it was copied is lost in a move, as with one file (7.7.1).
  - Under ThreadSanitizer the test has 100 small files in place of 1,000, which took more than its 150 s.

- **2026-12-29, What building the calls of programs settled (7.7.3).** (Claude.)
  - `CopyProgress` has an optional function, `running`, called when bytes begin to be copied. Why: who subscribed to `jobs` must hear when a job appears, and only `copy` knows that moment. The cost: one more thing between the two modules. Rejected: telling at the start of the call, when the job isn't there yet.
  - A module in `/proc` has `jobs` too. Why: `pc-link` copies for the PC (3.5.3.2).
  - A path over 1,023 bytes is `ERROR_FILE_BAD_NAME`, as in the other calls.
  - The jobs are under the lock of the list of programs. Why: the end of a program, which has it, must cancel them, and a copy that begins at that moment must see it.
  - A stop takes as long as the piece in progress, with 64 KB: 71 to 117 ms on a card in memory slower than a real one, on the Nano. Two copies to one card take turns, and then it is twice that.
