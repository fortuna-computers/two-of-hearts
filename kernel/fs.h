/* The files of the cards: mounts each card by itself, as sd, sd2, sd3 or sd4.
 * Full description: doc/internals/fs.md */
#ifndef FS_H
#define FS_H

#include "volume.h"

/* Before drivers_start. */
void fs_init(void);

/* Mounts this volume as sd, in place of the first card: for the emulator, whose card can be a
 * folder. It must keep exact dates (volume_now) and write at once; its calls come one at a time.
 * Once, before fs_start, also before fs_init. It must stay. */
void fs_add_volume(Volume *below);

/* After drivers_start: mounts the cards that are in, and from then on those that come. */
void fs_start(void);

/* Both are needed. They come one at a time and in order, and may call all of fs. */
typedef struct {
    void (*mounted_event)(Volume *);
    void (*unmounted_event)(Volume *); /* also when its card was taken out */
} MountEvents;

/* Saves all that is mounted, for when the computer stops: after the programs, before the drivers. */
void fs_stop(void);

/* Before drivers_start; several may register. */
void fs_register(MountEvents *events);

/* Goes through the mounted ones: NULL gives the first, and the last gives NULL. A Volume is never
 * freed: without its card, its calls give ERROR_GONE. */
Volume *fs_next(Volume *previous);

/* "sd", "sd2", "sd3" or "sd4", also without its card. After fs_init. */
const char *fs_name(const Volume *volume);

/* Until fs_mount, or until another card is put in or this one again. ERROR_FILE_OPEN if a file or
 * folder is open. ERROR_GONE if it isn't mounted. */
Error fs_unmount(Volume *volume);

/* After fs_unmount, without taking the card out. OK if it is mounted already. */
Error fs_mount(Volume *volume);

#endif
