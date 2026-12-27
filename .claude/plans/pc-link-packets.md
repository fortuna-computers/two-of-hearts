# Packets (3.2a)

Goal: `kernel/pc-link/packet.c` builds packets, and separates those that arrive from the text around them. No connection yet: that is 3.2b (`pc-link-connection.md`), its only user.

Decisions: `modules/kernel/pc-link.md`, all three entries.

The files of `kernel/pc-link/` in 3.2a and 3.2b include only standard C headers, each other and `crc32.h`. They allocate nothing and call nothing of the kernel, since the PC tool will use them too.

## The format

A packet on the cable: a zero byte, the COBS encoding of the contents, a zero byte. The contents, with little-endian numbers:

| Offset | Field | |
|---|---|---|
| 0 | `type` | 1 to 7 (see 3.2b) |
| 1 | `connection` | u32: the number of the connection |
| 5 | `number` | u32: its meaning depends on the type |
| 9 | `confirmed` | u32: how many messages of the other side were taken |
| 13 | data | 0 to 4,224 bytes |
| end | CRC-32 | u32: of all before it, the same as zlib's |

COBS: a group of 254 bytes without a zero is `ff` and the bytes; at the very end of the contents no empty group (`01`) follows it. The reader accepts both forms. So the largest packet has 4,260 bytes: 4,241 of contents, 17 of COBS, 2 zeros.

Types stay below 8, so every valid packet has a byte that text can't have: this is how the reader tells the two apart below.

Packets for the document and for the test. They were made by another program, in Python with `zlib`, so they check the C code. Connection 0x12345678:

```
type 1, number 0, confirmed 0, data 01 00 00 00
00 06 01 78 56 34 12 01 01 01 01 01 01 01 02 01 01 01 05 33 99 c2 90 00
type 2, number 0, confirmed 0, data 01 00 00 00
00 06 02 78 56 34 12 01 01 01 01 01 01 01 02 01 01 01 05 b7 c2 58 c3 00
type 4, number 0, confirmed 0, data 68 69 00
00 06 04 78 56 34 12 01 01 01 01 01 01 01 03 68 69 05 7e 2f 8e fb 00
type 5, number 0, confirmed 1, no data
00 06 05 78 56 34 12 01 01 01 02 01 01 01 05 2c 3a 84 fb 00
```

## Interface

```c
#define PACKET_DATA_MAX 4224 /* a piece of 4 KB, and 128 bytes for the request */
#define PACKET_SIZE_MAX 4260 /* on the cable */

typedef struct {
    uint8_t type;
    uint32_t connection, number, confirmed;
} PacketHeader;

/* Returns its size, with the two zeros. */
size_t packet_build(const PacketHeader *header, const void *data, size_t size,
                    uint8_t to[PACKET_SIZE_MAX]);

typedef struct {
    /* What they get is only valid during the call. */
    void (*packet)(void *context, const PacketHeader *header, const void *data, size_t size);
    void (*text)(void *context, const char *text, size_t size);
    bool saves_text; /* the text after a broken packet is handed over: for the PC's side */
} PacketReaderUser;

void packet_reader_init(PacketReader *r, const PacketReaderUser *user, void *context);

/* The bytes that arrived. */
void packet_reader_add(PacketReader *r, const void *bytes, size_t size, uint64_t now_us);

/* Nothing more had arrived by now: after 100 ms, half a packet is given up. */
void packet_reader_quiet(PacketReader *r, uint64_t now_us);
```

`PacketReader` is a struct in the header, which the caller allocates (about 4.3 KB). It counts `damaged`, the broken packets.

The silence is judged only in `packet_reader_quiet`, never from the time between two `packet_reader_add`: a busy PC may read late what arrived without a pause.

## The reader

Two states, `TEXT` and `PIECE` (after a zero). Text is handed over in stretches as long as possible, not byte by byte.

- `TEXT`: a zero begins a piece; anything else is text.
- `PIECE`, a zero arrives:
  - the piece is empty: it goes on, since that zero is the start of the next packet;
  - it is all text (no byte that text can't have): handed over as text, on both sides. It happens when a zero was lost. A new piece begins;
  - it is a valid packet: handed over, and back to `TEXT`;
  - else: `damaged` goes up, it is dropped, and a new piece begins, because that zero may be the start of the next packet.
- `PIECE` that grows beyond the largest packet, or quiet for 100 ms: if all text, handed over; else `damaged` goes up and, with `saves_text`, what follows the last byte that text can't have is handed over. Without `saves_text` it is all dropped. Back to `TEXT`. An empty piece is just forgotten.
- Text can't have: 0 to 31 except tab, newline, carriage return and escape; and 127. Bytes from 128 on are text (UTF-8 in names).

Look at "all text" before decoding, which is done in place. A valid packet: COBS without a group that goes past the end, at least 17 bytes, the CRC right. Any type is handed over; 3.2b ignores those it doesn't know.

## Steps

1. `kernel/crc32.h`, `kernel/crc32.c`: the function of `kernel/rom.c:60`, moved as it is with its comment. `rom.c` uses it. Don't make it faster: nobody has measured it (3.3 will).
2. `packet.h`, `packet.c` and the test. Add `kernel/pc-link/*.c` to the globs in the `Makefile` (`KERNEL`) and in `platform/nano/kernel.cmake`.
3. `doc/internals/pc-link.md`: what the link is for in two or three sentences, that only the packets exist yet, the format, the examples byte by byte, the reader's rules, and the reference of `packet.h`. Enough to write another PC tool from it. Add it to `doc/internals/README.md`, under "How it works", and `packet.h` under "Other headers". `doc/internals/rom.md` only if it names the function.
4. The Code map in `modules/kernel/pc-link.md`: `kernel/pc-link/packet.[ch]`, `kernel/crc32.[ch]`, the test.

## Tests

`test/kernel/pc-link-packet.c`, also in `test/nano/tests.txt`, after `values`. Run `make test`, `make test-threads`, and on the board `make nano-test TESTS="pc-link rom"`.

- CRC-32 of `123456789` is `cbf43926`.
- The four packets above, built and read.
- Built and read back equal: data of 0, 1, 239 to 243, 253 to 255, 508, 509 and 4,224 bytes, each all zeros, without zeros, and mixed. None has a zero inside, and none is larger than `PACKET_SIZE_MAX`.
- The other COBS form, with the final `01`, is accepted.
- Every one of these also given one byte at a time.
- Text, packet, text, two packets together, text: all arrive, in order.
- One packet of 40 bytes with each of its bits flipped in turn: it is never handed over as valid with other contents, and the good packet after it always arrives.
- The same with each byte removed, and with a byte added at each place.
- A first and a last zero lost, with text before and after: the text arrives.
- Half a packet, and then a crash report at once: with `saves_text` the report arrives whole after 100 ms of quiet, and at 99 ms nothing has. Without `saves_text`, nothing arrives, and later text does.
- The same with a report longer than the largest packet: it doesn't wait for the 100 ms.
- 200 ms between two `packet_reader_add` in the middle of a packet: it is still good.
- A COBS group that goes past the end, and contents of 0 to 16 bytes: dropped, nothing read outside the piece.
- A lone zero, then quiet, then text: all of the text arrives.

## Left open

- The speed of the CRC: 3.3 measures it on the Nano, with both directions full.
