# PC link

A program on a PC talks to Two of Hearts over the Type-C cable or, in the emulator, a socket:
mostly to run tests, and to look into the running system. The same cable carries the log and
[kshell](../user/kshell.md) as plain text, so what the link sends goes in packets between the
text.

Only the packets exist yet (`kernel/pc-link/packet.h`), and nothing sends them. This page has
what is needed to write another program that understands them.

- [A packet](#a-packet)
- [Examples](#examples-byte-by-byte)
- [Finding packets among text](#finding-packets-among-text)
- [packet.h](#packeth)

## A packet

On the cable: a zero byte, the contents in COBS, a zero byte. COBS is a way to write bytes
without any zero, so a zero is always the start or the end of a packet.

The contents, with little-endian numbers:

| Offset | Field | |
|---|---|---|
| 0 | `type` | 1 to 7 |
| 1 | `connection` | 32 bits: the number of the connection |
| 5 | `number` | 32 bits: its meaning depends on the type |
| 9 | `confirmed` | 32 bits: how many messages of the other side were taken |
| 13 | data | 0 to 4,224 bytes |
| end | CRC-32 | 32 bits: of all before it, as zlib's |

COBS cuts the contents at each zero, and drops the zeros. Each group is one byte with its
size, itself included, and then its bytes:

- A group shorter than 255 stands for its bytes and a zero, except the last one, which has no
  zero after it.
- 254 bytes without a zero are the group `ff` and the bytes, with no zero after them.
- If the contents end with a group `ff`, nothing follows it. Some programs write an empty
  group (`01`) there: the reader accepts both.

The largest packet has 4,260 bytes: 4,241 of contents, 17 of COBS and the 2 zeros.

The type is always below 8, a byte that [text can't have](#finding-packets-among-text). So a
packet is never taken for text.

## Examples, byte by byte

All of connection 0x12345678. The tests compare the code with these, which another program
made.

Type 1, number 0, confirmed 0, data `01 00 00 00`:

```
00 06 01 78 56 34 12 01 01 01 01 01 01 01 02 01
01 01 05 33 99 c2 90 00
```

Type 2, number 0, confirmed 0, data `01 00 00 00`:

```
00 06 02 78 56 34 12 01 01 01 01 01 01 01 02 01
01 01 05 b7 c2 58 c3 00
```

Type 4, number 0, confirmed 0, data `68 69 00`:

```
00 06 04 78 56 34 12 01 01 01 01 01 01 01 03 68
69 05 7e 2f 8e fb 00
```

Type 5, number 0, confirmed 1, no data:

```
00 06 05 78 56 34 12 01 01 01 02 01 01 01 05 2c
3a 84 fb 00
```

The last one, in parts:

```
00                 the start
06 05 78 56 34 12  type 5, the connection, and a zero
01 01 01           three zeros: the rest of number
02 01              confirmed: 1, and a zero
01 01              two zeros: the rest of confirmed
05 2c 3a 84 fb     the CRC-32, with no zero after it
00                 the end
```

## Finding packets among text

Text can have any byte but 0 to 31 and 127; of these, only tab, newline, carriage return and
escape are allowed. Bytes from 128 on are text (UTF-8).

What arrives is text until a zero. What follows the zero is a *piece*, which is kept until it
is known what it is. When another zero arrives:

| The piece | What happens |
|---|---|
| is empty | The new zero is the start of a packet, and the piece goes on |
| is all text | A zero was lost: it is handed over as text. A new piece begins |
| is a good packet | It is handed over. What follows is text |
| is anything else | It is damaged, and dropped. A new piece begins, since this zero may be the start of the next packet |

A good packet has groups that end where the piece does, from 0 to 4,224 bytes of data, and the
right CRC-32. Its type isn't looked at.

A piece is given up when it is longer than any packet, or when nothing more arrives for
100 ms, as when a crash cuts a packet in the middle. If it is all text, it is handed over. If
not, it is damaged, and what happens to the text after its last byte that text can't have
depends on the side:

- The PC's side hands it over: it may be the crash report. A few letters of the broken packet
  may come before it.
- The board's side drops it, because there text is keys for kshell.

After that, what arrives is text again.

One lost byte costs at most one packet. If it is the zero that ends a packet, and another
packet comes right behind, the first one is good, and the second is taken for text: its first
zero was used as the end of the first.

## packet.h

`kernel/pc-link/packet.h` builds packets and finds those that arrive. It only calculates: it
allocates nothing, waits for nothing and has no lock, so two threads can't use one reader at
the same time. It uses nothing of the kernel but `crc32.h`, so a program on the PC can be
built with it.

- [`packet_build`](#packet_build): builds one
- [`packet_reader_init`](#packet_reader_init): prepares a reader
- [`packet_reader_add`](#packet_reader_add): gives it the bytes that arrived
- [`packet_reader_quiet`](#packet_reader_quiet): tells it that nothing arrived

`PacketHeader` has the four fields of the contents: `type`, `connection`, `number`,
`confirmed`.

### packet_build

```c fragment
size_t packet_build(const PacketHeader *header,
                    const void *data, size_t size,
                    uint8_t to[PACKET_SIZE_MAX]);
```

Writes a whole packet, with its two zeros, in `to`, and returns its size. With more data than
`PACKET_DATA_MAX` (4,224 bytes) it writes nothing and returns 0. `data` may be NULL when
`size` is 0.

### packet_reader_init

```c fragment
typedef struct {
    void (*packet)(void *context, const PacketHeader *header,
                   const void *data, size_t size);
    void (*text)(void *context, const char *text, size_t size);
    bool saves_text;
} PacketReaderUser;

void packet_reader_init(PacketReader *r,
                        const PacketReaderUser *user,
                        void *context);
```

Prepares a reader. The caller allocates the `PacketReader`, about 4.3 KB, and keeps `user`
where it is while the reader is used.

- `packet`, `text`: called with each good packet and each stretch of text, in the order they
  arrived, during the two calls below. What they get is only valid during the call. The data
  isn't aligned. A stretch may be a part of a line, or of a character.
- `saves_text`: whether the text after a broken packet is handed over: `true` for the PC's
  side.
- `context`: given to both.

The field `damaged` of the reader counts the broken packets.

### packet_reader_add

```c fragment
void packet_reader_add(PacketReader *r, const void *bytes,
                       size_t size, uint64_t now_us);
```

Gives the reader the bytes that arrived, as many or as few as there are. `now_us` is the
present time in microseconds, from any clock that never goes back.

However long it is since the last call, a packet goes on: a busy PC may read late what arrived
without a pause.

### packet_reader_quiet

```c fragment
void packet_reader_quiet(PacketReader *r, uint64_t now_us);
```

Tells the reader that nothing more had arrived by `now_us`. Only here is a piece given up for
silence, 100 ms after the last bytes. Until it is called, text that follows a lone zero is not
handed over.
