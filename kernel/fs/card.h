/* A card as Sectors, over the driver of its disk. */
#ifndef FS_CARD_H
#define FS_CARD_H

#include "driver.h"
#include "fs/sectors.h"
#include "platform.h"

/* Where a card can be. The events of the driver change it. */
typedef struct {
    Device *device;   /* NULL: no card */
    unsigned number;  /* another one for each card */
    unsigned calls;   /* to its driver, in progress */
    uint64_t used_us; /* when the last call ended */
} Place;

/* Covers every Place, and the rest that fs shares with the driver's events and with who looks at
 * its values. Never held during a call to a driver. */
extern Lock fs_lock;

/* One card. After it is taken out it only gives ERROR_GONE, even if it comes back. */
typedef struct {
    Sectors sectors;
    Place *place;
    unsigned number;
    Driver *driver;
} Card;

/* The card that is there now. After ERROR_NOT_SUPPORTED, problem says why. */
Error card_open(Card *card, Place *place, char *problem, size_t size);

/* With fs_lock held. */
bool card_is_in(const Card *card);

#endif
