# fs: `volume.h`, FatFs, and reading (7.1a)

First of five: 7.1a to 7.1e, in order. Goal: a FAT or exFAT image is found, mounted and read through `volume.h`. No module, no thread, no writing.

Decisions: `modules/kernel/fs.md` (all entries), DECISIONS "The FAT code is FatFs, our own copy", "Cards in FAT and in exFAT", "Only the first partition of a card that we can read", "On the SD card, FAT's "hidden" mark is a link...". Andre approved the signatures below: don't change one without asking.

FatFs facts here were read in ESP-IDF's R0.16 (`components/fatfs/src/ff.c`), not run.

## `kernel/volume.h`

```c
typedef enum { FILE_ORDINARY, FILE_FOLDER, FILE_LINK } FileType;
typedef struct {
    FileType type;
    uint64_t size;            /* bytes; 0 for a folder */
    int64_t changed;          /* microseconds since 1970, UTC */
    bool executable, read_only;
    uint64_t id;              /* equal: the same file. May change on a rename. 0 from folder_next */
} FileInfo;
#define FILE_NAME_SIZE 766    /* 255 characters in UTF-8, and the final zero */

enum { OPEN_READ = 0, OPEN_WRITE = 1, OPEN_CREATE = 2, OPEN_NEW = 4, OPEN_EMPTY = 8 };
/* CREATE: if missing. NEW: create, an error if it exists. EMPTY: cut to size 0.
 * The last three need WRITE, or ERROR_BAD_REQUEST. WRITE can read too. */

Error volume_open(Volume *, const char *path, unsigned how, File **);
Error file_read(File *, uint64_t position, void *to, size_t size, size_t *got); /* fewer: the end */
Error file_write(File *, uint64_t position, const void *from, size_t size, size_t *written);
Error file_append(File *, const void *from, size_t size, size_t *written);
Error file_set_size(File *, uint64_t size);
Error file_flush(File *);
Error file_info(File *, FileInfo *);
Error file_close(File *);     /* always closes; the error is of the last save */

Error volume_file_info(Volume *, const char *path, FileInfo *);
Error volume_change(Volume *, const char *path, const FileChanges *);
Error volume_create_folder(Volume *, const char *path);
Error volume_create_link(Volume *, const char *path, const char *target);
Error volume_read_link(Volume *, const char *path, char *target, size_t size);
Error volume_remove(Volume *, const char *path);
Error volume_rename(Volume *, const char *from, const char *to);

Error volume_open_folder(Volume *, const char *path, Folder **);
Error folder_next(Folder *, char name[FILE_NAME_SIZE], FileInfo *); /* "" at the end */
void  folder_close(Folder *);
Error volume_info(Volume *, VolumeInfo *);

typedef struct { char name[8], format[8]; uint64_t size, free; bool read_only; } VolumeInfo;
typedef struct {              /* only what has its set_ field true is changed */
    bool set_changed, set_executable, set_read_only;
    int64_t changed;          /* as in FileInfo */
    bool executable, read_only;
} FileChanges;
```

- `Volume` holds a pointer to a `VolumeFunctions` with all of these; `File` and `Folder` hold their `Volume`. Whoever implements one puts it first in a struct of its own. The calls are inline, as in `kernel/devices/disk.h`; a NULL function gives `ERROR_NOT_SUPPORTED`.
- Paths: UTF-8, `/` between names, none at the start; `""` is the volume's own folder. `.` and `..` are `ERROR_FILE_BAD_NAME`: the resolver removes them.
- Links: `volume_file_info`, `volume_read_link`, `volume_remove`, `volume_rename` and `volume_change` accept one as the last name. Everywhere else, and in the middle of any path, `ERROR_FILE_IS_LINK`.
- From threads only. fs will allow many at once. What is below fs may require one call at a time for each `Volume`, and one `File` for each file open for writing.
- New errors in `error.h` and `error.c`: `ERROR_FILE_` + `NOT_FOUND`, `EXISTS`, `IS_LINK`, `IS_FOLDER`, `NOT_FOLDER`, `NOT_EMPTY`, `BAD_NAME`, `READ_ONLY` (its mark, a read-only card, or opened only for reading), `OPEN`, `NO_SPACE`, `TOO_BIG`, `DAMAGED` (the file system contradicts itself).

## Below it

- **`kernel/fs/sectors.h`**: `Sectors`, what the FAT code reads: `count`, `read_only` and the functions `read`, `write`, `flush`, with the meaning of `disk.h`. The test gives one over a file; 7.1c one over a `Device`. Sectors of 512 bytes only.
- **`kernel/fs/partition.c`**: finds the first partition with FAT or exFAT. Sector 0 may be the file system itself, an MBR (also logical partitions) or a GPT (protective type 0xEE; header in sector 1, entries of the size it says). Decide by looking at the partition's first sector, not at its type byte. Everything read is untrusted: check that a partition is inside the card, limit the entries (128) and the chain of logical ones (32). Refuse a FAT whose size times the number of FATs overflows 32 bits (CVE-2026-6682: IDF's copy has that check, the original may not). Also give the number of other partitions, and one line saying why there is none.
- **`third_party/fatfs/`**: `ff.c`, `ff.h`, `diskio.h`, `ffunicode.c` and the license from `http://elm-chan.org/fsw/ff/arc/ff16.zip`, unchanged, plus the patches of its `patches.html`, if any (name them in the commit). A README with version, source and patches. Ours is only `ffconf.h`: `FF_FS_READONLY 0`, `FF_USE_CHMOD 1`, `FF_USE_LFN 3` (heap: threads' stacks are small), `FF_LFN_UNICODE 2`, `FF_CODE_PAGE 437`, `FF_FS_EXFAT 1`, `FF_LBA64 0`, `FF_VOLUMES 4`, `FF_MIN_SS` and `FF_MAX_SS 512`, `FF_FS_TINY 0`, `FF_FS_LOCK 0` (7.1d does that work), `FF_FS_REENTRANT 0` (our lock), `FF_FS_NORTC 0`, mkfs and label off. `ff_memalloc` and `ff_memfree` are `mem_alloc` and `mem_free`.
- **`kernel/fs/fat.c`, `fat.h`**: `Error fat_mount(Sectors *, Volume **)`, `Error fat_unmount(Volume *)`, FatFs's disk functions (which add the partition's first sector), and the read half of `volume.h`.
  - FatFs only learns "disk error": keep the real `Error` of the last failure in the volume and return that.
  - It has no positions of its own in our interface: `f_lseek` before each read. A position past the end reads 0 bytes.
  - Marks: hidden = perhaps a link (read the file to decide; only hidden files cost that), system = executable, read-only.
  - `id`: FAT, sector and offset of the folder entry (`dir_sect`, `dir_ptr` minus the window's start); exFAT, `obj.c_scl` and `obj.c_ofs`. By path, open the file for reading to get it. Check that both exFAT fields are set for an empty file too. Folders: their first cluster with the top bit on; `""` has cluster 0.
  - Dates: local time to UTC with the time zone, in minutes, 0 for now (`volume_set_clock` comes in 7.1c). A date of 0 gives 1980-01-01.
- FatFs isn't compiled with our `-Wall -Wextra -Werror`.
- Build: `Makefile` (`KERNEL`, `-I`) and `platform/nano/kernel.cmake` (its `GLOB` and include folders) get `kernel/fs/*.c` and `third_party/fatfs/*.c`.

## Tests

`test/kernel/volume.h` (or `.c`) holds the shared tests: functions that get any `Volume` with a known content, for `ramdisk` (7.2) and the PC folder (6.5) later. `test/pc/fat.c` calls them for each image. The images are made by the test in its temporary folder: `mkfs.fat -F 12`, `16`, `32` and `mkfs.exfat`, with `sfdisk` for MBR and GPT, all without root. There is no `mcopy` here and mounting needs root, so the test puts the files in by calling FatFs itself (`f_open`, `f_write`, `f_chmod`), through the same disk functions; `fsck` then checks that the image is right.

Cases: each format, with MBR, GPT and no table; the readable partition second; none readable (ext4, empty card, random bytes), a partition beyond the end of the card, a chain of logical ones in a circle; a file of 0, 1, 512, 513 and several clusters, read whole, in odd pieces and past the end; names with accents, 255 characters, other capitals, and by the short name; equal `id`s for those; folders inside folders, an empty one, one with 1,000 files; links, and hidden files that aren't links (with zeros, two lines, 1,024 bytes, empty); a link in the middle of a path; a read error in the middle.

## Documents

New `doc/internals/volume.md` (in the README's list): every call, as `drivers.md` does. `drivers.md` "error_text", if it lists errors. Code map in `modules/kernel/fs.md`. FatFs's credit where the project keeps those.
