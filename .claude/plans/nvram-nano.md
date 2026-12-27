# The Nano's NVRAM (5.4c)

Goal: the driver `nvram` on the Nano, over IDF's library NVS, in the flash partition `nvs` (64 KB, already in `partitions.csv`). After 3.7a2.

Decisions: `modules/kernel/drivers.md` "The Nano's I2C bus, RTC and NVRAM (5.4)". The interface: `kernel/devices/nvram.h`, `doc/internals/drivers.md` "nvram.h".

## Facts, read in IDF 6.1.1 (nothing tried)

- Component `nvs_flash` (add to `NANO_REQUIRES`); it brings mbedtls into the build. No encryption (`CONFIG_NVS_ENCRYPTION` off).
- A blob is written whole under another version before the old one is erased (`nvs_storage.cpp`, `writeItem`), so a power cut leaves one of the two. It also means that replacing a value needs room for both.
- Writing the same value again writes nothing (`cmpMultiPageBlob`).
- Pages of garbage, such as what the old flash layout left at that address, count as free and are erased when needed (`nvs_pagemanager.cpp`, `load`). So the first start works on any board.
- `nvs_flash_init_partition` refuses with `ESP_ERR_NVS_NEW_VERSION_FOUND` or `ESP_ERR_NVS_NO_FREE_PAGES`. IDF's examples then erase everything; we don't.
- With the code in PSRAM and nothing of the flash mapped, a write leaves the cache on (`spi_flash_os_func_app.c`, `spi1_start`). So the picture should not shift, and our threads' stacks in PSRAM are allowed. Never map flash (`platform/nano/rom.c`).

## The code: `platform/nano/nvram.c`

- `NvramDriver nvram_driver`: name `nvram`, uses nothing, one device, "flash NVRAM". Last in `drivers.c`.
- All values are blobs, in one namespace, `kernel`. The handle stays open while the driver runs. One `Lock` around each call, start, stop and the action.
- `get`: `nvs_get_blob` with NULL for the size, then the value. Larger than `size`: `got` is set, nothing copied, `ERROR_BAD_REQUEST`.
- `set`: `nvs_set_blob`, then `nvs_commit`. `remove`: `nvs_erase_key`, then `nvs_commit`.
- Sizes of names and values are checked first, as in `platform/pc/nvram.c`: NVS has other limits.
- Errors: `ESP_ERR_NVS_NOT_FOUND` is `ERROR_NVRAM_NO_VALUE`; `ESP_ERR_NVS_NOT_ENOUGH_SPACE` is `ERROR_NVRAM_FULL`; `ESP_ERR_NO_MEM` is `ERROR_NO_MEMORY`; the rest is logged with IDF's name for it and the value's name, and is `ERROR_NO_ANSWER`.
- **An unreadable NVRAM.** `start` logs `cannot be used: <IDF's error>; "do nvram erase" empties it`, changes nothing in the flash, and answers `OK` without a device. Why not an error: a driver that failed runs no action but `restart` (`kernel/part-actions.c:151`), so `erase` couldn't repair it. Requests find no device, as with an empty card slot. A missing partition is an error of `start`.
- The action `erase`: removes the device if there is one, closes NVS, `nvs_flash_erase_partition`, opens it again and adds the device. `device_remove` and `device_add` are called without the lock held (`drivers.md` "Writing a driver"). Help: "forgets all values".
- `stop`: close the handle, `nvs_flash_deinit_partition`.

The emulator's NVRAM doesn't change.

## Tests

`test/nano/nvram.c` (`nvram`, `fresh`). The board's NVRAM is the real one, so the test uses only names that begin with `test-`, removes them at its beginning and its end, and never runs `erase`:
- From `test/pc/nvram.c`: `test_values`, `test_sizes` and `test_small_buffer`, with these names, and names with odd bytes. If most of it is equal, move the common part to a file that both include; don't copy it.
- Values are still there after a `driver_restart`.
- Full: values of 1000 bytes until `ERROR_NVRAM_FULL`, which must come after at least 40 and at most 64. The earlier ones are intact; one removed makes room for another. Then all are removed.
- 200 changes of one value of 1000 bytes, which makes NVS free its pages. Log the slowest `set`.

`nvram:set` and `nvram:kept` (`fresh`): a value survives the reset line.

By hand, once, with the result in the commit:
- `do nvram erase` in the daily build, then a value set and read.
- An unreadable one: a page whose header has a version older than NVS's and a right checksum, written over the partition with `esptool` (IDF's `nvs_page.hpp` has the header). The start says so and nothing changes in the flash; `erase` repairs it.
- The size of the kernel before and after: it must stay under 2 MB (`modules/kernel/rom.md`).

A power cut in the middle of a write isn't tested: it relies on NVS.

## Documents

- `doc/internals/nano.md`: a section "NVRAM": where it is, about how much fits, unreadable, `erase`. The row `nvs` in "The flash".
- `doc/internals/drivers.md` "nvram_set": replacing a value may need room for both.
- `modules/kernel/drivers.md`: the Code map.

Size: about 300 lines, tests included.
