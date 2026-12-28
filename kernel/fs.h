/* The files of the cards: mounts each card by itself, as sd, sd2, sd3 or sd4.
 * Full description: doc/internals/fs.md */
#ifndef FS_H
#define FS_H

#include "error.h"

/* The files of one card, in fs/tree.h. */
typedef struct FileTree FileTree;

/* Before drivers_start. */
void fs_init(void);

/* Mounts these files as sd, in place of the first card: for the emulator, whose card can be a
 * folder. They must keep exact dates (clock_now) and be written at once; the calls come one at a
 * time. Once, before fs_start, also before fs_init. It must stay. */
void fs_add_tree(FileTree *below);

/* After drivers_start: mounts the cards that are in, and from then on those that come. */
void fs_start(void);

/* Both are needed. They get the card's name, such as "sd2", which stays in memory. The resolver
 * knows already. They come one at a time and in order, and may call all of fs. */
typedef struct {
    void (*mounted_event)(const char *name);
    void (*unmounted_event)(const char *name); /* also when its card was taken out */
} MountEvents;

/* Saves all that is mounted, for when the computer stops: after the programs, before the drivers. */
void fs_stop(void);

/* Before drivers_start; several may register. */
void fs_register(MountEvents *events);

/* Goes through the names of what is mounted: NULL gives the first, and the last gives NULL. */
const char *fs_next(const char *previous);

/* Until fs_mount, or until another card is put in or this one again. ERROR_FILE_OPEN if a file or
 * folder is open. ERROR_GONE if it isn't mounted. ERROR_BAD_REQUEST: no card can have this name. */
Error fs_unmount(const char *name);

/* After fs_unmount, without taking the card out. OK if it is mounted already. */
Error fs_mount(const char *name);

#endif
