/* FAT12, FAT16, FAT32 and exFAT, through FatFs. */
#ifndef FS_FAT_H
#define FS_FAT_H

#include "fs/sectors.h"
#include "volume.h"

/* Mounts the partition of partition_find. At most 4 at once. sectors must stay until fat_unmount.
 * ERROR_NOT_SUPPORTED: no such partition; partition_find says why.
 * The calls of the volume come one at a time, and so do these two for all volumes.
 * A file that is open must not be opened again if either is for writing, nor removed, renamed,
 * replaced or changed by its path: nothing here checks it, and the card would be damaged. */
Error fat_mount(Sectors *sectors, Volume **volume);

/* Frees the volume. ERROR_FILE_OPEN, and nothing done, if a file or folder is open. */
Error fat_unmount(Volume *volume);

#endif
