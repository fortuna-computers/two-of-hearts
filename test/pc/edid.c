/* What a monitor says about our modes (platform/shared/edid.h). The blocks are built here. */
#include "edid.h"

#include <string.h>

#include "kernel.h"
#include "test.h"

#define DESCRIPTOR(i) (54 + (i) * 18)

typedef struct {
    unsigned width, height; /* of the preferred timing; 0: no timing */
    bool interlaced;
    bool lists_800x600;
    unsigned min_v, max_v, min_h, max_h; /* max_v 0: no limits */
    uint8_t limit_flags;
    unsigned limits_at; /* the descriptor, 1 to 3 */
} Monitor;

static void set_sum(uint8_t block[EDID_SIZE])
{
    uint8_t sum = 0;

    for (unsigned i = 0; i < EDID_SIZE - 1; i++)
        sum += block[i];
    block[EDID_SIZE - 1] = (uint8_t)-sum;
}

static void set_header(uint8_t block[EDID_SIZE])
{
    memset(block + 1, 0xff, 6);
    block[0] = block[7] = 0;
}

static void build(uint8_t block[EDID_SIZE], const Monitor *monitor)
{
    memset(block, 0, EDID_SIZE);
    set_header(block);
    if (monitor->lists_800x600)
        block[35] = 0x01;
    if (monitor->width) {
        uint8_t *timing = block + DESCRIPTOR(0);
        unsigned height = monitor->interlaced ? monitor->height / 2 : monitor->height;

        timing[0] = 0x02;
        timing[1] = 0x3a;
        timing[2] = monitor->width & 0xff;
        timing[4] = (monitor->width >> 4) & 0xf0;
        timing[5] = height & 0xff;
        timing[7] = (height >> 4) & 0xf0;
        timing[17] = monitor->interlaced ? 0x80 : 0;
    }
    if (monitor->max_v) {
        uint8_t *limits = block + DESCRIPTOR(monitor->limits_at ? monitor->limits_at : 1);

        limits[3] = 0xfd;
        limits[4] = monitor->limit_flags;
        limits[5] = (uint8_t)monitor->min_v;
        limits[6] = (uint8_t)monitor->max_v;
        limits[7] = (uint8_t)monitor->min_h;
        limits[8] = (uint8_t)monitor->max_h;
    }
    set_sum(block);
}

static void check_block(const uint8_t *block, MonitorAnswer wide, MonitorAnswer normal,
                        const char *file, int line)
{
    MonitorSays says;

    test_check(edid_read(block, &says), file, line, "the block is good");
    test_check(says.wide == wide, file, line, "wide");
    test_check(says.normal == normal, file, line, "normal");
}

static void check_monitor(Monitor monitor, MonitorAnswer wide, MonitorAnswer normal,
                          const char *file, int line)
{
    uint8_t block[EDID_SIZE];

    build(block, &monitor);
    check_block(block, wide, normal, file, line);
}

#define CHECK_MONITOR(wide, normal, ...) \
    check_monitor((Monitor){ __VA_ARGS__ }, (wide), (normal), __FILE__, __LINE__)

#define YES MONITOR_ACCEPTS
#define NO MONITOR_REFUSES
#define MAYBE MONITOR_UNKNOWN

/* A real block, of the HP E233, as the board read it. Its serial numbers are 0 here. */
static const uint8_t hp_e233[EDID_SIZE] = {
    0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x22, 0x0e, 0x61, 0x34, 0x00, 0x00, 0x00, 0x00,
    0x0f, 0x1f, 0x01, 0x03, 0x68, 0x33, 0x1d, 0x78, 0x2a, 0xeb, 0xf5, 0xa6, 0x56, 0x51, 0x9c, 0x26,
    0x10, 0x50, 0x54, 0xa1, 0x08, 0x00, 0xd1, 0xc0, 0x81, 0xc0, 0xa9, 0xc0, 0xb3, 0x00, 0x95, 0x00,
    0x81, 0x00, 0x81, 0x80, 0x01, 0x01, 0x02, 0x3a, 0x80, 0x18, 0x71, 0x38, 0x2d, 0x40, 0x58, 0x2c,
    0x45, 0x00, 0xfd, 0x1e, 0x11, 0x00, 0x00, 0x1e, 0x00, 0x00, 0x00, 0xfd, 0x00, 0x32, 0x3c, 0x1e,
    0x50, 0x11, 0x00, 0x0a, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xfc, 0x00, 0x48,
    0x50, 0x20, 0x45, 0x32, 0x33, 0x33, 0x0a, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xff,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x77,
};

/* The first two as measured: modules/kernel/video.md "Modes". */
static void test_known_monitors(void)
{
    /* The Dell P2422H. */
    CHECK_MONITOR(YES, YES, .width = 1920, .height = 1080, .lists_800x600 = true, .min_v = 56,
                  .max_v = 76, .min_h = 30, .max_h = 83);
    /* The A1703-T. */
    CHECK_MONITOR(NO, YES, .width = 1280, .height = 1024, .lists_800x600 = true);

    uint8_t block[EDID_SIZE];
    MonitorSays says;

    build(block, &(Monitor){ .width = 1920, .height = 1080 });
    CHECK(edid_read(block, &says) && says.width == 1920 && says.height == 1080);

    check_block(hp_e233, YES, YES, __FILE__, __LINE__);
    CHECK(edid_read(hp_e233, &says) && says.width == 1920 && says.height == 1080);
}

static void test_limits(void)
{
    CHECK_MONITOR(MAYBE, MAYBE, .width = 1920, .height = 1080);
    CHECK_MONITOR(NO, MAYBE, .width = 1920, .height = 1080, .min_v = 56, .max_v = 76, .min_h = 50,
                  .max_h = 83);
    CHECK_MONITOR(YES, YES, .width = 1920, .height = 1080, .min_v = 50, .max_v = 60, .min_h = 30,
                  .max_h = 83);
    CHECK_MONITOR(YES, YES, .width = 1920, .height = 1080, .min_v = 50, .max_v = 75, .min_h = 34,
                  .max_h = 80);
    CHECK_MONITOR(NO, YES, .width = 1920, .height = 1080, .min_v = 50, .max_v = 75, .min_h = 35,
                  .max_h = 80);

    /* In the second and in the fourth descriptor. */
    for (unsigned at = 1; at <= 3; at += 2)
        CHECK_MONITOR(YES, YES, .width = 1920, .height = 1080, .min_v = 56, .max_v = 76,
                      .min_h = 30, .max_h = 83, .limits_at = at);

    /* EDID 1.4: 255 more. A maximum of 1 is then 256, a minimum of 1 is 256. */
    CHECK_MONITOR(YES, YES, .width = 1920, .height = 1080, .min_v = 50, .max_v = 1, .min_h = 30,
                  .max_h = 1, .limit_flags = 0x0a);
    CHECK_MONITOR(NO, MAYBE, .width = 1920, .height = 1080, .min_v = 1, .max_v = 1, .min_h = 30,
                  .max_h = 83, .limit_flags = 0x03);
    CHECK_MONITOR(NO, MAYBE, .width = 1920, .height = 1080, .min_v = 50, .max_v = 75, .min_h = 1,
                  .max_h = 1, .limit_flags = 0x0c);
}

static void test_shapes(void)
{
    CHECK_MONITOR(YES, YES, .width = 1366, .height = 768, .min_v = 56, .max_v = 76, .min_h = 30,
                  .max_h = 83);
    CHECK_MONITOR(NO, YES, .width = 1920, .height = 1200, .min_v = 56, .max_v = 76, .min_h = 30,
                  .max_h = 83);
    CHECK_MONITOR(YES, YES, .width = 1920, .height = 1080, .interlaced = true, .min_v = 56,
                  .max_v = 76, .min_h = 30, .max_h = 83);

    /* Not listed and outside the limits. */
    CHECK_MONITOR(YES, MAYBE, .width = 1920, .height = 1080, .min_v = 56, .max_v = 76, .min_h = 30,
                  .max_h = 35);

    /* No preferred size. */
    CHECK_MONITOR(MAYBE, YES, .lists_800x600 = true);
    CHECK_MONITOR(MAYBE, YES, .min_v = 56, .max_v = 76, .min_h = 30, .max_h = 83);
    CHECK_MONITOR(MAYBE, MAYBE, .width = 0);
}

static void check_bad(const uint8_t *block, const char *file, int line)
{
    MonitorSays says = { .wide = MONITOR_ACCEPTS, .normal = MONITOR_ACCEPTS, .width = 1 };

    test_check(!edid_read(block, &says), file, line, "the block is refused");
    test_check(says.wide == MONITOR_UNKNOWN && says.normal == MONITOR_UNKNOWN && says.width == 0 &&
                   says.height == 0,
               file, line, "nothing is known");
}

#define CHECK_BAD(block) check_bad((block), __FILE__, __LINE__)

static void test_damaged(void)
{
    uint8_t block[EDID_SIZE];

    CHECK_BAD(NULL);
    memset(block, 0, sizeof block);
    CHECK_BAD(block);
    memset(block, 0xff, sizeof block);
    CHECK_BAD(block);

    build(block, &(Monitor){ .width = 1920, .height = 1080, .lists_800x600 = true });
    block[60] ^= 0x04;
    CHECK_BAD(block);

    build(block, &(Monitor){ .width = 1920, .height = 1080, .lists_800x600 = true });
    block[3] = 0xfe;
    set_sum(block);
    CHECK_BAD(block);
}

static uint32_t random_state = 57;

static uint8_t random_byte(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return (uint8_t)(random_state >> 8);
}

static void test_random(void)
{
    unsigned wrong = 0;

    for (unsigned n = 0; n < 100000; n++) {
        uint8_t block[EDID_SIZE];
        MonitorSays says;

        for (unsigned i = 0; i < EDID_SIZE; i++)
            block[i] = random_byte();
        set_header(block);
        set_sum(block);
        wrong += !edid_read(block, &says) || says.wide > MONITOR_REFUSES ||
                 says.normal > MONITOR_REFUSES;
    }
    CHECK(wrong == 0);
}

void kernel_main(void)
{
    test_known_monitors();
    test_limits();
    test_shapes();
    test_damaged();
    test_random();
    test_end();
}
