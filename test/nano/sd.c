/* The driver sd with the card that is in the slot: reading, the crash calls, and reading while c6
 * restarts, since both use the SDMMC controller. It writes only to sectors before the first
 * partition, which no file system uses, and puts back what was there. */
#include "c6.h"
#include "sd.h"

#include <stdlib.h>

#include "build/tests.h"
#include "log.h"
#include "nano.h"
#include "soc/sdmmc_struct.h"
#include "test.h"

#define SECTOR ((size_t)512)
#define COUNT 128 /* sectors of one large read: 64 KB */
#define C6_ROUNDS 1 /* each takes seconds, and the test has 30 */
#define SD_ROUNDS 3
#define READY_US (10 * 1000 * 1000)

static Driver *const list[] = { &sd_driver.common, &c6_driver, NULL };

static Device *_Atomic card;

static void added(Device *d)
{
    atomic_store(&card, d);
}

static void removed(Device *d, bool restarting)
{
    (void)d, (void)restarting;
    atomic_store(&card, NULL);
}

static DiskEvents events = { .common = { "disk", added, removed } };

static uint8_t *expected, *found; /* COUNT sectors, and one byte more */

static Error read_card(uint64_t sector, uint32_t count, void *to)
{
    Device *d = atomic_load(&card);
    Error e = d ? device_begin(d) : ERROR_GONE;

    if (e == OK) {
        e = disk_read(d, sector, count, to);
        device_end(d);
    }
    return e;
}

static Error write_card(uint64_t sector, uint32_t count, const void *from)
{
    Device *d = atomic_load(&card);
    Error e = d ? device_begin(d) : ERROR_GONE;

    if (e == OK) {
        e = disk_write(d, sector, count, from);
        device_end(d);
    }
    return e;
}

static bool reads_the_same(void)
{
    memset(found, 0, COUNT * SECTOR);
    return read_card(0, COUNT, found) == OK && memcmp(found, expected, COUNT * SECTOR) == 0;
}

static void test_read(const DiskInfo *info)
{
    uint64_t start_us = time_now_us();
    CHECK(read_card(0, COUNT, expected) == OK);
    log_info("test", "64 KB read in %u us", (unsigned)(time_now_us() - start_us));
    CHECK(expected[510] == 0x55 && expected[511] == 0xaa); /* a formatted card */

    /* One sector, and into memory that the controller can't use as it is. */
    CHECK(read_card(0, 1, found) == OK && memcmp(found, expected, SECTOR) == 0);
    memset(found, 0, COUNT * SECTOR + 1);
    CHECK(read_card(0, COUNT, found + 1) == OK && memcmp(found + 1, expected, COUNT * SECTOR) == 0);

    CHECK(read_card(info->sectors - 1, 1, found) == OK);
    CHECK(read_card(info->sectors, 1, found) == ERROR_BAD_REQUEST);
    CHECK(read_card(info->sectors - 1, 2, found) == ERROR_BAD_REQUEST);
}

/* The first of 8 sectors that nothing uses, or 0 if there is no such place. A card that our format
 * made has its partition at sector 63. */
static uint64_t unused_sectors(const uint8_t *boot_record)
{
    const uint8_t *entry = boot_record + 446; /* of the first partition */
    uint32_t start = 0;
    bool has_partitions = (entry[0] == 0 || entry[0] == 0x80) && entry[4] != 0 && entry[4] != 0xee;

    memcpy(&start, entry + 8, sizeof start);
    return has_partitions && start >= 63 ? start - 8 : 0;
}

typedef Error Write(uint64_t sector, uint32_t count, const void *from);
typedef Error Read(uint64_t sector, uint32_t count, void *to);

static void write_and_read_back(uint64_t sector, Write *write, Read *read, uint8_t first)
{
    static uint8_t before[8 * 512], pattern[8 * 512], after[8 * 512];

    CHECK(read(sector, 8, before) == OK);
    for (size_t i = 0; i < sizeof pattern; i++)
        pattern[i] = (uint8_t)(first + i + i / SECTOR);
    CHECK(write(sector, 8, pattern) == OK);
    CHECK(read(sector, 8, after) == OK && memcmp(after, pattern, sizeof after) == 0);
    CHECK(write(sector, 1, before) == OK);
    CHECK(write(sector + 1, 7, before + SECTOR) == OK);
    CHECK(read(sector, 8, after) == OK && memcmp(after, before, sizeof after) == 0);
}

static void check_crash_describe(const DiskInfo *normal)
{
    DiskInfo crash = { 0 };

    CHECK(sd_driver.crash_disk_describe(&crash) == OK);
    CHECK(crash.sector_size == normal->sector_size && crash.sectors == normal->sectors);
    CHECK(crash.read_only == normal->read_only);
    CHECK(strcmp(crash.maker, normal->maker) == 0 && strcmp(crash.name, normal->name) == 0);
    CHECK(strcmp(crash.serial_number, normal->serial_number) == 0);
}

/* The crash calls reset the controller and leave its interrupts off, as is right after a crash.
 * Here the computer goes on, so they are put back, and the driver is restarted. */
static void test_crash_calls(const DiskInfo *info, uint64_t unused)
{
    uint32_t ctrl = SDMMC.ctrl.val, intmask = SDMMC.intmask.val, idinten = SDMMC.idinten.val,
             bmod = SDMMC.bmod.val;

    memset(found, 0, COUNT * SECTOR);
    uint64_t start_us = time_now_us();
    CHECK(sd_driver.crash_disk_read(0, 1, found) == OK);
    log_info("test", "the first crash read, which starts the card, took %u ms",
             (unsigned)((time_now_us() - start_us) / 1000));
    CHECK(memcmp(found, expected, SECTOR) == 0);
    CHECK(sd_driver.crash_disk_read(0, COUNT, found + 1) == OK &&
          memcmp(found + 1, expected, COUNT * SECTOR) == 0);
    if (unused)
        write_and_read_back(unused, sd_driver.crash_disk_write, sd_driver.crash_disk_read, 77);

    check_crash_describe(info);
    check_crash_describe(info);
    memset(found, 0, COUNT * SECTOR);
    CHECK(sd_driver.crash_disk_read(0, COUNT, found) == OK &&
          memcmp(found, expected, COUNT * SECTOR) == 0);

    SDMMC.bmod.val = bmod;
    SDMMC.idinten.val = idinten;
    SDMMC.intmask.val = intmask;
    SDMMC.ctrl.val = ctrl;
}

static atomic_bool restarting;

static void restart_c6(void *unused)
{
    (void)unused;
    for (int i = 0; i < C6_ROUNDS; i++) {
        CHECK(driver_restart(&c6_driver) == OK);
        WAIT_SOON(c6_ready());
        CHECK(c6_ready());
    }
    atomic_store(&restarting, false);
}

static void test_beside_c6(void)
{
    uint64_t start_us = time_now_us();
    while (!c6_ready() && time_now_us() - start_us < READY_US)
        thread_sleep(5);
    CHECK(c6_ready());

    unsigned reads = 0, wrong = 0;
    atomic_store(&restarting, true);
    CHECK(thread_create("restarts", restart_c6, NULL, 8192, PRIORITY_NORMAL) != NULL);
    while (atomic_load(&restarting)) {
        reads++;
        if (!reads_the_same())
            wrong++;
    }
    log_info("test", "%u reads of 64 KB while c6 restarted %d time(s), %u wrong", reads, C6_ROUNDS,
             wrong);
    CHECK(reads > 0 && wrong == 0);

    /* A restart of sd opens its slot again, with the C6 on the other. */
    for (int i = 0; i < SD_ROUNDS; i++) {
        CHECK(driver_restart(&sd_driver.common) == OK);
        CHECK(reads_the_same());
    }
    CHECK(driver_restart(&c6_driver) == OK);
    WAIT_SOON(c6_ready());
    CHECK(c6_ready());
    CHECK(reads_the_same());
}

void kernel_main(void)
{
    expected = mem_alloc(COUNT * SECTOR);
    found = mem_alloc(COUNT * SECTOR + 1);
    CHECK(expected && found);
    events_register(&events.common);
    drivers_start(list);

    Device *d = atomic_load(&card);
    CHECK(d != NULL);
    if (!d) {
        log_error("test", "this test needs a card in the slot");
        test_end();
    }
    DiskInfo info = { 0 };
    CHECK(device_begin(d) == OK && disk_describe(d, &info) == OK);
    CHECK(disk_flush(d) == OK);
    device_end(d);
    log_info("test", "%s %s, %llu sectors, serial %s", info.maker, info.name,
             (unsigned long long)info.sectors, info.serial_number);

    CHECK(driver_begin(&sd_driver.common) == OK && sd_driver.check() == OK);
    driver_end(&sd_driver.common);
    CHECK(atomic_load(&card) == d);

    test_read(&info);
    uint64_t unused = unused_sectors(expected);
    if (unused)
        write_and_read_back(unused, write_card, read_card, 1);
    else
        log_info("test", "nothing written: no unused place on this card");

    test_beside_c6();
    test_crash_calls(&info, unused);
    CHECK(driver_restart(&sd_driver.common) == OK);
    CHECK(reads_the_same());

    drivers_stop();
    CHECK(sd_driver.crash_disk_describe(&info) == ERROR_GONE);
    test_end();
}
