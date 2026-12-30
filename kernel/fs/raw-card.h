/* The card itself, in /dev/sd: its bytes and its details, both only to read.
 * Full description: doc/internals/fs.md */
#ifndef FS_RAW_CARD_H
#define FS_RAW_CARD_H

#include "fs/card.h"
#include "resolver/resource.h"

/* The free space of the files on the card, in bytes; free NULL only asks whether there is one. Takes the
 * card's lock. ERROR_NOT_FOUND: it isn't mounted. */
typedef Error FreeSpaceCall(void *instance, uint64_t *free);

/* Where the card is. lock and place must stay. */
typedef struct {
    Lock *lock;       /* the card's, held during each call to its driver */
    CardPlace *place;
    unsigned number;  /* of the card that the resolver knows, as in CardPlace: another one is ERROR_GONE */
    FreeSpaceCall *free_space;
    void *instance;   /* for free_space */
} RawPlace;

/* The three resources of a place. */
typedef struct RawCard RawCard;

/* Does the work of an OpenCall. *raw is NULL before the first call for a place, which makes it; it stays for
 * ever. The number may only change while nothing of it is open. */
Error raw_card_open(RawCard **raw, const RawPlace *place, const char *inside, unsigned how,
                    Resource **resource);

#endif
