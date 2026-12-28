#include "fs/card.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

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
    return (c->place->device || c->place->waiting) && c->place->number == c->number;
}

bool card_is_same(const DiskInfo *a, const DiskInfo *b)
{
    return a->sector_size == b->sector_size && a->sectors == b->sectors &&
           strncmp(a->maker, b->maker, sizeof a->maker) == 0 &&
           strncmp(a->name, b->name, sizeof a->name) == 0 &&
           strncmp(a->serial_number, b->serial_number, sizeof a->serial_number) == 0;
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

/* What the disk had not saved when its driver was restarted may be lost. With fs_lock held, after a
 * request that worked. */
static void follow_flushes(Card *c, const Request *r, unsigned restarts)
{
    if (r->what == WRITE && !c->unflushed) {
        c->unflushed = true;
        c->written_restarts = restarts;
    } else if (r->what == FLUSH && c->unflushed) {
        c->unflushed = false;
        if (c->written_restarts != restarts)
            c->sectors.lost = true;
    }
}

/* After no answer: is the card still there? If the driver can tell, a restart isn't needed to know
 * that it is out. */
static bool is_out(Card *c)
{
    const DiskDriver *driver = (const DiskDriver *)c->driver;

    if (driver->check && driver_begin(c->driver) == OK) {
        driver->check(); /* its error changes nothing: there was no answer already */
        driver_end(c->driver);
    }
    lock(&fs_lock);
    bool in = card_is_in(c);
    unlock(&fs_lock);
    return !in;
}

static Error ask(Card *c, const Request *r)
{
    Recovery recovery = recovery_begin(c->driver);
    bool checked = false;
    unsigned restarts;
    Error e;

    do {
        lock(&fs_lock);
        Device *d = card_is_in(c) ? c->place->device : NULL;
        restarts = c->place->restarts;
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
            if (e == OK)
                follow_flushes(c, r, restarts);
            unlock(&fs_lock);
        }
        if (e == ERROR_NO_ANSWER && !checked) {
            checked = true;
            if (is_out(c))
                return ERROR_GONE;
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

Error card_open(Card *c, CardPlace *place, char *problem, size_t size)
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
    lock(&fs_lock);
    if (card_is_in(c)) {
        place->info = info;
        place->known = true;
    }
    unlock(&fs_lock);
    c->sectors.count = info.sectors;
    c->sectors.read_only = info.read_only;
    return OK;
}
