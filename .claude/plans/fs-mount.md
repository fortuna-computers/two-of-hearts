# fs: the module, and mounting (7.1c)

After 7.1b. Goal: a card in the emulator is mounted by itself as `sd`, at the start and when it is put in; other modules and kshell see it.

Decisions: `modules/kernel/fs.md`; DECISIONS "Cards are mounted and unmounted by themselves", "Only the first partition of a card that we can read", "Parts: one table for kshell and for programs (4.1)"; `design.md` "Disk" (the check).

## `kernel/fs.h`

```c
void fs_init(void);                   /* before drivers_start: registers its part and DiskEvents */
void fs_start(void);                  /* after it: mounts the cards that are in, then its thread */

typedef struct {
    void (*mounted_event)(Volume *);
    void (*unmounted_event)(Volume *);
} MountEvents;
void    fs_register(MountEvents *);   /* before drivers_start; several may register */
Volume *fs_next(Volume *previous);    /* the mounted ones; NULL gives the first */
Error   fs_unmount(Volume *);         /* ERROR_FILE_OPEN if a file is open */
Error   fs_mount(Volume *);           /* after fs_unmount, without taking the card out */
```

And in `volume.h`, with a small `kernel/volume.c`, since `ramdisk` (7.2) uses it too:

```c
/* Microseconds since 1970, UTC. minutes_east: the time zone, for the dates on cards.
 * Until it is called, changed files get 2026-01-01. */
void volume_set_clock(int64_t (*now)(void), int minutes_east);
int64_t volume_now(void);             /* for whoever implements a Volume */
```

Andre approved all but `fs_init`, `fs_start` and `volume_now`. After a hand `fs_unmount`, `fs_next` no longer gives the volume; the caller keeps the pointer for `fs_mount`.

## What the code needs

- **`kernel/fs/fs.c`**: a table of 4 slots: name (`sd`, `sd2`...), a `Volume` that is never freed, and the present card. A new card takes the first free name. Each public call takes the volume's lock, checks that the card is there (`ERROR_GONE`), and passes to the FAT code's `Volume`. Its `File` and `Folder` remember which mounting they belong to; 7.1d changes how they share.
- **`kernel/fs/card.c`**: `Sectors` over a `Device`, with the pattern of `driver_retry` (`doc/internals/drivers.md`). 7.1e completes the restarts.
- **Locks**: `added_event` and `removed_event` run in the thread "drivers", for which somebody inside a call may be waiting with the volume's lock. So they take only a small lock of their own, for the slot's `Device`, and wake fs's thread, which mounts and unmounts. Never hold the small lock during a call to a driver.
- **Mounting and FatFs's global variables**: one lock for all volumes around `fat_mount` and `fat_unmount`.
- **Card taken out**: calls give `ERROR_GONE` from `removed_event` on; the thread then frees what belonged to the card and sends `unmounted_event`. A `File` still open keeps only its own small struct until closed.
- **Events** are sent by fs's thread (or `fs_start`, `fs_mount`, `fs_unmount`'s caller) without any lock, one at a time, in order.
- **The check**: the thread calls the driver's `check` once a second when the disk was idle for that second (`doc/internals/drivers.md` "check"). With nothing to do and no such driver, it sleeps.
- **The log**: mounted (name, format, size), unmounted, why a card can't be read, other partitions ignored, a fifth card. One line each, not repeated every second.
- **Free space**: FatFs may read the whole table the first time. Ask once when mounted, by the thread, after `mounted_event`; `volume_info` waits for its turn.
- **The part `fs`**: values: the list `volumes` (name, format, size, free, read-only, open files), with the free space last known, so that reading takes no volume's lock. A card that couldn't be mounted looks wrong in `check`, with the reason. Actions: `mount` and `unmount`, with the name.
- `kernel/main.c`: `fs_init` before `drivers_start`, `fs_start` after.

## Tests

`test/pc/fs.c`, with the emulator's disk driver and images, moving the file away as `test/pc/disk.c` does: a card at the start and one put in later; none; swapped for another, also between two checks; the same `Volume` each time; taken out with a file and a folder open (`ERROR_GONE`, closing works, no memory lost: compare `mem_info` after 100 swaps); unmount with a file open, unmount and mount by hand, an unmounted card taken out and put in again is mounted; read-only; unreadable; events in order, and a call to fs from inside one; the clock and a time zone in a new file's date.

`test/kernel/fs-cards.c`, with a fake `DiskDriver` in memory for up to 5 cards: names `sd` to `sd4`, the fifth refused, a freed name used again. The shared tests of `volume.*` through fs, and 4 threads at once on one volume and on two. Also `make test-threads`.

## Documents

New `doc/internals/fs.md`: the module, `fs.h`, mounting, threads and locks. `emulator.md` "SD card" ("Nothing reads the files on the card yet"). `drivers.md` if a rule for modules changed. `doc/user/kshell.md` if it lists the parts. Code map.
