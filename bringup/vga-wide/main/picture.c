#include "picture.h"

#define WHITE 0xFF
#define DIGIT_W 3
#define DIGIT_H 5
#define DIGIT_SCALE 16
#define CIRCLE_RADIUS 200
#define BAR_W 30
#define BAR_H 120
#define MARGIN 10

//                                R3 R2 R1 R0  G3 G2 G1 G0  B3 B2 B1 B0
const routing_t picture_routing = {7, 6, 5, 7,  4, 3, 2, 4,  1, 0, 1, 0};

// Three bits per row, from the top.
static const uint8_t digits[10][DIGIT_H] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};

typedef struct {
    uint8_t *fb;
    int width, height;
} canvas_t;

static void fill_rect(const canvas_t *c, int x, int y, int w, int h, uint8_t value)
{
    for (int row = y; row < y + h; row++) {
        for (int col = x; col < x + w; col++)
            c->fb[row * c->width + col] = value;
    }
}

static void draw_digit(const canvas_t *c, int x, int y, int digit)
{
    for (int row = 0; row < DIGIT_H; row++) {
        for (int col = 0; col < DIGIT_W; col++) {
            if (digits[digit][row] >> (DIGIT_W - 1 - col) & 1)
                fill_rect(c, x + col * DIGIT_SCALE, y + row * DIGIT_SCALE,
                          DIGIT_SCALE, DIGIT_SCALE, WHITE);
        }
    }
}

// Also what the monitor's Auto Adjust needs to find the edges.
static void draw_border(const canvas_t *c)
{
    fill_rect(c, 0, 0, c->width, 1, WHITE);
    fill_rect(c, 0, c->height - 1, c->width, 1, WHITE);
    fill_rect(c, 0, 0, 1, c->height, WHITE);
    fill_rect(c, c->width - 1, 0, 1, c->height, WHITE);
}

// The pixels whose distance to the center is the radius, give or take half a pixel.
static void draw_circle(const canvas_t *c, int center_x, int center_y, int radius)
{
    for (int y = -radius; y <= radius; y++) {
        for (int x = -radius; x <= radius; x++) {
            int distance2 = x * x + y * y, radius2 = radius * radius;
            if (distance2 > radius2 - radius && distance2 <= radius2 + radius)
                fill_rect(c, center_x + x, center_y + y, 1, 1, WHITE);
        }
    }
}

static void draw_color_bars(const canvas_t *c, int center_x, int center_y)
{
    // White, yellow, cyan, green, magenta, red, blue, black.
    static const uint8_t bars[] = {0xFF, 0xFC, 0x1F, 0x1C, 0xE3, 0xE0, 0x03, 0x00};
    for (int i = 0; i < 8; i++)
        fill_rect(c, center_x + (i - 4) * BAR_W, center_y - BAR_H / 2, BAR_W, BAR_H, bars[i]);
}

// One pixel on, one off: blurs or shimmers if the monitor samples badly. Each area runs along
// a whole side, because a small error in the sampling shows only as a band somewhere on it.
static void draw_fine_lines(const canvas_t *c)
{
    const int strip_h = 20, strip_w = 180;
    const int strip_y = c->height - MARGIN - strip_h;
    for (int x = MARGIN; x < c->width - MARGIN; x += 2)
        fill_rect(c, x, strip_y, 1, strip_h, WHITE);
    for (int y = MARGIN; y < strip_y - MARGIN; y += 2)
        fill_rect(c, c->width - MARGIN - strip_w, y, strip_w, 1, WHITE);
}

void draw_picture(uint8_t *fb, int width, int height, int number)
{
    const canvas_t canvas = {fb, width, height};
    draw_border(&canvas);
    draw_digit(&canvas, 2 * MARGIN, 2 * MARGIN, number);
    draw_circle(&canvas, width / 2, height / 2, CIRCLE_RADIUS);
    draw_color_bars(&canvas, width / 2, height / 2);
    draw_fine_lines(&canvas);
}
