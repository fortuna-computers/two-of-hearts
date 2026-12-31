#include "test-picture.h"

#include <stdbool.h>
#include <string.h>

/* The palette: a black, then four ramps of 16 steps. */
#define STEPS 16
#define RAMPS 4 /* red, green, blue and gray */
#define BLACK 0
#define WHITE (TEST_PICTURE_COLORS - 1)

#define RAMP_HEIGHT 40
#define RAMPS_TOP 32
#define LINES_SIZE 128 /* of the squares with lines of 1 pixel, at both sides of the circle */
#define SIDE_MARGIN 32

void test_picture_palette(Color colors[TEST_PICTURE_COLORS])
{
    colors[BLACK] = (Color){ 0, 0, 0 };
    for (unsigned i = 0; i < STEPS; i++) {
        uint8_t level = (uint8_t)(i * 17);
        colors[1 + i] = (Color){ .red = level };
        colors[1 + STEPS + i] = (Color){ .green = level };
        colors[1 + 2 * STEPS + i] = (Color){ .blue = level };
        colors[1 + 3 * STEPS + i] = (Color){ level, level, level };
    }
}

static void ramp_line(uint8_t *pixels, unsigned ramp, unsigned width)
{
    unsigned step_width = (width - 2 * SIDE_MARGIN) / STEPS;

    for (unsigned i = 0; i < STEPS; i++)
        memset(pixels + SIDE_MARGIN + i * step_width, (int)(1 + ramp * STEPS + i), step_width);
}

/* The two points of a circle 2 pixels thick: where the distance from the center passes. */
static void circle_line(uint8_t *pixels, int dy, int center, int radius)
{
    int outside = radius * radius, inside = (radius - 2) * (radius - 2);

    for (int dx = -radius; dx <= radius; dx++) {
        int distance = dx * dx + dy * dy;
        if (distance <= outside && distance > inside)
            pixels[center + dx] = WHITE;
    }
}

void test_picture_line(uint8_t *pixels, unsigned y, unsigned width, unsigned height)
{
    const unsigned ramps_end = RAMPS_TOP + RAMPS * RAMP_HEIGHT;
    const int center_y = (int)(ramps_end + height) / 2, dy = (int)y - center_y;
    const int radius = (int)(height - ramps_end) / 2 - 16;

    memset(pixels, y == 0 || y == height - 1 ? WHITE : BLACK, width);
    if (y >= RAMPS_TOP && y < ramps_end)
        ramp_line(pixels, (y - RAMPS_TOP) / RAMP_HEIGHT, width);
    if (dy >= -radius && dy <= radius)
        circle_line(pixels, dy, (int)width / 2, radius);
    if (dy >= -LINES_SIZE / 2 && dy < LINES_SIZE / 2) {
        for (unsigned x = 0; x < LINES_SIZE; x += 2)
            pixels[SIDE_MARGIN + x] = WHITE; /* upright */
        if (dy % 2 == 0)
            memset(pixels + width - SIDE_MARGIN - LINES_SIZE, WHITE, LINES_SIZE);
    }
    pixels[0] = pixels[width - 1] = WHITE;
}
