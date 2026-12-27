/* Finds the part of a card that has files. */
#ifndef FS_PARTITION_H
#define FS_PARTITION_H

#include "fs/sectors.h"

typedef struct {
    uint64_t first, count; /* sectors */
    unsigned others;       /* partitions besides this one, which are ignored */
    char problem[80];      /* after an error: why there is none, in one line */
} Partition;

/* The first partition with FAT or exFAT, or the whole card if it has no partitions.
 * ERROR_NOT_SUPPORTED: there is none. Other errors are of reading. */
Error partition_find(Sectors *sectors, Partition *found);

#endif
