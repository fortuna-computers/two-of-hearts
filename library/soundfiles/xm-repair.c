/* See xm-repair.h.
 *
 * libxm goes through a file twice: to add up how much memory it needs, and to fill it. Where the two don't understand
 * the same, it writes outside. This goes the same way through the parts, before it:
 *
 *   the header, the patterns (a header and packed notes), and the instruments (a header, the headers of its samples, and
 *   their bytes), each after the other. The lengths are in the headers.
 *
 * What is past the end of the file counts as zeros, for libxm too: so a file that was cut short has empty patterns and
 * instruments without samples from there on. */
#include "xm-repair.h"

#include <string.h>

#include "xm-sniff.h"

#define HEADER_BYTES        (60 + 276) /* the fixed part, with the table of the song's order */
#define SAMPLE_HEADER_BYTES 40
#define MOST_ROWS           (65535 - 64) /* of all patterns; libxm may add one of 64 rows */
#define SIXTEEN_BITS        0x10         /* in a sample's kind */

typedef struct {
    uint8_t *data;
    uint32_t size;
} Bytes;

static unsigned get8(const Bytes *b, uint32_t at) { return at < b->size ? b->data[at] : 0; }
static unsigned get16(const Bytes *b, uint32_t at) { return get8(b, at) | get8(b, at + 1) << 8; }
static uint32_t get32(const Bytes *b, uint32_t at) { return get16(b, at) | (uint32_t)get16(b, at + 2) << 16; }

static void put8(Bytes *b, uint32_t at, uint8_t value)
{
    if (at < b->size)
        b->data[at] = value;
}

static void clear(Bytes *b, uint32_t at, uint32_t count)
{
    for (; count; at++, count--)
        put8(b, at, 0);
}

/* A length longer than any file, which would also make the sums below wrap around. */
static bool too_long(uint32_t length) { return length > XM_REPAIR_MOST; }

/* The pattern at *at, which moves to what follows it. Adds its rows to *rows. */
static bool repair_pattern(Bytes *b, uint32_t *at, uint32_t *rows)
{
    uint32_t header = get32(b, *at), notes = get16(b, *at + 7);

    if (too_long(header))
        return false;
    if (notes && *at + header > b->size) { /* they would be read from far outside */
        clear(b, *at + 7, 2);
        notes = 0;
    }
    if (!notes) { /* an empty pattern has 64 rows, whatever it says */
        put8(b, *at + 5, 64);
        put8(b, *at + 6, 0);
    }
    *rows += notes ? get16(b, *at + 5) : 64;
    *at += header + notes;
    return *rows <= MOST_ROWS;
}

/* The sample whose header is at `header` and whose bytes are at *at, which moves to what follows them. */
static bool repair_sample(Bytes *b, uint32_t header, uint32_t *at)
{
    uint32_t length = get32(b, header);

    if (too_long(length))
        return false;
    if (too_long(get32(b, header + 4)) || too_long(get32(b, header + 8)))
        clear(b, header + 4, 8); /* the loop: its start and length */
    if ((get8(b, header + 14) & SIXTEEN_BITS) && length % 2) {
        /* libxm skips this last half of a sample in only one of its two passes: it goes away. */
        length--;
        b->data[header] &= 0xfe;
        if (*at + length < b->size) {
            b->size--;
            memmove(b->data + *at + length, b->data + *at + length + 1, b->size - (*at + length));
            b->data[b->size] = 0;
        }
    }
    *at += length;
    return true;
}

static bool repair_instrument(Bytes *b, uint32_t *at)
{
    uint32_t header = get32(b, *at);
    unsigned samples = get16(b, *at + 27);

    if (too_long(header))
        return false;
    /* The first pass takes the number of samples with 16 bits, also from after a short header; the second with 8. */
    if (header < 29 && samples)
        return false;
    if (samples > 255) {
        clear(b, *at + 28, 1);
        samples &= 255;
    }
    if (header > 235 && get8(b, *at + 235) > 3) /* the wave of its vibrato */
        clear(b, *at + 235, 1);

    uint32_t headers = *at + header;

    *at = headers + samples * SAMPLE_HEADER_BYTES;
    for (unsigned i = 0; i < samples; i++)
        if (!repair_sample(b, headers + i * SAMPLE_HEADER_BYTES, at))
            return false;
    return true;
}

bool xm_repair(uint8_t *data, uint32_t *size)
{
    Bytes b = { data, *size };

    if (!xmf_sniff(data, *size) || *size < HEADER_BYTES)
        return false;

    uint32_t header = get32(&b, 60), at = 60 + header, rows = 0;
    unsigned places = get16(&b, 64), channels = get16(&b, 68), patterns = get16(&b, 70), instruments = get16(&b, 72),
             beats = get16(&b, 78);

    if (too_long(header) || !places || !channels || !beats) /* it divides by the beats per minute */
        return false;
    for (unsigned i = 0; i < patterns; i++)
        if (!repair_pattern(&b, &at, &rows))
            return false;
    for (unsigned i = 0; i < instruments; i++)
        if (!repair_instrument(&b, &at))
            return false;
    *size = b.size;
    return true;
}
