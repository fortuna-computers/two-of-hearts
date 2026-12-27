/* What the FAT code reads and writes: numbered sectors of 512 bytes. */
#ifndef FS_SECTORS_H
#define FS_SECTORS_H

#include <stdbool.h>
#include <stdint.h>

#include "error.h"

#define SECTOR_SIZE 512

/* The functions mean the same as disk_read, disk_write and disk_flush of devices/disk.h. Whoever
 * implements one puts it first in a struct of its own. */
typedef struct Sectors Sectors;
struct Sectors {
    uint64_t count;
    bool read_only;
    bool lost; /* some of what was written may not be there, and nobody knows what */
    Error (*read)(Sectors *, uint64_t sector, uint32_t count, void *to);
    Error (*write)(Sectors *, uint64_t sector, uint32_t count, const void *from);
    Error (*flush)(Sectors *);
};

#endif
