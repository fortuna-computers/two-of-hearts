# fs.h

The files of the cards (`kernel/fs.h`). The module `fs` mounts each card by itself, at the
start and when it is put in, and unmounts it when it is taken out. What can be done with the
files is in [Volumes](volume.md): fs gives a `Volume` for each card.

- [Cards and names](#cards-and-names)
- [A card that goes away](#a-card-that-goes-away)
- [Looking and commanding](#looking-and-commanding)
- [Threads and locks](#threads-and-locks)
- [Functions](#functions)

**Not built yet:** two users of one file, and removing or renaming one that is open. Until
then, the care that [the FAT code](volume.md#the-fat-code) asks for is needed here too. A
restart of the disk's driver counts as taking the card out and putting it in.

## Cards and names

- A new card gets the first free name of `sd`, `sd2`, `sd3` and `sd4`. A fifth card is
  ignored, and the log says so.
- One card gives one volume: its first partition with FAT or exFAT.
- A name keeps its `Volume` for ever: the next card with that name has the same pointer.

```
fs: sd: ignored 1 other partition
fs: sd: mounted, exFAT, 59 GB
fs: sd: unmounted: its card is gone
fs: ERROR: sd: can't be mounted: no FAT, exFAT or partition table
```

The line `mounted` comes once the free space is known, which on a large card may take a
moment. The volume can be used before that.

A card that can't be mounted is tried once. After formatting it, use the action `mount`.

## A card that goes away

From the moment that the driver says so, every call on the volume is `ERROR_GONE`, until
another card has the name. A `File` or `Folder` that was open is `ERROR_GONE` for ever, even
if the same card comes back, and still has to be closed. `file_close` then gives
`ERROR_GONE` too.

A driver with [`check`](drivers.md#check) can't tell by itself. fs asks it once a second,
when its disk was idle for that second. A call on a card that was just pulled out gets no
answer; the driver is restarted, finds no card, and the call gives `ERROR_GONE`.

## Looking and commanding

The [part](parts.md) `fs` has two lists:

- `volumes`: what is mounted, with `name`, `format`, `size` and `free` in bytes, `read_only`
  and `open_files`, where open folders count too. Reading them never waits for a card, so
  `free` is what was last seen.
- `problems`: the cards that are in and can't be mounted, with the `reason`. While there is
  one, the part has failed, so that kshell's `check` shows it. The other cards work.

Its actions are `mount` and `unmount`, with the name: `do fs unmount sd`.

## Threads and locks

| Lock | Covers | Held |
|---|---|---|
| The volume's, one for each name | what is mounted there and what is open | during a whole call |
| `fat_lock` | FatFs's variables for all volumes | while mounting and unmounting |
| `fs_lock` | which card is where, the values, the events to tell | never during a call to a driver |

They are taken in this order. Two volumes work at the same time; calls on one wait for each
other.

`added_event` and `removed_event` run in a thread for which a call may be waiting with the
volume's lock, so they take only `fs_lock`, note what happened and wake the thread `fs`. That
thread mounts, unmounts, asks for the free space, and calls `check`.

[Events](#mountevents) are told without any lock, by whoever mounted or unmounted. If a
thread is already telling some, it goes on with the new ones, and the other doesn't wait.

`kernel/fs/card.c` has the requests to the driver, each with
[`driver_retry`](drivers.md#driver_retry).

## Functions

- [`fs_init`, `fs_start`](#fs_init-and-fs_start): for the kernel's start
- [`MountEvents`, `fs_register`](#mountevents): hearing about cards
- [`fs_next`](#fs_next): what is mounted
- [`fs_unmount`](#fs_unmount), [`fs_mount`](#fs_mount): by hand

### fs_init and fs_start

```c fragment
void fs_init(void);
void fs_start(void);
```

`kernel_main` calls the first before `drivers_start`, and the second after it. When
`fs_start` returns, the cards that were in are mounted.

### MountEvents

```c fragment
typedef struct {
    void (*mounted_event)(Volume *);
    void (*unmounted_event)(Volume *);
} MountEvents;

void fs_register(MountEvents *events);
```

For modules that want to know what is mounted. Up to 8 may register, before
`drivers_start`; both functions are needed, and the struct must stay.

- The events come one at a time and in order, the same for all who registered.
- They may call all of fs, `fs_unmount` and `fs_mount` too. The events of those come after
  the present one ends.
- When one comes, more may have happened already: the card of `mounted_event` may be gone,
  and its calls are then `ERROR_GONE`.
- `unmounted_event` also comes when the card was taken out.

### fs_next

```c fragment
Volume *fs_next(Volume *previous);
```

Goes through what is mounted: NULL gives the first, and the last gives NULL. `previous` may
be unmounted meanwhile.

```c fragment
for (Volume *v = fs_next(NULL); v; v = fs_next(v))
    show(v);
```

### fs_unmount

```c fragment
Error fs_unmount(Volume *volume);
```

Unmounts a card that stays in. It is mounted again by `fs_mount`, or when a card is put in,
this one too. Meanwhile its calls are `ERROR_GONE` and `fs_next` doesn't give it: keep the
pointer.

- `ERROR_FILE_OPEN`: a file or folder is open. Nothing was done.
- `ERROR_GONE`: it isn't mounted.

### fs_mount

```c fragment
Error fs_mount(Volume *volume);
```

Mounts it again. `OK` also if it is mounted already.

- `ERROR_GONE`: there is no card.
- `ERROR_NOT_SUPPORTED`: nothing on the card can be read; the log says why.
- Any other: of the disk, or `ERROR_FILE_DAMAGED`.
