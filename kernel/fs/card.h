/* A card as Sectors, over the driver of its disk. */
#ifndef FS_CARD_H
#define FS_CARD_H

#include "devices/disk.h"
#include "fs/sectors.h"
#include "platform.h"

/* Where a card can be. The events of the driver change it. */
typedef struct {
    Device *device;   /* NULL: no card, or its driver is being restarted */
    Driver *driver;   /* of the card */
    DiskInfo info;    /* of the card, if `known`: to recognize it after a restart */
    bool known;
    bool waiting;     /* for the card to come back after a restart */
    unsigned number;  /* another one for each card */
    unsigned restarts; /* of the driver, with this card in */
    unsigned calls;   /* to its driver, in progress */
    uint64_t used_us; /* when the last call ended */
} CardPlace;

/* Covers every CardPlace, and the rest that fs shares with the driver's events and with who looks at
 * its values. Never held during a call to a driver. */
extern Lock fs_lock;

/* One card. After it is taken out it only gives ERROR_GONE, even if it comes back. */
typedef struct {
    Sectors sectors;
    CardPlace *place;
    unsigned number;
    Driver *driver;
    bool unflushed;           /* something was written since the last flush */
    unsigned written_restarts; /* the place's `restarts` when that began */
} Card;

/* The card that is there now. After ERROR_NOT_SUPPORTED, problem says why. */
Error card_open(Card *card, CardPlace *place, char *problem, size_t size);

/* With fs_lock held. Also while its driver is being restarted. */
bool card_is_in(const Card *card);

/* The same card, by what its driver says of it? */
bool card_is_same(const DiskInfo *a, const DiskInfo *b);

#endif
