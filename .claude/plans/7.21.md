# `/dev/i2c`, the I2C bus for programs (7.21)

Goal: `/dev/i2c/0x68/registers` and `/dev/i2c/0x68/data`, for each chip on the bus. It needs nothing of `process`: the tests use the kernel's calls (`kernel/block.h`, `stream.h`, `database.h`).

Decisions: all three entries of `modules/kernel/i2c.md`.

## The driver's side

`kernel/devices/i2c.h`:

```c
typedef struct {
    Driver common;
    Error (*exchange)(...); /* as now */
    const uint8_t *own_chips; /* those that other drivers use, which programs only read; 0 ends. Or NULL */
} I2cDriver;

/* Is the chip at `address` one of the kernel's? */
static inline bool i2c_is_own_chip(const Device *d, uint8_t address);
```

`platform/nano/i2c_bus.c` fills it in: 0x18, the codec, and 0x50, the monitor (its driver doesn't exist yet; `design.md` "Monitor DDC"). The codec's address is a private constant of `es8311.c`: move it to `nano.h`, so that it is written once.

## The module: `kernel/i2c.c`

One file, no header: `MODULE(i2c_init)`. It registers the events of the type `i2c`, its `Part`, and `resolver_add("i2c", open_inside, NULL)`, once. It never calls `resolver_remove`. The model for a module with a `Part` is `ramdisk_init` (`kernel/ramdisk.c`).

### The device

- With the module's lock: `Device *device` and `Driver *driver`. `added_event` sets both. If there is one already, a second is ignored, with a line in the log. `removed_event` of that device clears `device`; `driver` stays, so that a request can wait for the restart.
- One function makes each request, after the pattern of `ask` in `kernel/fs/card.c`: `recovery_begin(driver)`; under the lock take the device and `device_begin`; out of the lock `i2c_exchange`, `device_end`; then `driver_retry`. Never hold the lock during an exchange or `driver_retry`.
- It has a parameter that says whether it may be repeated. If not (it sends data), after `ERROR_NO_ANSWER` it still calls `driver_retry` once, so that the bus restarts, but gives back `ERROR_NO_ANSWER` without trying again. After `ERROR_GONE` nothing was sent, so there it does try again.
- Never had a bus (`driver` NULL): `ERROR_GONE`, which the folder and `open_inside` turn into "empty" and `ERROR_FILE_NOT_FOUND`. A bus that failed is different: they return the error, so that it is seen.

### Paths

`inside` is one of:

| `inside` | What |
|---|---|
| `""` | the folder of the chips, one static `Resource` |
| `0x68` | the folder of a chip |
| `0x68/registers` | `RESOURCE_BLOCK` |
| `0x68/data` | `RESOURCE_STREAM` |

- An address is exactly `0x` and two digits in lower case, from `0x08` to `0x77`. Anything else is `ERROR_FILE_NOT_FOUND`, so that each chip has one name. Names after `registers` or `data`: `ERROR_FILE_NOT_FOUND`, or what `ramdisk.c` gives for names after a file, if it is `ERROR_FILE_NOT_FOLDER`.
- Opening asks the chip (an exchange with both sizes 0). `ERROR_I2C_NOBODY` becomes `ERROR_FILE_NOT_FOUND`; other errors stay.
- `OPEN_WRITE` on a chip of the kernel's: `ERROR_FILE_READ_ONLY`. `block_write` and `stream_write` already refuse who opened only to read (`kernel/resolver/block.c`, `stream.c`), so the resources need no check of their own.
- `OPEN_CREATE`, `OPEN_NEW` and `OPEN_EMPTY`: as the other modules whose things aren't files; look at `rom.c` and `fs.c`'s folders, and do the same.
- The same thing must give the same `Resource`. Not a static array: 112 chips with 3 resources each are about 24 KB. A `Chip` from `mem_alloc` (address, its three resources, which of them are open), in a list, created at the first open and freed in the `close` of its last one. `open` and `close` of one place take turns (`doc/internals/resolver.md` "Threads"), so only the `Part`'s count needs the lock.

### What each one does

- **The folder of the chips**, `list`: asks each address, in order. `RESOURCE_FOLDER`, with `read_only` for the kernel's chips. An error other than `ERROR_I2C_NOBODY` ends the listing with it.
- **The folder of a chip**, `list`: `registers` (`RESOURCE_BLOCK`, size 256) and `data` (`RESOURCE_STREAM`), with `read_only` as above. No `update` in either folder.
- **`registers`**: `size` is 256.
  - `read_at`: sends the position as one byte, receives `size`, cut at the end. At 256 or after: `OK` with 0 bytes. Size 0: `OK` without an exchange. May be repeated.
  - `write_at`: sends the position and the data in one exchange, from a buffer of 257 bytes on the stack. Past the end, even in part: `ERROR_FILE_TOO_BIG`, and nothing is sent. Size 0: `OK` without an exchange. Not repeated.
  - No `resize`, `flush` or `map`: a mapped copy of registers that change would lie.
- **`data`**: always ready.
  - `read`: receives `size` bytes, at most `I2C_SIZE_MAX`. `to` NULL (the question) or size 0: `OK`, without an exchange. `sender` stays `""`. May be repeated.
  - `write`: more than `I2C_SIZE_MAX`: `ERROR_BAD_REQUEST`, and nothing is sent. `from` NULL: `OK`. Otherwise one exchange with all of it. Not repeated.
  - It never ends, since the chip always gives something: say so in `doc/`.

### Its values

`bus` (is there one now), `open_chips`, `exchanges`. No actions: `scan` is the driver's.

## Tests

`test/kernel/i2c-module.c`, on both, marked `fresh`, with a fake driver of the type `i2c`, which keeps in memory: a chip with registers at 0x68 (the first byte sent is the register; it goes on by itself), one without registers at 0x3c (keeps what it gets, gives a known sequence), and one of the kernel's at 0x18. It can be told to answer `ERROR_NO_ANSWER` the next N times, and to take a chip out. It counts exchanges.

- Without a bus: `/dev/i2c` is an empty folder; `/dev/i2c/0x68/registers` isn't found.
- The listing: the three chips and nothing else, in order, with `read_only` only on 0x18; what is in each. A chip put in appears in the next listing.
- Names that don't exist: `0x07`, `0x78`, `0x6`, `0x068`, `0X68`, `0x3C`, `104`, `0x68/x`, `0x68/registers/x`, and a chip that isn't there.
- `registers`: one, several, the last, across the end, at 256, near `UINT64_MAX`, size 0; written and read back; a write across the end sends nothing; size 256; resize and map refused. Each read or write is exactly one exchange.
- `data`: a write arrives whole and in one exchange, also of 4,096 bytes; 4,097 sends nothing; a read; size 0; `stream_wait` says ready for both, without an exchange.
- 0x18: read by both ways; opening to write is `ERROR_FILE_READ_ONLY`, and the chip got nothing.
- The wrong type: `registers` as a stream, `data` as a block: `ERROR_WRONG_TYPE`.
- The chip goes out while open: `ERROR_I2C_NOBODY`, no restart; it comes back: works, with the same open block.
- `ERROR_NO_ANSWER` once: a read works after one restart; a write gives the error, reached the driver once, and the next one works. What was open stays open through the restart.
- The driver fails for good: an error for all, also for the listing, and no thread stays waiting. `driver_restart` brings it back.
- Two threads that read different registers of one chip, 1,000 times, while a third opens and closes `data` and a fourth restarts the driver: no wrong value and no leak. Also in `make test-threads` and `make test-memory`.

`test/nano/i2c.c`, with the real codec: call `resolver_init` and `modules_init` in place of its own events for a new part of the test, or make it a second file `test/nano/i2c-module.c` if the two don't fit together (one type has one listener). `/dev/i2c` lists `0x18`; registers 0xFD and 0xFE give 0x83 and 0x11; opening to write is refused; measure how long the listing takes, for `doc/`.

Add each new file to `test/tests.txt`. `test/kernel/devices-other.c` keeps passing.

`make test-all`; on the board, `make nano-test TESTS="i2c i2c-module sound"`. If `test-small` goes over its budget, stop and ask: only Andre raises it.

## Documents

- New `doc/internals/i2c.md`: the paths, both ways into a chip with an example of each through the kernel's calls (a clock at 0x68 with `registers`; a sensor that takes a two-byte command with `data`), chips with two-byte numbers, the kernel's chips, errors, what a restart does, how long a listing takes.
- `doc/internals/README.md`: its line; `resolver.md`: the table of what is registered; `drivers.md` "i2c.h": the new field and function; `nano.md` "The I2C bus": which chips are the kernel's, and a pointer.
- `doc/internals/img/internals.svg` and its `.png`, if they show the modules under `/dev`.
- The Code map of `modules/kernel/i2c.md`.

## Open

Nothing.
