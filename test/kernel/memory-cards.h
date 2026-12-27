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
    Device *device;   /* NULL: not put in */
    bool inserted_at_start;
} Memory;

static Memory cards[6]; /* those that the test makes */
#define CARDS (sizeof cards / sizeof cards[0])

static Error describe(Device *d, DiskInfo *info)
{
    Memory *c = d->driver_data;

    *info = (DiskInfo){ .sector_size = c->sector_size, .sectors = c->sectors,
                        .read_only = c->read_only };
    return OK;
}

static bool is_inside(const Memory *c, uint64_t sector, uint32_t count)
{
    return sector < c->sectors && count <= c->sectors - sector;
}

static Error read_memory(Device *d, uint64_t sector, uint32_t count, void *to)
{
    Memory *c = d->driver_data;

    if (atomic_load(&c->slow))
        thread_sleep(20);
    if (!is_inside(c, sector, count))
        return ERROR_BAD_REQUEST;
    memcpy(to, c->data + sector * 512, count * 512);
    return OK;
}

static Error write_memory(Device *d, uint64_t sector, uint32_t count, const void *from)
{
    Memory *c = d->driver_data;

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
static void stop(void) {}

static DiskDriver driver = {
    .common = { .part = { .name = "cards" }, .type = DEVICE_DISK, .start = start, .stop = stop },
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
