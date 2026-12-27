/* What every volume of fs does with files that are open, above whatever keeps them (the FAT code):
 * several users of one file, removing and renaming an open one, exact dates. How it behaves:
 * doc/internals/volume.md; how it is done: doc/internals/fs.md */
#ifndef FS_FILES_H
#define FS_FILES_H

#include "volume.h"

/* In the main folder: where files go that are removed while open. Whoever keeps the files hides it
 * from other systems when it is created. */
#define REMOVED_FOLDER ".removed"

/* Makes a volume above this one, which from then on is used only through it, and empties its
 * REMOVED_FOLDER. name is for the log, and must stay.
 * remove_left: how to remove what a power cut left in REMOVED_FOLDER; NULL if it is read-only.
 * has_exact_dates: the dates below are always right, so none are remembered here.
 * The calls of the new volume come one at a time. After dates_init. */
Error files_mount(Volume *below, const char *name,
                  Error (*remove_left)(Volume *below, const char *path), bool has_exact_dates,
                  Volume **volume);

/* Saves all files with changes. The first error; each file's own is also given once, by its next
 * write, flush or close. */
Error files_save(Volume *volume);

/* How many have changes that aren't saved. */
unsigned files_unsaved(const Volume *volume);

/* Frees it, but not the one below. ERROR_FILE_OPEN, and nothing done, if a file or folder is
 * open. */
Error files_unmount(Volume *volume);

#endif
