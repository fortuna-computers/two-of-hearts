/* For the tests of fs: cards in memory, empty FAT12s, and their driver. */
#ifndef TEST_MEMORY_CARDS_H
#define TEST_MEMORY_CARDS_H

#include "devices/disk.h"
#include "test.h"

typedef struct {
    uint8_t *data;
    uint32_t sectors, sector_size;
    bool read_only;
    atomic_bool slow; /* each read takes a while */
    atomic_bool slow_writes;
    Device *device;   /* NULL: not put in */
    bool inserted_at_start;
    int serial;
} Memory;

/* Faults, for the tests that want them. */
static atomic_int unanswered;     /* so many calls get no answer */
static atomic_uint bad_sector;    /* writing it fails, unless 0 */
static atomic_bool start_fails;
static void (*when_stopped)(void); /* or NULL. Called once, while the driver is stopped */

static Memory cards[6]; /* those that the test makes */
#define CARDS (sizeof cards / sizeof cards[0])

static Error describe(Device *d, DiskInfo *info)
{
    Memory *c = d->driver_data;

    *info = (DiskInfo){ .sector_size = c->sector_size, .sectors = c->sectors,
                        .read_only = c->read_only };
    strcpy(info->name, "a name");
    snprintf(info->serial_number, sizeof info->serial_number, "%d",
             (int)(c - cards) * 100 + c->serial);
    return OK;
}

static bool is_inside(const Memory *c, uint64_t sector, uint32_t count)
{
    return sector < c->sectors && count <= c->sectors - sector;
}

static bool has_answer(void)
{
    int left = atomic_load(&unanswered);

    if (left > 0)
        atomic_store(&unanswered, left - 1);
    return left == 0;
}

static Error read_memory(Device *d, uint64_t sector, uint32_t count, void *to)
{
    Memory *c = d->driver_data;

    if (atomic_load(&c->slow))
        thread_sleep(20);
    if (!has_answer())
        return ERROR_NO_ANSWER;
    if (!is_inside(c, sector, count))
        return ERROR_BAD_REQUEST;
    memcpy(to, c->data + sector * 512, count * 512);
    return OK;
}

static Error write_memory(Device *d, uint64_t sector, uint32_t count, const void *from)
{
    Memory *c = d->driver_data;

    unsigned bad = atomic_load(&bad_sector);

    if (atomic_load(&c->slow_writes))
        thread_sleep(1);
    if (!has_answer())
        return ERROR_NO_ANSWER;
    if (bad && bad >= sector && bad < sector + count)
        return ERROR_DISK_DAMAGED;
    if (c->read_only)
        return ERROR_NOT_SUPPORTED;
    if (!is_inside(c, sector, count))
        return ERROR_BAD_REQUEST;
    memcpy(c->data + sector * 512, from, count * 512);
    return OK;
}

static Error flush(Device *d)
{
    (void)d;
    return OK;
}

static Error start(void);
static void stop(void)
{
    if (when_stopped)
        when_stopped();
    when_stopped = NULL;
}

static DiskDriver driver = {
    .common = { .part = { .name = "cards" }, .type = "disk", .start = start, .stop = stop },
    .describe = describe,
    .read = read_memory,
    .write = write_memory,
    .flush = flush,
};

static inline void put_in(Memory *c)
{
    c->device = device_add(&driver.common, "a card", c);
    CHECK(c->device != NULL);
}

static inline void take_out(Memory *c)
{
    Device *d = c->device;

    c->device = NULL;
    device_remove(d);
}

/* Those that are in when it stops come back. */
static Error start(void)
{
    if (atomic_load(&start_fails))
        return ERROR_NO_ANSWER;
    for (size_t i = 0; i < CARDS; i++)
        if (cards[i].device || cards[i].inserted_at_start)
            put_in(&cards[i]);
    return OK;
}

static inline void put16(uint8_t *to, unsigned value)
{
    to[0] = (uint8_t)value;
    to[1] = (uint8_t)(value >> 8);
}

/* An empty FAT12, without partitions. */
static inline void format(Memory *c, unsigned cluster_sectors)
{
    unsigned table = (c->sectors / cluster_sectors * 3 / 2 + 511) / 512 + 1;
    uint8_t *boot = c->data;

    memset(c->data, 0, c->sectors * 512);
    memcpy(boot, "\xeb\x3c\x90MSDOS5.0", 11);
    put16(boot + 11, 512);
    boot[13] = (uint8_t)cluster_sectors;
    put16(boot + 14, 1);          /* sectors before the table */
    boot[16] = 1;                 /* tables */
    put16(boot + 17, 512);        /* entries of the main folder */
    put16(boot + 19, c->sectors);
    boot[21] = 0xf8;
    put16(boot + 22, table);
    boot[38] = 0x29;
    memcpy(boot + 43, "NO NAME    FAT12   ", 19);
    put16(boot + 510, 0xaa55);
    memcpy(boot + 512, "\xf8\xff\xff", 3);
}

static inline void make_card(Memory *c, uint32_t sectors, unsigned cluster_sectors)
{
    c->data = mem_alloc(sectors * 512);
    CHECK(c->data != NULL);
    c->sectors = sectors;
    c->sector_size = 512;
    format(c, cluster_sectors);
}

static Driver *const drivers[] = { &driver.common, NULL };

#endif
