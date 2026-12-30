# i2c

The I2C bus for programs, at `/dev/i2c`. Its driver is `i2c_bus` (`drivers.md`, "The Nano's I2C bus, RTC and NVRAM (5.4)"). That it is a module of its own: DECISIONS "Programs reach the I2C bus and the serial port". Built in 7.21; what it does: `doc/internals/i2c.md`.

## Code map

| File | |
|---|---|
| `kernel/i2c.c` | The whole module: the bus, the requests and their restarts, `registers`, `data`, the folders, opening |
| `kernel/devices/i2c.h` | What it asks of the driver, and `own_chips` |
| `platform/nano/i2c_bus.c` | The Nano's driver, with its `own_chips` |
| `test/kernel/i2c-module.c` | All of it, with a bus and three chips in memory. Only in the emulator (OPEN_QUESTIONS, the board's test build) |
| `test/nano/i2c-module.c` | With the real codec |

## Decisions

- **2026-12-28, Each chip is a folder, with `registers` and `data` (7.21).** (Andre.) `/dev/i2c/0x68/registers` is a block where the position is the number of the register; `/dev/i2c/0x68/data` is a stream of plain bytes, for chips without registers. Why: most chips are a table of registers, and reading one takes a write and a read with nobody in between. A read of a block says its position, so it is one exchange, while an open stream can't tie what was written to what is read next. The cost: two ways into one chip, and on `data` two programs can still mix. Rejected: only the stream; a kernel call of its own, `i2c_exchange`, which is no resource, so kshell's commands couldn't use it.
- **2026-12-28, The kernel's own chips can only be read (7.21).** (Andre.) The codec (0x18) and the monitor (0x50). Why: reading does no harm, a wrong write breaks the sound until its driver restarts, and in some monitors it could damage their description for good. Rejected: everything allowed; hiding them.
- **2026-12-28, The small choices of `/dev/i2c` (7.21).** (Claude's picks, Andre agreed.)
  - `/dev/i2c` is always there, an empty folder if there is no bus. Why: taking a path away waits for the calls inside it, and one of those may be waiting for the driver's restart, so both would wait for ever.
  - Listing it asks every address from 0x08 to 0x77, each time. Why: what is plugged in appears without anything else to do.
  - Opening something of a chip that doesn't answer is "not found". One unplugged while open gives `ERROR_I2C_NOBODY`, and works again when it is back.
  - `registers` has 256 places. Chips with two-byte numbers go through `data`. Rejected for now: a second block for them, until a chip needs it.
  - In `data` each write or read is one exchange, of at most 4 KB; a longer write is refused. Why: the chip would take the second piece as a new command.
  - The driver says which chips are the kernel's, in a field of `I2cDriver`. The cost: a chip of the user's at 0x50 can't be written, but it would clash with the monitor anyway.
  - A stuck bus restarts its driver, as any device. Then a read is repeated, and a write isn't, since the chip may have acted on it. The cost: a bad chip on the Qwiic connector can interrupt the sound, which uses the same bus.
  - It doesn't wait for `process`: the resolver is enough, and programs reach it when they can open paths (7.8.2).
- **2026-12-30, What is open is allocated at its open, `/dev/i2c` itself too (7.21).** There are no constant tables with pointers either: `set_functions` fills in each resource. Why: such tables count in the memory budget, which had 26 bytes free. The cost: an open can be `ERROR_NO_MEMORY`.
- **2026-12-30, The folder of one of the kernel's chips opens to write too (7.21).** Only `registers` and `data` refuse it. Why: other folders that can't be changed do the same.
