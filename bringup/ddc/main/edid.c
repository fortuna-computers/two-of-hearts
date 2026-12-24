#include "edid.h"

#include <stdio.h>
#include <string.h>

#define DESCRIPTOR_COUNT 4
#define DESCRIPTOR_SIZE 18
#define FIRST_DESCRIPTOR 54
#define FIRST_STANDARD 38
#define STANDARD_COUNT 8
#define FIRST_ESTABLISHED 35

#define TAG_NAME 0xFC
#define TAG_LIMITS 0xFD

const uint8_t edid_header[EDID_HEADER_SIZE] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};

typedef struct {
    int min_v_hz, max_v_hz, min_h_khz, max_h_khz;
} limits_t;

// From bit 7 of byte 35 on. Byte 37 has only one, in its bit 7.
static const char *const established[] = {
    "720x400@70",  "720x400@88",          "640x480@60",   "640x480@67",  "640x480@72",
    "640x480@75",  "800x600@56",          "800x600@60",   "800x600@72",  "800x600@75",
    "832x624@75",  "1024x768@87 (interlaced)", "1024x768@60", "1024x768@70", "1024x768@75",
    "1280x1024@75", "1152x870@75",
};
#define ESTABLISHED_COUNT (sizeof(established) / sizeof(established[0]))

static const struct {
    const char *name;
    double h_khz, v_hz;
} our_signals[] = {
    {"800x600", 37.88, 60.3},
    {"960x540", 33.75, 60.05},
};
#define OUR_SIGNALS (sizeof(our_signals) / sizeof(our_signals[0]))

bool edid_header_ok(const uint8_t *block)
{
    return memcmp(block, edid_header, EDID_HEADER_SIZE) == 0;
}

bool edid_sum_ok(const uint8_t block[EDID_BLOCK_SIZE])
{
    uint8_t sum = 0;
    for (int i = 0; i < EDID_BLOCK_SIZE; i++)
        sum += block[i];
    return sum == 0;
}

int edid_extra_blocks(const uint8_t block[EDID_BLOCK_SIZE])
{
    return block[126];
}

void edid_print_raw(const uint8_t block[EDID_BLOCK_SIZE])
{
    for (int i = 0; i < EDID_BLOCK_SIZE; i++)
        printf("%02x%c", block[i], i % 16 == 15 ? '\n' : ' ');
}

static void print_identity(const uint8_t *block)
{
    // Three letters of 5 bits, where 1 is A.
    int letters = block[8] << 8 | block[9];
    printf("manufacturer: %c%c%c\n", '@' + (letters >> 10 & 31), '@' + (letters >> 5 & 31),
           '@' + (letters & 31));
    printf("EDID version: %d.%d\n", block[18], block[19]);
    printf("input: %s\n", block[20] & 0x80 ? "digital" : "analog");
    printf("size: %d x %d cm\n", block[21], block[22]);
}

static void print_established(const uint8_t *block)
{
    printf("established modes:");
    for (int i = 0; i < ESTABLISHED_COUNT; i++) {
        if (block[FIRST_ESTABLISHED + i / 8] & 0x80 >> i % 8)
            printf(" %s", established[i]);
    }
    printf("\n");
}

static void print_standard(const uint8_t *block)
{
    printf("standard modes:");
    for (int i = 0; i < STANDARD_COUNT; i++) {
        const uint8_t *mode = &block[FIRST_STANDARD + 2 * i];
        if (mode[0] == 0x01 && mode[1] == 0x01)
            continue;
        // Shape codes; before EDID 1.3, code 0 meant 1:1.
        static const struct {
            int w, h;
        } shapes[] = {{16, 10}, {4, 3}, {5, 4}, {16, 9}};
        int width = (mode[0] + 31) * 8;
        int shape = mode[1] >> 6;
        printf(" %dx%d@%d", width, width * shapes[shape].h / shapes[shape].w,
               (mode[1] & 0x3F) + 60);
    }
    printf("\n");
}

static const char *shape_name(int width, int height)
{
    static const struct {
        const char *name;
        double ratio;
    } shapes[] = {{"4:3", 4.0 / 3}, {"5:4", 5.0 / 4}, {"16:10", 16.0 / 10}, {"16:9", 16.0 / 9}};
    double ratio = height ? (double)width / height : 0;
    for (int i = 0; i < sizeof(shapes) / sizeof(shapes[0]); i++) {
        // 1% of room, because 1366x768 is sold as 16:9.
        if (ratio > shapes[i].ratio * 0.99 && ratio < shapes[i].ratio * 1.01)
            return shapes[i].name;
    }
    return "other";
}

static void print_timing(const uint8_t *timing, bool preferred)
{
    int pixel_clock = (timing[0] | timing[1] << 8) * 10000;
    int width = timing[2] | (timing[4] & 0xF0) << 4;
    int h_blank = timing[3] | (timing[4] & 0x0F) << 8;
    int height = timing[5] | (timing[7] & 0xF0) << 4;
    int v_blank = timing[6] | (timing[7] & 0x0F) << 8;
    int total = (width + h_blank) * (height + v_blank);
    printf("%s: %dx%d%s, pixel clock %.2f MHz, %.2f Hz\n",
           preferred ? "preferred mode" : "detailed mode", width, height,
           timing[17] & 0x80 ? " (interlaced)" : "", pixel_clock / 1e6,
           total ? (double)pixel_clock / total : 0);
    if (preferred)
        printf("shape: %s\n", shape_name(width, height));
}

static void print_name(const uint8_t *descriptor)
{
    printf("name: ");
    for (int i = 5; i < DESCRIPTOR_SIZE && descriptor[i] != '\n'; i++)
        putchar(descriptor[i] >= ' ' && descriptor[i] < 0x7F ? descriptor[i] : '?');
    printf("\n");
}

static limits_t read_limits(const uint8_t *descriptor)
{
    // EDID 1.4: each of these flags adds 255 to one limit.
    int flags = descriptor[4];
    return (limits_t){
        .min_v_hz = descriptor[5] + ((flags & 0x03) == 0x03 ? 255 : 0),
        .max_v_hz = descriptor[6] + (flags & 0x02 ? 255 : 0),
        .min_h_khz = descriptor[7] + ((flags & 0x0C) == 0x0C ? 255 : 0),
        .max_h_khz = descriptor[8] + (flags & 0x08 ? 255 : 0),
    };
}

static void print_limits(limits_t limits)
{
    printf("limits: %d-%d Hz vertical, %d-%d kHz horizontal\n", limits.min_v_hz, limits.max_v_hz,
           limits.min_h_khz, limits.max_h_khz);
    for (int i = 0; i < OUR_SIGNALS; i++) {
        bool inside = our_signals[i].v_hz >= limits.min_v_hz &&
                      our_signals[i].v_hz <= limits.max_v_hz &&
                      our_signals[i].h_khz >= limits.min_h_khz &&
                      our_signals[i].h_khz <= limits.max_h_khz;
        printf("our %s (%.2f kHz, %.1f Hz): %s the limits\n", our_signals[i].name,
               our_signals[i].h_khz, our_signals[i].v_hz, inside ? "inside" : "OUTSIDE");
    }
}

void edid_print(const uint8_t block[EDID_BLOCK_SIZE])
{
    print_identity(block);
    print_established(block);
    print_standard(block);
    bool has_limits = false;
    for (int i = 0; i < DESCRIPTOR_COUNT; i++) {
        const uint8_t *descriptor = &block[FIRST_DESCRIPTOR + i * DESCRIPTOR_SIZE];
        // A pixel clock of 0 marks a descriptor that isn't a timing.
        if (descriptor[0] || descriptor[1]) {
            print_timing(descriptor, i == 0);
        } else if (descriptor[3] == TAG_NAME) {
            print_name(descriptor);
        } else if (descriptor[3] == TAG_LIMITS) {
            print_limits(read_limits(descriptor));
            has_limits = true;
        }
    }
    if (!has_limits)
        printf("limits: not given\n");
    printf("extra blocks: %d\n", edid_extra_blocks(block));
}
