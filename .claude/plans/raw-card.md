# The raw card (7.11)

Goal: `/dev/sd/data`, all the bytes of the card, and `/dev/sd/settings`, its details. Both only to read. The same for `sd2` to `sd4`. After 7.5b2, which has the calls of blocks. It needs nothing of `process`: the tests use the kernel's calls.

Decisions: `modules/kernel/fs.md` "The raw card is in fs, and only read (7.11)".

## The code: `kernel/fs/raw-card.h`, `raw-card.c`

Not in `fs.c`, which is large already.

```c
/* The card itself, in /dev/sd: its bytes and its details, both only to read. */
typedef struct {
    Resource folder, data, settings;
    Lock *lock;       /* the card's, held during each call to its driver */
    CardPlace *place;
    Card card;        /* of its own, beside the one of the mounting */
    DiskInfo info;
} RawCard;

/* Once. lock and place must stay. */
void raw_card_init(RawCard *raw, Lock *lock, CardPlace *place);

/* An OpenCall; instance is a RawCard. */
Error raw_card_open(void *raw, const char *inside, unsigned how, Resource **resource);
```

- Each `Slot` of `fs.c` has a `RawCard`, prepared in `fs_init`. `tell_resolver` registers `raw_card_open` with it, in place of `open_card`. With an added tree (the emulator's PC folder) it stays the empty folder of now, so `open_card` and `list_nothing` stay for that case; correct the comment there.
- One `RawCard` for each slot is enough, with no memory taken by an `open`: `tell_resolver` removes the `Place` before the slot has another card, and `resolver_remove` returns only when all that was open is closed.
- `inside`: "" the folder, `data`, `settings`; any other `ERROR_FILE_NOT_FOUND`. The folder's `list` gives `data` (`RESOURCE_BLOCK`, its size, `read_only`) and `settings` (`RESOURCE_DATABASE`).
- Opening `data` or `settings`, and listing the folder: with the lock, `card_open` (`fs/card.c`) into a local `Card`, copied to `raw->card` only if it worked. Not again while `card_is_in(&raw->card)` (with `fs_lock`), so that what is open isn't changed below, and opening works during a restart of the driver. Only the first open of a card during a restart is `ERROR_GONE`, since `card_open` needs its device: accepted.
- `card_open` keeps the `DiskInfo` in `place->info`: copy it from there, with `fs_lock`.
- Sectors of another size than 512: `ERROR_NOT_SUPPORTED`, from `card_open`, for both.

### `data`

- `how & OPEN_WRITE`: `ERROR_FILE_READ_ONLY`. The resource has `read_at` and `size`, and no `write_at`, `resize`, `flush`, `map` or `replace`. So `block_map` is `ERROR_NOT_SUPPORTED`: a card doesn't fit in memory.
- `read_at` takes any position and size. Past the end: `OK` with fewer bytes, or 0; mind the overflow of position + size. The whole sectors go straight into `to`, which can be any memory (`devices/disk.h`); a part of a sector goes through 512 bytes from `mem_alloc`, taken only when needed, never on the stack.
- In pieces of at most 64 KB, each with the lock taken and released, all inside one `read_at`, since fewer bytes mean the end. `Lock` isn't fair on the Nano (FreeRTOS): who releases it can take it again before the one that waits. Measure it with the test below; if the other waits for the whole read, `thread_sleep(1)` between pieces.
- An error in the middle: that error, with `*got` as what was read before it. After any error, if the card isn't in, `ERROR_GONE`.
- Restarts of the driver, retries and the time of the last use are done by `card.c`.

### `settings`

A database with `list` and `get`, and no `update`, so changes are refused by the resolver. Keys: `name`, `maker` and `serial_number`, texts as the driver gives them, maybe empty; `size`, a whole number of bytes; `read_only`, true or false, the card's own lock. All from `raw->info`, without asking the card. And `free`, a whole number of bytes: the free space of the files, as kshell's `show fs` gets it (`measure` in `fs.c`, measured first if it wasn't yet, which may take long on a large card). While the card isn't mounted the key doesn't exist: not listed, `ERROR_NOT_FOUND`. A listing doesn't measure: it only names the key. `raw-card.c` gets it through one function of `fs.c`, given to `raw_card_init`.

## What follows from the rest

- While `/sd` is mounted, what fs hasn't saved isn't in a read. Nothing is saved first.
- Unmounting by hand takes `/dev/sd` away and adds it again (OPEN_QUESTIONS "A card that is unmounted and mounted again may change its number"), so what was open of it is `ERROR_GONE`. Mounting doesn't. So: unmount, then open.

## Tests

`test/kernel/raw-card.c`, on both, with `memory-cards.h`:

- `free`: less after a file is written, back after it is removed; missing after `fs_unmount` and on a card without a format.
- The folder's list; `settings`: each key, against what the driver says; setting and removing one is refused; a read-only card.
- `data`: size; the whole card against the memory; from the middle of a sector, across two, inside one, 0 bytes, the last byte, across the end, past it, near `UINT64_MAX`; more than 64 KB, starting and ending inside sectors.
- Opened to write, resized, mapped: refused, and the card didn't change. As a stream: `ERROR_WRONG_TYPE`.
- A card without a format, and one unmounted by `fs_unmount`: both are there. What was open before the unmount is `ERROR_GONE`.
- Taken out while open, and put in again: `ERROR_GONE` for the old one, and a new open works. Another card in its place: the new details.
- The driver restarts during a read (`unanswered`): the read ends well. A driver that fails for good: an error, and no thread stays waiting.
- Sectors of another size: `ERROR_NOT_SUPPORTED`.
- Two cards: each its own bytes.
- With `slow`, a thread reads the whole card while another writes and reads a file on it: the second ends before the first, and the file is right.
- Two threads that open, read and close, 100 times, while the card is taken out and put in. No leaks. Also in `make test-threads`.

`test/kernel/resolver-cards.c` keeps passing. In `test/pc/card-folder.c`: `/dev/sd` is an empty folder.

On the Nano, for `doc/`: MB/s of 4 MB of `/dev/sd/data` in one read and in pieces of 4 KB. It only reads, so any card will do.

`make test-all`.

## Documents

- `doc/internals/fs.md`: a new section, "The raw card", and "Threads and locks"; `resolver.md`, the table of what is registered; `block.md`, a pointer.
- `doc/user/cards.md`: `/dev/sd`, in two or three lines.
- `doc/internals/img/internals.svg` and its `.png`: the box `storage` goes, and `/dev/sd` moves to the box `fs`.
- The Code map of `modules/kernel/fs.md`: `raw-card.h`, `raw-card.c` and the test.

## Open

Nothing.
