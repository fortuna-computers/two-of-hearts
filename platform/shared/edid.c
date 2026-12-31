#include "edid.h"

#include <string.h>

#define ESTABLISHED_800X600 35 /* the byte, and in it the bit of 800x600 at 60 Hz */
#define ESTABLISHED_800X600_BIT 0x01
#define FIRST_DESCRIPTOR 54
#define DESCRIPTOR_SIZE 18
#define DESCRIPTOR_COUNT 4
#define TAG_LIMITS 0xFD

/* In hundredths of Hz and of kHz. */
typedef struct {
    uint32_t v, h;
} Signal;

static const Signal signal_wide = { 6005, 3375 };
static const Signal signal_normal = { 6032, 3788 };

static bool is_good(const uint8_t *block)
{
    static const uint8_t header[] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    uint8_t sum = 0;

    for (unsigned i = 0; i < EDID_SIZE; i++)
        sum += block[i];
    return sum == 0 && memcmp(block, header, sizeof header) == 0;
}

/* The first descriptor, if it is a timing: a pixel clock that isn't 0. */
static void preferred_size(const uint8_t *block, MonitorSays *out)
{
    const uint8_t *timing = block + FIRST_DESCRIPTOR;
    unsigned width = timing[2] | (timing[4] & 0xF0) << 4;
    unsigned height = timing[5] | (timing[7] & 0xF0) << 4;

    if ((timing[0] == 0 && timing[1] == 0) || width == 0 || height == 0)
        return;
    if (timing[17] & 0x80) /* interlaced: the timing has half the lines */
        height *= 2;
    out->width = (uint16_t)width;
    out->height = (uint16_t)height;
}

/* With 1% of room, since 1366x768 is sold as 16:9. */
static bool is_16_9(uint32_t width, uint32_t height)
{
    return width * 900 > height * 16 * 99 && width * 900 < height * 16 * 101;
}

static const uint8_t *limits_descriptor(const uint8_t *block)
{
    for (unsigned i = 0; i < DESCRIPTOR_COUNT; i++) {
        const uint8_t *descriptor = block + FIRST_DESCRIPTOR + i * DESCRIPTOR_SIZE;

        if (descriptor[0] == 0 && descriptor[1] == 0 && descriptor[3] == TAG_LIMITS)
            return descriptor;
    }
    return NULL;
}

/* The limits are whole numbers, so half a unit beyond them is still inside. */
static bool is_between(uint32_t hundredths, uint32_t min, uint32_t max)
{
    return hundredths + 50 >= min * 100 && hundredths <= max * 100 + 50;
}

static bool is_inside(const uint8_t *limits, Signal signal)
{
    /* EDID 1.4: each of these flags adds 255 to one limit. */
    uint8_t flags = limits[4];
    uint32_t min_v = limits[5] + ((flags & 0x03) == 0x03 ? 255 : 0);
    uint32_t max_v = limits[6] + (flags & 0x02 ? 255 : 0);
    uint32_t min_h = limits[7] + ((flags & 0x0C) == 0x0C ? 255 : 0);
    uint32_t max_h = limits[8] + (flags & 0x08 ? 255 : 0);

    return is_between(signal.v, min_v, max_v) && is_between(signal.h, min_h, max_h);
}

bool edid_read(const uint8_t *block, MonitorSays *out)
{
    *out = (MonitorSays){ .wide = MONITOR_UNKNOWN, .normal = MONITOR_UNKNOWN };
    if (!block || !is_good(block))
        return false;

    const uint8_t *limits = limits_descriptor(block);

    preferred_size(block, out);
    if (out->width != 0) {
        if (!is_16_9(out->width, out->height))
            out->wide = MONITOR_REFUSES;
        else if (limits)
            out->wide = is_inside(limits, signal_wide) ? MONITOR_ACCEPTS : MONITOR_REFUSES;
    }
    if (block[ESTABLISHED_800X600] & ESTABLISHED_800X600_BIT ||
        (limits && is_inside(limits, signal_normal)))
        out->normal = MONITOR_ACCEPTS;
    return true;
}
