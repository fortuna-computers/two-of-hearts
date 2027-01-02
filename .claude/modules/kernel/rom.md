# rom

The read-only files of `/rom`. It gives the resolver's callbacks (`resolver.md`). Its place among the modules: DECISIONS "The file systems' small choices". What it does: `doc/internals/rom.md`.

## Code map

| File | What it has |
|---|---|
| `kernel/rom.h`, `kernel/rom.c` | All of the module: the image's table, paths, the functions of its resources, its values and `verify` |
| `scripts/make-rom.py` | Packs a folder into an image, and the files of `--add`; `--list` checks one |
| `platform/pc/rom.c` | `platform_rom_read` and `--rom`, over a file |
| `platform/nano/rom.c`, `partitions.csv` | `platform_rom_read` over the flash partition `rom`; how the flash is divided |
| `platform/nano/kernel.cmake` | `nano_add_rom`: makes the image in the Nano's builds, and flashes it |
| `rom/` | The files of `/rom` |
| `test/make-rom.sh` | Makes the files of the tests' image |
| `test/kernel/rom.c` | The shared reading tests (`test/kernel/file-tests.h`), names, dates, read-only, threads, `verify` |
| `test/pc/rom.sh` | The script's refusals, and the emulator with bad images |

## Decisions

- **2026-12-26, `/rom` is an image in a flash partition of its own (7.3).** (Andre.) The build packs the files into one image, and `make nano-flash` writes it beside the kernel. Why: the kernel is copied whole to PSRAM at start (DECISIONS "The code is stored in flash and runs from PSRAM"), so files inside it would take RAM all the time. Rejected: the files inside the kernel, as constants.
- **2026-12-26, The kernel stays under 2 MB (7.3).** (Andre; Claude's pick was 4.) Its partition has 2 MB, so the build fails above that. Then tell Andre: don't enlarge the partition. It had 260 KB on that day. The NVRAM gets 64 KB, and `/rom` the rest, 13.9 MB.
- **2026-12-26, The image has our own format (7.3).** (Andre.) A header, a table and the files, each in one piece, written by a script on the PC. Why: little code in the kernel, with capitals, links and executables. Rejected: a FAT image (`rom` would depend on fs's FAT code, and have FAT's names); Linux's `romfs` (no dates) and SquashFS (a large reader, and a new tool).
- **2026-12-26, The emulator reads the same kind of image (7.3).** (Andre.) Why: the code of `rom` is the same on both, so its faults show on the PC. The cost: a changed file needs `make` and a restart of the emulator. Rejected: a folder on the PC, a second implementation.
- **2026-12-26, The flash is read by a call, never mapped into memory for good (7.3).** (Andre; replaces, minutes later, a function that gave the image's address.) `platform_rom_read` copies bytes. Why: while a part of the flash is mapped without a limit in time, ESP-IDF turns off the cache and stops both cores at each write to the flash, so saving a setting could shift the picture (read in IDF 6.1.1, `spi_flash_os_func_app.c` `spi1_start` and `spi_flash_mmap.h` `SPI_FLASH_MMAP_FLAG_BLOCKS_WRITE`; not measured). The cost: programs and fonts are copied to memory before use.
- **2026-12-26, Small choices of `rom` (7.3).** (Andre, Claude's picks.)
  - The files come from the folder `rom/` of the repository, with the tree of `/rom`. Programs will be added by the build, directly in `/rom`.
  - No compression. The header has a format number, so it can come later.
    - 2027-01-02: Claude proposed compressing the files, and that `make` shows how full the kernel's partition and `/rom` are. Andre: not for now. Measured that day: the image of 820 KB takes about 530 with `gzip -9`, and the tools of sbase 309 in place of 558.
  - Names as in `/tmp`: capitals matter, up to 255 characters. PC files that start with a dot are left out.
  - The executable mark, links and dates are those of the PC's files.
  - Without a good image the system starts anyway, and `rom` is a failed part. Why: kshell can then say what is wrong.
  - At start only the table's checksum is tested; the action `verify` reads all. Why: a faster start.
  - A kernel and an image of different versions only give a warning. Refusing can come with the SDK, when the kernel calls get a version.
  - The board's tests have the same partitions, and an image of their own.
- **2026-12-27, Choices made while building it (7.3.1).** (Claude's.)
  - A name that isn't valid UTF-8 is not found, while in `/tmp` it is a bad name. Why: nothing can be created in `/rom`, so checking it would only add code.
  - A call that would change something is "read-only" whatever its path, also one that doesn't exist.
  - The start also reads the image's last byte. Why: an image that was cut is noticed there, not when a file is read.
  - The message about a missing or blank image is the same on both platforms, with "(on the Nano: run make nano-flash)". Why: common code doesn't ask where it runs.
  - The warning about another version is an ordinary line that starts with "warning:". Why: the log has only two kinds of line, and this isn't an error.
- **2026-12-27, Choices made while building the Nano's side (7.3.2).** (Claude's.)
  - `make-rom.py` takes the version from `version.h` (`--version-from`). Why: given to CMake, each new version would configure the build again.
  - The tests' program has the checksum of its image. Why: the PC tool flashes only when the program is another, so a change in only the image would be missed.
  - "Past the end" is the partition's end on the Nano. Why: the platform doesn't know the image's format.
- **2026-12-27, Reading by a call is fast enough (7.3.2).** Measured on the Nano, without video, through `file_read`, three times each: 300,000 bytes take 40 ms in calls of 4 KB (7.5 MB/s), 36.5 of 64 KB and 36.3 all at once (8.3 MB/s); `rom_init` takes 13.9 ms with the tests' 1,036 files. The plan's limit for telling Andre was 2 MB/s, so mapping during a long read wasn't tried.
