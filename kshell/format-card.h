/* Writes an empty FAT32 or exFAT on a card. Knows only sectors: it finds no card, asks nothing and
 * shows nothing. Full description: doc/internals/format.md */
#ifndef FORMAT_CARD_H
#define FORMAT_CARD_H

#include <stddef.h>
#include <stdint.h>

#include "fs/sectors.h"

typedef enum {
    FORMAT_BY_SIZE, /* FAT32 up to 32 GB, exFAT above */
    FORMAT_FAT32,
    FORMAT_EXFAT,
} CardFormat;

/* What FORMAT_BY_SIZE is for a card with this many sectors. */
CardFormat format_for_size(uint64_t sectors);

/* Erases the card. work: memory for it to use, at least 512 bytes; with more, fewer and larger
 * writes. One call at a time. Works after a kernel crash too, if the functions of card do.
 * The card wasn't touched after these:
 *   ERROR_FILE_READ_ONLY
 *   ERROR_NOT_SUPPORTED: too small for the format, or 2^32 sectors or more
 *   ERROR_BAD_REQUEST: too little work
 * Any other error is of the card's functions, as it came: the card is then without a format, or as
 * it was if the first write failed. If only the last flush failed, the new format may be there. */
Error format_card(Sectors *card, CardFormat format, uint32_t serial_number, void *work,
                  size_t work_size);

#endif
