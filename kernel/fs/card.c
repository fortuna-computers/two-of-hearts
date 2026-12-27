#include "fs/card.h"

#include <inttypes.h>
#include <stdio.h>

#include "devices/disk.h"

/* What to ask of the driver. */
typedef struct {
    enum { DESCRIBE, READ, WRITE, FLUSH } what;
    uint64_t sector;
    uint32_t count;
    void *to;
    const void *from;
    DiskInfo *info;
} Request;

bool card_is_in(const Card *c)
{
    return c->place->device && c->place->number == c->number;
}

static Error ask_once(Device *d, const Request *r)
{
    switch (r->what) {
    case DESCRIBE: return disk_describe(d, r->info);
    case READ: return disk_read(d, r->sector, r->count, r->to);
    case WRITE: return disk_write(d, r->sector, r->count, r->from);
    case FLUSH: return disk_flush(d);
    }
    return ERROR_BAD_REQUEST;
}

static Error ask(Card *c, const Request *r)
{
    Recovery recovery = recovery_begin(c->driver);
    Error e;

    do {
        lock(&fs_lock);
        Device *d = card_is_in(c) ? c->place->device : NULL;
        e = d ? device_begin(d) : ERROR_GONE;
        if (e == OK)
            c->place->calls++;
        unlock(&fs_lock);
        if (e == OK) {
            e = ask_once(d, r);
            device_end(d);
            lock(&fs_lock);
            c->place->calls--;
            c->place->used_us = time_now_us();
            unlock(&fs_lock);
        }
    } while (driver_retry(&recovery, e));
    return e;
}

static Error read_sectors(Sectors *s, uint64_t sector, uint32_t count, void *to)
{
    return ask((Card *)s, &(Request){ .what = READ, .sector = sector, .count = count, .to = to });
}

static Error write_sectors(Sectors *s, uint64_t sector, uint32_t count, const void *from)
{
    return ask((Card *)s, &(Request){ .what = WRITE, .sector = sector, .count = count, .from = from });
}

static Error flush(Sectors *s)
{
    return ask((Card *)s, &(Request){ .what = FLUSH });
}

Error card_open(Card *c, Place *place, char *problem, size_t size)
{
    DiskInfo info;
    Error e;

    *c = (Card){ .sectors = { .read = read_sectors, .write = write_sectors, .flush = flush },
                 .place = place };
    lock(&fs_lock);
    if (place->device) {
        c->number = place->number;
        c->driver = place->device->driver;
    }
    unlock(&fs_lock);
    if (!c->driver)
        return ERROR_GONE;
    e = ask(c, &(Request){ .what = DESCRIBE, .info = &info });
    if (e != OK)
        return e;
    if (info.sector_size != SECTOR_SIZE) {
        snprintf(problem, size, "its sectors have %" PRIu32 " bytes, not %d", info.sector_size,
                 SECTOR_SIZE);
        return ERROR_NOT_SUPPORTED;
    }
    c->sectors.count = info.sectors;
    c->sectors.read_only = info.read_only;
    return OK;
}
