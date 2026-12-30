# I2C

The kernel module `i2c` (`kernel/i2c.c`) gives the chips on the I2C bus, such as a sensor on the Qwiic
connector, at `/dev/i2c`. It has no header: everything goes by path, with the calls of [blocks](block.md),
[streams](stream.md) and [databases](database.md). Programs open these paths as any other.

- [Paths](#paths)
- [Registers](#registers)
- [Plain bytes](#plain-bytes)
- [The kernel's chips](#the-kernels-chips)
- [Errors](#errors)
- [When the bus is stuck](#when-the-bus-is-stuck)
- [Looking](#looking)
- [How it is kept](#how-it-is-kept)

## Paths

| Path | |
|---|---|
| `/dev/i2c` | a folder with the chips that answer now |
| `/dev/i2c/0x68` | a chip, by its address: a folder with the next two |
| `/dev/i2c/0x68/registers` | a block: its 256 registers |
| `/dev/i2c/0x68/data` | a stream: plain bytes to and from it |

- An address is `0x` and two digits in lower case, from `0x08` to `0x77`; the others are reserved. Any
  other way to write it isn't found, so each chip has one name.
- Each listing of `/dev/i2c` asks all 112 addresses, so what was plugged in appears. On the Nano that
  takes 18 ms.
- Opening something of a chip asks it too: if it doesn't answer, it is `ERROR_FILE_NOT_FOUND`.
- Without a bus, as in the emulator, `/dev/i2c` is an empty folder.
- Nothing can be created, renamed or removed here.

## Registers

Most chips are a table of registers: they take the number of one, and then give or take its value. In
the block `registers` the position is that number. Seven registers of a clock at 0x68, from number 0:

```c fragment
Block *clock;
uint8_t time[7];

if (block_open("/dev/i2c/0x68/registers", OPEN_READ, &clock) == OK) {
    if (block_read(clock, 0, time, sizeof time, NULL) == OK)
        log_info("test", "%02x:%02x", time[2], time[1]);
    block_close(clock);
}
```

- Each read or write is one exchange, with nobody in between, also when several programs use the chip.
- More than one register at once needs a chip that goes on to the next by itself. Most do. The Nano's codec
  doesn't: read its registers one by one.
- The size is always 256, whatever the chip has. A read stops there. A write that would pass the end is
  `ERROR_FILE_TOO_BIG`, and nothing is sent.
- It can't be mapped or get another size: `ERROR_NOT_SUPPORTED`.
- A chip whose registers have numbers of two bytes, such as a larger EEPROM, needs `data`.

## Plain bytes

The stream `data` is for chips without registers. Each write is one exchange that sends all its
bytes, and each read is one that receives as many as were asked. A sensor at 0x44 that takes a command of
two bytes, and has the answer 15 ms later:

```c fragment
static const uint8_t measure[] = { 0x24, 0x00 };
Stream *sensor;
uint8_t answer[6];

if (stream_open("/dev/i2c/0x44/data", OPEN_WRITE, &sensor, 0) == OK) {
    if (stream_write(sensor, measure, sizeof measure, NULL, 0) == OK) {
        thread_sleep(15);
        stream_read(sensor, answer, sizeof answer, NULL, 0);
    }
    stream_close(sensor);
}
```

- One exchange has at most 4,096 bytes. A longer write is `ERROR_BAD_REQUEST`, and nothing is sent: the
  chip would take the second piece as a new command. A longer read gives 4,096.
- It never ends, since the chip always gives something: whoever copies it must say how much.
- It is always ready, so `stream_wait` returns at once, and the time limits do nothing.
- Between a write and the read after it, another program can talk to the same chip. If both use
  `data`, they must agree on turns.

## The kernel's chips

Those that a driver uses can only be read, by either way: opening them with `OPEN_WRITE` is
`ERROR_FILE_READ_ONLY`, and the listings say `read_only`. On the [Nano](nano.md#the-i2c-bus) they are the
codec, 0x18, and the monitor, 0x50. The driver of the bus says which they are, in
[`own_chips`](drivers.md#i2c_is_own_chip).

A read of `data` can still move the register that such a chip gives next. The drivers always say which
one they want, so it does no harm.

## Errors

| Error | |
|---|---|
| `ERROR_FILE_NOT_FOUND` | opening: no chip answers there, the name is wrong, or there never was a bus |
| `ERROR_FILE_NOT_FOLDER` | opening: a name after `registers` or `data` |
| `ERROR_I2C_NOBODY` | the chip was unplugged after the open, or refused a byte. When it is back, what is open works again |
| `ERROR_NO_ANSWER` | the bus was stuck: see below |
| `ERROR_GONE` | the driver of the bus has failed. Opening and listing say so too |

## When the bus is stuck

If the bus doesn't answer, its driver is [restarted](drivers.md), and what is open stays open.

- A read is then tried again, so who asked sees only a delay.
- A write isn't, since the chip may have acted on it: it is `ERROR_NO_ANSWER`, and the next one works.
- The bus is the codec's too, so a bad chip can interrupt the sound.

## Looking

The [part](parts.md) `i2c` has the values `bus` (whether there is one now), `open_chips` and `exchanges`. The
action `scan`, which lists the addresses that answer, is [the driver's](nano.md#the-i2c-bus).

```
kshell> ls /dev/i2c
folder                                               0x18   read only
```

## How it is kept

- A chip takes memory only while something of it is open: a `Chip`, with a resource for its folder and for
  each of the two ways into it.
- `/dev/i2c` is never taken away, also without a bus. That would wait for the calls inside it, and one
  of them may be waiting for the driver's restart.
- Only the first bus is used. The log says if there is another.
