/* The packets of the PC link: building them, and separating those that arrive from the text around
 * them. Only calculates: no memory of its own, no lock, no clock. The PC's side uses it too, so it
 * includes nothing of the kernel but crc32.h.
 * Full description: doc/internals/pc-link.md */
#ifndef PACKET_H
#define PACKET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PACKET_DATA_MAX 4224 /* a piece of 4 KB, and 128 bytes for the request */
#define PACKET_SIZE_MAX 4260 /* on the cable */
#define PACKET_QUIET_US 100000 /* when nothing more comes for so long, half a packet is given up */

typedef struct {
    uint8_t type; /* 1 to 7 */
    uint32_t connection, number, confirmed;
} PacketHeader;

/* Returns its size, with the two zeros; 0 if there is more data than PACKET_DATA_MAX. */
size_t packet_build(const PacketHeader *header, const void *data, size_t size,
                    uint8_t to[PACKET_SIZE_MAX]);

typedef struct {
    /* What they get is only valid during the call. */
    void (*packet)(void *context, const PacketHeader *header, const void *data, size_t size);
    void (*text)(void *context, const char *text, size_t size);
    bool saves_text; /* the text after a broken packet is handed over: for the PC's side. Without
                      * it, a piece that is too long takes all up to the next zero with it. */
} PacketReaderUser;

typedef struct {
    unsigned damaged; /* broken packets; the only field for others to read */
    const PacketReaderUser *user;
    void *context;
    uint64_t last_us; /* when the last bytes arrived */
    bool in_piece;    /* after a zero: what arrives may be a packet */
    bool dropping;    /* after a piece that was too long: nothing counts until the next zero */
    size_t size;      /* of the piece, without that zero */
    uint8_t piece[PACKET_SIZE_MAX - 2 + 1]; /* one more, to notice that it is too long */
} PacketReader;

/* user must stay where it is while the reader is used. */
void packet_reader_init(PacketReader *r, const PacketReaderUser *user, void *context);

/* The bytes that arrived. */
void packet_reader_add(PacketReader *r, const void *bytes, size_t size, uint64_t now_us);

/* Nothing more had arrived by now: after PACKET_QUIET_US, half a packet is given up, and what comes next is
 * new. */
void packet_reader_quiet(PacketReader *r, uint64_t now_us);

#endif
