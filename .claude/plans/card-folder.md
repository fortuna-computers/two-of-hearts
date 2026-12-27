# The emulator's SD card as a PC folder (6.5b)

Goal: `make run` keeps `/sd` in an ordinary folder of the PC, `~/.two-of-hearts/sd`; `CARD=` takes another folder or an image. After 6.5a.

Decisions: `modules/kernel/fs.md` "The emulator's card as a PC folder (6.5)". The interface to fill in is `kernel/volume.h` (`doc/internals/volume.md`). `kernel/fs/files.c` is above it, so each file is open once, and nothing open is removed or renamed from inside.

## The volume: `platform/pc/card-folder.c`

In `pc.h`:

```c
/* The SD card as a folder: for fs_add_volume. NULL, and the reason, if it can't be used. */
Volume *card_folder_open(const char *path, const char **reason);
```

It keeps a descriptor of the folder (`O_DIRECTORY | O_CLOEXEC`) for the whole run, with `flock(LOCK_EX | LOCK_NB)`: a second emulator gets "already in use by another emulator", as in `disk.c`. The folder is read-only if `faccessat(..., W_OK)` fails.

- **Walking a path.** One function does all: name by name with `openat(..., O_PATH | O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC)`, never with a whole path, so no link is ever followed. It gives the descriptor of the last name's folder, the real name there (or that it is missing) and its `lstat`. A link in the middle is `ERROR_FILE_IS_LINK`, a file there `ERROR_FILE_NOT_FOLDER`.
- **Names.** The rules of the FAT code (`check_path`, `check_new_path` in `kernel/fs/fat.c`; its table in `volume.md` "Paths"): bad characters are `ERROR_FILE_BAD_NAME`; a dot or space at the end isn't found, and is a bad name for something new; more than 255 UTF-16 units is a bad name. Also a bad name: over 255 bytes, or not valid UTF-8.
- **Capitals.** First the exact name (`fstatat`); only if it is missing, the folder is read, comparing code points through FatFs's `ff_wtoupper`. Of several, the first in byte order. A new file whose name differs only in capitals from one that is there is that file.
- **Hidden**: names that the rules refuse, and whatever isn't a file, folder or symbolic link. By path they are `ERROR_FILE_NOT_FOUND`; creating over one is `ERROR_FILE_EXISTS` (always create with `O_EXCL`). Open files with `O_NONBLOCK`, and check the type again with `fstat`, or a FIFO would block. A folder with only hidden things isn't empty.
- **The log** says once for each hidden name, and once for each pair that differs in capitals, that it can't be used: remember a hash of each, up to 64, and after that say nothing more.
- **Lists.** `open_folder` reads all names into memory, sorted by the upper-case form and then by bytes, and drops the repeated ones; `folder_next` asks `fstatat` of each and skips what is gone.
- **`FileInfo`**: `id` from `st_ino` and `st_dev` (never 0), `changed` from `st_mtim`, `executable` = `S_IXUSR` (false for a folder or a link), `read_only` = no `S_IWUSR` (false for a link), size 0 for a folder.
- **Marks.** Look at the mode ourselves, not only at Linux's answer, since root may do anything: a `read_only` file can't be opened to write, removed or replaced. Setting it takes `w` from all, clearing it gives it to the owner. `executable` gives `x` to whoever has `r`, clearing takes it from all. Any mark on a link, or `executable` on a folder, is `ERROR_NOT_SUPPORTED`.
- **Dates.** After each call that changes a file's content, and for what is created, `futimens`/`utimensat` (`AT_SYMLINK_NOFOLLOW`) with `volume_now()`: the emulator's clock isn't the PC's.
- **Writing**: `pwrite` in a loop, going on after `EINTR`; append is `fstat` and then `pwrite`, since `O_APPEND` makes Linux ignore the position. No holes that later don't fit: growth past the end by more than `statvfs` says is free is `ERROR_FILE_NO_SPACE` before anything changes, and a size over `INT64_MAX` is `ERROR_FILE_TOO_BIG`. `file_flush` is `fsync`.
- **Rename**: `renameat`. Between two hard links of one file Linux does nothing and says it worked: if both real names exist, are different and have the same id, `unlinkat` the old one. Only other capitals: an ordinary `renameat` to the new spelling.
- **Info**: format `folder`; size and free space from `statvfs` (`f_bavail`).
- **Errors**: one function from `errno`. `ENOSPC`, `EDQUOT`: no space. `EFBIG`: too big. `EROFS`, `EACCES`, `EPERM` on a change: read-only. `ENOMEM`, `EMFILE`, `ENFILE`: no memory. `EACCES` on a read, and all the rest: `ERROR_DISK_DAMAGED`, with a line in the log that has the name and `strerror`.

Memory comes from `mem_alloc`, except Linux's own `DIR`.

## Options: `platform/pc/main.c`, `Makefile`

- `--card PATH`: a folder is opened with `card_folder_open` and given to `fs_add_volume`; anything else goes to `disk_init`, as today (a path that doesn't exist too: an empty slot and an error in the log).
- Neither option: the folder `sd` in `folder_path()`, created with 0700 if missing.
- `--no-card`: `disk_init(NULL)`. Together with `--card`: usage, status 2.
- With a folder, `disk_init(NULL)`: the driver `sd` runs with an empty slot.
- A folder that can't be used: `cannot use PATH as the SD card: REASON`, status 1. Its log line says which folder it is.
- `make run`: `NO_CARD=1`; update the comment above it, and `--help`.

## Tests

1. `test/kernel/volume.h`: `volume_test_opening` creates `WIDE_255`, which Linux can't have (765 bytes). Leave it out under `VOLUME_FROM_LINUX`, and extend the comment on top.
2. `test/pc/card-folder.c` (add to `PC_TESTS`), in a temporary folder, through `fs_add_volume`, with its own clock:
   - The shared tests: `volume_put_content` and reading, both tests of card names, opening, writing, names, changes, open files, appends. Not `volume_test_full`: it would fill the PC's disk. Instead, a gap and a size larger than the free space.
   - Then with Linux's calls: links are symbolic links with the right target, the modes are right, contents and dates (the test's clock) too.
   - Capitals: `AÇÃO.txt` and `ação.txt`; a folder in the middle of a path; renaming to other capitals; two files that differ only so: one in the list, each reached by its exact name, one line in the log.
   - Links that lead out of the folder, absolute and with `..`: never followed, in the middle or at the end.
   - Hidden: `a:b`, `a.`, invalid UTF-8, a FIFO (which must not block), a socket.
   - Changes from outside: created, written, dated, removed, and replaced by a rename, with the file closed and open.
   - Two hard links renamed one to the other. A file removed while open is in `.removed`, and gone after the close.
   - A read-only folder of the PC (skip as root). A second `card_folder_open` is refused.
3. `test/pc/emulator.sh`: the case `no-card` uses `--no-card`; new: without options, `sd/` appears and the log has `fs: sd: mounted, folder, `; a file put there is still there after a restart; a folder in `--card`; the same one in a second emulator is refused (today's line 116 expects "Is a directory", so it goes); `--card` with `--no-card` is refused. Check that the other scripts still pass with the default folder (`rom.sh`, `window.sh`, `screenshot.sh`).

## Documents

- `doc/internals/emulator.md`: "SD card" (folder first, then image), "Options", "The folder", the examples and the log on top.
- `doc/internals/volume.md`: "What is built", and a column for the PC folder in the table of "Paths"; what differs from a card: marks of links, a read-only folder's content can't change, names of 255 bytes.
- `doc/user/cards.md` only if it speaks of the emulator.
- The Code map of `modules/kernel/fs.md`: `platform/pc/card-folder.c` and its test.

Done when `make test`, `make test-memory` and `make test-threads` pass, and `make run` twice keeps a file.

## Open

- What `/settings/mounts` shows for a folder (OPEN_QUESTIONS).
