# The microSD card alone (2.3a)

**Goal:** the first use of the Nano's microSD slot: start a card, mount it, write and read a file correctly, and know the speed. A smoke test: report to Andre before 2.3b is built.

## Decisions

`DECISIONS.md`, "How the microSD card is tested (2.3)".

## What the board and IDF impose

- **Power:** LDO 4 -> transistor Q1 -> card (Nano schematic). GPIO 45 low, or not driven (10k to ground), is on; high is off. 10 uF sit on the card's side.
- **LDO 4** is acquired as in `power_blue_pins()` (`bringup/vga-wide-palette/main/main.c`), and `host.pwr_ctrl_handle` stays NULL. IDF's `sd_pwr_ctrl_new_on_chip_ldo()` asks for an adjustable channel, which `esp_ldo_acquire_channel()` refuses if the channel is in use (`esp_ldo_regulator.c:62-73`).
- **`slot_config.width` must be 4.** The default, 0, means the widest the slot allows, which is 8 on slot 0, and its D4-D7 are GPIO 45-48: the card's power switch and VGA B1 and B0 (`sdmmc_default_configs.h`, `sd_host_sdmmc.c:1286`).
- Slot 0; its default pins (43, 44, 39-42) are the Nano's.
- A buffer goes straight to the card's DMA, with no copy, only if its address and size are multiples of the cache line (`sd_host_check_buffer_alignment()`).
- exFAT is off in IDF's FatFs (`ffconf.h`, `FF_FS_EXFAT 0`).

## Steps

New firmware `bringup/sd`. Don't change the other test folders.

1. Project files as in `bringup/vga-sync`; requires `fatfs`, `sdmmc`, `esp_driver_sdmmc`, `esp_driver_gpio`, `esp_hw_support`, `esp_timer`.
2. **`card.c`, `card.h`**, which 2.3b will copy:
   - `card_mount(max_khz)` at `/sd`, with `esp_vfs_fat_sdmmc_mount()` and `format_if_mount_failed = false`. It returns whether it worked and says what failed. If a card answers but can't be mounted, the message says it must be FAT32, not exFAT.
   - `card_unmount()`.
   - `card_power_cycle()`, only when unmounted: GPIO 45 high for 500 ms, then low, then 100 ms of wait. While off, GPIO 39-44 are inputs without pull-ups: IDF turns pull-ups on for them, which would feed the card through its data lines.
3. **`file_test.c`, `file_test.h`**, also for 2.3b: a file of 16 MB, `/sd/twohtest.bin`, in blocks of 64 KB, with `open`, `write`, `read` and `close` (not `fopen`, whose own buffer adds a copy).
   - One block of xorshift noise; the first word of each block written is its number plus a seed that changes at each run, so a block in the wrong place or left from an older run shows.
   - The caller gives the buffer: internal RAM (`MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA`) or PSRAM, allocated aligned to 128 bytes.
   - Write (with `fsync` inside the timed part), read, and read-and-compare. The times leave the comparison out. The first wrong byte is reported with its offset and both values.
4. **`main.c`:** hold LDO 4, power cycle, then for 20 MHz and 40 MHz (`SDMMC_FREQ_DEFAULT`, `SDMMC_FREQ_HIGHSPEED`): mount; print the card (`sdmmc_card_print_info()`), its real clock (`real_freq_khz`), its bus width and the free space; write, read and compare with the internal buffer, then with the PSRAM one; delete the file; unmount; power cycle.
   - Stop with a clear message if less than 32 MB are free, or if `twohtest.bin` exists and is larger than 16 MB. Up to 16 MB, it is left from an interrupted run: replace it.
   - After a failure, still try to delete the file.
5. `RESULT: ok` if all the data is right at both clocks, on 4 lines. The speeds are printed, not judged.

## Tests

`make build`, `flash`, then `make log T=sd WAIT=180` (hold `TEST.lock` while a command runs):
1. With Andre's FAT32 card: `RESULT: ok`; note the model, size, clocks and the 8 speeds. At most 10 MB/s at 20 MHz and 20 at 40, by calculation.
2. With no card (ask Andre): a clear message and `RESULT: failed`, no crash and no long wait.
3. Ask Andre to look at the card on the PC: his files are there, and `twohtest.bin` is not.

## When done

- `.claude/design.md`, "Storage": the results, marked "measured", and the traps above that the OS's driver must know (width 4, LDO 4 held by us, GPIO 45). `pinout.md`: GPIO 45 low is on.
- If 40 MHz fails and 20 works: record it, tell Andre, and don't tune the input delay in this task.
- No `doc/` pages. Move 2.3a to `TASKS_DONE.md` and delete this plan, in the same commit. Then stop and report to Andre.
