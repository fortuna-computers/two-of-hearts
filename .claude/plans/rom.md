# `rom`: the script, the module and the emulator (7.3a)

After 7.1b, which has all of `volume.h` and its shared tests. Goal: the files of the folder `rom/` are read through a `Volume`, on the PC. Nobody uses it until the resolver (7.4). The Nano is 7.3b (`rom-nano.md`).

Decisions: `modules/kernel/rom.md` (all entries); `modules/kernel/fs.md` (the calls). How every call behaves: `doc/internals/volume.md`.

## Interfaces

In `kernel/platform.h` (approved by Andre), which includes `error.h` from now on:

```c
/* Copies bytes of the image of /rom. ERROR_GONE: there is none. ERROR_BAD_REQUEST: past its end.
 * ERROR_NO_ANSWER: reading failed. From threads only, many at once. */
Error platform_rom_read(size_t offset, void *to, size_t size);
```

`kernel/rom.h`:

```c
/* Reads the image's table and registers the part "rom". Before drivers_start. Without a good
 * image the part has failed, and the calls of its volume give ERROR_GONE. */
void rom_init(void);

/* Always the same one: /rom is never unmounted. */
Volume *rom_volume(void);
```

## The image

Numbers are little-endian, as both processors are. In this order: the header, the entries, the names, the contents.

Header, 64 bytes:

| Offset | Field | |
|---|---|---|
| 0 | `magic` | the bytes `2ROM` |
| 4 | `format` | 1 |
| 8 | `image_size` | bytes of all of it |
| 12 | `count` | entries, at least 1 |
| 16 | `names_size` | bytes of the names |
| 20 | `contents_crc` | CRC-32 (as Python's `zlib.crc32`) from the end of the names to the end |
| 24 | `version` | 36 bytes, text ended by zeros: the `VERSION` of the build, cut if longer |
| 60 | `table_crc` | CRC-32 of the first 60 bytes, then the entries, then the names |

Each entry, 24 bytes:

| Offset | Field | |
|---|---|---|
| 0 | `changed` | `int64_t`, microseconds since 1970, UTC |
| 8 | `name` | where its name starts, counted from the first name; names end with a zero |
| 12 | `start` | file, link: where its content starts in the image. Folder: number of its first child |
| 16 | `size` | bytes; folder: how many children |
| 20 | `type` | one byte: 0 file, 1 folder, 2 link |
| 21 | `executable` | one byte, 0 or 1 |
| 22 | | zeros |

Entry 0 is `/rom` itself, with an empty name. The children of a folder are together, sorted by the bytes of their names, so a name is found by halving. A link's content is its target, without a zero. Contents start at multiples of 4.

## Steps

1. **`scripts/make-rom.py --version TEXT [--max-size BYTES] FOLDER IMAGE`**, with Python's standard library only.
   - Links aren't followed; the executable mark is the owner's permission in Linux. Names starting with a dot are skipped.
   - Refuses, naming the file: anything that isn't a file, folder or link; a name that isn't UTF-8 or has over 255 characters; a target of more than 1,023 bytes; an image over `--max-size`, giving both sizes.
   - Writes to a temporary file and renames it, since an emulator may be reading the old one. If nothing would change, it leaves the file alone.
   - `make-rom.py --list IMAGE` checks both CRCs and prints the files, for debugging.
2. **`platform/pc/rom.c`**: `rom_image_open(const char *file)`, declared in `pc.h` and called by `main.c`; `platform_rom_read` with `pread`, repeated when it gives fewer bytes. Without `--rom FILE`, the file is `rom.img` in the folder of the running program (`/proc/self/exe`); if it is missing, `ERROR_GONE`. A file named with `--rom` that can't be opened ends the emulator with an error, as `--card` does. Keep the descriptor open: the image must stay the same while it runs.
3. **`kernel/rom.c`**:
   - `rom_init` reads the header, then the entries and names into one `mem_alloc`, kept for good. Check, before allocating, that the sizes fit in `image_size` and that the table is under 1 MB. After the CRC matches, trust the table.
   - What failed goes to the log and to `part_set_failed`: no image, blank (the first 4 bytes all 0x00 or all 0xFF), not an image, another format, damaged. On the Nano the first two say "run make nano-flash".
   - Log one line: files, bytes, version. If the version isn't `VERSION` (`version.h`), a warning with both.
   - Reading calls: from the table, and `platform_rom_read` for contents. A failed read: its error, and `part_count_error`. `id` is the entry's number plus 1. `file_info` and the others give `read_only` true.
   - Changing calls, and opening with `OPEN_WRITE`: `ERROR_FILE_READ_ONLY`. None may be NULL, which would give `ERROR_NOT_SUPPORTED`. `file_flush` and closing give `OK`.
   - `volume_info`: name "rom", format "ROM", size `image_size`, free 0, read-only.
   - No lock: nothing changes after `rom_init`, and an open file or folder is used by one caller.
   - The part: values `files` (with folders and links), `size` and `version`, all read-only; action `verify`, which reads the contents in pieces of 4 KB and compares `contents_crc`. Its answer: "12 files, all good", or an error and "damaged".
   - CRC-32 is a small function in the same file, until something else needs it.
4. **`kernel/main.c`**: `rom_init` beside `fs_init` and `ramdisk_init`, if these exist by then.
5. **`rom/readme.txt`**: two or three lines saying what `/rom` is.
6. **`Makefile`**: `$(BUILD)/rom.img`, part of `all`, runs the script every time (it only writes on a change), with `VERSION`; `ROM=<file>` for `make run`. `version.h` is now needed by `kernel/rom.o` too. The tests' image: `$(BUILD)/test/kernel/rom.img`, which is beside the programs of `test/kernel`, so they find it alone.

## Tests

- **`test/make-rom.sh FOLDER`** makes the tree of the tests' image, with fixed dates (`touch -h -d`), so that the image is always the same: files of 0, 1, 4095, 4096, 4097 and 300,000 bytes; `A.txt` and `a.txt`; accents, a name of 255 characters; folders inside folders, an empty one, one with 1,000 files; names where sorting is easy to get wrong (`a`, `a-b`, `a/b`, `ab`); an executable; links to a file, to a folder and to nothing; a file starting with a dot. Nothing of it is committed but the script.
- **`test/kernel/rom.c`**, on the PC (and the Nano, in 7.3b; mark it `skip` in `test/nano/tests.txt` until then): the shared reading tests of `test/kernel/volume.*`; the content, marks and dates above; the dotted file is missing; `A.txt` isn't `a.txt`, and `A.TXT` isn't there; each changing call gives `ERROR_FILE_READ_ONLY` and changes nothing; reads past the end, in odd pieces, from 4 threads at once; a link in the middle of a path; a list gives each name exactly once; `verify`.
- **`test/pc/rom.sh`**, with the emulator, as `emulator.sh`: `--rom` with each bad image: a missing file (the emulator doesn't start), empty, shorter than its header, cut in the middle, all 0xFF, text, another format number, one changed byte in the table (starts, logs why). One changed byte in a content: starts well, and `do rom verify` finds it (typing in kshell: as the existing scripts do, or call the action in a small test program). Another version: the warning. `make-rom.py`: each refusal, and an unchanged image keeps its date.
- The existing tests that list the parts may now show `rom`: adapt them.
- `make test`, `make test-threads`.

## Documents

New `doc/internals/rom.md`, in the README's list: the image's format, the script, adding a file, what each failure says. `doc/internals/platform.md` (`platform_rom_read`), `emulator.md` ("Options", `make run`), `volume.md` where volumes differ. A Code map in `modules/kernel/rom.md`.
