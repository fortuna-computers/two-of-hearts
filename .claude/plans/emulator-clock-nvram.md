# The emulator's RTC and NVRAM (6.6a)

**Goal:** the drivers `rtc` and `nvram`, both always present, with their contents in the emulator's folder.

**Decisions:** `modules/kernel/drivers.md` "The emulator's other devices (6.6)". `rtc.h` and `nvram.h` don't change.

Read first: `doc/internals/drivers.md` "Writing a driver", "rtc.h", "nvram.h"; `platform/pc/disk.c` as an example.

## Saving a file: `platform/pc/folder.c`

```c
/* Replaces the file with this path whole: after true it survives a power cut, and before that
 * the old one or the new one is there, never a mix. False: errno says why. */
bool file_save(const char *path, const void *from, size_t size);
```

Write to `<folder of path>/.new`, `fsync`, `rename`, `fsync` of the folder. Remove `.new` after a failure. A leftover `.new` is overwritten. The callers hold their driver's lock; the RTC's file and the NVRAM's are in different folders, so the two never share a `.new`.

## `platform/pc/rtc.c`

In `pc.h`: `extern RtcDriver rtc_driver;` (device `PC clock`), `void rtc_init(void);` and, as a fault, `void rtc_lose_time(void);`.

- The file `rtc` in the folder is one line: the difference to the PC's clock in microseconds, a space, and `trusted` or `lost`. No file: 0 and trusted.
- `start` reads it. If it can't be read or understood: an error line in the log, and the clock has lost its time (it isn't rewritten until `rtc_set`).
- `read`: `CLOCK_REALTIME` plus the difference. `set`: new difference, trusted, saved. If saving fails: a log line with the reason, `ERROR_NO_ANSWER`, and the old difference stays.
- A clock that lost its time starts at 2000-01-01 00:00 UTC, not trusted, and goes on from there.
- Negative times (before 1970) are accepted. A difference that overflows is `ERROR_BAD_REQUEST` (`__builtin_sub_overflow`).

## `platform/pc/nvram.c`

In `pc.h`: `extern NvramDriver nvram_driver;` (device `PC NVRAM`) and `void nvram_init(void);`.

- Folder `nvram/` in the emulator's folder, created by `start` (mode 0700; it exists: fine). Can't be created: log line, `ERROR_NO_ANSWER`.
- The file's name is the value's name; every byte that isn't a letter, a digit, `_` or `-` becomes `%XX`. So no name can be a path or `.new`.
- Names of 1 to 15 bytes and values of 1 to 4,096; others `ERROR_BAD_REQUEST`, before anything else.
- `get`: `got` is the file's size. No file, or an empty one: `ERROR_NVRAM_NO_VALUE`. Larger than `size`: `ERROR_BAD_REQUEST`, nothing copied. 
- `set`: the total is the sum of (size + 32) over the files, without `.new` and without the value being replaced. Above `NVRAM_SIZE` (16 KB) with the new one: `ERROR_NVRAM_FULL`. `ENOSPC` and `EDQUOT` from Linux too. It is counted from the folder each time, since files may be deleted by hand.
- `remove`: `unlink`, then `fsync` of the folder.
- Other errors of Linux: log line with the name and the reason, `ERROR_NO_ANSWER`.

## Steps

1. `file_save`, `rtc.c`, `nvram.c`, `pc.h`; both in `platform/pc/drivers.c`, after the mouse; the two `_init` in `main.c` beside `input_init`. Existing tests that compare the whole log of the start may need the new lines (`test/pc/*.sh`).
2. The tests, in `TESTS` of the `Makefile`; `make test` and `make test-threads`.
3. Documents, same commit: `doc/internals/emulator.md` (first paragraph, the log example, "The folder", a section "Clock and NVRAM"); the Code map in `modules/kernel/drivers.md`; the open question "The emulator's NVRAM limit" stays.

## Tests

Each test runs with an empty home folder (`test/run.sh`); `driver_restart` stands for turning off and on.

`test/pc/rtc.c`:
- New: close to `CLOCK_REALTIME` (within 1 s), trusted.
- Set to 2001: reads that, and goes on; the same after `driver_restart`. The PC's clock didn't change.
- Set before 1970; `INT64_MAX` and `INT64_MIN` don't crash, and answer OK or `ERROR_BAD_REQUEST`.
- `rtc_lose_time`: not trusted, year 2000; still so after a restart; `rtc_set` makes it trusted.
- The file with junk: not trusted, one error line.
- The file deleted, then a restart: the PC's time.

`test/pc/nvram.c`:
- Set, get, replace with a shorter one, remove; get and remove of one that isn't there.
- Sizes 1 and 4,096; 0 and 4,097 are refused. Names of 1 and 15; empty and 16 are refused.
- `get` with a small buffer: `got` is the real size, the buffer is untouched.
- Names `a/b`, `..`, `.new`, `a%2Fb`, `é`, and `A` beside `a`: all different values, all files inside `nvram/`.
- Fill it: `ERROR_NVRAM_FULL`, the old values are whole, replacing one with the same size works, and after a remove there is room.
- All survive `driver_restart`. A leftover `.new` does no harm.
- A file deleted by hand: `ERROR_NVRAM_NO_VALUE`.
- The folder made read-only: `ERROR_NO_ANSWER` and the old value stays. (Skip if the test runs as root.)

## Open

The limit (OPEN_QUESTIONS).
