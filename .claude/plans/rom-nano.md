# `rom` on the Nano (7.3b)

After 7.3a. Goal: the flash is divided into partitions, `make nano-flash` writes the image of `/rom`, and the kernel reads it there. It needs the board connected, but nobody's hands on it.

Decisions: `modules/kernel/rom.md`, above all "The kernel stays under 2 MB" and "The flash is read by a call, never mapped into memory for good".

IDF facts here were read in 6.1.1, not run.

## Steps

1. **`platform/nano/partitions.csv`**, for the OS and the tests:

   | Name | Type | Subtype | Offset | Size |
   |---|---|---|---|---|
   | `nvs` | data | nvs | 0x10000 | 0x10000 (64 KB) |
   | `kernel` | app | factory | 0x20000 | 0x200000 (2 MB) |
   | `rom` | data | 0x40 | 0x220000 | 0xDE0000 (13.9 MB) |

   No `phy_init`: the P4 has no radio. Nothing uses `nvs` until 5.4. In `platform/nano/sdkconfig.defaults`: `CONFIG_PARTITION_TABLE_CUSTOM=y` and `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="../../platform/nano/partitions.csv"`, a path from the project's folder that is right for both projects (`platform/nano`, `test/nano`). The bring-up firmwares keep IDF's table.
2. **The kernel's limit**: IDF's build already fails when the program doesn't fit its partition. Check it once, with a partition made too small, and don't commit that. Say in `doc/internals/nano.md` that the limit is Andre's.
3. **`platform/nano/rom.c`**: finds the partition once, in `nano_init` (`esp_partition_find_first` maps flash for a moment, so not later), and logs an error if it is missing. `platform_rom_read` checks the end and calls `esp_partition_read`: never `esp_partition_mmap`. `esp_partition` goes in `NANO_REQUIRES`.
4. **Building and flashing the image**, in `platform/nano/kernel.cmake`, as `components/spiffs/project_include.cmake` of IDF does: a target that always runs `scripts/make-rom.py`, with `--max-size` from `partition_table_get_partition_info(size "--partition-name rom" "size")`, then `esp_partition_register_target(rom <image> FLASH_IN_PROJECT ALWAYS_PLAINTEXT DEPENDS <target>)`. That also puts it in `flash_args`, which `scripts/nano.py` uses. The OS packs `rom/`; the tests, what `test/make-rom.sh` makes. The version comes from the Makefile, as `version.h` does.
5. **`scripts/nano.py` flashes the tests only when the program is another** (`open_board`), so a change in only the image would be missed. `make-rom.py --header FILE` also writes `#define ROM_TABLE_CRC 0x...`; `test/kernel/rom.c` compares it with the image's (give the PC's build the same header). Then a new image makes a new program.

## Tests

- `test/kernel/rom.c` in `test/nano/tests.txt`, without `skip`.
- It also logs, on the Nano, the time to read 300,000 bytes in calls of 4 KB, of 64 KB, and all at once, and how long `rom_init` takes. Put the numbers in `modules/kernel/rom.md`. Below 2 MB/s, tell Andre: starting a large program would be felt. A faster way is to map only during one long read (with `ESP_PARTITION_MMAP_BLOCKS_WRITE`).
- By hand: `make nano-flash`, then `make nano-log`: the line of `rom`, with the same version as the kernel. Then with the partition erased (`parttool.py erase_partition`): the system starts and says "run make nano-flash". Flash it again at the end.
- `make nano-test`, all of it: the kernel is now at another address.

## Documents

`doc/internals/nano.md`: the partitions, the image, the kernel's limit. `rom.md`: the Nano's side. The Code map. In `OPEN_QUESTIONS.md`, "The emulator's NVRAM limit" stays until 5.4.
