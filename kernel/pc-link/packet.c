#include "packet.h"

#include <string.h>

#include "crc32.h"

#define HEADER_SIZE 13
#define CRC_SIZE 4
#define GROUP_MAX 255 /* COBS: the count and 254 bytes without a zero */

static void put_u32(uint8_t *to, uint32_t n)
{
    for (int i = 0; i < 4; i++)
        to[i] = (uint8_t)(n >> 8 * i);
}

static uint32_t get_u32(const uint8_t *from)
{
    return from[0] | (uint32_t)from[1] << 8 | (uint32_t)from[2] << 16 | (uint32_t)from[3] << 24;
}

/* ---- Building ---- */

typedef struct {
    uint8_t *to;
    size_t size;
    size_t group; /* where the present group's count goes */
} Encoder;

static void end_group(Encoder *e)
{
    e->to[e->group] = (uint8_t)(e->size - e->group);
}

static void begin_group(Encoder *e)
{
    e->group = e->size++;
}

static void encode(Encoder *e, const void *data, size_t size)
{
    const uint8_t *bytes = data;

    for (size_t i = 0; i < size; i++) {
        /* Only now that a byte follows, so that no empty group comes at the end. */
        if (e->size - e->group == GROUP_MAX) {
            end_group(e);
            begin_group(e);
        }
        if (bytes[i]) {
            e->to[e->size++] = bytes[i];
        } else {
            end_group(e);
            begin_group(e);
        }
    }
}

size_t packet_build(const PacketHeader *header, const void *data, size_t size,
                    uint8_t to[PACKET_SIZE_MAX])
{
    uint8_t start[HEADER_SIZE], end[CRC_SIZE];
    Encoder e = { .to = to };

    if (size > PACKET_DATA_MAX)
        return 0;
    start[0] = header->type;
    put_u32(start + 1, header->connection);
    put_u32(start + 5, header->number);
    put_u32(start + 9, header->confirmed);
    put_u32(end, crc32(crc32(0, start, sizeof start), data, size));

    to[e.size++] = 0;
    begin_group(&e);
    encode(&e, start, sizeof start);
    encode(&e, data, size);
    encode(&e, end, sizeof end);
    end_group(&e);
    to[e.size++] = 0;
    return e.size;
}

/* ---- Reading ---- */

/* In place, since the contents are never longer. False: a group goes past the end. */
static bool decode(uint8_t *bytes, size_t *size)
{
    size_t from = 0, to = 0;

    while (from < *size) {
        size_t count = bytes[from];

        if (count > *size - from)
            return false;
        memmove(bytes + to, bytes + from + 1, count - 1);
        to += count - 1;
        from += count;
        if (count < GROUP_MAX && from < *size)
            bytes[to++] = 0;
    }
    *size = to;
    return true;
}

static bool is_text(uint8_t byte)
{
    return (byte >= 32 && byte != 127) || byte == '\t' || byte == '\n' || byte == '\r' ||
           byte == 27; /* escape, which starts the terminal's colors */
}

/* What follows the last byte that text can't have. 0: it is all text. */
static size_t text_start(const PacketReader *r)
{
    size_t start = r->size;

    while (start > 0 && is_text(r->piece[start - 1]))
        start--;
    return start;
}

static void hand_text(PacketReader *r, const uint8_t *text, size_t size)
{
    if (size > 0)
        r->user->text(r->context, (const char *)text, size);
}

static bool hand_packet(PacketReader *r)
{
    uint8_t *contents = r->piece;
    size_t size = r->size;

    if (!decode(contents, &size) || size < HEADER_SIZE + CRC_SIZE ||
        size > HEADER_SIZE + PACKET_DATA_MAX + CRC_SIZE)
        return false;
    size -= CRC_SIZE;
    if (crc32(0, contents, size) != get_u32(contents + size))
        return false;

    PacketHeader header = {
        .type = contents[0],
        .connection = get_u32(contents + 1),
        .number = get_u32(contents + 5),
        .confirmed = get_u32(contents + 9),
    };
    r->user->packet(r->context, &header, contents + HEADER_SIZE, size - HEADER_SIZE);
    return true;
}

/* A zero arrived. Unless it ends a good packet, it may be the start of the next one. */
static void end_piece(PacketReader *r)
{
    if (r->size == 0)
        return;
    if (text_start(r) == 0)
        hand_text(r, r->piece, r->size);
    else if (hand_packet(r))
        r->in_piece = false;
    else
        r->damaged++;
    r->size = 0;
}

/* It is too long, or its end doesn't come. */
static void give_up_piece(PacketReader *r)
{
    size_t start = text_start(r);

    if (start > 0)
        r->damaged++;
    if (start == 0 || r->user->saves_text)
        hand_text(r, r->piece + start, r->size - start);
    r->in_piece = false;
    r->size = 0;
}

void packet_reader_init(PacketReader *r, const PacketReaderUser *user, void *context)
{
    memset(r, 0, sizeof *r);
    r->user = user;
    r->context = context;
}

void packet_reader_add(PacketReader *r, const void *bytes, size_t size, uint64_t now_us)
{
    const uint8_t *next = bytes, *end = next + size;

    if (size == 0)
        return;
    r->last_us = now_us;
    while (next < end) {
        const uint8_t *zero = memchr(next, 0, (size_t)(end - next));
        size_t length = (size_t)((zero ? zero : end) - next);

        if (r->dropping) {
            r->dropping = zero == NULL;
            r->in_piece = zero != NULL; /* it may be the start of a packet */
        } else if (!r->in_piece) {
            hand_text(r, next, length);
            r->in_piece = zero != NULL;
        } else {
            size_t room = sizeof r->piece - r->size;

            if (length >= room) { /* the rest, zero included, is seen again: as text, or dropped */
                memcpy(r->piece + r->size, next, room);
                r->size += room;
                next += room;
                give_up_piece(r);
                /* Lost bytes may have joined two packets: then it is the rest of the second. */
                r->dropping = !r->user->saves_text;
                continue;
            }
            memcpy(r->piece + r->size, next, length);
            r->size += length;
            if (zero)
                end_piece(r);
        }
        next += length + (zero != NULL);
    }
}

void packet_reader_quiet(PacketReader *r, uint64_t now_us)
{
    if (now_us < r->last_us + PACKET_QUIET_US)
        return;
    if (r->in_piece)
        give_up_piece(r);
    r->dropping = false; /* its zero was lost too */
}
