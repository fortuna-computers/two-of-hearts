/* Disks: numbered sectors, with no idea of files.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_DISK_H
#define DEVICES_DISK_H

#include "driver.h"

typedef struct {
    uint32_t sector_size; /* bytes, normally 512 */
    uint64_t sectors;
    bool read_only;
    char maker[16], name[32], serial_number[32]; /* tell one card from another */
} DiskInfo;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*describe)(Device *, DiskInfo *);
    Error (*read)(Device *, uint64_t sector, uint32_t count, void *to);
    Error (*write)(Device *, uint64_t sector, uint32_t count, const void *from);
    Error (*flush)(Device *);

    /* Optional. Asks now whether there is a card. If that changed, the driver calls device_add
     * or device_remove before returning. OK with an empty slot too. NULL: the hardware tells
     * by itself, as USB does. It has no Device, since an empty slot has none. */
    Error (*check)(void);

    /* Optional, the three together or none. After a kernel crash: without interrupts, locks,
     * memory allocation or log.
     *
     * describe starts the disk again from zero and says what is in the slot now, which may be
     * another card than before. ERROR_GONE: no card, or the driver isn't running.
     * ERROR_NO_ANSWER: the card doesn't answer, or there is none and the driver can't tell.
     * ERROR_NOT_SUPPORTED: a card of an unknown kind.
     *
     * read and write are as disk_read and disk_write, and start the disk if nothing did yet.
     * write returns when the disk has saved the data, so there is no flush. */
    Error (*crash_disk_describe)(DiskInfo *info);
    Error (*crash_disk_read)(uint64_t sector, uint32_t count, void *to);
    Error (*crash_disk_write)(uint64_t sector, uint32_t count, const void *from);
} DiskDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common; /* a card was added or removed; no events of its own */
} DiskEvents;

/* ---- Calls: from the module to the driver, one at a time per disk ----
 * ERROR_DISK_DAMAGED: the disk answers, but can't read or write that sector. */

/* Gets the disk's size and identity. */
static inline Error disk_describe(Device *d, DiskInfo *info)
{
    return DEVICE_CALL(DiskDriver, d, describe, (d, info));
}

/* Reads `count` sectors, starting at `sector`. Returns when they are in `to`, which can be
 * any memory. ERROR_BAD_REQUEST beyond the end. After an error, `to` may be half filled. */
static inline Error disk_read(Device *d, uint64_t sector, uint32_t count, void *to)
{
    return DEVICE_CALL(DiskDriver, d, read, (d, sector, count, to));
}

/* Writes `count` sectors, starting at `sector`. The disk may still be saving them when this
 * returns: see disk_flush. ERROR_NOT_SUPPORTED if it is read-only. After an error, any of
 * these sectors may have the old or the new data. */
static inline Error disk_write(Device *d, uint64_t sector, uint32_t count, const void *from)
{
    return DEVICE_CALL(DiskDriver, d, write, (d, sector, count, from));
}

/* Returns when everything written so far would survive a power cut. */
static inline Error disk_flush(Device *d)
{
    return DEVICE_CALL(DiskDriver, d, flush, (d));
}

#endif
