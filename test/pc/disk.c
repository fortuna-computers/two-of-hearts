/* The emulator's SD card, through disk.h. The test plays with files in a temporary folder, as
 * someone does who takes cards out and puts others in. */
#include "devices/disk.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"
#include "test.h"

#define SECTOR 512
#define SECTORS 200 /* of the usual card */

/* Only this test's thread and the thread "drivers" use these, never at the same time: the test
 * waits for each start, stop and check. */
static Device *current;
static int added, removed;
static bool was_restarting;
static Error first_read; /* the one inside added_event */

static char folder[] = "/tmp/two-of-hearts-disk-XXXXXX";
static char card[64], other[64], away[64];

static void added_event(Device *d)
{
    uint8_t sector[SECTOR];

    current = d;
    added++;
    first_read = disk_read(d, 0, 1, sector);
}

static void removed_event(Device *d, bool restarting)
{
    CHECK(d == current);
    current = NULL;
    removed++;
    was_restarting = restarting;
}

static DiskEvents events = { .common = { "disk", added_event, removed_event } };

static Error check_slot(void)
{
    Error e = driver_begin(&disk_driver.common);

    if (e == OK) {
        e = disk_driver.check();
        driver_end(&disk_driver.common);
    }
    return e;
}

/* What the test expects of a check: how many cards leave and come. */
static bool check_changes(int leave, int come)
{
    int added_before = added, removed_before = removed;

    return check_slot() == OK && removed - removed_before == leave && added - added_before == come;
}

/* A new file of this size, all zeros, without using space on the PC's disk. */
static void create(const char *path, off_t size)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);

    CHECK(fd >= 0 && ftruncate(fd, size) == 0);
    close(fd);
}

static void fill(uint8_t *data, size_t size, unsigned seed)
{
    for (size_t i = 0; i < size; i++)
        data[i] = (uint8_t)(i * 7 + i / SECTOR + seed);
}

static bool file_has(const char *path, off_t position, const void *data, size_t size)
{
    uint8_t *found = malloc(size);
    int fd = open(path, O_RDONLY);
    bool same = pread(fd, found, size, position) == (ssize_t)size &&
                memcmp(found, data, size) == 0;

    close(fd);
    free(found);
    return same;
}

static int count_in_log(const char *text)
{
    static char log[64 * 1024 + 1];
    int count = 0;

    log[log_read(log, sizeof log - 1)] = '\0';
    for (const char *at = log; (at = strstr(at, text)); at++)
        count++;
    return count;
}

static void test_describe(void)
{
    DiskInfo info;
    struct stat s;
    char serial[32];

    CHECK(added == 1 && first_read == OK);
    CHECK(strcmp(current->name, "PC card card.img") == 0);
    CHECK(disk_describe(current, &info) == OK);
    CHECK(info.sector_size == SECTOR && info.sectors == SECTORS && !info.read_only);
    CHECK(strcmp(info.maker, "PC") == 0 && strcmp(info.name, "card.img") == 0);
    CHECK(stat(card, &s) == 0);
    snprintf(serial, sizeof serial, "%llx", (unsigned long long)s.st_ino);
    CHECK(strcmp(info.serial_number, serial) == 0);
}

static void test_read_and_write(void)
{
    static uint8_t expected[SECTORS * SECTOR], data[100 * SECTOR];

    fill(data, SECTOR, 1);
    memcpy(expected, data, SECTOR);
    CHECK(disk_write(current, 0, 1, data) == OK);
    fill(data, SECTOR, 2);
    memcpy(expected + (SECTORS - 1) * SECTOR, data, SECTOR);
    CHECK(disk_write(current, SECTORS - 1, 1, data) == OK);
    fill(data, sizeof data, 3);
    memcpy(expected + 50 * SECTOR, data, sizeof data);
    CHECK(disk_write(current, 50, 100, data) == OK);
    CHECK(disk_flush(current) == OK);
    CHECK(file_has(card, 0, expected, sizeof expected));

    memset(data, 0, sizeof data);
    CHECK(disk_read(current, 0, 1, data) == OK && memcmp(data, expected, SECTOR) == 0);
    CHECK(disk_read(current, SECTORS - 1, 1, data) == OK &&
          memcmp(data, expected + (SECTORS - 1) * SECTOR, SECTOR) == 0);
    CHECK(disk_read(current, 50, 100, data) == OK &&
          memcmp(data, expected + 50 * SECTOR, sizeof data) == 0);

    /* Beyond the end: nothing changes, not even the sectors that exist. */
    fill(data, sizeof data, 4);
    CHECK(disk_write(current, SECTORS, 1, data) == ERROR_BAD_REQUEST);
    CHECK(disk_write(current, SECTORS - 1, 2, data) == ERROR_BAD_REQUEST);
    CHECK(disk_write(current, UINT64_MAX, 2, data) == ERROR_BAD_REQUEST);
    CHECK(disk_write(current, UINT64_MAX / SECTOR + 1, 1, data) == ERROR_BAD_REQUEST);
    CHECK(disk_write(current, 0, SECTORS + 1, data) == ERROR_BAD_REQUEST);
    CHECK(disk_read(current, SECTORS, 1, data) == ERROR_BAD_REQUEST);
    CHECK(disk_read(current, SECTORS - 1, 2, data) == ERROR_BAD_REQUEST);
    CHECK(disk_read(current, UINT64_MAX, 2, data) == ERROR_BAD_REQUEST);
    CHECK(disk_write(current, 0, 0, data) == OK && disk_read(current, 0, 0, data) == OK);
    CHECK(file_has(card, 0, expected, sizeof expected));
    struct stat s;
    CHECK(stat(card, &s) == 0 && s.st_size == sizeof expected);
}

static bool values_are(uint64_t sectors, bool read_only)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(&disk_driver.common.part, "sectors", &value));
    CHECK(part_value_read(&value, &data) == OK);
    if (data.unsigned_number != sectors)
        return false;
    CHECK(part_value_find(&disk_driver.common.part, "read_only", &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.boolean == read_only;
}

static void test_out_and_in(void)
{
    DiskInfo before, after;
    uint8_t data[SECTOR];

    CHECK(check_changes(0, 0) && values_are(SECTORS, false));
    CHECK(disk_describe(current, &before) == OK);
    CHECK(rename(card, away) == 0);
    CHECK(disk_read(current, 0, 1, data) == ERROR_NO_ANSWER);
    CHECK(disk_write(current, 0, 1, data) == ERROR_NO_ANSWER);
    CHECK(disk_flush(current) == ERROR_NO_ANSWER);
    CHECK(check_changes(1, 0) && !was_restarting && !current && values_are(0, false));
    CHECK(check_changes(0, 0));
    CHECK(driver_restart(&disk_driver.common) == OK && !current);
    CHECK(rename(away, card) == 0);
    CHECK(check_changes(0, 1) && first_read == OK && values_are(SECTORS, false));
    CHECK(disk_describe(current, &after) == OK);
    CHECK(strcmp(before.serial_number, after.serial_number) == 0);
}

static void test_swap(void)
{
    DiskInfo before, after;
    uint8_t data[SECTOR];
    Device old = *current;

    CHECK(disk_describe(current, &before) == OK);
    create(other, 10 * SECTOR);
    CHECK(rename(other, card) == 0);
    CHECK(check_changes(1, 1) && !was_restarting && first_read == OK);
    CHECK(disk_describe(current, &after) == OK && after.sectors == 10);
    CHECK(strcmp(before.serial_number, after.serial_number) != 0);

    /* A call that began before the swap must not reach the new card. */
    memset(data, 1, sizeof data);
    CHECK(disk_driver.describe(&old, &before) == ERROR_GONE);
    CHECK(disk_driver.read(&old, 0, 1, data) == ERROR_GONE);
    CHECK(disk_driver.write(&old, 0, 1, data) == ERROR_GONE);
    CHECK(disk_driver.flush(&old) == ERROR_GONE);
    memset(data, 0, sizeof data);
    CHECK(file_has(card, 0, data, sizeof data));
}

static void test_not_a_card(void)
{
    create(other, 1000);
    CHECK(rename(other, card) == 0);
    CHECK(check_changes(1, 0) && !current);
    CHECK(check_changes(0, 0));
    CHECK(count_in_log("not a multiple of 512 bytes") == 1);

    CHECK(truncate(card, 0) == 0);
    CHECK(check_changes(0, 0) && check_changes(0, 0));
    CHECK(count_in_log("the file is empty") == 1);

    /* Opening it must not wait for someone to write. */
    CHECK(unlink(card) == 0 && mkfifo(card, 0600) == 0);
    CHECK(check_changes(0, 0) && check_changes(0, 0));
    CHECK(count_in_log("not an ordinary file") == 1);
    CHECK(unlink(card) == 0);
}

static void test_cut_file(void)
{
    static uint8_t data[SECTORS * SECTOR];

    create(card, SECTORS * SECTOR);
    CHECK(check_changes(0, 1));
    CHECK(truncate(card, SECTORS / 2 * SECTOR) == 0);
    CHECK(disk_read(current, SECTORS / 2, 1, data) == ERROR_DISK_DAMAGED);
    CHECK(count_in_log("cannot read sector 100: the file was cut") == 1);
    CHECK(disk_read(current, 0, SECTORS, data) == ERROR_DISK_DAMAGED);
    CHECK(disk_read(current, 0, SECTORS / 2, data) == OK);
    CHECK(check_changes(0, 0));
}

static void test_read_only(void)
{
    DiskInfo info;
    uint8_t data[SECTOR];

    create(other, SECTORS * SECTOR);
    CHECK(chmod(other, 0400) == 0 && rename(other, card) == 0);
    CHECK(check_changes(1, 1));
    CHECK(disk_describe(current, &info) == OK && info.read_only && values_are(SECTORS, true));
    CHECK(disk_write(current, 0, 1, data) == ERROR_NOT_SUPPORTED);
    CHECK(disk_write(current, SECTORS, 1, data) == ERROR_NOT_SUPPORTED);
    CHECK(disk_read(current, 0, 1, data) == OK && disk_flush(current) == OK);
}

static void test_restart(void)
{
    DiskInfo before, after;
    uint8_t data[SECTOR], found[SECTOR];
    int added_before = added, removed_before = removed;

    create(other, SECTORS * SECTOR);
    CHECK(rename(other, card) == 0 && check_changes(1, 1));
    added_before = added;
    removed_before = removed;
    CHECK(disk_describe(current, &before) == OK);
    fill(data, sizeof data, 5);
    CHECK(disk_write(current, 3, 1, data) == OK);
    CHECK(driver_restart(&disk_driver.common) == OK);
    CHECK(removed == removed_before + 1 && was_restarting && added == added_before + 1);
    CHECK(disk_describe(current, &after) == OK);
    CHECK(before.sectors == after.sectors && !after.read_only &&
          strcmp(before.name, after.name) == 0 && strcmp(before.maker, after.maker) == 0 &&
          strcmp(before.serial_number, after.serial_number) == 0);
    CHECK(disk_read(current, 3, 1, found) == OK && memcmp(data, found, SECTOR) == 0);
}

static void test_large(void)
{
    const uint64_t size = 5ull << 30, last = size / SECTOR - 1;
    DiskInfo info;
    uint8_t data[SECTOR], found[SECTOR];

    create(other, (off_t)size);
    CHECK(rename(other, card) == 0 && check_changes(1, 1));
    CHECK(disk_describe(current, &info) == OK && info.sectors == last + 1);
    fill(data, sizeof data, 6);
    CHECK(disk_write(current, last, 1, data) == OK);
    CHECK(disk_read(current, last, 1, found) == OK && memcmp(data, found, SECTOR) == 0);
    CHECK(file_has(card, (off_t)(last * SECTOR), data, SECTOR));
    CHECK(disk_write(current, last + 1, 1, data) == ERROR_BAD_REQUEST);
}

/* Called as they are, without a crash. */
static void test_crash_calls(void)
{
    static uint8_t data[20 * SECTOR], found[20 * SECTOR];
    DiskInfo info, crash;
    struct stat s;

    create(other, SECTORS * SECTOR);
    CHECK(rename(other, card) == 0 && check_changes(1, 1));
    CHECK(disk_describe(current, &info) == OK);
    CHECK(disk_driver.crash_disk_describe(&crash) == OK);
    CHECK(crash.sector_size == info.sector_size && crash.sectors == info.sectors &&
          crash.read_only == info.read_only && strcmp(crash.maker, info.maker) == 0 &&
          strcmp(crash.name, info.name) == 0 &&
          strcmp(crash.serial_number, info.serial_number) == 0);
    CHECK(disk_driver.crash_disk_describe(&crash) == OK);

    fill(data, sizeof data, 7);
    CHECK(disk_driver.crash_disk_write(30, 20, data) == OK);
    CHECK(disk_read(current, 30, 20, found) == OK && memcmp(data, found, sizeof data) == 0);
    fill(data, sizeof data, 8);
    CHECK(disk_write(current, 60, 20, data) == OK);
    CHECK(disk_driver.crash_disk_read(60, 20, found) == OK &&
          memcmp(data, found, sizeof data) == 0);

    CHECK(disk_driver.crash_disk_read(SECTORS - 1, 2, found) == ERROR_BAD_REQUEST);
    CHECK(disk_driver.crash_disk_write(SECTORS, 1, data) == ERROR_BAD_REQUEST);
    CHECK(disk_driver.crash_disk_write(UINT64_MAX, 2, data) == ERROR_BAD_REQUEST);
    CHECK(stat(card, &s) == 0 && s.st_size == SECTORS * SECTOR);

    /* A cut file: the errors aren't logged. */
    int logged = count_in_log("cannot read sector");
    CHECK(truncate(card, 10 * SECTOR) == 0);
    CHECK(disk_driver.crash_disk_read(10, 1, found) == ERROR_DISK_DAMAGED);
    CHECK(count_in_log("cannot read sector") == logged);

    /* Another card in its place: read and write refuse until describe. */
    create(other, 10 * SECTOR);
    CHECK(rename(other, card) == 0);
    CHECK(disk_driver.crash_disk_read(0, 1, found) == ERROR_NO_ANSWER);
    CHECK(disk_driver.crash_disk_write(0, 1, data) == ERROR_NO_ANSWER);
    CHECK(disk_driver.crash_disk_describe(&crash) == OK && crash.sectors == 10);
    CHECK(strcmp(crash.serial_number, info.serial_number) != 0);
    CHECK(disk_driver.crash_disk_write(9, 1, data) == OK && file_has(card, 9 * SECTOR, data, SECTOR));

    CHECK(chmod(card, 0400) == 0);
    CHECK(disk_driver.crash_disk_describe(&crash) == OK && crash.read_only);
    CHECK(disk_driver.crash_disk_write(0, 1, data) == ERROR_NOT_SUPPORTED);
    CHECK(disk_driver.crash_disk_read(0, 1, found) == OK);

    CHECK(unlink(card) == 0);
    CHECK(disk_driver.crash_disk_describe(&crash) == ERROR_GONE);
    CHECK(disk_driver.crash_disk_read(0, 1, found) == ERROR_GONE);
    CHECK(disk_driver.crash_disk_write(0, 1, data) == ERROR_GONE);

    /* The first call may be a read. */
    create(card, SECTORS * SECTOR);
    CHECK(disk_driver.crash_disk_read(0, 1, found) == OK);

    /* Without a slot, as with --no-card: the driver runs, and there is no card. */
    disk_init(NULL);
    CHECK(disk_driver.crash_disk_describe(&crash) == ERROR_GONE);
    CHECK(disk_driver.crash_disk_read(0, 1, found) == ERROR_GONE);
    CHECK(disk_driver.crash_disk_write(0, 1, data) == ERROR_GONE);
}

/* The slot has a card, but nothing drives it. */
static void test_crash_calls_stopped(void)
{
    uint8_t data[SECTOR] = { 0 };
    DiskInfo info;

    CHECK(disk_driver.crash_disk_describe(&info) == ERROR_GONE);
    CHECK(disk_driver.crash_disk_read(0, 1, data) == ERROR_GONE);
    CHECK(disk_driver.crash_disk_write(0, 1, data) == ERROR_GONE);
}

void kernel_main(void)
{
    CHECK(mkdtemp(folder) != NULL);
    snprintf(card, sizeof card, "%s/card.img", folder);
    snprintf(other, sizeof other, "%s/other.img", folder);
    snprintf(away, sizeof away, "%s/away.img", folder);
    create(card, SECTORS * SECTOR);

    events_register(&events.common);
    disk_init(card);
    drivers_start(platform_drivers);
    test_describe();
    test_read_and_write();
    test_out_and_in();
    test_swap();
    test_not_a_card();
    test_cut_file();
    test_read_only();
    test_restart();
    test_large();
    test_crash_calls();
    drivers_stop();
    CHECK(!current && !was_restarting);
    test_crash_calls_stopped();

    unlink(card);
    CHECK(rmdir(folder) == 0);
    test_end();
}
