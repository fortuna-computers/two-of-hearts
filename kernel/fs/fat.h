/* FAT12, FAT16, FAT32 and exFAT, through FatFs. */
#ifndef FS_FAT_H
#define FS_FAT_H

#include "fs/sectors.h"
#include "volume.h"

/* Mounts the partition of partition_find. At most 4 at once. sectors must stay until fat_unmount.
 * ERROR_NOT_SUPPORTED: no such partition; partition_find says why.
 * The calls of the volume come one at a time, and so do these two for all volumes.
 * A file that is open must not be opened again if either is for writing, nor removed, renamed or
 * replaced: nothing here checks it, and the card would be damaged. It may be changed by its path
 * after file_flush, but file_info doesn't notice. fs/files.h takes care of all this. */
Error fat_mount(Sectors *sectors, Volume **volume);

/* Saves the card, but not the files that are open to write: flush those first. Then takes off its
 * "not finished" mark, which the first write put on. */
Error fat_finish(Volume *volume);

/* Was something written since fat_finish, or since the mounting? */
bool fat_is_unsaved(const Volume *volume);

/* It had the mark when it was mounted, or its Sectors lost something since. The mark stays. FAT12
 * has none. */
bool fat_needs_repair(const Volume *volume);

/* For what a power cut left in REMOVED_FOLDER. If the card had the mark when it was mounted, or is
 * FAT12, which has none, another name may lead to the same content: then only the name goes, its
 * space stays in use until a repair, and a folder stays as it is, which is also OK. Otherwise the
 * same as volume_remove. */
Error fat_remove_left(Volume *volume, const char *path);

/* Frees the volume. ERROR_FILE_OPEN, and nothing done, if a file or folder is open. */
Error fat_unmount(Volume *volume);

#endif
