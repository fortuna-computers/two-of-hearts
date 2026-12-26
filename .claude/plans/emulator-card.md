# The emulator's SD card as an image file (6.4)

**Goal:** `build/pc/emulator --card FILE` has a card whose sectors are in FILE, through `kernel/devices/disk.h`. No files or folders yet: `/sd` needs the file system module.

**Decisions:** `modules/kernel/drivers.md` "The emulator's SD card as an image (6.4)". `disk.h` doesn't change.

Read first: `doc/internals/drivers.md` "Writing a driver" and "disk.h"; `platform/pc/screen.c` as the example of a driver.

## The driver: `platform/pc/disk.c`

In `pc.h`: `extern DiskDriver disk_driver;` (named `sd` in the log) and

```c
/* The file that is the SD card, or NULL for an empty slot. Before drivers_start. Ends the
 * program with a message if it can't be a card; a missing file is only an empty slot. */
void disk_init(const char *path);
```

- `disk_init` opens the card and keeps it open for `start`. The main program calls it after `log_init` and `folder_open`; a test calls it again in its `kernel_main`, with its own file.
- **Opening**, one function for `disk_init`, `start` and `check`: `O_RDWR | O_CLOEXEC | O_NONBLOCK` (so that a FIFO can't block it); on `EACCES` or `EROFS` again with `O_RDONLY`, and the card is read-only. Then `fstat`: an ordinary file, not empty, a multiple of 512 bytes. Then `flock(LOCK_EX | LOCK_NB)`, which works on a read-only file too. The size is read only here.
- **What a failure does**: a missing file (`ENOENT`) is an empty slot, with one error line in the log at start (`disk_init`). Anything else ends the program with status 1 in `disk_init`, with a message on stderr like those of `folder.c`: the path and the reason. In `start` and `check` it is an empty slot, with an error line only when the reason differs from the last one, since `check` runs every second.
- **`start`**: opens the card if it isn't open (a driver restart), and announces it. An empty slot is `OK`. **`stop`**: closes the file.
- **`check`**: `stat` of the path, compared (`st_dev`, `st_ino`) with the open file. Same: nothing. Missing or another: close and `device_remove`. Then, if there is a file and no card, open and `device_add`. A swapped card is both, in that order. `OK` in all these cases. While our file is open its inode can't be reused, so the comparison is safe.
- **`read`, `write`, `flush`**: first the same comparison; if the file isn't at its path any more, `ERROR_NO_ANSWER`, as a card pulled out of the board would give. The module's `check` then finds out why.
  - `write` to a read-only card: `ERROR_NOT_SUPPORTED`, before anything else is checked.
  - Range: `count > sectors || sector > sectors - count` (no overflow) is `ERROR_BAD_REQUEST`. A count of 0 is `OK`.
  - `pread`/`pwrite` in a loop, for `EINTR` and partial results. Any other error, or the end of the file (someone cut it), is `ERROR_DISK_DAMAGED`, with a log line that has the sector and Linux's reason.
  - `flush`: `fdatasync`; `OK` on a read-only card.
- **`describe`**: 512, the sectors, `read_only`, maker `PC`, the file's name without folders (cut to fit), and the inode in hexadecimal as serial number. The device's name is `PC card <file name>`.
- `crash_disk_read` and `crash_disk_write` stay NULL.
- **Lock**: one `Lock` covers the card's state and is held during the reads and writes, but never during `device_add` or `device_remove`: the module may read inside `added_event`.
- **Old devices**: a call can still reach a device just removed, perhaps with another card already in. `driver_data` is a number that grows with each card, not a pointer; a call whose number isn't the present card's is `ERROR_GONE`.
- `device_add` without memory gives NULL: close the file and return `ERROR_NO_MEMORY`.

## Steps

1. `disk.c`, `pc.h`, and `&disk_driver.common` in `platform/pc/drivers.c`, after the screen.
2. `main.c`: `--card FILE`, in the usage text too. `read_options` returns only the folder today: make it fill a struct, unless 6.2b or 6.3b (which add options too) already did. `Makefile`: `make run CARD=<file>`, and the new test in `TESTS`, beside `test/pc/screen.c`.
3. The tests below; `make test` and `make test-threads`.
4. Documents, same commit:
   - `doc/internals/emulator.md`: the option, a section "SD card" (what it is, taking it out by moving the file, read-only, two emulators, when an image is refused), and the first paragraph, which says there are no other devices. How to create one: `truncate -s 64M card.img`, then `mkfs.fat -F 32 card.img` (try both first; `/usr/sbin` may not be in the PATH). Warn not to mount the image on the PC while the emulator uses it.
   - `modules/kernel/drivers.md`: the Code map.

## Tests

`test/pc/disk.c`, through `disk.h` with a module of the test's own, as `test/pc/screen.c`; files in a temporary folder:
- Describe: size, name, maker, not read-only, a serial number.
- Write and read back the first sector, the last, and many at once; the file holds the same bytes at the right place, and the sectors beside them didn't change.
- One sector past the end, a range that crosses the end, `sector` near 2^64: `ERROR_BAD_REQUEST`, and nothing written. Count 0: `OK`.
- A read inside `added_event` works.
- File renamed: a read gives `ERROR_NO_ANSWER`; `check` removes the device (`restarting` false); a second `check` does nothing; renamed back, `check` adds it with the same serial number.
- Another file moved over it: one `check` removes and adds, with another serial number.
- An old device after a swap, by calling the driver's struct directly with a copy of the `Device`: `ERROR_GONE`.
- A file of 1,000 bytes put in the slot: `check` is `OK`, the slot is empty, and two checks log one line.
- File cut to half while in use: a read beyond it is `ERROR_DISK_DAMAGED`; the first half still reads.
- `chmod 400`: read-only, a write is `ERROR_NOT_SUPPORTED`, read and flush work.
- `driver_restart`: removed with `restarting` true, back with the same identity and data.
- An image larger than 4 GB (sparse, 5 GB): the last sector is written and read.

`test/pc/emulator.sh`:
- `--card` with a good image: the log says it was added; Ctrl-C ends with status 0.
- A missing file: starts, with the error line. Without `--card`: starts, without it.
- Refused with status 1 and the reason: a folder, an empty file, 1,000 bytes, an image another emulator is using (which goes on running).
- After `kill -9` of the first, the image can be used again.

## Open

Nothing. Left for others: a default card (6.5), losing the writes that weren't flushed (6.7), the crash calls (with the task that saves the log).
